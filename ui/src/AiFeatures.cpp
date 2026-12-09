// ============================================================================
//  AiFeatures.cpp  -  AI 功能实现
// ============================================================================
#include "AiPrompt.h"
#include "AiFeatures.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include "AiClient.h"

namespace bw {

// ---------------------------------------------------------------------------
//  强度六档
// ---------------------------------------------------------------------------
const QStringList& effectIntensityNames() {
    static QStringList names = {QStringLiteral("极少"),   QStringLiteral("较少"),
                                QStringLiteral("适中"),   QStringLiteral("较多"),
                                QStringLiteral("极多"),   QStringLiteral("视觉盛宴")};
    return names;
}

QString effectIntensityKey(EffectIntensity e) {
    switch (e) {
        case EffectIntensity::VeryLow:  return "verylow";
        case EffectIntensity::Low:      return "low";
        case EffectIntensity::Medium:   return "medium";
        case EffectIntensity::High:     return "high";
        case EffectIntensity::VeryHigh: return "veryhigh";
        case EffectIntensity::Feast:    return "feast";
    }
    return "medium";
}

EffectIntensity effectIntensityFromKey(const QString& key) {
    // 【中英文都要认】
    //  界面上"特效多到什么程度"存的是中文文案（极少/较少/适中/较多/极多/视觉盛宴），
    //  而早期这里只匹配英文 key（verylow/low/...），
    //  导致用户选了"视觉盛宴"实际一直被当成"适中"——
    //  强度档位形同虚设，AI 永远按中等密度出特效。
    //  现在两种都认；都不匹配时才退回适中。
    const QString k = key.trimmed();
    // 英文 key
    if (k.compare("verylow", Qt::CaseInsensitive) == 0)  return EffectIntensity::VeryLow;
    if (k.compare("low", Qt::CaseInsensitive) == 0)      return EffectIntensity::Low;
    if (k.compare("medium", Qt::CaseInsensitive) == 0)   return EffectIntensity::Medium;
    if (k.compare("high", Qt::CaseInsensitive) == 0)     return EffectIntensity::High;
    if (k.compare("veryhigh", Qt::CaseInsensitive) == 0) return EffectIntensity::VeryHigh;
    if (k.compare("feast", Qt::CaseInsensitive) == 0)    return EffectIntensity::Feast;

    // 中文文案（界面上实际存的就是这些）
    if (k == QStringLiteral("极少"))  return EffectIntensity::VeryLow;
    if (k == QStringLiteral("较少"))  return EffectIntensity::Low;
    if (k == QStringLiteral("适中"))  return EffectIntensity::Medium;
    if (k == QStringLiteral("较多"))  return EffectIntensity::High;
    if (k == QStringLiteral("极多"))  return EffectIntensity::VeryHigh;
    if (k == QStringLiteral("视觉盛宴")) return EffectIntensity::Feast;

    // 数字（0~5），兼容自定义存储
    bool ok = false;
    const int n = k.toInt(&ok);
    if (ok && n >= 0 && n <= 5) {
        return static_cast<EffectIntensity>(n);
    }
    return EffectIntensity::Medium;
}

QString effectIntensityDescription(EffectIntensity e) {
    switch (e) {
        case EffectIntensity::VeryLow:
            return QStringLiteral("只在最关键的地方放一点点，几乎感觉不到");
        case EffectIntensity::Low:
            return QStringLiteral("偶尔有一点，不抢节奏");
        case EffectIntensity::Medium:
            return QStringLiteral("正常水平，看得出有心做但不过分");
        case EffectIntensity::High:
            return QStringLiteral("特效比较明显，视觉上开始有存在感");
        case EffectIntensity::VeryHigh:
            return QStringLiteral("特效很多，整首歌都在闪");
        case EffectIntensity::Feast:
            return QStringLiteral("视觉盛宴：拉满，各种特效轮番上，追求最炫");
    }
    return QString();
}

// ---------------------------------------------------------------------------
//  ChartSummary
// ---------------------------------------------------------------------------
QString ChartSummary::toPromptText() const {
    QString s;
    s += QStringLiteral("曲名: %1\n").arg(audioName);
    s += QStringLiteral("BPM: %1   时长: %2 秒   起始偏移: %3 ms\n")
             .arg(bpm, 0, 'f', 2)
             .arg(durationSec, 0, 'f', 1)
             .arg(offsetMs, 0, 'f', 0);
    s += QStringLiteral("砖块总数: %1\n").arg(tileCount);

    // 角度分布
    s += QStringLiteral("角度分布: ");
    QStringList parts;
    for (auto it = angleHistogram.constBegin(); it != angleHistogram.constEnd(); ++it) {
        parts << QStringLiteral("%1°×%2").arg(it.key()).arg(it.value().toInt());
    }
    s += parts.join(QStringLiteral(", ")) + "\n";

    s += QStringLiteral("已有特殊砖: 旋转 %1 / 中旋 %2 / 长按 %3 / 已有效果事件 %4\n")
             .arg(twirlCount)
             .arg(midSpinCount)
             .arg(holdCount)
             .arg(existingEvents);

    // 段落
    if (!sections.isEmpty()) {
        s += QStringLiteral(
            "段落划分（按音乐活跃度自动推算，%1 段）：\n"
            "  · 标「活跃」的段：转角密集/幅度大，通常是副歌或高潮，适合集中放特效\n"
            "  · 标「平缓」的段：转角稀疏，通常主歌或间奏，应当克制，别加太多\n"
            "  · 每段的砖号区间 = 起始秒 × BPM / 60，可直接换算成 floor\n")
                 .arg(sections.size());
        const int n = qMin<int>(sections.size(), 30);
        for (int i = 0; i < n; ++i) {
            const Section& sec = sections[i];
            s += QStringLiteral("  [%1] %2~%3 秒  %4  %5 砖\n")
                     .arg(i)
                     .arg(sec.startSec, 0, 'f', 1)
                     .arg(sec.endSec, 0, 'f', 1)
                     .arg(sec.isVoice ? QStringLiteral("活跃(疑似副歌)") : QStringLiteral("平缓(疑似主歌/间奏)"))
                     .arg(sec.tileCount);
        }
        if (sections.size() > n) {
            s += QStringLiteral("  ...（其余 %1 段省略）\n").arg(sections.size() - n);
        }
    }
    return s;
}

// ---------------------------------------------------------------------------
//  AiEditPlan
// ---------------------------------------------------------------------------
QString AiEditPlan::describe() const {
    if (!ok) {
        return QStringLiteral("AI 没有给出可用结果：") + error;
    }
    QString s = summary.isEmpty() ? QStringLiteral("AI 已完成分析") : summary;
    s += QStringLiteral("\n共 %1 条修改").arg(actions.size());
    if (confidence > 0.0) {
        s += QStringLiteral("（置信度 %1%）").arg(int(confidence * 100));
    }
    return s;
}

// ---------------------------------------------------------------------------
//  AiRunResult
// ---------------------------------------------------------------------------
QString AiRunResult::describe() const {
    if (!ok) {
        return QStringLiteral("AI 处理失败：") + error;
    }
    QString s = QStringLiteral("完成 %1 轮，共应用 %2 条修改").arg(rounds).arg(totalApplied);
    for (const QString& line : roundLog) {
        s += QStringLiteral("\n  · ") + line;
    }
    return s;
}

// ---------------------------------------------------------------------------
//  系统提示词
// ---------------------------------------------------------------------------
QString AiFeatures::systemPrompt(AiTaskKind kind, EffectIntensity intensity) {
    // 完整规则从 AiPrompt.h 取（那份文件里写着极详细的格式说明、
    // 正反例、自查清单）。这里只追加本次任务的侧重点。
    QString s = prompt::rulebook();
    s += QStringLiteral("\n\n═══════════════════════════════════════════════════════════\n");
    s += QStringLiteral("七、本次任务参数\n");
    s += QStringLiteral("═══════════════════════════════════════════════════════════\n");
    // 按任务类型补充侧重
    switch (kind) {
        case AiTaskKind::Effects: {
            // 强度对应的数量指引
            int per100 = 2;
            switch (intensity) {
                // 与 AiEvents.h 的 maxEventsFor 保持完全一致：
                //  AI 被要求的数量 = 程序实际允许的数量，不会出现
                //  "AI 给了 40 条但程序只收 12 条" 的落差。
                case EffectIntensity::VeryLow:  per100 = 1;   break;
                case EffectIntensity::Low:      per100 = 2;   break;
                case EffectIntensity::Medium:   per100 = 3;   break;
                case EffectIntensity::High:     per100 = 5;   break;
                case EffectIntensity::VeryHigh: per100 = 8;   break;
                case EffectIntensity::Feast:    per100 = 12;  break;
            }
            s += QStringLiteral("【本次任务：加入特效】目标强度「%1」（%2）。\n")
                     .arg(effectIntensityNames().at(static_cast<int>(intensity)),
                          effectIntensityDescription(intensity));
            s += QStringLiteral(
                     "建议密度：每 100 块砖放约 %1 条 effect 指令。\n"
                     "只在音乐有明显段落变化、重拍、副歌进入处放特效；"
                     "平淡的段落不要加。\n")
                     .arg(per100);
            break;
        }
        case AiTaskKind::Tidy:
            s += QStringLiteral(
                "【本次任务：谱面整理】\n"
                "目标是让谱面更好读：\n"
                "  · 找出节奏平淡、连续同方向过长的区间，建议改写（用 twirl / effect 点缀）\n"
                "  · 找出适合做长按的长音位置，用 hold 标注\n"
                "  · 尽量不要增删砖块\n");
            break;
        case AiTaskKind::Optimize:
            s += QStringLiteral(
                "【本次任务：谱面优化】\n"
                "目标是让谱面更好玩：\n"
                "  · 在副歌/高潮处集中加强（twirl + effect）\n"
                "  · 在主歌/安静处保持克制\n"
                "  · 让强弱对比更明显\n");
            break;
    }

    return s;
}

// ---------------------------------------------------------------------------
//  用户提示词
// ---------------------------------------------------------------------------
QString AiFeatures::userPrompt(const ChartSummary& sum, const AiRunConfig& cfg, int round) {
    QString s;
    s += QStringLiteral("第 %1 轮。这是当前谱面的摘要：\n\n").arg(round);
    s += sum.toPromptText();
    s += QStringLiteral("\n");

    if (cfg.kind == AiTaskKind::Effects) {
        s += QStringLiteral("请按「%1」的强度，给出这一轮的特效指令。\n")
                 .arg(effectIntensityNames().at(static_cast<int>(cfg.intensity)));
    }

    if (!cfg.extraRequirement.trimmed().isEmpty()) {
        s += QStringLiteral("\n【用户的额外要求】\n%1\n").arg(cfg.extraRequirement.trimmed());
    }

    if (round > 1) {
        s += QStringLiteral(
            "\n这是后续轮次。前几轮已经应用过一些修改，"
            "请针对仍然缺少的地方补充，不要重复已有的特效。\n");
    }

    s += QStringLiteral("\n只返回 JSON。");
    return s;
}

// ---------------------------------------------------------------------------
//  解析 AI 返回
// ---------------------------------------------------------------------------
AiEditPlan AiFeatures::parsePlan(const QString& aiText, int maxTileIndex) {
    AiEditPlan plan;

    const QString jsonText = extractJson(aiText);
    const QJsonDocument doc = QJsonDocument::fromJson(jsonText.toUtf8());
    if (!doc.isObject()) {
        plan.ok    = false;
        plan.error = QStringLiteral("AI 返回的内容不是合法 JSON");
        return plan;
    }

    const QJsonObject root = doc.object();
    plan.raw         = root;
    plan.summary     = root.value("summary").toString();
    plan.confidence  = root.value("confidence").toDouble(0.0);

    const QJsonArray arr = root.value("actions").toArray();
    if (arr.isEmpty()) {
        plan.ok    = true;   // 合法但没动作，不算错
        plan.error = QStringLiteral("AI 认为这里不需要修改");
        return plan;
    }

    // 白名单
    static const QStringList kAllowed = {QStringLiteral("twirl"), QStringLiteral("midspin"),
                                         QStringLiteral("hold"), QStringLiteral("effect")};

    for (const QJsonValue& v : arr) {
        if (!v.isObject()) {
            continue;
        }
        const QJsonObject o = v.toObject();
        AiAction          a;
        a.type   = o.value("type").toString().trimmed().toLower();
        a.from   = o.value("from").toInt(-1);
        a.to     = o.value("to").toInt(a.from);
        a.detail = o.value("detail").toString();
        a.reason = o.value("reason").toString();

        if (!kAllowed.contains(a.type)) {
            continue;   // 未知类型直接丢弃（防 AI 瞎编）
        }
        if (a.from < 0 || a.from > maxTileIndex) {
            continue;   // 越界丢弃
        }
        if (a.to < a.from) {
            a.to = a.from;
        }
        if (a.to > maxTileIndex) {
            a.to = maxTileIndex;
        }
        plan.actions.append(a);
    }

    plan.ok = true;
    if (plan.actions.isEmpty()) {
        plan.error = QStringLiteral("AI 给出的指令都不合法，已全部丢弃");
    }
    return plan;
}

}  // namespace bw







