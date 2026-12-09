// ============================================================================
//  AiWorker.h  -  AI 生成流程（真正调用 AI，多轮）
//  ---------------------------------------------------------------------------
//  之前的问题：AiFeatures 里的提示词和解析代码写好了，但**从未被调用**。
//  界面上勾了"让 AI 加特效"，实际只传了个 --effects（CLI 内置的随机特效），
//  所以用户看到"3 秒做完了"——因为根本没跑 AI。
//
//  这个类把整条链路接起来：
//    1) 生成谱面后，读出谱面的摘要（BPM、砖数、段落、角度分布）
//    2) 按用户选的强度/轮数/额外要求，逐轮请求 AI
//    3) 解析 AI 返回的指令，翻译成 ADOFAI 事件
//    4) 写成 --ai-actions 文件，交给 bw.exe 并入谱面
//    5) 每轮都通过信号把进度打到界面日志上（让用户看见 AI 在做什么）
// ============================================================================
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>

#include "AiFeatures.h"

namespace bw {

class AiClient;

// ---------------------------------------------------------------------------
//  AI 执行配置
// ---------------------------------------------------------------------------
struct AiRunSettings {
    bool             enableEffects  = false;
    EffectIntensity  intensity      = EffectIntensity::Medium;
    int              effectRounds   = 2;

    bool             enableTidy     = false;
    int              tidyRounds     = 2;

    bool             enableOptimize = false;
    int              optimizeRounds = 2;

    QString          extraRequirement;   // 用户额外要求
    QString          providerId;
    QString          apiKey;
    QString          model;
    QString          baseUrl;
};

// ---------------------------------------------------------------------------
//  AI 执行结果
// ---------------------------------------------------------------------------
struct AiRunOutcome {
    bool         ok = false;
    QString      error;
    int          rounds = 0;
    int          actions = 0;
    int          events = 0;
    QJsonArray   eventsJson;    // 翻译好的 ADOFAI 事件
    QStringList  roundLog;      // 每轮摘要
};

// ---------------------------------------------------------------------------
//  AI 执行器
// ---------------------------------------------------------------------------
class AiWorker : public QObject {
    Q_OBJECT

public:
    explicit AiWorker(QObject* parent = nullptr);
    ~AiWorker() override;

    // 同步执行（内部跑事件循环等待每个请求）。
    //  在 UI 线程调用会卡界面，所以调用方应放在 QtConcurrent 或自己的线程里；
    //  这里为了简单，先做成同步 + 进度信号，界面用 processEvents 保持刷新。
    AiRunOutcome run(const ChartSummary& summary, const AiRunSettings& settings);

signals:
    // 进度日志（显示到界面的日志区）
    void log(const QString& line);
    // 进度百分比 0~100
    void progress(int percent);

private:
    // 单轮：发一次请求 + 解析
    AiEditPlan runOneRound(AiClient* client, const ChartSummary& sum, const AiRunSettings& s,
                           AiTaskKind kind, int round, int totalRounds);

    AiClient* client_ = nullptr;
};

}  // namespace bw
