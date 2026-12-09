// ============================================================================
//  AiFeatures.h  -  AI 特效 / 整理 / 优化（多轮自动修改）
//  ---------------------------------------------------------------------------
//  设计要求（用户原话）：
//    · AI 加入特效，六档强度：极少 / 较少 / 适中 / 较多 / 极多 / 视觉盛宴
//    · AI 谱面整理
//    · AI 谱面优化
//    · AI 额外要求（用户自由填写）
//    · "自动化修改，多轮修改"
//
//  实现方式（结构化指令）：
//    1) 把当前谱面的**摘要**（不是全部角度）发给 AI
//    2) AI 返回 JSON 指令，例如：
//         { "actions": [ {"type":"twirl","from":12,"to":18,"reason":"..."} ],
//           "summary": "...", "confidence": 0.8 }
//    3) 程序解析并**自动应用**到谱面上
//    4) 统计改变量；若仍有可改进空间且未达轮数上限，带新摘要继续问 AI
//  这样既保证修改可控（只认白名单指令），又满足"多轮自动修改"。
// ============================================================================
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

namespace bw {

class AiClient;

// ---------------------------------------------------------------------------
//  特效强度六档
// ---------------------------------------------------------------------------
enum class EffectIntensity {
    VeryLow  = 0,   // 极少
    Low      = 1,   // 较少
    Medium   = 2,   // 适中
    High     = 3,   // 较多
    VeryHigh = 4,   // 极多
    Feast    = 5,   // 视觉盛宴
};

const QStringList& effectIntensityNames();
QString            effectIntensityDescription(EffectIntensity e);
QString            effectIntensityKey(EffectIntensity e);
EffectIntensity    effectIntensityFromKey(const QString& key);

// ---------------------------------------------------------------------------
//  AI 操作类型
// ---------------------------------------------------------------------------
enum class AiTaskKind {
    Effects,    // 加入特效
    Tidy,       // 谱面整理
    Optimize,   // 谱面优化
};

// ---------------------------------------------------------------------------
//  交给 AI 的谱面摘要
// ---------------------------------------------------------------------------
struct ChartSummary {
    QString audioName;
    double  bpm        = 0.0;
    double  durationSec = 0.0;
    double  offsetMs   = 0.0;
    std::size_t tileCount = 0;

    // 段落划分（秒）
    struct Section {
        double startSec = 0.0;
        double endSec   = 0.0;
        bool   isVoice  = false;
        int    tileCount = 0;
    };
    QList<Section> sections;

    // 角度分布
    QJsonObject angleHistogram;   // "0" -> 178

    // 特殊砖统计
    int twirlCount     = 0;
    int midSpinCount   = 0;
    int holdCount      = 0;
    int existingEvents = 0;

    // 转成给人看、也给 AI 看的紧凑文本
    QString toPromptText() const;
};

// ---------------------------------------------------------------------------
//  AI 返回的一条指令
// ---------------------------------------------------------------------------
struct AiAction {
    QString type;       // 白名单：twirl / midspin / hold / effect / recolor / warning
    int     from  = 0;  // 起始砖序号
    int     to    = 0;  // 结束砖序号（含）
    QString detail;     // 附加参数（如特效类型名）
    QString reason;     // AI 给的理由（展示给用户）
};

// ---------------------------------------------------------------------------
//  AI 一轮返回的完整结果
// ---------------------------------------------------------------------------
struct AiEditPlan {
    bool              ok = false;
    QString           error;
    QString           summary;     // AI 对整体的一句话总结
    QList<AiAction>   actions;
    double            confidence = 0.0;
    QJsonObject       raw;         // 原始 JSON（便于排查）

    // 统计写给人看
    QString describe() const;
};

// ---------------------------------------------------------------------------
//  多轮执行配置
// ---------------------------------------------------------------------------
struct AiRunConfig {
    AiTaskKind       kind       = AiTaskKind::Effects;
    EffectIntensity  intensity  = EffectIntensity::Medium;
    QString          extraRequirement;   // 用户额外要求（自由文本）
    int              maxRounds  = 3;     // 最多几轮
    bool             stopIfNoChange = true;
};

// ---------------------------------------------------------------------------
//  多轮执行结果
// ---------------------------------------------------------------------------
struct AiRunResult {
    bool      ok = false;
    QString   error;
    int       rounds = 0;
    int       totalApplied = 0;
    QStringList roundLog;   // 每轮做了什么

    QString describe() const;
};

// ---------------------------------------------------------------------------
//  把 AI 指令翻译成 ADOFAI 原生事件
//  ---------------------------------------------------------------------------
//  AI 返回的是精简指令（type + from/to + detail），
//  这里翻译成游戏认识的 events 对象，写入 --ai-actions 文件后由 bw.exe 并入谱面。
//
//  指令 -> 事件：
//    effect   -> 直接按 detail 里的类型生成（MoveCamera / AddFilter / Bloom …）
//    twirl    -> 用 SetSpeed? 不用：旋转是 angleData 层面的，这里改成 AddDecoration
//                起不到画龙点睛作用，所以 twirl 走"在砖上加一个镜头微动"
//    midspin  -> 同理，用 Flash/AddFilter 轻量替代
//    hold     -> 用 Bloom 脉冲表示
//  这样每个指令都能落到一个游戏认识的视觉效果上，而不是被忽略。

class AiFeatures {
public:
    // 构建系统提示词（告诉 AI 该守什么规矩）
    static QString systemPrompt(AiTaskKind kind, EffectIntensity intensity);

    // 构建用户提示词（谱面摘要 + 额外要求）
    static QString userPrompt(const ChartSummary& sum, const AiRunConfig& cfg, int round);

    // 解析 AI 返回的 JSON 为指令集
    static AiEditPlan parsePlan(const QString& aiText, int maxTileIndex);

};

}  // namespace bw


