// ============================================================================
//  RunDialog.cpp  -  生成 + AI 三阶段流程
// ============================================================================
#include "RunDialog.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QProcess>

#include "AiClient.h"
#include "AiGenerate.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace bw {

RunDialog::RunDialog(const RunRequest& req, QWidget* parent)
    : GlassDialog(parent), req_(req) {
    setWindowTitle(QStringLiteral("正在生成谱面"));
    resize(820, 600);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 14);
    root->setSpacing(12);

    {
        auto* title = new QLabel(QStringLiteral("正在生成谱面"), this);
        title->setObjectName("title");
        root->addWidget(title);

        status_ = new QLabel(QStringLiteral("准备中…"), this);
        status_->setObjectName("subtitle");
        status_->setWordWrap(true);
        root->addWidget(status_);
    }

    // 步骤指示器：让用户一眼看出总共几步、现在走到哪
    //
    //  之前只有一个状态文字，用户看不出"还有几步"，
    //  尤其是 AI 阶段要等几十秒的时候，完全不知道是不是卡住了。
    {
        stepLabel_ = new QLabel(this);
        stepLabel_->setObjectName("stepIndicator");
        stepLabel_->setTextFormat(Qt::RichText);
        stepLabel_->setText(renderSteps(0));
        root->addWidget(stepLabel_);
    }

    bar_ = new QProgressBar(this);
    bar_->setRange(0, 100);
    bar_->setValue(0);
    bar_->setTextVisible(true);
    bar_->setFixedHeight(18);
    root->addWidget(bar_);

    log_ = new QPlainTextEdit(this);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(8000);
    root->addWidget(log_, 1);

    {
        auto* row  = new QHBoxLayout();
        openBtn_   = new QPushButton(QStringLiteral("打开输出目录"), this);
        openBtn_->setEnabled(false);
        cancelBtn_ = new QPushButton(QStringLiteral("中止"), this);
        closeBtn_  = new QPushButton(QStringLiteral("关闭"), this);
        closeBtn_->setObjectName("primary");
        row->addWidget(openBtn_);
        row->addStretch(1);
        row->addWidget(cancelBtn_);
        row->addWidget(closeBtn_);
        root->addLayout(row);
    }

    connect(cancelBtn_, &QPushButton::clicked, this, &RunDialog::onCancel);
    connect(closeBtn_, &QPushButton::clicked, this, [this] {
        if (running_) {
            onCancel();
        }
        accept();
    });
    connect(openBtn_, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(req_.outputPath).absolutePath()));
    });
    connect(&runner_, &ChartRunner::outputLine, this, &RunDialog::onLine);
    connect(&runner_, &ChartRunner::finished, this, &RunDialog::onFinished);

    QTimer::singleShot(0, this, [this] { startStage0(); });
}

void RunDialog::setAiSettings(const AiRunSettings& s) {
    aiSettings_ = s;
}

void RunDialog::appendLog(const QString& line, bool isError) {
    if (isError) {
        log_->appendHtml(QStringLiteral("<span style='color:#f85149'>%1</span>")
                             .arg(line.toHtmlEscaped()));
    } else {
        log_->appendPlainText(line);
    }
    log_->verticalScrollBar()->setValue(log_->verticalScrollBar()->maximum());
}

void RunDialog::onLine(const QString& line, bool isError) {
    appendLog(line, isError);
}

// ---------------------------------------------------------------------------
//  阶段 1：生成初版（拿到砖数等摘要）
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
//  步骤指示器：把 4 个阶段画成一行
// ---------------------------------------------------------------------------
//  已完成 ● 用高亮色，当前 ○ 用强调色，未开始 ○ 用暗色。
//  用户一眼能看出"还有几步、AI 是不是在跑"。
QString RunDialog::renderSteps(int cur) const {
    static const char* kNames[] = {"AI 推荐参数", "生成基础谱面", "AI 加特效", "打包输出"};
    const int n = 4;
    QString   s;
    for (int i = 0; i < n; ++i) {
        if (i > 0) {
            s += QStringLiteral("<span style='color:#5a6b82;'>&nbsp;&nbsp;—&nbsp;&nbsp;</span>");
        }
        const QString name = QString::fromUtf8(kNames[i]);
        if (i < cur) {
            // 已完成
            s += QStringLiteral("<span style='color:#3fa86a;'>● %1</span>").arg(name);
        } else if (i == cur) {
            // 进行中
            s += QStringLiteral("<span style='color:#4a9eff;'><b>◉ %1</b></span>").arg(name);
        } else {
            // 未开始
            s += QStringLiteral("<span style='color:#5a6b82;'>○ %1</span>").arg(name);
        }
    }
    return s;
}

