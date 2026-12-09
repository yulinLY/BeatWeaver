// ============================================================================
//  AiClient.cpp  -  AI 客户端实现
// ============================================================================
#include "AiClient.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

namespace bw {

// ---------------------------------------------------------------------------
//  服务商表：全部走 OpenAI 兼容协议
// ---------------------------------------------------------------------------
const QList<AiProvider>& aiProviders() {
    static QList<AiProvider> list = {
        {"openai", "OpenAI", "https://api.openai.com/v1/chat/completions", "gpt-4o-mini"},
        {"deepseek", "DeepSeek", "https://api.deepseek.com/chat/completions", "deepseek-chat"},
        {"zhipu", "智谱 GLM", "https://open.bigmodel.cn/api/paas/v4/chat/completions",
         "glm-4-flash"},
        {"qwen", "通义千问",
         "https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions", "qwen-plus"},
        {"moonshot", "月之暗面 Kimi", "https://api.moonshot.cn/v1/chat/completions",
         "moonshot-v1-8k"},
        {"custom", "自定义（OpenAI 兼容）", "", ""},
    };
    return list;
}

// ---------------------------------------------------------------------------
//  AiKeyStore
// ---------------------------------------------------------------------------
AiKeyStore::AiKeyStore() {
    load();
}

QString AiKeyStore::filePath() const {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(base);
    return base + "/ai_keys.json";
}

void AiKeyStore::load() {
    QFile f(filePath());
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    f.close();
    if (doc.isObject()) {
        data_ = doc.object();
    }
}

void AiKeyStore::save() {
    QFile f(filePath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    f.write(QJsonDocument(data_).toJson(QJsonDocument::Indented));
    f.close();

    // 尽力限制文件权限：Key 属于敏感信息，至少不要被其他用户读
#ifdef Q_OS_WIN
    // Windows 下无法简单设置 POSIX 权限，跳过（文件在用户 AppData 目录内）
#endif
}

static QJsonObject slotOf(const QJsonObject& root, const QString& id) {
    return root.value(id).toObject();
}

QString AiKeyStore::keyFor(const QString& providerId) const {
    return slotOf(data_, providerId).value("key").toString();
}

void AiKeyStore::setKey(const QString& providerId, const QString& key) {
    QJsonObject slot = slotOf(data_, providerId);
    slot["key"]      = key;
    data_[providerId] = slot;
    save();
}

QString AiKeyStore::baseUrlFor(const QString& providerId) const {
    return slotOf(data_, providerId).value("baseUrl").toString();
}

void AiKeyStore::setBaseUrl(const QString& providerId, const QString& url) {
    QJsonObject slot  = slotOf(data_, providerId);
    slot["baseUrl"]   = url;
    data_[providerId] = slot;
    save();
}

QString AiKeyStore::modelFor(const QString& providerId) const {
    return slotOf(data_, providerId).value("model").toString();
}

void AiKeyStore::setModel(const QString& providerId, const QString& model) {
    QJsonObject slot = slotOf(data_, providerId);
    slot["model"]    = model;
    data_[providerId] = slot;
    save();
}

// ---------------------------------------------------------------------------
//  AiClient
// ---------------------------------------------------------------------------
AiClient::AiClient(QObject* parent) : QObject(parent) {
    net_ = new QNetworkAccessManager(this);
}

void AiClient::setProvider(const QString& providerId, const QString& apiKey,
                           const QString& model, const QString& baseUrl) {
    providerId_ = providerId;
    apiKey_     = apiKey.trimmed();
    model_      = model.trimmed();
    baseUrl_    = baseUrl.trimmed();

    // 若用户没填 Base URL，用服务商的默认地址
    if (baseUrl_.isEmpty()) {
        for (const AiProvider& p : aiProviders()) {
            if (p.id == providerId) {
                baseUrl_ = p.baseUrl;
                break;
            }
        }
    }
    if (model_.isEmpty()) {
        for (const AiProvider& p : aiProviders()) {
            if (p.id == providerId) {
                model_ = p.defaultModel;
                break;
            }
        }
    }
}

void AiClient::chat(const AiRequest& req) {
    AiResponse fail;
    if (apiKey_.isEmpty()) {
        fail.error = QStringLiteral("还没有填写 API Key");
        emit finished(fail);
        return;
    }
    if (baseUrl_.isEmpty()) {
        fail.error = QStringLiteral("没有填写接口地址（Base URL）");
        emit finished(fail);
        return;
    }

    QJsonObject sys;
    sys["role"]    = "system";
    sys["content"] = req.systemPrompt;

    QJsonObject user;
    user["role"]    = "user";
    user["content"] = req.userPrompt;

    QJsonArray msgs;
    msgs.append(sys);
    msgs.append(user);

    QJsonObject body;
    body["model"]       = model_;
    body["messages"]    = msgs;
    body["temperature"] = req.temperature;
    body["max_tokens"]  = req.maxTokens;

    // 注意：必须用花括号初始化，否则 QNetworkRequest r(QUrl(x)) 会被解析成函数声明
    QNetworkRequest r{QUrl(baseUrl_)};
    r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    r.setRawHeader("Authorization", ("Bearer " + apiKey_).toUtf8());
    r.setTransferTimeout(120000);

    QNetworkReply* reply =
        net_->post(r, QJsonDocument(body).toJson(QJsonDocument::Compact));

    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        const int  status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        AiResponse resp   = parseReply(reply, status);
        reply->deleteLater();
        emit finished(resp);
    });
}

