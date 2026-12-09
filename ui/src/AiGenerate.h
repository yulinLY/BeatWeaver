// ============================================================================
//  AiGenerate.h  -  AI 参与生成（不是只加特效）
//  ---------------------------------------------------------------------------
//  【设计目标】
//  之前的 AI 只在"生成完之后"加特效，本质是个后处理工具，
//  对谱面本身长什么样没有任何影响。
//
//  这里让 AI 参与**生成参数决策**：
//    1) 先跑一次快速分析（只分析音频，不排砖），拿到 BPM / 时长 /
//       人声段占比 / 节奏点密度这些客观数据
//    2) 把这些数据交给 AI，让它给出"走位风格 / 难度 / 是否开特殊砖"的建议
//    3) 建议严格校验后才应用到真实生成上
//
//  【为什么不让 AI 直接生成谱面】
//  AI 自由生成砖块角度序列必然写出非法数据（角度非整数、时间轴错乱），
//  我们已经在这上面栽过跟头。参数决策是**离散的、可枚举的**，
//  校验成本极低，出错也不会毁掉谱面 —— 这是 AI 最适合介入的位置。
//
//  【安全兜底】
//  所有 AI 建议的参数都会经过 whitelistInt / clamp 校验，
//  任何越界或非法值一律退回用户原本的设置，并在日志里注明。
// ============================================================================
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "AiFeatures.h"

namespace bw {

// ---------------------------------------------------------------------------
//  分析阶段拿到的客观数据（全部来自 CLI，不含主观判断）
// ---------------------------------------------------------------------------
struct AudioProfile {
    double bpm          = 0.0;
    double durationSec  = 0.0;
    int    rhythmPoints = 0;     // 节奏点数量
    double density      = 0.0;   // 节奏点/秒
    double vocalPercent = 0.0;   // 人声段占比 0~100

    bool valid() const { return bpm > 1.0 && durationSec > 1.0; }
};

// ---------------------------------------------------------------------------
//  AI 给出的生成参数建议
// ---------------------------------------------------------------------------
struct AiGenAdvice {
    bool    ok         = false;
    QString error;
    QString summary;             // 一句话说明为什么这样选

    QString pathMode;            // "greedy" / "template" / "polygon"
    int     difficulty = 0;      // 1~20，0 表示不修改
    bool    rhythm     = false;  // 是否开节奏密度
    bool    special    = false;  // 是否开特殊砖
    bool    twirl      = false;
    bool    speed      = false;
    bool    effects    = false;
    bool    tidy       = false;