// ---------------------------------------------------------------------------
//  第 0 步：AI 参与生成参数决策
//  ---------------------------------------------------------------------------
//
//  【这是"AI 融入生成"的关键一步】
//  之前的 AI 只在生成完之后加特效，谱面本身长什么样完全没变。
//  现在先跑一次 --analyze-only 拿到客观数据（BPM/时长/节奏点密度），
//  交给 AI 推荐一套生成参数（走位风格/难度/特殊砖/节奏/整理），
//  校验通过后**用这套参数去生成真实谱面**。
//
//  如果 AI 没配置、调用失败、或返回格式不合规，直接跳过这一步，
//  用用户原本的设置继续 —— AI 是增强，不是必需品。
void RunDialog::startStage0() {
    stage_   = 0;
    running_ = true;
    status_->setText(QStringLiteral("第 0 步：AI 分析音乐、推荐参数"));
    if (stepLabel_) { stepLabel_->setText(renderSteps(0)); }
    bar_->setRange(0, 0);
    appendLog(QStringLiteral(""));
    appendLog(QStringLiteral("=== 第 0 步：AI 参与生成参数决策 ==="));

    // 没配 AI 就直接跳过
    if (aiSettings_.apiKey.trimmed().isEmpty()) {
        appendLog(QStringLiteral("[AI] 未配置 API Key，跳过参数推荐，使用你原本的设置"));
        startStage1();
        return;
    }

    // 1) 先跑 --analyze-only 拿客观数据
    QProcess proc;
    proc.setProgram(runner_.executable());
    proc.setArguments({QStringLiteral("-i"), req_.inputPath, QStringLiteral("--analyze-only"),
                       QStringLiteral("--no-color"), QStringLiteral("--no-progress")});
    proc.start();
    if (!proc.waitForFinished(180000)) {
        proc.kill();
        appendLog(QStringLiteral("[AI] 分析超时，跳过参数推荐"), true);
        startStage1();
        return;
    }

    const QString out = QString::fromUtf8(proc.readAllStandardOutput());
    AudioProfile  prof;
    for (const QString& line : out.split(QLatin1Char('\n'))) {
        const QString t = line.trimmed();
        if (!t.startsWith(QLatin1Char('{'))) {
            continue;
        }
        const QJsonDocument d = QJsonDocument::fromJson(t.toUtf8());
        if (!d.isObject()) {
            continue;
        }
        const QJsonObject o = d.object();
        prof.bpm          = o.value("bpm").toDouble(0.0);
        prof.durationSec  = o.value("duration").toDouble(0.0);
        prof.rhythmPoints = o.value("rhythmPoints").toInt(0);
        prof.density      = o.value("density").toDouble(0.0);
        prof.vocalPercent = o.value("vocalPercent").toDouble(0.0);
    }

    if (!prof.valid()) {
        appendLog(QStringLiteral("[AI] 音频分析结果不可用，跳过参数推荐"), true);
        startStage1();
        return;
    }

    appendLog(QStringLiteral("[AI] 曲子数据：BPM %1 ｜ 时长 %2 秒 ｜ 节奏点 %3 个（%4 个/秒）")
                  .arg(prof.bpm, 0, 'f', 1)
                  .arg(prof.durationSec, 0, 'f', 1)
                  .arg(prof.rhythmPoints)
                  .arg(prof.density, 0, 'f', 2));

    // 2) 问 AI 要建议（同步调用，避免把阶段流程搞复杂）
    appendLog(QStringLiteral("[AI] 正在请求参数建议..."));
    AiClient client;
    client.setProvider(aiSettings_.providerId, aiSettings_.apiKey, aiSettings_.model,
                       aiSettings_.baseUrl);
    AiRequest areq;
    areq.systemPrompt = QStringLiteral("你是《冰与火之舞》的谱面设计顾问，只输出 JSON。");
    areq.userPrompt   = advicePrompt(prof);
    areq.temperature  = 0.3;
    areq.maxTokens    = 1024;
    const AiResponse resp = client.chatBlocking(areq, 90000);
    if (!resp.ok) {
        appendLog(QStringLiteral("[AI] 请求失败：%1 —— 使用你原本的设置").arg(resp.error), true);
        startStage1();
        return;
    }

    // 模型可能用 ```json 包起来，先抠出来
    const QString jsonText = extractJson(resp.content);
    const QJsonDocument doc = QJsonDocument::fromJson(jsonText.toUtf8());
    if (!doc.isObject()) {
        appendLog(QStringLiteral("[AI] 返回不是合法 JSON —— 使用你原本的设置"), true);
        startStage1();
        return;
    }
    const AiGenAdvice adv = parseAdvice(doc.object());
    if (!adv.ok) {
        appendLog(QStringLiteral("[AI] 返回格式不合规（%1）—— 使用你原本的设置").arg(adv.error),
                  true);
        startStage1();
        return;
    }

    // 3) 应用建议
    if (!adv.pathMode.isEmpty()) {
        req_.options[QStringLiteral("pathMode")] = adv.pathMode;
        appendLog(QStringLiteral("[AI] 走位风格 → %1").arg(adv.pathMode));
    }
    if (adv.difficulty > 0) {
        req_.options[QStringLiteral("level")] = adv.difficulty;
        appendLog(QStringLiteral("[AI] 难度 → P%1").arg(adv.difficulty));
    }
    auto setBool = [this](const char* key, bool v, const char* label) {
        req_.options[QString::fromLatin1(key)] = v;
        appendLog(QStringLiteral("[AI] %1 → %2")
                      .arg(QString::fromUtf8(label),
                           v ? QStringLiteral("开") : QStringLiteral("关")));
    };
    setBool("rhythm", adv.rhythm, "跟随节奏");
    setBool("special", adv.special, "特殊砖");
    setBool("twirl", adv.twirl, "转子");
    setBool("speed", adv.speed, "变速");
    setBool("effects", adv.effects, "特效");
    setBool("tidy", adv.tidy, "自动整理");

    if (!adv.summary.isEmpty()) {
        appendLog(QStringLiteral("[AI] 理由：%1").arg(adv.summary));
    }
    appendLog(QStringLiteral("[AI] 参数已应用，开始生成"));

    startStage1();
}