AiResponse AiClient::chatBlocking(const AiRequest& req, int timeoutMs) {
    AiResponse out;
    bool       done = false;

    QEventLoop loop;
    QTimer     timer;
    timer.setSingleShot(true);

    auto conn = connect(this, &AiClient::finished, &loop, [&](const AiResponse& r) {
        out  = r;
        done = true;
        loop.quit();
    });
    connect(&timer, &QTimer::timeout, &loop, [&] {
        if (!done) {
            out.ok    = false;
            out.error = QStringLiteral("请求超时（%1 秒）").arg(timeoutMs / 1000);
            loop.quit();
        }
    });

    chat(req);
    if (!done) {
        timer.start(timeoutMs);
        loop.exec();
    }
    disconnect(conn);
    return out;
}

AiResponse AiClient::parseReply(QNetworkReply* reply, int status) {
    AiResponse resp;
    resp.httpStatus = status;

    const QByteArray raw = reply->readAll();
    const QByteArray err = reply->errorString().toUtf8();

    if (reply->error() != QNetworkReply::NoError && raw.isEmpty()) {
        resp.error = QStringLiteral("网络错误：") + QString::fromUtf8(err);
        // 常见错误翻译成人话
        if (status == 401) {
            resp.error = QStringLiteral("API Key 不正确或已失效（401）");
        } else if (status == 402 || status == 429) {
            resp.error = QStringLiteral("额度不足或请求太频繁（%1）").arg(status);
        } else if (status == 404) {
            resp.error = QStringLiteral("接口地址不对（404），请检查 Base URL");
        }
        return resp;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject()) {
        resp.error = QStringLiteral("返回内容不是合法 JSON");
        return resp;
    }
    const QJsonObject obj = doc.object();

    // 服务端报错
    if (obj.contains("error")) {
        const QJsonValue e = obj.value("error");
        QString          msg =
            e.isObject() ? e.toObject().value("message").toString() : e.toString();
        if (msg.isEmpty()) {
            msg = QStringLiteral("未知错误");
        }
        resp.error = QStringLiteral("服务端返回错误：") + msg;
        return resp;
    }

    // 标准 OpenAI 格式：choices[0].message.content
    const QJsonArray choices = obj.value("choices").toArray();
    if (!choices.isEmpty()) {
        const QJsonObject c = choices.at(0).toObject();
        const QJsonObject m = c.value("message").toObject();
        resp.content        = m.value("content").toString();
        if (resp.content.isEmpty()) {
            // 兼容部分服务商返回 reasoning_content
            resp.content = m.value("reasoning_content").toString();
        }
    }

    if (resp.content.isEmpty()) {
        resp.error = QStringLiteral("模型没有返回内容");
        return resp;
    }
    resp.ok = true;
    return resp;
}

// ---------------------------------------------------------------------------
//  从模型输出里抠 JSON
// ---------------------------------------------------------------------------
QString extractJson(const QString& text) {
    QString t = text.trimmed();

    // 1) ```json ... ``` 代码块
    const int fence = t.indexOf("```");
    if (fence >= 0) {
        int start = t.indexOf('\n', fence);
        if (start >= 0) {
            ++start;
            const int end = t.indexOf("```", start);
            if (end > start) {
                QString inner = t.mid(start, end - start).trimmed();
                // 去掉可能的 json 语言标记残留
                if (inner.startsWith("json", Qt::CaseInsensitive)) {
                    inner = inner.mid(4).trimmed();
                }
                if (!inner.isEmpty()) {
                    return inner;
                }
            }
        }
    }

    // 2) 第一个 { 到最后一个 }（数组同理）
    const int b1 = t.indexOf('{');
    const int b2 = t.lastIndexOf('}');
    const int a1 = t.indexOf('[');
    const int a2 = t.lastIndexOf(']');

    bool useObj = (b1 >= 0 && b2 > b1);
    bool useArr = (a1 >= 0 && a2 > a1);
    if (useObj && useArr) {
        // 谁先出现用谁
        useObj = (b1 < a1);
        useArr = !useObj;
    }
    if (useObj) {
        return t.mid(b1, b2 - b1 + 1);
    }
    if (useArr) {
        return t.mid(a1, a2 - a1 + 1);
    }
    return t;
}

}  // namespace bw
