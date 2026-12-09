// ============================================================================
//  AiClient.h  -  AI 服务客户端（多服务商 + API Key 管理）
//  ---------------------------------------------------------------------------
//  支持的服务商（均为 OpenAI 兼容的 /chat/completions 协议）：
//      OpenAI       api.openai.com
//      DeepSeek     api.deepseek.com
//      智谱 GLM     open.bigmodel.cn
//      通义千问     dashscope.aliyuncs.com
//      月之暗面     api.moonshot.cn
//      自定义       用户自己填 Base URL
//
//  API Key 管理：
//    · 自动记忆：保存到 %APPDATA%/BeatWeaverStudio/ai_keys.json
//    · 自动隐藏：界面上始终以圆点显示，不显示明文
//    · 按服务商分别记忆：切换服务商自动带出各自的 Key
// ============================================================================
#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

namespace bw {

// ---------------------------------------------------------------------------
//  服务商定义
// ---------------------------------------------------------------------------
struct AiProvider {
    QString id;        // 存盘用（英文）
    QString name;      // 显示名
    QString baseUrl;   // 完整的 chat/completions 地址
    QString defaultModel;
};

const QList<AiProvider>& aiProviders();

// ---------------------------------------------------------------------------
//  API Key 存储
// ---------------------------------------------------------------------------
class AiKeyStore {
public:
    AiKeyStore();

    QString keyFor(const QString& providerId) const;
    void    setKey(const QString& providerId, const QString& key);
    QString baseUrlFor(const QString& providerId) const;
    void    setBaseUrl(const QString& providerId, const QString& url);
    QString modelFor(const QString& providerId) const;
    void    setModel(const QString& providerId, const QString& model);

    void save();
    void load();

    QString filePath() const;

private:
    QJsonObject data_;
};

// ---------------------------------------------------------------------------
//  一次对话请求
// ---------------------------------------------------------------------------
struct AiRequest {
    QString systemPrompt;
    QString userPrompt;
    double  temperature = 0.7;
    int     maxTokens   = 4096;
};

struct AiResponse {
    bool    ok = false;
    QString content;      // 模型返回的文本
    QString error;        // 失败原因（给人看的中文）
    int     httpStatus = 0;
};

// ---------------------------------------------------------------------------
//  AI 客户端
// ---------------------------------------------------------------------------
class AiClient : public QObject {
    Q_OBJECT

public:
    explicit AiClient(QObject* parent = nullptr);

    // 设置当前使用的服务商与凭据
    void setProvider(const QString& providerId, const QString& apiKey, const QString& model,
                     const QString& baseUrl = QString());

    bool ready() const { return !apiKey_.isEmpty(); }

    // 发起一次对话（异步，结果通过信号返回）
    void chat(const AiRequest& req);

    // 同步版本（内部启动事件循环等待），供批处理场景使用
    AiResponse chatBlocking(const AiRequest& req, int timeoutMs = 60000);

    QString lastError() const { return lastError_; }

signals:
    void finished(const AiResponse& resp);

private:
    AiResponse parseReply(QNetworkReply* reply, int httpStatus);

    QNetworkAccessManager* net_ = nullptr;
    QString                providerId_;
    QString                apiKey_;
    QString                model_;
    QString                baseUrl_;
    QString                lastError_;
};

// ---------------------------------------------------------------------------
//  通用工具：从模型输出里抠出 JSON（容忍 ```json 包裹与前后废话）
// ---------------------------------------------------------------------------
QString extractJson(const QString& text);

}  // namespace bw