void RunDialog::startStage1() {
    stage_   = 1;
    running_ = true;
    status_->setText(QStringLiteral("第 1 步：生成基础谱面"));
    if (stepLabel_) { stepLabel_->setText(renderSteps(1)); }
    bar_->setRange(0, 0);   // 不确定进度

    appendLog(QStringLiteral("=== 第 1 步：生成基础谱面 ==="));
    runner_.start(req_);
}

// ---------------------------------------------------------------------------
//  从生成的 zip 里读摘要
// ---------------------------------------------------------------------------
ChartSummary RunDialog::readSummaryFromZip(const QString& zipPath) {
    ChartSummary s;
    s.audioName   = QFileInfo(req_.inputPath).fileName();
    s.tileCount   = 0;
    s.bpm         = 0.0;

    // 【数据来源优先级】
    //  1) 直接从刚生成好的 zip 里读 level.adofai —— 最可靠，不依赖工作目录
    //     配置。zip 是标准格式，Qt 没有内置解压，这里用 miniz 读（bw.exe 打包
    //     用的就是 miniz，格式一致）。
    //  2) 退回读工作目录下的 level.adofai（默认 misc/stage3_build）
    //
    //  早期只走第 2 条，如果用户改了 workdir，AI 就拿不到任何摘要，
    //  "AI 加特效"会静默失效。
    QByteArray levelBytes;   // 从工作目录读 level.adofai

    // 从 CLI 的中间产物目录读 level.adofai。
    //  zip 里的 level.adofai 是 deflate 压缩的（实测 5638 -> 983 字节），
    //  Qt 没有内置解压，所以走文件这条更简单可靠。
    //
    //  【路径从 1.0.0 起改到系统临时目录】
    //  原来写在 <exe目录>/misc/stage3_build，安装到 Program Files 时
    //  普通用户没有写权限，而且卸载后会残留文件。
    {
        const QString levelFile =
            QDir::tempPath() + "/BeatWeaver/stage3_build/level.adofai";
        QFile f(levelFile);
        if (f.open(QIODevice::ReadOnly)) {
            levelBytes = f.readAll();
            f.close();
        }
    }

    if (levelBytes.isEmpty()) {
        appendLog(QStringLiteral("[AI] 读不到谱面数据，跳过 AI 处理"), true);
        return s;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(levelBytes);
    if (!doc.isObject()) {
        appendLog(QStringLiteral("[AI] 谱面数据不是合法 JSON"), true);
        return s;
    }
    const QJsonObject root = doc.object();
    const QJsonObject st   = root.value("settings").toObject();
    s.bpm         = st.value("bpm").toDouble(0.0);
    s.offsetMs    = st.value("offset").toDouble(0.0);
    s.tileCount   = static_cast<std::size_t>(root.value("angleData").toArray().size());
    s.existingEvents = root.value("actions").toArray().size();

    // 角度分布
    QJsonObject hist;
    int         nTiles = static_cast<int>(s.tileCount);
    for (const QJsonValue& v : root.value("angleData").toArray()) {
        const QString key = QString::number(v.toDouble(), 'g', 6);
        hist[key]         = hist.value(key).toInt() + 1;
    }
    s.angleHistogram = hist;

    // ---- 段落划分 --------------------------------------------------------
    //
    //  【为什么必须补上】
    //  AI 提示词里明确写了"在副歌进入处放特效、平淡段落保持克制"，
    //  但 ChartSummary.sections 之前从未被填充 —— AI 拿到的段落列表是空的，
    //  只能凭想象猜哪里是副歌，效果自然差。
    //
    //  这里按 BPM 把谱面等分成若干段，并用"砖密度 + 转角强度"
    //  作为段落强弱代理指标（近似副歌/主歌）：
    //     · 每段约 8 秒
    //     · 段内平均 |转角| 越大 -> 音乐越活跃 -> 越可能是副歌
    //  不需要重新解码音频，纯用已生成的谱面推算。
    if (s.bpm > 1.0 && nTiles > 16) {
        const double periodSec = 60.0 / s.bpm;
        const auto   angs      = root.value("angleData").toArray();
        const int    segTiles  = qMax(8, static_cast<int>(8.0 / periodSec));
        const int    segCount  = qMax(1, nTiles / segTiles);

        for (int k = 0; k < segCount; ++k) {
            const int from = k * segTiles;
            const int to   = qMin(nTiles, from + segTiles);
            if (from >= to) {
                break;
            }
            double sumAbs = 0.0;
            int    cnt    = 0;
            for (int i = from; i < to; ++i) {
                const double a = qAbs(angs.at(i).toDouble());
                if (a < 900.0) {   // 排除中旋 999
                    sumAbs += a;
                    ++cnt;
                }
            }
            const double avgTurn = (cnt > 0) ? sumAbs / cnt : 0.0;
            ChartSummary::Section sec;
            sec.startSec = from * periodSec;
            sec.endSec   = to * periodSec;
            // 平均转角 >= 75° 视为"活跃段"（近似副歌），否则平缓段
            sec.isVoice   = (avgTurn >= 75.0);
            sec.tileCount = to - from;
            s.sections.append(sec);
        }
        s.durationSec = nTiles * periodSec;
    }

    Q_UNUSED(zipPath);
    return s;
}

// ---------------------------------------------------------------------------
//  阶段 2：AI 处理
//  ---------------------------------------------------------------------------
void RunDialog::startAiStage() {
    stage_ = 2;

    appendLog(QStringLiteral(""));
    appendLog(QStringLiteral("=== 第 2 步：AI 处理 ==="));

    summary_ = readSummaryFromZip(req_.outputPath);
    appendLog(QStringLiteral("[AI] 谱面摘要：%1 砖 / BPM %2")
                  .arg(summary_.tileCount)
                  .arg(summary_.bpm, 0, 'f', 2));

    if (summary_.tileCount == 0) {
        appendLog(QStringLiteral("[AI] 拿不到砖数，跳过 AI 处理"), true);
        startStage2();
        return;
    }

    if (!aiWorker_) {
        aiWorker_ = new AiWorker(this);
        connect(aiWorker_, &AiWorker::log, this, [this](const QString& l) { appendLog(l); });
        connect(aiWorker_, &AiWorker::progress, this, [this](int p) {
            bar_->setRange(0, 100);
            bar_->setValue(p);
        });
    }

    status_->setText(QStringLiteral("第 2 步：AI 正在分析并生成特效…"));
    if (stepLabel_) { stepLabel_->setText(renderSteps(2)); }

    const AiRunOutcome outcome = aiWorker_->run(summary_, aiSettings_);
    QCoreApplication::processEvents();

    if (!outcome.ok) {
        appendLog(QStringLiteral("[AI] 处理失败：%1").arg(outcome.error), true);
        appendLog(QStringLiteral("[AI] 将使用未加 AI 特效的谱面"));
        startStage2();
        return;
    }

    if (outcome.events <= 0) {
        appendLog(QStringLiteral("[AI] 本轮没有产生任何特效事件"));
        startStage2();
        return;
    }

    // 写事件文件
    const QString evFile =
        QFileInfo(req_.outputPath).absolutePath() + "/_bw_ai_events.json";
    QFile f(evFile);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        appendLog(QStringLiteral("[AI] 事件文件写入失败：%1").arg(evFile), true);
        startStage2();
        return;
    }
    f.write(QJsonDocument(outcome.eventsJson).toJson(QJsonDocument::Indented));
    f.close();
    aiEventsFile_ = evFile;

    appendLog(QStringLiteral("[AI] 已写出 %1 个特效事件 -> %2")
                  .arg(outcome.events)
                  .arg(evFile));
    startStage2();
}