    QJsonObject raw;
};

namespace gen_detail {

// 从 JSON 里读一个枚举字符串，不在白名单就返回空
inline QString pickEnum(const QJsonObject& o, const QString& key, const QStringList& allowed) {
    if (!o.contains(key)) {
        return QString();
    }
    const QString v = o.value(key).toString().trimmed().toLower();
    return allowed.contains(v) ? v : QString();
}

// 从 JSON 里读一个整数并夹到范围内；非法返回 fallback
inline int pickInt(const QJsonObject& o, const QString& key, int lo, int hi, int fallback) {
    if (!o.contains(key)) {
        return fallback;
    }
    const QJsonValue v = o.value(key);
    if (!v.isDouble()) {
        return fallback;
    }
    const double d = v.toDouble();
    if (d != static_cast<double>(static_cast<long long>(d))) {
        return fallback;   // 带小数，不合法
    }
    const int n = static_cast<int>(d);
    if (n < lo || n > hi) {
        return fallback;
    }
    return n;
}

// 读 bool，只接受真正的布尔值（不接受 "true" 字符串）
inline bool pickBool(const QJsonObject& o, const QString& key, bool fallback) {
    if (!o.contains(key)) {
        return fallback;
    }
    const QJsonValue v = o.value(key);
    return v.isBool() ? v.toBool() : fallback;
}

}  // namespace gen_detail

// ---------------------------------------------------------------------------
//  解析 AI 返回的参数建议
// ---------------------------------------------------------------------------
inline AiGenAdvice parseAdvice(const QJsonObject& root) {
    AiGenAdvice a;
    if (!root.contains("advice") || !root.value("advice").isObject()) {
        a.error = QStringLiteral("返回里没有 advice 对象");
        return a;
    }
    const QJsonObject adv = root.value("advice").toObject();
    a.raw     = adv;
    a.summary = root.value("summary").toString();

    // 走位风格：只接受三个已知值
    a.pathMode = gen_detail::pickEnum(adv, QStringLiteral("pathMode"),
                                      {QStringLiteral("greedy"), QStringLiteral("template"),
                                       QStringLiteral("polygon")});

    // 难度：1~20，0 或越界表示不修改
    a.difficulty = gen_detail::pickInt(adv, QStringLiteral("difficulty"), 1, 20, 0);

    a.rhythm  = gen_detail::pickBool(adv, QStringLiteral("rhythm"), false);
    a.special = gen_detail::pickBool(adv, QStringLiteral("special"), false);
    a.twirl   = gen_detail::pickBool(adv, QStringLiteral("twirl"), false);
    a.speed   = gen_detail::pickBool(adv, QStringLiteral("speed"), false);
    a.effects = gen_detail::pickBool(adv, QStringLiteral("effects"), false);
    a.tidy    = gen_detail::pickBool(adv, QStringLiteral("tidy"), false);

    // 特殊砖子项依赖总开关：开了子项但没开 special，就自动把 special 打开
    if (a.twirl || a.speed) {
        a.special = true;
    }
    a.ok = true;
    return a;
}

// ---------------------------------------------------------------------------
//  拼"分析数据 + 可选参数"的提示词
// ---------------------------------------------------------------------------
inline QString advicePrompt(const AudioProfile& prof) {
    QString s;
    s += QStringLiteral(
        "你是《冰与火之舞》(A Dance of Fire and Ice) 的谱面设计顾问。\n"
        "根据下面这首曲子的客观分析数据，为它**推荐一套生成参数**。\n\n");

    s += QStringLiteral("【曲子数据】\n");
    s += QStringLiteral("  BPM: %1\n").arg(prof.bpm, 0, 'f', 2);
    s += QStringLiteral("  时长: %1 秒\n").arg(prof.durationSec, 0, 'f', 1);
    s += QStringLiteral("  节奏点: %1 个（平均 %2 个/秒）\n")
             .arg(prof.rhythmPoints)
             .arg(prof.density, 0, 'f', 2);
    s += QStringLiteral("  人声段占比: %1%%\n\n").arg(prof.vocalPercent, 0, 'f', 1);

    s += QStringLiteral(
        "【可调参数与取值范围】\n"
        "  pathMode    走位风格，三选一：\n"
        "                \"greedy\"   逐步打分，最自然，适合大多数曲子\n"
        "                \"template\" 段落配方，变化多，适合结构清晰的曲子\n"
        "                \"polygon\"  几何绕圈，有规律感，适合节奏规整的曲子\n"
        "  difficulty  难度，整数 1~20（1 最简单，20 最难）\n"
        "  rhythm      节奏密度：true 时砖块跟着人声/乐器走，false 每拍一块\n"
        "  special     特殊砖总开关（转子/中旋/变速）\n"
        "  twirl       转子（在砖上加旋转）\n"
        "  speed       变速（SetSpeed 加减速）\n"
        "  effects     视角/泛光/闪屏/震屏等特效\n"
        "  tidy        生成后自动整理谱面（打断过多直线段）\n\n");

    s += QStringLiteral(
        "【推荐原则】\n"
        "  · 节奏点密度 > 4 个/秒：说明音乐活跃，难度可以高一些（12~16）\n"
        "  · 节奏点密度 2~4 个/秒：中等，难度 7~11\n"
        "  · 节奏点密度 < 2 个/秒：舒缓，难度 4~7，别加太多特殊砖\n"
        "  · 人声占比 > 50%：建议 rhythm = true（跟着歌词走更贴切）\n"
        "  · BPM > 160：慎用 speed（已经很快了，再变速容易乱）\n"
        "  · 时长 > 180 秒：建议 tidy = true（长谱面容易积累直线段）\n"
        "  · effects 一般建议 true，但 BPM < 80 的慢歌要克制\n\n");

    s += QStringLiteral(
        "【输出格式】\n"
        "只返回一个 JSON 对象，不要 Markdown 代码块，不要解释文字之外的任何东西：\n"
        "{\n"
        "  \"summary\": \"一句话说明你为什么这样推荐（中文）\",\n"
        "  \"advice\": {\n"
        "    \"pathMode\": \"greedy\",\n"
        "    \"difficulty\": 9,\n"
        "    \"rhythm\": true,\n"
        "    \"special\": true,\n"
        "    \"twirl\": false,\n"
        "    \"speed\": false,\n"
        "    \"effects\": true,\n"
        "    \"tidy\": true\n"
        "  }\n"
        "}\n\n");

    s += QStringLiteral(
        "【硬性要求】\n"
        "  · pathMode 只能是小写的 greedy / template / polygon 三者之一\n"
        "  · difficulty 必须是 1~20 的整数，不能带小数\n"
        "  · 其余字段必须是真正的布尔值 true/false，不能写成字符串\n"
        "  · advice 里必须包含全部 8 个字段，缺一个就算格式错误\n");
    return s;
}

}  // namespace bw
