// ============================================================================
//  AiWorker.cpp  -  AI 生成流程实现
// ============================================================================
#include "AiWorker.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>

#include "AiClient.h"
#include "AiEvents.h"

namespace bw {

AiWorker::AiWorker(QObject* parent) : QObject(parent) {}

AiWorker::~AiWorker() = default;

// ---------------------------------------------------------------------------
//  单轮请求
// ---------------------------------------------------------------------------
AiEditPlan AiWorker::runOneRound(AiClient* client, const ChartSummary& sum,
                                 const AiRunSettings& s, AiTaskKind kind, int round,
                                 int totalRounds) {
    AiEditPlan plan;

    AiRequest req;
    req.systemPrompt = AiFeatures::systemPrompt(kind, s.intensity);

    AiRunConfig cfg;
    cfg.kind        = kind;
    cfg.intensity   = s.intensity;
    cfg.maxRounds   = totalRounds;
    cfg.extraRequirement = s.extraRequirement;
    req.userPrompt  = AiFeatures::userPrompt(sum, cfg, round);
    req.temperature = 0.8;
    req.maxTokens   = 4096;

    emit log(QStringLiteral("  → 第 %1/%2 轮：已发送谱面摘要（%3 砖 / BPM %4），等待 AI 回复…")
                 .arg(round)
                 .arg(totalRounds)
                 .arg(sum.tileCount)
                 .arg(sum.bpm, 0, 'f', 1));
    QCoreApplication::processEvents();   // 让界面能刷新

    const AiResponse resp = client->chatBlocking(req, 90000);
    if (!resp.ok) {
        plan.ok    = false;
        plan.error = resp.error;
        emit log(QStringLiteral("  ✗ 第 %1 轮失败：%2").arg(round).arg(resp.error));
        return plan;
    }

    // 解析
    plan = AiFeatures::parsePlan(resp.content, static_cast<int>(sum.tileCount) - 1);
    if (!plan.ok) {
        emit log(QStringLiteral("  ✗ 第 %1 轮返回无法解析：%2").arg(round).arg(plan.error));
        return plan;
    }

    if (plan.actions.isEmpty()) {
        emit log(QStringLiteral("  · 第 %1 轮：AI 认为这里不需要改动").arg(round));
    } else {
        emit log(QStringLiteral("  ✓ 第 %1 轮：%2 条指令（%3）")
                     .arg(round)
                     .arg(plan.actions.size())
                     .arg(plan.summary.isEmpty() ? QStringLiteral("无说明") : plan.summary));
    }
    QCoreApplication::processEvents();
    return plan;
}

// ---------------------------------------------------------------------------
//  主流程
// ---------------------------------------------------------------------------
AiRunOutcome AiWorker::run(const ChartSummary& summary, const AiRunSettings& s) {
    AiRunOutcome out;

    if (s.apiKey.trimmed().isEmpty()) {
        out.error = QStringLiteral("还没有配置 API Key。请先点主界面的「AI 设置」填好再运行。");
        emit log(QStringLiteral("✗ ") + out.error);
        return out;
    }

    client_ = new AiClient(this);
    client_->setProvider(s.providerId, s.apiKey, s.model, s.baseUrl);

    // 三类任务按顺序跑：特效 -> 整理 -> 优化
    struct Job {
        bool        enabled;
        AiTaskKind  kind;
        int         rounds;
        QString     label;
    };
    QList<Job> jobs;
    if (s.enableEffects) {
        jobs.append({true, AiTaskKind::Effects, qBound(1, s.effectRounds, 8),
                     QStringLiteral("加入特效")});
    }
    if (s.enableTidy) {
        jobs.append({true, AiTaskKind::Tidy, qBound(1, s.tidyRounds, 8),
                     QStringLiteral("谱面整理")});
    }
    if (s.enableOptimize) {
        jobs.append({true, AiTaskKind::Optimize, qBound(1, s.optimizeRounds, 8),
                     QStringLiteral("谱面优化")});
    }

    if (jobs.isEmpty()) {
        out.ok = true;
        emit log(QStringLiteral("没有勾选任何 AI 任务，跳过"));
        return out;
    }

    const int totalRoundsAll = [&] {
        int n = 0;
        for (const Job& j : jobs) {
            n += j.rounds;
        }
        return n;
    }();
    int doneRounds = 0;

    emit log(QStringLiteral("开始 AI 处理：共 %1 个任务 / %2 轮")
                 .arg(jobs.size())
                 .arg(totalRoundsAll));

    QJsonArray allEvents;

    for (const Job& job : jobs) {
        emit log(QStringLiteral("【%1】开始，%2 轮").arg(job.label).arg(job.rounds));

        for (int r = 1; r <= job.rounds; ++r) {
            const AiEditPlan plan = runOneRound(client_, summary, s, job.kind, r, job.rounds);

            if (plan.ok && !plan.actions.isEmpty()) {
                // 翻译成事件并累积
                // 严格翻译：只产出白名单内、字段完整的事件。
                //  旧的宽松翻译会原样透传 AI 编的类型、把 Hold 当装饰事件，
                //  导致游戏报"文件.adofai已损坏"。
                const QJsonArray evs = translateStrict(
                    plan, summary.bpm, static_cast<int>(summary.tileCount), s.intensity);
                for (const QJsonValue& e : evs) {
                    allEvents.append(e);
                }
                out.actions += plan.actions.size();
                out.events += evs.size();
                const int dropped = plan.actions.size() - evs.size();
                out.roundLog.append(QStringLiteral("%1 第%2轮：%3 条指令 → %4 个事件%5")
                                        .arg(job.label)
                                        .arg(r)
                                        .arg(plan.actions.size())
                                        .arg(evs.size())
                                        .arg(dropped > 0
                                                 ? QStringLiteral("（丢弃 %1 条不合规）").arg(dropped)
                                                 : QString()));
            }

            ++doneRounds;
            emit progress(doneRounds * 100 / qMax(1, totalRoundsAll));

            // 用户没配 Key 或网络错误时，后续轮次没意义，提前退出
            if (!plan.ok && !plan.error.isEmpty() &&
                (plan.error.contains(QStringLiteral("Key")) ||
                 plan.error.contains(QStringLiteral("网络")))) {
                out.error = plan.error;
                emit log(QStringLiteral("✗ 提前结束：") + plan.error);
                return out;
            }
        }
    }

    out.ok          = true;
    out.eventsJson  = allEvents;
    emit log(QStringLiteral("AI 处理完成：%1 条指令 → %2 个谱面事件")
                 .arg(out.actions)
                 .arg(out.events));
    return out;
}

}  // namespace bw