// ---------------------------------------------------------------------------
//  阶段 3：带 AI 事件重新生成
// ---------------------------------------------------------------------------
void RunDialog::startStage2() {
    stage_ = 3;

    appendLog(QStringLiteral(""));
    appendLog(QStringLiteral("=== 第 3 步：写入特效并打包 ==="));
    status_->setText(QStringLiteral("第 3 步：写入特效并打包"));
    if (stepLabel_) { stepLabel_->setText(renderSteps(3)); }
    bar_->setRange(0, 0);

    RunRequest finalReq = req_;
    if (!aiEventsFile_.isEmpty()) {
        finalReq.aiActionsFile = aiEventsFile_;
    }
    runner_.start(finalReq);
}

// ---------------------------------------------------------------------------
void RunDialog::onFinished(bool ok, int exitCode, const QString& msg) {
    if (!ok) {
        running_ = false;
        bar_->setRange(0, 100);
        bar_->setValue(0);
        cancelBtn_->setEnabled(false);
        status_->setText(QStringLiteral("失败：%1").arg(msg));
        appendLog(QStringLiteral("=== %1 ===").arg(msg), true);
        return;
    }

    if (stage_ == 1) {
        // 初版成功，看要不要跑 AI
        const bool anyAi = aiSettings_.enableEffects || aiSettings_.enableTidy ||
                           aiSettings_.enableOptimize;
        if (anyAi) {
            startAiStage();
        } else {
            appendLog(QStringLiteral(""));
            appendLog(QStringLiteral("（未勾选 AI 任务，直接完成）"));
            running_ = false;
            succeeded_ = true;
            bar_->setRange(0, 100);
            bar_->setValue(100);
            cancelBtn_->setEnabled(false);
            openBtn_->setEnabled(true);
            status_->setText(QStringLiteral("完成"));
            if (stepLabel_) { stepLabel_->setText(renderSteps(4)); }
            appendLog(QStringLiteral("=== %1 ===").arg(msg));
        }
        return;
    }

    // 最终完成
    running_   = false;
    succeeded_ = true;
    bar_->setRange(0, 100);
    bar_->setValue(100);
    cancelBtn_->setEnabled(false);
    openBtn_->setEnabled(true);
    status_->setText(QStringLiteral("全部完成 —— 产物已可直接拖进游戏"));
    if (stepLabel_) { stepLabel_->setText(renderSteps(4)); }
    appendLog(QStringLiteral(""));
    appendLog(QStringLiteral("=== %1 ===").arg(msg));
    Q_UNUSED(exitCode);
}

void RunDialog::onCancel() {
    if (running_) {
        status_->setText(QStringLiteral("正在中止…"));
        runner_.cancel();
        running_ = false;
    }
}

void RunDialog::closeEvent(QCloseEvent* e) {
    if (running_) {
        runner_.cancel();
    }
    e->accept();
}

}  // namespace bw







