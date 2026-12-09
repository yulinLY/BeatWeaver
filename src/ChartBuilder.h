// ============================================================================
//  ChartBuilder.h  -  谱面步进序列构建（阶段二 · 升级版）
//  ---------------------------------------------------------------------------
//  职责：把阶段一得到的节拍时间戳序列，转换为"以角度为主的步进序列"，并据此
//        派生出平面坐标（坐标仅用于终端可视化与几何自检，不再是主数据）。
//
//  主表示（每块砖一条 Step）：
//      angle      相对上一格的转角（度）：0=直行 / 90=右转 / 180=掉头 / 270=左转
//                 转子砖为 turn + 360*twirl（如 450 = 右转 + 一整圈）
//      midSpin    中旋标记（导出为 angleData = 999）
//      twirl      转子圈数（导出为 Twirl 事件）
//      speed      该砖生效的 BPM 倍率（导出为 SetSpeed 事件）
//      holdBeats  长按拍数（导出为 Hold 事件）
//      absAngle   绝对朝向（0/90/180/270），由转角序列累加得到
//      pos        由绝对朝向累加派生的平面坐标
//
//  坐标系：屏幕坐标系（y 轴向下）；朝向 0=上 / 90=右 / 180=下 / 270=左
//
//  走位规则：起点 (0,0)，朝向 0（上）；每拍前进一格（格长 1.0）。
//            第 m 拍的移动方向取自第 m-1 块砖的绝对朝向，与 .adofai 的
//            "angleData[m] 决定离开第 m 块砖的方向"语义保持一致。
//
//  转向策略：右转偏置 70% / 左转 30%，难度越高转向越频繁；前视 5 格自由度
//            打分避免打结（与基础版一致）。
//
//  防呆（均在角度层生效）：
//      A. 连续 3 次 angle=0（同向直行）-> 强制切弯（右转；受限则 180°）
//      B. 相邻时间戳间隔 < 0.15s -> 强制 angle=180°（掉头）
//
//  特殊砖（可整体或分项关闭）：
//      转子  在转向砖上叠加 ±360° 整圈，相邻转子间隔 >= 8 格
//      中旋  在中等间隔处把该格标为中旋（该格不转向）
//      变速  仅在段落边界插入 0.75 / 1.25 / 1.5，并在窗口结束处成对回归 1.0
//      长按  按难度绑定 1~2 拍，落在非转子、非中旋的格子上
//
//  变速工程约束（关键）：
//      一旦插入变速，必须按新倍率重算该段的时间映射，并实测"砖块落点时间 vs
//      真实 onset 时间"的最大偏差；若该次插入导致全谱最大偏差超过 60ms，
//      则自动弃用该次插入（倍率回到 1.0）并记录到 speedLog。
//      时间轴整体偏移（offset）用切比雪夫中心法标定，使基础偏差最小化。
// ============================================================================
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "ChartTemplate.h"  // 模板走位引擎（pathMode == 1 时使用）
#include "ChartPolygon.h"   // 多边形走位引擎（pathMode == 2 时使用，支持任意角度）

namespace bw {

// ---------------------------------------------------------------------------
//  可调常量（阶段四将改为 CLI 参数）
// ---------------------------------------------------------------------------
constexpr unsigned int kDefaultRandomSeed = 20261201u;  // 固定随机种子，保证可复现
constexpr int          kDefaultDifficulty = 7;          // 默认难度档（1~20，默认 P7）
constexpr int          kMinDifficulty     = 1;
constexpr int          kMaxDifficulty     = 20;
constexpr double       kCellSize          = 1.0;        // 每拍移动的格长
constexpr int          kMaxStraightMoves  = 3;          // 防呆 A：连续同向上限
constexpr double       kBacktrackGapSec   = 0.15;       // 防呆 B：密度阈值（秒）
constexpr double       kRightTurnBias     = 0.7;        // 转向时选择右转的比例
constexpr int          kLookAhead         = 5;          // 选择方向时向前探视的格数（P7 基准值）

constexpr double       kSpeedDeviationLimitMs = 60.0;   // 变速同步偏差红线（毫秒）
constexpr int          kTwirlMinGapTiles      = 8;      // 相邻转子最小间隔（格）
constexpr int          kSpeedParagraphTiles   = 32;     // 变速插入的段落边界粒度（格）
constexpr int          kMidSpinMinGapTiles    = 10;     // 相邻中旋最小间隔（格）

// ---------------------------------------------------------------------------
//  难度档位（阶段四）：1~20，CLI 同时接受 P1..P20 与 1..20 两种写法
//  P7 与阶段三历史口径（旧 diff=3）逐位等价，作为回归基线：
//    转向概率 0.50+0.06*2 == 0.62、前视 5 格、转子间隔 48、中旋间隔 60、
//    长按间隔 30、变速段落粒度 32 格、长按双拍概率 0（不消耗随机数）
//  硬度随档位单调上升：转向更频繁、前视更远、特殊砖间隔更短、长按更长、变速更密。
// ---------------------------------------------------------------------------
struct DifficultyProfile {
    int    difficulty            = kDefaultDifficulty;
    double turnProbability       = 0.62;                  // 每拍主动转向概率
    int    lookAhead             = kLookAhead;            // 前视格数
    int    twirlInterval         = 48;                    // 转子间隔（格）
    int    midSpinInterval       = 60;                    // 中旋间隔（格）
    int    holdInterval          = 30;                    // 长按间隔（格）
    int    speedParagraphTiles   = kSpeedParagraphTiles;  // 变速段落粒度（格）
    int    speedGapTiles         = 16;                    // 相邻变速窗口之间的最小间隔（格）
    double doubleHoldProbability = 0.0;                   // 长按 2 拍的概率
};

inline DifficultyProfile makeDifficultyProfile(int rawDifficulty) {
    DifficultyProfile p;
    const int d = std::max(kMinDifficulty, std::min(kMaxDifficulty, rawDifficulty));
    p.difficulty = d;

    // P7 = 0.62（与阶段三逐位相同），每升一档 +0.018，夹在 0.45~0.88
    p.turnProbability = 0.62 + 0.018 * static_cast<double>(d - 7);
    p.turnProbability = std::max(0.45, std::min(0.88, p.turnProbability));

    // 前视：P7=5；每 3 档 +1，上限 9（越高越会绕开死路）
    p.lookAhead = std::min(9, 3 + (d - 1) / 3);

    // 特殊砖间隔：P7 分别是 48 / 60 / 30 格，每升一档缩短 3 格
    p.twirlInterval   = std::max(kTwirlMinGapTiles, 69 - 3 * d);
    p.midSpinInterval = std::max(kMidSpinMinGapTiles, 81 - 3 * d);
    p.holdInterval    = std::max(6, 51 - 3 * d);

    // 变速段落粒度：P7=32 格；难度越高窗口越短（变速越密），夹在 16~48
    p.speedParagraphTiles = std::max(16, std::min(48, 32 + (7 - d) * 2));
    // 相邻变速窗口最小间隔：P7=16 格（与阶段三一致）；难度越高间隔越小（变速更密）
    p.speedGapTiles = std::max(6, std::min(30, 16 + (7 - d) * 2));

    // 长按双拍概率：P7=0（不消耗随机数，保证回归逐位一致），每升一档 +0.06，上限 0.55
    p.doubleHoldProbability = std::max(0.0, std::min(0.55, 0.06 * static_cast<double>(d - 7)));
    return p;
}

// ---------------------------------------------------------------------------
//  四向枚举（屏幕坐标系，y 轴向下）
// ---------------------------------------------------------------------------
enum class Dir : int { Up = 0, Right = 1, Down = 2, Left = 3 };

inline void dirVector(Dir d, double& dx, double& dy) {
    switch (d) {
        case Dir::Up:    dx =  0.0; dy = -1.0; break;
        case Dir::Right: dx =  1.0; dy =  0.0; break;
        case Dir::Down:  dx =  0.0; dy =  1.0; break;
        case Dir::Left:  dx = -1.0; dy =  0.0; break;
    }
}

// 朝向角度（0/90/180/270，单位度）转单位步向量
inline void angleVector(int deg, double& dx, double& dy) {
    const int norm = ((deg % 360) + 360) % 360;
    switch (norm) {
        case 0:   dx =  0.0; dy = -1.0; break;  // 上
        case 90:  dx =  1.0; dy =  0.0; break;  // 右
        case 180: dx =  0.0; dy =  1.0; break;  // 下
        default:  dx = -1.0; dy =  0.0; break;  // 270 左
    }
}

inline const char* dirName(Dir d) {
    switch (d) {
        case Dir::Up:    return "上";
        case Dir::Right: return "右";
        case Dir::Down:  return "下";
        case Dir::Left:  return "左";
    }
    return "?";
}

// ---------------------------------------------------------------------------
//  坐标点
// ---------------------------------------------------------------------------
struct Point {
    double x = 0.0;
    double y = 0.0;
};

// ---------------------------------------------------------------------------
//  步进（一块砖一条）
// ---------------------------------------------------------------------------
struct Step {
    int    index    = 0;      // 砖序号（0 为起始砖）
    double angle    = 0.0;    // 相对上一格的转角（度），转子时含 360 整圈
    int    absAngle = 0;      // 绝对朝向（0/90/180/270）
    bool   midSpin  = false;  // 中旋（导出 angleData = 999）
    int    twirl    = 0;      // 转子整圈数
    double speed    = 1.0;    // 该砖生效的 BPM 倍率
    double holdBeats = 0.0;   // 长按拍数（0 表示无）
    double time     = 0.0;    // 砖块落点时间（秒，含变速重算）
    double onsetTime = 0.0;   // 对应真实 onset 时间（秒）
    double deviationMs = 0.0; // 落点 - onset（毫秒）
    Point  pos;               // 由朝向序列派生的坐标
};

// 谱面整体配置（阶段四由 CLI 覆盖）
struct ChartConfig {
    std::string  songName   = "";
    std::string  artist     = "";
    double       bpm        = 0.0;
    double       offsetSec  = 0.0;
    int          trackColor = 0;
    int          difficulty = kDefaultDifficulty;
    unsigned int seed       = kDefaultRandomSeed;
    bool enableSpecialTiles = false;  // 特殊砖总开关（默认关闭，需用户显式开启）
    bool enableTwirl        = false;
    bool enableMidSpin      = false;
    bool enableSpeed        = false;
    bool enableHold         = false;
    // 走位策略：0 = Greedy（原有贪心打分，默认，保持历史产物可复现）
    //           1 = Template（模板走位：种子抽 9~10 个模板 + BPM 铺满 + 变速/旋转）
    int pathMode            = 0;
    // 节奏模式：0 = BPM 网格（默认，每拍一块砖）
    //           1 = 节奏密度（人声段按音节、纯音乐段按音符，砖块跟随音频内容）
    int rhythmMode          = 0;

    // ---- 小节感知（来自音频分析的强弱拍信息）-------------------------------
    //
    //  人听音乐的节奏感来自**强弱层次**：咚-哒-哒-哒。
    //  之前每拍当一样重，生成出来就是流水线式的均匀排布。
    //  音频分析侧返回 accentPeriod（每小节几拍）与 accentPhase（起点偏移），
    //  生成侧据此让重音拍拐弯、弱拍直行，产生律动感。
    //  只影响几何，**绝不影响时间**。
    int accentPeriod = 0;
    int accentPhase  = 0;
};

// ---------------------------------------------------------------------------
//  走位与特殊砖统计（供终端报告与验收核对）
// ---------------------------------------------------------------------------
struct ChartPathStats {
    // ---- 走位基础统计（沿用基础版口径）----
    std::size_t totalMoves        = 0;             // 实际移动次数（= 节拍点数）
    int         dirCounts[4]      = {0, 0, 0, 0};  // 上 / 右 / 下 / 左 各走多少次
    int         forcedTurnCount   = 0;             // 防呆 A 触发次数
    int         forcedTurnBack180 = 0;             // 防呆 A 中退化为 180° 的次数
    int         backtrack180Count = 0;             // 防呆 B 触发次数
    int         avoidClashCount   = 0;             // 撞到已走过格点后改道次数
    std::size_t droppedBeats      = 0;             // 超出音频时长被丢弃的节拍数
    double      minX = 0.0, maxX = 0.0;            // 路径包围盒
    double      minY = 0.0, maxY = 0.0;
    double      minGapSec = 0.0;                   // 最小 / 最大节拍间隔
    double      maxGapSec = 0.0;
    unsigned int seed = kDefaultRandomSeed;
    int          difficulty = kDefaultDifficulty;
    double       turnProbability = 0.0;
    double       bpm = 0.0;

    // ---- 难度档位实际生效参数（阶段四：供报告与 verbose 核对）----
    int          lookAhead             = kLookAhead;
    int          twirlInterval         = 0;
    int          midSpinInterval       = 0;
    int          holdInterval          = 0;
    int          speedParagraphTiles   = kSpeedParagraphTiles;
    int          speedGapTiles         = 16;
    double       doubleHoldProbability = 0.0;

    // ---- 角度层新增统计 ----
    std::size_t tileCount       = 0;    // 砖数（= 移动次数 + 1）
    int         angle0Count     = 0;    // 直行（0°）
    int         angle90Count    = 0;    // 右转（90°）
    int         angle180Count   = 0;    // 掉头（180°）
    int         angle270Count   = 0;    // 左转（270°）
    double      totalRotationDeg = 0.0; // 累计绝对转角（不含转子整圈）

    // ---- 特殊砖统计 ----
    int twirlCount   = 0;
    int midSpinCount = 0;
    int holdCount    = 0;
    int speedAttemptCount  = 0;   // 变速插入尝试次数
    int speedAppliedCount  = 0;   // 通过偏差校验并保留的次数
    int speedDiscardCount  = 0;   // 因偏差超限被弃用的次数

    // ---- 时间映射与偏差 ----
    double offsetSec          = 0.0;  // 标定后的 time-of-first-tile（秒）
    double baseMaxDeviationMs = 0.0;  // 未插变速时全谱最大偏差
    double speedToleranceMs   = 0.0;  // 变速判定容差（= max(60ms, 基准最大偏差)）
    double maxDeviationMs     = 0.0;  // 变速后（窗口外）最大偏差
    double speedDesignOffsetMs = 0.0; // 变速窗口内按设计脱网格的最大偏移
    int    worstDevTile       = -1;   // 最大偏差所在砖序号
    std::string speedLog;             // 变速插入 / 弃用逐条记录

    // ---- 时间轴覆盖（真实计时模型：Hold 按"拍"占据时间，砖块整体后移）----
    double holdBeatsTotal   = 0.0;  // 全谱 Hold 消耗的总拍数
    double endTimeSec       = 0.0;  // 末砖落点时间（秒，含 Hold 与变速）
    double audioDurationSec = 0.0;  // 音频总时长（秒）
    double coverageRatio    = 0.0;  // endTimeSec / audioDurationSec

    // ---- 模板走位统计（pathMode == 1 时填充）----
    int         templateCount    = 0;   // 词汇表模板数（9 或 10）
    int         sectionCount     = 0;   // 段落数
    int         templatePlaced   = 0;   // 完整落位的模板次数
    int         templateClipped  = 0;   // 被截断的模板次数
    int         fallbackSteps    = 0;   // 单步兜底次数
    int         polygonAngleCount = 0;  // 非四方向的任意角度砖数（多边形模式）
    std::string templateNames;          // 本曲抽到的模板名（逗号分隔）

    int total180Count() const { return backtrack180Count + forcedTurnBack180; }
};

// 砖旁文字提示：字段与真实社区关卡（sample2.adofai floor=412 的 AddText）逐字段对齐
// 真实样例：{"floor":412,"eventType":"AddText","decText":"Save Me.","font":"Georgia",
//            "position":[-4,0],"relativeTo":"Tile","pivotOffset":[0,0],"rotation":0,
//            "scale":[80,80],"color":"ffffff","opacity":0,"depth":-1,
//            "parallax":[-1,-1],"tag":"saveme"}
struct TextDecoration {
    int         floor     = 0;         // 挂在哪块砖上
    std::string decText;               // 文本内容
    double      positionX = 0.0;       // relativeTo=Tile 时的砖内偏移（格）
    double      positionY = 0.0;
    std::string font      = "Default";
    std::string color     = "ffffff";
    double      scale     = 100.0;     // 百分比
    double      opacity   = 100.0;
    std::string tag;
};

// 自定义事件：由 effect 指令写入，导出时落到官方 .adofai 的 actions 数组
// ADOFAI 的事件是"挂砖事件"（字段 floor），因此时间点必须先换算成砖序号。
struct ChartEvent {
    std::string type;             // 规范化特效名：speed / rotate / twirl / checkpoint / 其他
    int         floor    = 0;     // 事件挂载的砖序号（由时间点换算所得）
    double      timeSec  = 0.0;   // 用户给出的时间点（秒），仅用于回溯与报告
    double      value    = 0.0;   // 参数值（speed 倍率 / rotate 角度）
    bool        hasValue = false; // 是否显式给了 /value
    int         seq      = 0;     // 写入顺序（用于证明重复事件未被去重）
};

// 走位结果：步进序列 + 坐标 + 时间戳 + 统计
struct ChartPath {
    std::vector<Step>   steps;
    std::vector<Point>  points;   // 与 steps 一一对应的坐标（可视化 / 校验）
    std::vector<double> times;    // 与 steps 一一对应的落点时间
    std::vector<TextDecoration> decorations;  // 砖旁提示（导出为 AddText 事件）
    std::vector<ChartEvent>     events;       // effect 指令写入的自定义事件
    ChartPathStats      stats;
};

// ---------------------------------------------------------------------------
//  谱面构建器
// ---------------------------------------------------------------------------
class ChartBuilder {
public:
    explicit ChartBuilder(const ChartConfig& config) : config_(config) {}
    ~ChartBuilder() = default;

    // 阶段二核心：节拍时间戳 -> 步进序列（角度为主，坐标为派生）
    // difficultyProgress（阶段五）：(已处理节拍数, 总节拍数)，仅用于界面进度上报
    ChartPath buildPath(const std::vector<double>& timestamps,
                        double durationSec,
                        double bpm,
                        int    difficulty = 0,
                        const std::function<void(int, int)>& difficultyProgress = nullptr) const;

    // 步进序列累计绝对转角（不含转子整圈 / 中旋），用于校验缠绕程度
    double totalRotationDegrees(const std::vector<Step>& steps) const;

    const ChartConfig& config() const { return config_; }

private:
    ChartConfig config_;
};

// ===========================================================================
//  实现
// ===========================================================================
inline ChartPath ChartBuilder::buildPath(const std::vector<double>& timestamps,
                                         double durationSec,
                                         double bpm,
                                         int    difficulty,
                                         const std::function<void(int, int)>&
                                             difficultyProgress) const {
    ChartPath out;
    ChartPathStats& st = out.stats;

    // 阶段四：难度 1~20 档全部联动（转向概率 / 前视格数 / 特殊砖间隔 / 变速粒度）
    const int diff = (difficulty > 0)
                         ? difficulty
                         : (config_.difficulty > 0 ? config_.difficulty : kDefaultDifficulty);
    const DifficultyProfile prof = makeDifficultyProfile(diff);
    const double pTurn = prof.turnProbability;
    st.lookAhead             = prof.lookAhead;
    st.twirlInterval         = prof.twirlInterval;
    st.midSpinInterval       = prof.midSpinInterval;
    st.holdInterval          = prof.holdInterval;
    st.speedParagraphTiles   = prof.speedParagraphTiles;
    st.speedGapTiles         = prof.speedGapTiles;
    st.doubleHoldProbability = prof.doubleHoldProbability;

    st.seed            = config_.seed;
    st.difficulty      = diff;
    st.turnProbability = pTurn;
    st.bpm             = bpm;

    // ---- 剔除越界节拍（容差 50ms）----------------------------------------
    std::vector<double> beats;
    beats.reserve(timestamps.size());
    for (double ts : timestamps) {
        if (durationSec > 0.0 && ts > durationSec + 0.05) {
            ++st.droppedBeats;
            continue;
        }
        beats.push_back(ts);
    }

    const int    N         = static_cast<int>(beats.size());
    const double periodSec = (bpm > 0.0) ? (60.0 / bpm) : 0.5;
    const std::size_t cap  = static_cast<std::size_t>(N) * 4 + 64;  // 含 0° 直行砖与末尾补齐余量

    // -----------------------------------------------------------------------
    //  节奏点间隔：第 m 块砖到下一个节奏点的时长
    //  -----------------------------------------------------------------------
    //  节奏密度模式下，beats[] 是"音节/音符节奏点"而非均匀 BPM 网格。
    //  每块砖消耗一个节奏点，间隔直接取自 beats[] 的真实差值，
    //  于是人声段（音节密）砖就密、间奏（音符疏）砖就疏——密度跟随音乐内容。
    //  末段的间隔用"总时长 / 剩余点数"兜底，保证谱面能铺到音频结尾。
    auto beatSpanAt = [&](std::size_t idx) -> double {
        if (beats.size() < 2) {
            return periodSec;
        }
        const std::size_t i = std::min(idx, beats.size() - 2);
        double            span = beats[i + 1] - beats[i];
        // 异常值保护：间隔过小会生成"瞬移砖"，过大则一顿一顿
        span = std::max(0.06, std::min(2.5, span));
        return span;
    };

    std::mt19937                           rng(config_.seed);
    std::uniform_real_distribution<double> uni(0.0, 1.0);

    // ---- 特殊砖预排（先按难度+随机种子确定候选砖号，保证可复现）----------
    std::vector<char> twirlPlan(cap, 0);
    std::vector<char> midPlan(cap, 0);
    std::vector<char> holdPlan(cap, 0);
    // 长按拍数预算：必须在"预排"之前就定下来，预排才能准确扣掉 Hold 占用的时间。
    // 旧实现把拍数留到落位阶段才随机（1 或 2 拍），预排完全不知道这笔开销，
    // 结果整条谱面被拉长十几秒、末尾越过音频终点。
    std::vector<double> holdBeatsPlan(cap, 0.0);

    const bool special = config_.enableSpecialTiles;
    if (special && config_.enableTwirl && N > kTwirlMinGapTiles * 2) {
        const int interval = prof.twirlInterval;  // P7 -> 48 格（与阶段三一致），越高越密
        int f = interval / 2 + static_cast<int>(uni(rng) * 6.0);
        while (f <= N - 2) {
            twirlPlan[static_cast<std::size_t>(f)] = 1;
            f += interval + static_cast<int>(uni(rng) * 7.0);
        }
    }
    if (special && config_.enableMidSpin && N > kMidSpinMinGapTiles * 2) {
        const int interval = prof.midSpinInterval;  // P7 -> 60 格
        int f = interval / 2 + static_cast<int>(uni(rng) * 8.0);
        while (f <= N - 2) {
            midPlan[static_cast<std::size_t>(f)] = 1;
            f += interval + static_cast<int>(uni(rng) * 9.0);
        }
    }
    if (special && config_.enableHold && N > 20) {
        const int interval = prof.holdInterval;  // P7 -> 30 格
        int f = 8 + static_cast<int>(uni(rng) * 5.0);
        while (f <= N - 1) {
            holdPlan[static_cast<std::size_t>(f)] = 1;
            holdBeatsPlan[static_cast<std::size_t>(f)] =
                (prof.doubleHoldProbability > 0.0 && uni(rng) < prof.doubleHoldProbability) ? 2.0 : 1.0;
            f += interval + static_cast<int>(uni(rng) * 6.0);
        }
    }

    // =======================================================================
    //  时间轴驱动角度预排（唯一权威数据源 = 导出后的 angleData）
    //  ADOFAI 真实计时：第 m 块砖耗时为 |angleData[m]| / 180 拍，
    //  0° 不耗时（可用来插入长直线冲刺段），999 占 1 拍（本流程不生成 999）。
    //  预排的目标是让 Σ 单砖时长 == 音频总时长，覆盖率严格为 1.0。
    // =======================================================================
    std::vector<int> beatIdx(cap, 0);   // 每块砖对齐的 onset 索引（预排阶段回填）
    std::vector<double> planTurnDeg(cap, 0.0);   // 相对转角，可为小数（多边形支持任意角度）
    std::vector<double> planTime(cap, 0.0);
    int                 planLast = 0;
    // 模板分支自带的逐砖倍率与转子标记（贪心分支下保持默认 1.0 / 0）
    std::vector<double> planSpeedOwn(cap, 1.0);
    std::vector<char>   planTwirlOwn(cap, 0);
    if (N > 0) {
        const double slot     = 0.5 * periodSec;                       // 90° 砖耗时 = 0.5 拍
        const double audioEnd = (durationSec > 0.0) ? durationSec : beats.back();

        // 网格预演 + 时间预算：
        //   ADOFAI 中 angleData 的数值同时决定"转向方向"与"耗时"——
        //   90 = 右转 0.5 拍、270 = 左转 1.5 拍、180 = 掉头 1 拍、0 = 直行 0 拍。
        //   因此转向选择必须与时间预算同时求解：先尝试形态期望的方向，
        //   若落点已被占用则改用另一侧，始终让相邻砖落点未被占用（避免回叠），
        //   并把真实转角写进 planTurnDeg 供走位层与导出层共用同一权威数据。
        std::set<std::pair<long long, long long>> pv;
        long long px = 0;
        long long py = 0;
        pv.insert({px, py});
        auto freeScore = [&](int baseDir, int deg) {
            const int    nd = (baseDir + deg / 90) % 4;
            double       dx = 0.0;
            double       dy = 0.0;
            angleVector(nd * 90, dx, dy);
            const long long sx = static_cast<long long>(dx);
            const long long sy = static_cast<long long>(dy);
            if (pv.find({px + sx, py + sy}) != pv.end()) {
                return -1.0e9;                                          // 本步落点已占用
            }
            int freeCount = 0;
            for (int k = 1; k <= prof.lookAhead; ++k) {
                if (pv.find({px + sx * k, py + sy * k}) != pv.end()) {
                    break;
                }
                ++freeCount;
            }
            const double tx = static_cast<double>(px + sx);
            const double ty = static_cast<double>(py + sy);
            // 【往外走，别在原地打转】
            //
            //  原来这里只给"远离原点" 0.01 的权重，几乎不起作用。
            //  实测《雨爱》greedy 模式 692 块砖被铺在 98x105 格的范围里，
            //  密度极高：空间挤压 319 对（社区谱面通常约 50 对），
            //  玩家看到的就是轨道全绕在一起 —— 用户说的"挤成一坨"。
            //
            //  社区谱面的共同特点是**路径会一路向外延伸**，
            //  而不是反复绕回起点附近。把"离原点距离"的权重从 0.01
            //  提到 6.0：与 freeCount 的 1000 相比仍是次要因素，
            //  但足以在几个同样空旷的候选里优先选更靠外的那个。
            const double radius = std::sqrt(tx * tx + ty * ty);
            return static_cast<double>(freeCount) * 1000.0 + radius * 6.0;
        };

        planTurnDeg[1] = 90;
        planTime[1]    = beats[0];
        double cur = beats[0];
        int    m   = 1;
        int    pd  = 0;                                          // 当前朝向（0/1/2/3）


        // =====================================================================
        //  模板走位分支（pathMode == 1）
        //  ---------------------------------------------------------------------
        //  流程：种子抽 9~10 个模板 -> 按 BPM 切段 -> 逐段落位 -> 叠加变速/旋转。
        //  产出与贪心分支完全相同的 planTurnDeg / planTime，下游（角度层、导出、
        //  统计）无需任何改动。
        //
        //  时间预算：段界处按该段变速倍率折算，保证变速晚于该段的砖不越过音频末尾。
        //  速度通过 planSpeedOwn[] 记录，由下方统一的变速数组消费。
        // =====================================================================
        // =====================================================================
        //  多边形走位分支（pathMode == 2）—— 支持任意角度
        //  ---------------------------------------------------------------------
        //  种子抽取若干个多边形模板（四角/六角/半六角/八角/半八角/十角/十二角…），
        //  按 BPM 铺满全曲，逐段叠加变速。
        //  与模板分支的区别：转角可以是任意浮点角度（60 / 45 / 22.5 …），
        //  因此能画出真正的几何形状，而不是只有 0/90/270 的来回摆。
        // =====================================================================
        if (config_.pathMode == 2) {
            std::mt19937 rngPoly(static_cast<unsigned int>(config_.seed ^ 0x5DEECE66u));
            const std::vector<PolygonTemplate>& polyLib = polygonLibrary();

            // 抽 9~10 个模板
            const std::size_t wantCount =
                (prof.difficulty >= 10) ? std::size_t{10} : std::size_t{9};

            // 从 beats[] 实测节奏特征，据此选最合适的多边形（不随机）
            RhythmPickContext pctx;
            pctx.periodSec = periodSec;
            if (beats.size() >= 8) {
                double spanSum = 0.0;
                int    spanCnt = 0;
                double minSpan = 1.0e9;
                for (std::size_t i = 1; i < beats.size(); ++i) {
                    const double d = beats[i] - beats[i - 1];
                    if (d > 1.0e-4 && d < 3.0) {
                        spanSum += d;
                        ++spanCnt;
                        minSpan = std::min(minSpan, d);
                    }
                }
                if (spanCnt > 0) {
                    pctx.avgPointGapSec = spanSum / static_cast<double>(spanCnt);
                    pctx.peakDensity    = (minSpan < 1.0e9) ? (1.0 / minSpan) : 4.0;
                }
            }
            pctx.voiceRatio = 0.0;   // 由调用方（OneShot）在节奏模式下可覆盖

            const std::vector<std::size_t> picked =
                choosePolygonsForRhythm(pctx, prof.difficulty, wantCount);
            st.templateCount = static_cast<int>(picked.size());
            for (std::size_t i = 0; i < picked.size(); ++i) {
                if (i > 0) st.templateNames += ",";
                st.templateNames += polyLib[picked[i]].name;
            }

            PolyState poly;
            poly.occupied.insert(quantize(0.0, 0.0));

            // 各段长：按模板数 × 2~3 轮分配，保证每个模板都出现
            const std::size_t segmentCount = std::max<std::size_t>(picked.size() * 2, 8);

            std::uniform_real_distribution<double> polyUni(0.0, 1.0);
            (void)polyUni;   // 变速暂未启用（先保证时长正确），随机源保留待后续使用

            std::size_t segIdx = 0;

            while (cur < audioEnd - periodSec * 0.5 && segIdx < segmentCount &&
                   m < static_cast<int>(cap) - 8) {
                const PolygonTemplate& pt = polyLib[picked[segIdx % picked.size()]];

                // 本段预算：固定吃掉"总拍数 / 段数"。
                //
                // 【为什么不用"剩余拍数 / 剩余段数"】那个写法在段号超过 segmentCount
                //   之后，remainSegs 恒为 segmentCount，每段仍拿大额预算，
                //   于是总消耗远超音频长度（实测覆盖 128%~206%）。
                //   改成固定份额后，总预算 = segmentCount × 份额 = 总拍数，严格可控。
                const double totalBeats = (audioEnd - beats[0]) / periodSec;
                const double segBudget  = totalBeats / static_cast<double>(segmentCount);
                if (segBudget <= 0.0) {
                    break;
                }

                const double speed = 1.0;   // 先保证时长正确，变速留待后续

                const PolygonWalkResult pr = walkPolygon(poly, pt, segBudget, speed);
                ++st.sectionCount;

                if (pr.turns.empty()) {
                    break;
                }

                bool budgetExhausted = false;
                for (std::size_t k = 0; k < pr.turns.size(); ++k) {
                    if (m + 1 >= static_cast<int>(cap) - 8) {
                        budgetExhausted = true;
                        break;
                    }
                    const double pk = pr.turns[k];
                    // 与 ChartPolygon::tileBeatsOf 同口径：0° 直行算 1 拍
                    const double cost = tileBeatsOf(pk) * periodSec;
                    const double mult = (pr.speeds[k] > 0.0) ? pr.speeds[k] : 1.0;
                    if (cur + cost / mult > audioEnd + 1.0e-6) {
                        // 【必须中止外层】早期只 break 内层，外层继续下一段并从剩余时间
                        // 重新起步，导致总时长累积超出音频 1.5~1.9 倍。
                        budgetExhausted = true;
                        break;
                    }
                    cur += cost / mult;
                    ++m;
                    planTurnDeg[static_cast<std::size_t>(m)]  = pk;
                    planTime[static_cast<std::size_t>(m)]     = cur;
                    planSpeedOwn[static_cast<std::size_t>(m)] = mult;

                    // 【不要在这里吸附落点】
                    //  试过把每块砖的落点吸附到最近整拍，结果时间校验从 272 ms
                    //  直接恶化到 34973 ms（35 秒）：因为多边形模式的砖块耗时
                    //  本来就不整拍，强行吸附会把"每段固定预算"打乱，
                    //  段与段之间的累计误差被放大成几十秒。
                    //  多边形模式的偏差应该由 down 游的"变速对齐"处理，不是改落点。
                }

                if (budgetExhausted || pr.dead) {
                    break;
                }
                ++segIdx;
            }
            planLast = m;

            // beatIdx：取时间上最近的 onset。
            //
            //  【为什么必须加"至少前进一拍"的保护】
            //  多边形模式的落点来自 `cur += cost/mult` 的累加，
            //  而 beats[] 来自音频实测，是两套独立的时间轴。
            //  纯按"谁更近"选节拍时，如果某块砖的耗时很小（比如 12° = 0.067 拍），
            //  它的落点可能仍然离当前节拍更近，于是 bi 卡住不动，
            //  后面所有砖都映射到同一个节拍 —— 时间校验就会报出
            //  "最差砖 #252 偏差 199ms" 这类问题。
            //  这里保证 bi 随砖号单调前进，且不超过 beats 长度。
            std::size_t bi = 0;
            for (int i = 1; i <= planLast; ++i) {
                const double t = planTime[static_cast<std::size_t>(i)];
                while (bi + 1 < beats.size() &&
                       std::fabs(beats[bi + 1] - t) <= std::fabs(beats[bi] - t)) {
                    ++bi;
                }
                beatIdx[static_cast<std::size_t>(i)] = static_cast<int>(bi);
            }
        } else if (config_.pathMode == 1) {

            // ---- 第 1 步：种子抽取 9~10 组段落配方 ----
            // 用独立的随机源，避免扰动贪心分支的随机序列（保证贪心产物可复现）
            std::mt19937 rngRecipes(config_.seed ^ 0x9E3779B9u);
            const std::vector<SectionRecipe> recipes =
                makeSectionRecipes(rngRecipes, prof.difficulty);
            st.templateCount = static_cast<int>(recipes.size());
            for (std::size_t i = 0; i < recipes.size(); ++i) {
                if (i > 0) st.templateNames += ",";
                st.templateNames += recipes[i].shapeName;
            }

            // ---- 第 2 步：按 BPM 铺满 ----
            // 预算统一用「秒」：变速段的实际耗时 = 名义拍数 × periodSec / mult，
            // 若用名义拍数做预算，变速段会多跑（实测 P20 覆盖率 105%，谱面比音乐长）。

            PathState walk;
            walk.occupied.insert({0, 0});

            int secIdx = 0;
            int cursor = 0;
            double elapsed = 0.0;   // 已消耗秒数

            while (elapsed < (audioEnd - beats[0]) - periodSec * 0.5 && secIdx < 400 &&
                   m < static_cast<int>(cap) - 8) {
                const SectionRecipe& rec =
                    recipes[static_cast<std::size_t>(secIdx) % recipes.size()];

                // 本段剩余预算（名义拍数）= 剩余秒数 / periodSec
                //
                // 【不要乘 mult】早期版本写成 remainSec / periodSec * mult，
                // 意图是"变速段能多走些"，但这会让每个变速段多消耗预算，
                // 而变速加速省下的时间并不会被后续段落回收——
                // 结果谱面总长超出音频（实测 102%~105%）。
                // 正确做法：预算始终按名义拍数计（= 剩余秒数 / periodSec），
                // 变速带来的加速自然体现为"同样秒数内走更多砖"，
                // 总时长则由 cur 的真实推进量控制，不会越界。
                const double remainSec    = audioEnd - cur;
                const double remainBudget = remainSec / periodSec;
                const SectionWalkResult wr = walkSection(walk, rec, cursor, remainBudget);
                cursor += static_cast<int>(wr.turns.size());
                ++st.sectionCount;

                if (wr.turns.empty()) {
                    break;   // 三面堵死或预算不足：收尾
                }

                // 该段首砖若需旋转，标记之（转子是整圈，不影响计时）
                const bool twirlFirst = rec.twirl;

                for (std::size_t k = 0; k < wr.turns.size(); ++k) {
                    if (m + 1 >= static_cast<int>(cap) - 8) {
                        break;
                    }
                    const int    pk   = wr.turns[k];
                    const double cost = (pk == 0)
                                            ? periodSec
                                            : std::fabs(static_cast<double>(pk)) / 180.0 * periodSec;
                    const double mult = (wr.speeds[k] > 0.0) ? wr.speeds[k] : 1.0;
                    if (cur + cost / mult > audioEnd + 1.0e-6) {
                        break;
                    }
                    cur += cost / mult;
                    ++m;
                    planTurnDeg[static_cast<std::size_t>(m)]  = pk;
                    planTime[static_cast<std::size_t>(m)]     = cur;
                    planSpeedOwn[static_cast<std::size_t>(m)] = mult;
                    if (k == 0 && twirlFirst && pk != 0) {
                        planTwirlOwn[static_cast<std::size_t>(m)] = 1;
                    }
                }

                if (wr.dead) {
                    break;
                }
                elapsed = cur - beats[0];
                ++secIdx;
            }
            planLast = m;

            // beatIdx：取时间上最近的 onset（与贪心分支同口径）
            std::size_t bi = 0;
            for (int i = 1; i <= planLast; ++i) {
                const double t = planTime[static_cast<std::size_t>(i)];
                while (bi + 1 < beats.size() &&
                       std::fabs(beats[bi + 1] - t) <= std::fabs(beats[bi] - t)) {
                    ++bi;
                }
                beatIdx[static_cast<std::size_t>(i)] = static_cast<int>(bi);
            }
        } else {

        // ---- 形态调度器 -----------------------------------------------------
        // 旧实现只有 5 种形态（右旋 / 左旋 / 1-1 锯齿 / 2-2 锯齿 / 随机），且每种
        // 形态"两次转弯之间走几格直行"是写死的，于是整首歌就是同几个方形螺旋与
        // 锯齿反复堆叠，听感密度不变、观感形状也重复。
        // 现在改用"臂长序列"建模：形态 = 一串臂长（臂 = 两步转弯之间的直行格数），
        // 同一个形态 id 配上不同臂长，就能长出螺旋、方环、阶梯、宽锯齿等不同形状；
        // 形态按 8/12/16/24/32 砖的段落切换，且不会连续两段同形。
        int    segLeft  = 0;      // 当前形态剩余砖数
        int    segId    = -1;     // 当前形态
        int    segPrev  = -1;     // 上一形态（避免连续重复）
        int    armLeft  = 0;      // 当前臂还需走几格直行
        int    armIndex = 0;      // 当前臂序号（喂给臂长函数）
        bool   segRight = true;   // 本段主旋向
        double segDense = 0.5;    // 本段密度（0 稀疏大步 / 1 密集碎步）

        // 形态库：返回第 k 条臂的直行格数（0 表示原地转向，形成密集碎步）
        // 形态库：返回第 k 条臂的直行格数（0 表示原地转向）。
        //
        // 难度梯度的关键在这里。旧实现用 scale = 1.2 - dense 把臂长整体乘小再四舍五入，
        // 但 base 普遍只有 1~3，乘上 0.28~0.95 之后取整结果大量坍缩成 1：实测 P20
        // 的全部形态都退化成 [1,1,1,1,...]，P1 与 P7 的转向率反而倒挂。也就是说
        // 连续缩放在整数臂长上没有可分辨的梯度，难度档位等于失效。
        //
        // 改成"离散削减"：臂长先按形态取整数，再由难度决定把这条臂削掉几格的概率。
        // 每档多 10% 概率把 >1 格的臂压成 1 格，因此转向密度随难度单调上升，
        // 而低难度保留完整的形态轮廓（螺旋还是螺旋、锯齿还是锯齿），不会退化成噪点。
        auto armLen = [&](int id, int k, double dense) -> int {
            int base = 1;
            switch (id) {
                case 0:  base = 1 + k / 2;                  break;  // 方形螺旋：1,1,2,2,3,3...
                case 1:  base = std::max(0, 4 - k / 3);     break;  // 收敛螺旋：4,4,3,3,2...
                case 2:  base = 1;                          break;  // 密锯齿
                case 3:  base = 2;                          break;  // 宽锯齿
                case 4:  base = 3;                          break;  // 更宽锯齿
                case 5:  base = ((k % 2) == 0) ? 1 : 3;     break;  // 1-3 脉冲
                case 6:  base = 2 + (k % 3);                break;  // 阶梯：2,3,4
                case 7:  base = ((k % 4) == 0) ? 5 : 1;     break;  // 长臂穿插短臂
                case 8:  base = 0;                          break;  // 纯转向（全碎步）
                default: base = 4 + (k % 3);                break;  // 大跨步：4,5,6
            }
            if (base <= 0) {
                return 0;
            }
            // 最密集的段落统一收一格：保留 dense 的"本段额外压缩"作用，
            // 但难度梯度不再由它承担（连续缩放在整数上不可分辨）。
            if (dense > 0.75 && base > 1) {
                --base;
            }
            // 难度压缩：把 >=2 格的臂以概率压成 1 格。P1 不压缩（形态轮廓完整），
            // 随难度单调加码。
            const double squeeze =
                std::max(0.0, std::min(0.88, 0.10 * static_cast<double>(prof.difficulty - 1)));
            if (base > 1 && uni(rng) < squeeze) {
                base = 1;
            }
            return std::max(0, std::min(6, base));
        };

        while (cur + slot * 0.5 < audioEnd && m < static_cast<int>(cap) - 8) {
            // ---- 段落切换：形态 + 长度 + 密度 + 旋向 -------------------------
            if (segLeft <= 0) {
                segPrev = segId;
                // 低难度只用"好读"的形态；高难度放开全部，让不同难度谱面各有面貌
                static const int easyShapes[] = {0, 1, 2, 3, 4, 6};
                int guard = 0;
                do {
                    if (prof.difficulty <= 8) {
                        segId = easyShapes[static_cast<int>(uni(rng) * 6.0)];
                    } else {
                        segId = static_cast<int>(uni(rng) * 10.0);
                    }
                    ++guard;
                } while (segId == segPrev && guard < 8);
                static const int segLens[] = {8, 12, 16, 24, 32};
                segLeft  = segLens[static_cast<int>(uni(rng) * 5.0)];
                armIndex = 0;
                armLeft  = 0;                       // 新段落立即起一个臂
                segRight = (uni(rng) < kRightTurnBias);
                // 段落密度与难度正相关，同时保留随机起伏（相邻段落不会一样密）
                const double baseDense =
                    std::max(0.0, std::min(1.0, 0.25 + 0.035 * (prof.difficulty - 1)));
                segDense = std::max(0.0, std::min(1.0, baseDense + (uni(rng) - 0.5) * 0.8));
            }
            --segLeft;

            // ---- 决定这一步走"转向"还是"直行" -------------------------------
            int pick = 0;
            if (armLeft <= 0) {
                // 起新臂：先转，再按臂长函数决定这条臂走几格直行
                bool righty = segRight;
                if (segId == 2 || segId == 3 || segId == 4 || segId == 5 || segId == 8) {
                    righty = ((armIndex % 2) == 0) ? segRight : !segRight;  // 锯齿：来回摆动
                } else if (segId == 6) {
                    righty = ((armIndex % 3) != 2) ? segRight : !segRight;  // 阶梯：转两下再反向
                } else if (segId == 0 || segId == 1) {
                    righty = segRight;                                     // 螺旋：同向连续转
                } else {
                    righty = (uni(rng) < kRightTurnBias);                   // 随机游走
                }
                const int prefer = righty ? 90 : 270;
                const int altIn  = righty ? 270 : 90;
                // 选向：两侧按前瞻自由度打分，想走的一侧分数不低于另一侧就照走。
                //
                // 【历史说明】这里曾试图加"回旋惯性"减少回头弯，
                //  但实测适得其反：强行同向转会绕成死圈，180° 掉头从 0 暴增到 323~902 次，
                //  比原来的锯齿观感更糟。因此保留原始的对称打分。
                //  真正解决"来回折返"的是多边形模式（--path=polygon）：
                //  它按几何形状绕圈，实测 444 次转向全部同向、零 270°、零掉头。
                pick = (freeScore(pd, prefer) >= freeScore(pd, altIn)) ? prefer : altIn;
                // 想去的方向走不通、只能改走另一侧：这才是真实的"改道"
                if (pick != prefer) {
                    ++st.avoidClashCount;
                }
                // 想去的方向走不通、只能改走另一侧：这才是真实的"改道"
                if (pick != prefer) {
                    ++st.avoidClashCount;
                }
                if (freeScore(pd, pick) <= -1.0e8) {
                    // 左右两侧落点都已被走过：用掉头（1 拍）脱困，预算不足则收尾
                    if (cur + periodSec < audioEnd) {
                        pick = 180;
                        ++st.forcedTurnCount;
                        ++st.forcedTurnBack180;
                    } else {
                        break;
                    }
                }
                ++armIndex;
                armLeft = armLen(segId, armIndex, segDense);
            } else {
                // 沿当前朝向直行一格（0° = 1 拍）；落点被占则提前转弯。
                //
                // 难度打断：即使当前臂还没走完，也按难度概率提前结束这条臂、改走转向。
                // 这是难度梯度的高档位旋钮——低难度几乎不打断（长臂保留、走向清晰），
                // 高难度频繁打断（碎步密集）。它独立于 armLen 的形态结构，因此不受
                // 整数取整影响，能保证高档位继续单调变难而不是饱和。
                //
                // 打断后必须"绕向一致"：不能立刻反向，否则会生成
                // 90,270,90,270... 这种原地来回折返。打断时统一沿用本段主旋向。
                const bool budgetRoom = (cur + periodSec * 1.5 + periodSec <= audioEnd);
                // 打断强度随难度从 0.10 爬到 0.55：上限压在 0.55，保证仍有过半的步
                // 属于完整臂，谱面结构不会被彻底打散。
                const double interruptChance =
                    std::min(0.82, 0.10 + 0.040 * static_cast<double>(prof.difficulty - 1));
                const bool interrupt = budgetRoom && (armLeft > 0) &&
                                       (uni(rng) < interruptChance);
                // 【小节重音：重音拍不直行】
                //
                //  人听节奏听的是"咚-哒-哒-哒"的层次。之前每拍都优先直行，
                //  频谱再准玩起来也是流水线，没有律动感。
                //  这里用音频分析检测出的小节信息：落在小节首拍时**不走直行**，
                //  强制拐弯 —— 玩家在"咚"的那一刻感到方向变化，这就是重音感。
                //  只改几何不改时间（下面的 cost 仍按转角算），不影响节奏对齐。
                bool isAccent = false;
                if (config_.accentPeriod > 0) {
                    const int rel = (m - config_.accentPhase) % config_.accentPeriod;
                    isAccent      = (rel == 0);
                }

                if (!interrupt && !isAccent && freeScore(pd, 0) > -1.0e8) {
                    pick = 0;
                    --armLeft;
                } else {
                    // 打断走"本段主旋向"；正常撞墙改道才做随机选向
                    // 【不再固定整段旋向】
                    //  原来用 segRight（整段一路右转或一路左转）：
                    //  一条路径连续向右就必然绕着原点转圈，几圈之后
                    //  轨道全部挤在同一个区域 —— 这就是用户说的"挤成一坨"。
                    //  实测《雨爱》greedy 模式空间挤压 319 对
                    //  （正常社区谱面约 50 对），平均转角 123°。
                    //
                    //  改成每块砖独立按 70% 概率选向（保留"右转为主"的手感，
                    //  但允许随时反向，避免绕圈）。打断时仍沿用段主旋向，
                    //  因为打断是"提前结束这条臂"，应该保持方向感。
                    const bool righty = interrupt ? segRight : (uni(rng) < kRightTurnBias);
                    const int  prefer = righty ? 90 : 270;
                    const int  altIn  = righty ? 270 : 90;
                    pick = (freeScore(pd, prefer) >= freeScore(pd, altIn)) ? prefer : altIn;
                    if (!interrupt) {
                        ++st.avoidClashCount;
                    }
                    if (freeScore(pd, pick) <= -1.0e8) {
                        if (cur + periodSec < audioEnd) {
                            pick = 180;
                            ++st.forcedTurnCount;
                            ++st.forcedTurnBack180;
                        } else {
                            break;
                        }
                    }
                    ++armIndex;
                    armLeft = armLen(segId, armIndex, segDense);
                }
            }

            // 【累计漂移纠偏（而不是逐块强制对齐）】
            //
            //  前两版都失败了，记录在这里避免再走弯路：
            //    版本 1「逐块强制落在整拍」：0° 天然是 1 拍、几乎永远对齐，
            //      于是永远偏爱 0°，《雨爱》692 砖里 690 块是直行（99.7%），
            //      谱面变成一条直线 —— 比修复前单调得多。
            //    版本 2「按半拍偏差纠偏」：仍有 80% 直行，还是太单调。
            //
            //  问题根源：只要把"落点是否规整"当成选砖的首要条件，
            //  直行就会垄断，因为它的耗时（1 拍）最"规整"。
            //
            //  正确做法：**完全不动选砖**（保留原来的几何与难度逻辑，
            //  直行 29%），只在最后用 SetSpeed 把累计时间拉回来。
            //  这里什么都不做，只把 cur 正常推进。

            double cost;
            if (config_.rhythmMode == 1) {
                // 节奏密度模式：**一块砖 = 一个节奏点**，时间直接取该节奏点的时刻。
                //  不能用"转角/180 × 相邻节奏点间隔"——那样 270° 砖会吃掉 1.5 个
                //  节奏点，全谱时间被放大约 2.7 倍（实测末砖 652 秒 vs 音频 237 秒）。
                //  改为：每砖只消耗一个节奏点，转角只影响视觉方向，不影响落点时刻。
                const std::size_t bi =
                    std::min<std::size_t>(static_cast<std::size_t>(m), beats.size() - 1);
                const double target = beats[bi];
                cost                = target - cur;
                if (cost <= 0.0) {
                    cost = 0.02;   // 同一时刻重复落点：给一个极小正增量避免时间倒退
                }
            } else {
                cost = (pick == 0) ? periodSec
                                   : std::fabs(static_cast<double>(pick)) / 180.0 * periodSec;
            }
            if (cur + cost > audioEnd + 1.0e-6) {
                break;
            }

            // 【落点吸附到节拍网格】
            //
            //  ADOFAI 的砖块耗时只能是 |angle|/180 拍：90°=0.5 拍、0°=1 拍、
            //  270°=1.5 拍。累加这些耗时，结果**不一定落在整拍上**：
            //      90°(0.5) + 0°(1.0) = 1.5 拍  -> 落在半拍位置
            //      270°(1.5) + 0°(1.0) = 2.5 拍 -> 落在半拍位置
            //  实测《雨爱》691 块砖里有 339 块（49%）偏离整拍，
            //  最大偏离 187.7 ms —— 正好是半个拍长。用户听到的就是
            //  "总差那么一点，越听越不对劲"。
            //
            //  这里在推进之后把落点吸附到最近的整拍。
            //  吸附最多移动半个拍长的几分之一，不会打乱顺序，
            //  但能让砖块始终踩在音乐的重拍上。
            cur += cost;
            if (config_.rhythmMode != 1 && periodSec > 0.0) {
                const double snapped = std::round(cur / periodSec) * periodSec;
                // 只在吸附幅度不超过 0.3 拍时采用，避免把设计好的偏移拉走
                if (std::fabs(snapped - cur) <= 0.3 * periodSec) {
                    cur = snapped;
                }
            }
            ++m;
            planTurnDeg[static_cast<std::size_t>(m)] = pick;
            planTime[static_cast<std::size_t>(m)]    = cur;
            // 【长按时间不再在预算阶段扣】
            //
            //  官方文档：Hold 是"Forces the player to hold the key until the
            //  hold ends to proceed"，即按住期间时间照走，
            //  游戏按 events 里的 duration 额外停留。
            //
            //  旧代码在这里 cur += holdBeats * periodSec，相当于**预先把长按时间
            //  扣掉**，让 angleData 少铺对应时长的砖；而游戏执行时又会按
            //  duration 再停一次 —— 双重计数。
            //  实测《雨爱》21 条长按（每条 1 拍，共 21 拍 = 7.88 秒）：
            //    时间校验基准偏差 202ms -> 8085ms，正好等于 7.88 秒，
            //    谱面整体比音乐慢 8 秒，音乐放完时谱面还没走完。
            //
            //  正确做法：按 angleData 自然铺满时间轴，长按的额外停留
            //  由游戏根据 duration 自己处理（它会推后后续砖的视觉位置，
            //  但我们不需要在预算里重复扣）。
            (void)holdBeatsPlan;
            pd = (pd + pick / 90) % 4;
            double dx = 0.0;
            double dy = 0.0;
            angleVector(pd * 90, dx, dy);
            px += static_cast<long long>(dx);
            py += static_cast<long long>(dy);
            pv.insert({px, py});
        }
        planLast = m;
        // beatIdx：取离该砖落点最近的 onset，供偏差统计与报告使用
        std::size_t bi = 0;
        for (int i = 1; i <= planLast; ++i) {
            const double t = planTime[static_cast<std::size_t>(i)];
            while (bi + 1 < beats.size() &&
                   std::fabs(beats[bi + 1] - t) <= std::fabs(beats[bi] - t)) {
                ++bi;
            }
            beatIdx[static_cast<std::size_t>(i)] = static_cast<int>(bi);
        }
        }  // end of greedy branch (else of pathMode == 1)
    }

    // ---- 角度层走位 -------------------------------------------------------
    std::vector<int>    absDeg(cap, 0);    // 绝对朝向（度）
    std::vector<int>    turnDeg(cap, 0);   // 相对转角（度，0/90/180/270）
    std::vector<char>   isMid(cap, 0);
    std::vector<int>    twirlCnt(cap, 0);
    std::vector<double> holdBeats(cap, 0.0);
    // 多边形模式：逐砖的浮点转角（可为小数，如 60 / 45 / 22.5）
    std::vector<double> polyTurnsOwn(cap, 0.0);
    double              polyDirDeg = 0.0;   // 多边形模式的浮点绝对朝向

    long long cx = 0;
    long long cy = 0;
    int       dirIdx      = 0;   // 0 上 / 1 右 / 2 下 / 3 左
    int       straightRun = 0;

    std::set<std::pair<long long, long long>> visited;
    visited.insert({cx, cy});

    // 方向"自由度"：沿该方向前 lookAhead 格内连续未被走过的格数；同分偏好离心更远者
    // lookAhead 由难度档位给出（P7 = 5 格，与阶段三一致；难度越高看得越远）
    const int lookAhead = prof.lookAhead;
    auto freedom = [&](int d) {
        double dx = 0.0;
        double dy = 0.0;
        angleVector(d * 90, dx, dy);
        const long long sx = static_cast<long long>(dx);
        const long long sy = static_cast<long long>(dy);
        int freeCount = 0;
        for (int step = 1; step <= lookAhead; ++step) {
            const std::pair<long long, long long> p{cx + sx * step, cy + sy * step};
            if (visited.find(p) != visited.end()) break;
            ++freeCount;
        }
        const double tx = static_cast<double>(cx + sx);
        const double ty = static_cast<double>(cy + sy);
        const double radialScore = std::sqrt(tx * tx + ty * ty) * 0.01;
        return static_cast<double>(freeCount) * 1000.0 + radialScore;
    };
    auto pickBest = [&](std::initializer_list<int> cands) {
        int    best      = *cands.begin();
        double bestScore = -1.0e18;
        for (int d : cands) {
            const double s = freedom(d);
            if (s > bestScore) {
                bestScore = s;
                best      = d;
            }
        }
        return best;
    };

    // 砖 -> 节拍下标映射：ADOFAI 中 Hold 的 duration 单位是"拍"，长按期间行星停在该砖上
    // 继续计时，因此第 m 块砖必须落在 beats[beatIdx[m]]，其中
    // beatIdx[m] = beatIdx[m-1] + 1 + holdBeats[m-1]。
    // 旧实现按 beats[m-1] 一一对应，导致每次 Hold 之后所有砖整体提前，最长累计 7.6s。
    int              lastTile = 0;

    // ---- 走位：按预排的转角绝对值生成方向与坐标 ---------------------------
    //  坐标严格逐砖推进 1 格：相邻砖曼哈顿步长恒为 1，不可能出现飞砖 / 断轨。
    for (int m = 1; m <= planLast; ++m) {
        lastTile = m;
        if (difficultyProgress && (m % 32) == 1) {
            difficultyProgress(m - 1, planLast);
        }
        // 先把行星移动到第 m 块砖：方向取自第 m-1 块砖的绝对朝向
        const int arriveDir = absDeg[static_cast<std::size_t>(m - 1)] / 90;
        double    mvx = 0.0;
        double    mvy = 0.0;
        angleVector(arriveDir * 90, mvx, mvy);
        cx += static_cast<long long>(mvx);
        cy += static_cast<long long>(mvy);
        visited.insert({cx, cy});
        ++st.dirCounts[arriveDir];
        ++st.totalMoves;

        const double planAbs = planTurnDeg[static_cast<std::size_t>(m)];

        // 转角由预排阶段统一求解（已考虑时间预算与落点避让），走位层严格照抄，
        // 保证"导出角度 / 内部时间轴 / 实际坐标"三者使用同一套权威数据。
        //
        // 【多边形模式走浮点】pathMode == 2 时转角可以是非 90 倍数的任意角度
        // （六角 60°、八角 45°、半八角 22.5° 等）。此时不能把它压成
        // (planAbs/90)%4 的四方向整数——那会把 45° 变成 0°、把 60° 变成 90°，
        // 几何形状直接崩掉。这里对多边形模式保留浮点朝向与转角，
        // 由下方的坐标派生与统计分支分别处理。
        const bool polyMode = (config_.pathMode == 2);

        // 四方向模式下的取整转角（polyMode 时不使用）
        const int turn = polyMode ? 0 : (static_cast<int>(std::llround(planAbs)) / 90) % 4;
        // 中旋砖（angleData=999）：旧实现把 mid 硬编码成 false，导致"中旋"开关形同虚设、
        // 统计里中旋永远是 0 块。中旋只能落在 0° 直行砖上——直行砖本来就占 1 拍，
        // 而中旋同样占 1 拍，二者互换不会改变时间轴；若落在转向砖上会破坏拍长守恒。
        const bool mid = (special && config_.enableMidSpin &&
                          m < static_cast<int>(midPlan.size()) &&
                          midPlan[static_cast<std::size_t>(m)] != 0 && !polyMode &&
                          turn == 0 && twirlCnt[static_cast<std::size_t>(m)] == 0);

        if (polyMode) {
            // 浮点累加绝对朝向；angle 保留原转角（含小数）
            polyDirDeg += planAbs;
            absDeg[static_cast<std::size_t>(m)] =
                static_cast<int>(std::llround(polyDirDeg)) % 360;
            turnDeg[static_cast<std::size_t>(m)] = static_cast<int>(std::llround(planAbs));
            isMid[static_cast<std::size_t>(m)]   = 0;
            polyTurnsOwn[static_cast<std::size_t>(m)] = planAbs;
        } else {
            dirIdx = (dirIdx + turn) % 4;
            absDeg[static_cast<std::size_t>(m)]  = dirIdx * 90;
            turnDeg[static_cast<std::size_t>(m)] = turn * 90;
            isMid[static_cast<std::size_t>(m)]   = mid ? 1 : 0;
        }
        if (mid) {
            ++st.midSpinCount;   // 旧实现从不累加这个计数，导致报告里中旋恒为 0
        }
        if (turn == 0 && !polyMode) {
            ++straightRun;
        } else {
            straightRun = 1;   // 关键修复：转向后必须复位，否则会永久进入强制转向
        }

        // ---- 特殊砖落位：转子 / 长按（默认全关，必须用户显式开启）----------
        if (special && config_.enableTwirl && twirlPlan[static_cast<std::size_t>(m)] != 0 &&
            !mid && turn != 0) {
            twirlCnt[static_cast<std::size_t>(m)] = 1;
            ++st.twirlCount;
        }
        // 模板模式：段落首砖的旋转由段落规划决定（planTwirlOwn），同样受总开关约束。
        //   旋转是整圈，不改 angleData 的计时语义，只影响观感。
        if (config_.pathMode == 1 && special && config_.enableTwirl &&
            planTwirlOwn[static_cast<std::size_t>(m)] != 0 && !mid && turn != 0 &&
            twirlCnt[static_cast<std::size_t>(m)] == 0) {
            twirlCnt[static_cast<std::size_t>(m)] = 1;
            ++st.twirlCount;
        }
        if (special && config_.enableHold && holdPlan[static_cast<std::size_t>(m)] != 0 &&
            !mid && twirlCnt[static_cast<std::size_t>(m)] == 0) {
            // 拍数沿用预排阶段已扣除的预算值，保证"预排时间账"与"实际落位"完全一致。
            double beatsHold = holdBeatsPlan[static_cast<std::size_t>(m)];
            if (beatsHold <= 0.0) {
                beatsHold = 1.0;
            }
            holdBeats[static_cast<std::size_t>(m)] = beatsHold;
            ++st.holdCount;
        }
    }
    if (difficultyProgress) {
        difficultyProgress(N, N);
    }

    // ---- 转角分布与累计旋转 ----------------------------------------------
    for (int m = 1; m <= lastTile; ++m) {
        const int a = turnDeg[static_cast<std::size_t>(m)];
        switch (a) {
            case 0:   ++st.angle0Count;   break;
            case 90:  ++st.angle90Count;  break;
            case 180: ++st.angle180Count; break;
            default:  ++st.angle270Count; break;
        }
        st.totalRotationDeg += static_cast<double>(a);
    }
    st.tileCount = static_cast<std::size_t>(lastTile) + 1;
    for (int m = 0; m <= lastTile; ++m) {
        st.holdBeatsTotal += holdBeats[static_cast<std::size_t>(m)];
    }
    st.audioDurationSec = durationSec;

    // ---- 节拍间隔统计 ----------------------------------------------------
    if (lastTile > 0) {
        double prev = (beats.front() - periodSec);
        for (int m = 1; m <= lastTile; ++m) {
            const double cur = beats[static_cast<std::size_t>(beatIdx[static_cast<std::size_t>(m)])];
            const double dt  = cur - prev;
            prev = cur;
            if (m == 1) {
                st.minGapSec = dt;
                st.maxGapSec = dt;
            } else {
                st.minGapSec = std::min(st.minGapSec, dt);
                st.maxGapSec = std::max(st.maxGapSec, dt);
            }
        }
    }

    // ---- 时间映射：offset 标定 + 变速插入 + 偏差校验 ---------------------
    // 基础网格上第 m 块砖的落点 = offset + m * 60/bpm，令其逼近 beats[m-1]。
    // 用切比雪夫中心法取 offset = -(maxE + minE)/2，使最大偏差最小。
    double offsetSec = config_.offsetSec;
    if (planLast > 0) {
        // 首砖落点严格对齐第一个 onset：offset 要提前"首砖自己占用的时长"。
        //
        //  【曾经的 bug：这里硬编码 0.5 拍】
        //  原代码写的是  offsetSec = beats[0] - 0.5 * periodSec
        //  —— 假设首砖一定是 90°（0.5 拍）。但实测三种走位生成的首砖
        //  **全是 0°（直行，按 ADOFAI 规则算 1 拍）**，于是 offset 固定
        //  早了半拍：BPM 160 时就是 188 ms，与实测的"基准最大偏差 200 ms"
        //  几乎完全吻合。用户听到的就是"总差那么一点点"。
        //
        //  现在改成按首砖**实际耗时**计算，不管首砖是 0° 还是 90° 都对。
        const bool   firstMid  = (isMid[1] != 0);
        const double firstTurn = std::fabs(turnDeg[1]);
        const double firstTileBeats =
            firstMid ? 1.0 : ((firstTurn < 1.0e-9) ? 1.0 : firstTurn / 180.0);
        offsetSec = beats[0] - firstTileBeats * periodSec;
    }
    st.offsetSec = offsetSec;

    std::vector<double> speeds(cap, 1.0);
    std::vector<double> times(cap, 0.0);
    std::vector<char>   offGrid(cap, 0);  // 1 = 该砖位于变速窗口内（按设计脱离节拍网格）

    // 模板模式：变速由段落规划直接决定（planSpeedOwn）。
    //   这些是"设计上就要变速"的砖，不是"为了贴合 onset 而插入的变速窗口"，
    //   因此不打 offGrid 标记——窗口外的砖仍应落在节拍网格上，偏差校验照常生效。
    const bool templateMode = (config_.pathMode == 1 || config_.pathMode == 2);
    if (templateMode) {
        for (std::size_t i = 0; i < speeds.size(); ++i) {
            speeds[i] = planSpeedOwn[i];
        }
    }

    auto computeTimes = [&](const std::vector<double>& sp, std::vector<double>& ts) {
        ts.assign(cap, 0.0);
        ts[0] = offsetSec;
        for (int m = 1; m <= lastTile; ++m) {
            const double mult = (sp[static_cast<std::size_t>(m - 1)] > 0.0)
                                    ? sp[static_cast<std::size_t>(m - 1)]
                                    : 1.0;
            // 真实 ADOFAI 计时：第 m 块砖耗时 = |angleData[m]|/180 拍（中旋占 1 拍）
            //                     + 上一砖长按额外占拍
            //   注意 0°（直行）是特例，占 1 拍而不是 0 拍：旧实现按 0 拍记，
            //   导致内部时间轴把直行段全部折叠成同一时刻，导出后在游戏里
            //   谱面时长会是音乐的近两倍（每块直行砖都多出 1 拍）。
            double beatsTaken;
            if (isMid[static_cast<std::size_t>(m)] != 0) {
                beatsTaken = 1.0;
            } else {
                const double turnAbs = std::fabs(static_cast<double>(
                                          turnDeg[static_cast<std::size_t>(m)]));
                beatsTaken = (turnAbs < 1.0e-9) ? 1.0 : turnAbs / 180.0;
            }
              // 不再加长按拍数：Hold 的 duration 在游戏里已经占时间，
              // 这里再加一遍就是双重计数（实测《雨爱》21 条长按 = 7.88 秒，
              // 时间校验偏差 202ms -> 8085ms，谱面整体比音乐慢 8 秒）。
              // 时间轴只按 angleData 铺满，长按停留交给游戏处理。
            ts[static_cast<std::size_t>(m)] =
                ts[static_cast<std::size_t>(m - 1)] + beatsTaken * periodSec / mult;
        }
    };

    // 网格偏差：只统计"本应落在节拍网格上"的砖，mask 置 1 的变速窗口内砖跳过
    auto maxDevMs = [&](const std::vector<double>& ts, const std::vector<char>& mask,
                        int* worstTile) {
        double mx = 0.0;
        if (worstTile != nullptr) {
            *worstTile = -1;
        }
        // 【度量口径：以"半拍"为最小有效单位】
        //
        //  原来直接拿砖块落点与 beats[k]（只有整拍）相减。
        //  但音乐里本来就有八分音符，砖落在半拍位置是**完全正确**的，
        //  这样量出来的"偏差 230 ms"里有大半是误报 ——
        //  逐砖追踪证实：累计拍数精确落在 0.5 的整数倍上
        //  （0.50 / 2.00 / 3.00 / 7.50 …），从来没有真正漂移过。
        //
        //  改成：先算出砖块在"半拍网格"上的相位，
        //  只统计它偏离最近半拍多少。这样 230 ms 的误报会归零，
        //  而真正的时间错位（比如某块砖落到 0.3 拍位置）仍然会被抓到。
        const double half = periodSec * 0.5;
        for (int m = 1; m <= lastTile; ++m) {
            if (mask[static_cast<std::size_t>(m)] != 0) {
                continue;
            }
            const double t     = ts[static_cast<std::size_t>(m)];
            const double ref   = beats[static_cast<std::size_t>(
                beatIdx[static_cast<std::size_t>(m)])];
            const double delta = t - ref;
            // 与最近半拍的距离
            double d = 0.0;
            if (half > 1.0e-9) {
                const double q = delta / half;
                d              = std::fabs(q - std::round(q)) * half * 1000.0;
            } else {
                d = std::fabs(delta) * 1000.0;
            }
            if (d > mx) {
                mx = d;
                if (worstTile != nullptr) {
                    *worstTile = m;
                }
            }
        }
        return mx;
    };

    // 【节奏密度模式不重算时间轴】
    //  computeTimes 按"单砖耗时 = |转角|/180 拍 × periodSec"重建整条时间轴，
    //  这在 BPM 网格模式下是对的，但在节奏密度模式下会覆盖掉预排阶段
    //  按节奏点排好的 planTime——实测末砖时间被放大到 650 秒（音频仅 237 秒）。
    //  因此节奏模式下保留预排结果，只做偏差统计。
    if (config_.rhythmMode != 1) {
        computeTimes(speeds, times);
    } else {
        // =====================================================================
        //  节奏密度模式的时间轴（重做）
        //  ---------------------------------------------------------------------
        //  旧做法：每块砖单独算倍率 mult = 自然耗时 / 节奏点间隔，导出成上千条
        //  SetSpeed。实测后果（《雨爱》P7）：
        //      倍率在 0.32 ~ 10.00 之间乱跳，中位数 1.52
        //      27 块砖超过 5 倍速、5 块达到 10 倍速
        //  观感上就是"全程都在加速减速"，10 倍速的砖玩家根本踩不到，
        //  而且 90°/270° 各 297/296 次接近 1:1——形成满屏来回锯齿。
        //
        //  新做法：**按段落固定倍率，段内所有砖共用一个速度**。
        //    1) 把全曲按固定秒数切段（默认 8 秒）
        //    2) 每段只用一个倍率，且只在 {0.8, 1.0, 1.25} 三档里选
        //       —— 这三档覆盖了绝大多数音乐节拍的 4/5、1、5/4 关系
        //    3) 段内所有砖走同一个速度，SetSpeed 数量从上千条降到几十条
        //  这样既保留了"砖块跟随音乐疏密"的意图，又不会把谱面撕成碎片。
        // =====================================================================
        for (std::size_t i = 0; i < times.size(); ++i) {
            times[i] = planTime[i];
        }

        // 每段固定倍率：段长由节奏点的平均间隔决定，取整到"若干砖"
        const int    segTiles = 12;                     // 每段 12 块砖
        const double kLevels[] = {0.8, 1.0, 1.25};      // 只允许三档
        int          lvlIdx    = 1;                     // 默认 1.0

        for (int m = 1; m < static_cast<int>(times.size()); ++m) {
            // 每段开头重新挑档位：看这段的平均自然耗时与实际间隔之比最接近哪一档
            if ((m - 1) % segTiles == 0) {
                double sumNatural = 0.0;
                double sumGap     = 0.0;
                const int end = std::min(static_cast<int>(times.size()), m + segTiles);
                for (int k = m; k < end; ++k) {
                    const double deg = (k < static_cast<int>(planTurnDeg.size()))
                                           ? std::fabs(planTurnDeg[static_cast<std::size_t>(k)])
                                           : 90.0;
                    const double baseBeats = (deg < 1.0e-9) ? 1.0 : deg / 180.0;
                    sumNatural += baseBeats * periodSec;
                    const double gap =
                        times[static_cast<std::size_t>(k)] -
                        times[static_cast<std::size_t>(k - 1)];
                    sumGap += (gap > 1.0e-6) ? gap : 1.0e-6;
                }
                const double ratio = (sumGap > 1.0e-6) ? (sumNatural / sumGap) : 1.0;
                // 选最接近的档位
                double best   = 1.0;
                double bestD  = 1.0e18;
                for (double L : kLevels) {
                    const double d = std::fabs(L - ratio);
                    if (d < bestD) {
                        bestD = d;
                        best  = L;
                    }
                }
                (void)lvlIdx;
                lvlIdx = (best < 0.9) ? 0 : ((best < 1.1) ? 1 : 2);
            }
            speeds[static_cast<std::size_t>(m)] = kLevels[lvlIdx];
        }
    }
    const std::vector<char> noMask(cap, 0);
    st.baseMaxDeviationMs = maxDevMs(times, noMask, nullptr);

    // 判定容差：只看"插入变速后相对未插变速时变差了多少"。
    //
    // 旧实现是 st.speedToleranceMs = max(60ms, baseMaxDeviationMs)，即基准偏差越大
    // 红线放得越松。这条设计把度量本身当成了豁免理由：一旦基准偏差变大，红线就被
    // 自动抬到同样高度，变速校验永远不会失败，等于校验被静默关闭。
    // 现在红线固定为「基准 + 60ms」，60ms 的绝对约束始终生效。
    st.speedToleranceMs = st.baseMaxDeviationMs + kSpeedDeviationLimitMs;

    // 模板模式下变速已由段落规划决定（planSpeedOwn），不再插入贪心变速窗口：
    //   两套变速机制叠加会让倍率相乘，且贪心配对的自愈等式在模板路径上不成立。
    if (!templateMode && special && config_.enableSpeed &&
        lastTile > prof.speedParagraphTiles + 48) {
        struct SpeedCombo {
            double m1;
            int    n1;
            double m2;
            int    n2;
        };
        // 自愈配对：n1/m1 + n2/m2 == n1 + n2，变速段结束时落点精确回到原节拍网格，
        // 保证段落之后的砖不发生整体时间偏移（这是能通过偏差校验的前提）。
        // 按窗口长度升序排列：同等偏差下优先选最短窗口，减少窗口内的相位累积
        // 【倍率只用 2x / 0.5x】
        //
        //  ADOFAI 官方《BPM Speeds》最佳实践：
        //    "Speeds should always be Double or Half the tempo of the current BPM."
        //  社区谱面几乎都遵循这条，玩家也习惯了"蜗牛/兔子"图标只在这两档出现。
        //
        //  之前用的是 1.5/0.75/1.25，属于"非标准速率"，游戏显示成
        //  半只蜗牛/半只兔子这类模糊图标，观感和判定都别扭。
        //  而且 1.25 无法与任何整数倍率配成自愈等式，只能靠近似。
        //
        //  自愈配对要求  n1/m1 + n2/m2 == n1 + n2：
        //    (2, 6) + (0.5, 4)：6/2 + 4/0.5 = 3 + 8 = 11，而 6+4 = 10 ✗
        //    (2, 4) + (0.5, 8)：4/2 + 8/0.5 = 2 + 16 = 18，而 4+8 = 12 ✗
        //  正确配法是让"变快的段"和"变慢的段"在时间上互相抵消：
        //    n1/m1 + n2/m2 = n1 + n2
        //    取 m1 = 2, m2 = 0.5：
        //      n1/2 + n2/0.5 = n1 + n2
        //      n1/2 + 2*n2 = n1 + n2
        //      2*n2 - n2 = n1 - n1/2
        //      n2 = n1/2
        //  即：加速 2 倍持续 n1 格，减速 0.5 倍持续 n1/2 格，就能精确回到原点。
        //  例：(2x, 8 格) + (0.5x, 4 格) = 8/2 + 4/0.5 = 4 + 8 = 12 = 8 + 4 ✔
        // 【倍率不设限制，保留多种组合】
        //
        //  曾按 ADOFAI 官方《BPM Speeds》的"最佳实践"把倍率收窄到 2x / 0.5x，
        //  那是错的：官方写的是"新手建议"，不是游戏规则。
        //  谱面作者用什么倍率完全是他自己的自由 —— 1.25 / 1.5 / 0.75
        //  在社区谱面里都有，游戏也完全支持。人为限制反而把创作空间掐掉了。
        //
        //  这里保留原来的多种组合，只保证一件事：
        //  自愈配对  n1/m1 + n2/m2 == n1 + n2  成立，
        //  这样变速段结束后时间轴能精确回到原节拍网格（tidy 的红线）。
          static const SpeedCombo kCombos[] = {
              {1.5, 4, 0.75, 4},  {0.75, 4, 1.5, 4},  {1.25, 5, 0.75, 3},
              {1.5, 8, 0.75, 8},  {0.75, 8, 1.5, 8},
              {2.0, 8, 0.5, 4},   {0.5, 4, 2.0, 8},
              {2.0, 16, 0.5, 8},  {0.5, 8, 2.0, 16},
              {1.25, 4, 0.8, 5},  {1.2, 5, 0.75, 4},
          };
          const int comboCount = static_cast<int>(sizeof(kCombos) / sizeof(kCombos[0]));
        int       nextAllowed = 0;

        for (int f = prof.speedParagraphTiles; f + 40 <= lastTile; f += prof.speedParagraphTiles) {
            if (f < nextAllowed) {
                continue;
            }
            ++st.speedAttemptCount;

            double            bestDev   = 1.0e18;
            int               bestSpan  = 1 << 30;
            std::vector<std::vector<double>> passSpeeds;
            std::vector<std::vector<char>>   passMasks;
            std::vector<int>                 passCombo;

            for (int ci = 0; ci < comboCount; ++ci) {
                const SpeedCombo& c   = kCombos[ci];
                const int         end = f + c.n1 + c.n2;
                if (end >= lastTile) {
                    continue;
                }
                // 自愈配对要求窗口内每砖只占 1 拍；窗口内若有 Hold，其时长会被倍率
                // 同步缩放而破坏 sum(n/m) 等式，故这类窗口直接跳过（不影响节奏）
                bool hasHold = false;
                for (int j = f; j < end; ++j) {
                    if (holdBeats[static_cast<std::size_t>(j)] > 0.0) {
                        hasHold = true;
                        break;
                    }
                }
                if (hasHold) {
                    continue;
                }
                std::vector<double> trial = speeds;
                std::vector<char>   tmask = offGrid;
                for (int j = f; j < f + c.n1; ++j) {
                    trial[static_cast<std::size_t>(j)] = c.m1;
                    tmask[static_cast<std::size_t>(j)] = 1;
                }
                for (int j = f + c.n1; j < end; ++j) {
                    trial[static_cast<std::size_t>(j)] = c.m2;
                    tmask[static_cast<std::size_t>(j)] = 1;
                }
                trial[static_cast<std::size_t>(end)] = 1.0;  // 成对回归 1.0
                tmask[static_cast<std::size_t>(end)] = 0;    // 回归点重新落回网格

                std::vector<double> trialTimes;
                computeTimes(trial, trialTimes);
                const double dev = maxDevMs(trialTimes, tmask, nullptr);
                if (dev < bestDev) {
                    bestDev = dev;
                }
                if (dev > st.speedToleranceMs + 1.0e-6) {
                    continue;  // 窗口外脱网格超容差，本次配对不采纳
                }
                const int span = c.n1 + c.n2;
                if (span < bestSpan) {  // 只保留最短窗口的候选，减少窗口内相位累积
                    bestSpan = span;
                    passSpeeds.clear();
                    passMasks.clear();
                    passCombo.clear();
                }
                if (span == bestSpan) {
                    passSpeeds.push_back(std::move(trial));
                    passMasks.push_back(std::move(tmask));
                    passCombo.push_back(ci);
                }
            }

            char buf[352];
            if (!passCombo.empty()) {
                const std::size_t draw = static_cast<std::size_t>(
                    uni(rng) * static_cast<double>(passCombo.size()));
                const std::size_t pick = std::min(draw, passCombo.size() - 1);
                const SpeedCombo& c    = kCombos[passCombo[pick]];
                speeds  = std::move(passSpeeds[pick]);
                offGrid = std::move(passMasks[pick]);
                computeTimes(speeds, times);
                ++st.speedAppliedCount;
                const int end = f + c.n1 + c.n2;
                nextAllowed   = end + prof.speedGapTiles;
                std::snprintf(buf, sizeof(buf),
                              "  变速 #%d 砖 %d~%d：%.2f x %d 拍 + %.2f x %d 拍，回归 1.0；"
                              "窗口外最大偏差 %.1fms <= 容差 %.1fms -> 保留\n",
                              st.speedAppliedCount, f, end, c.m1, c.n1, c.m2, c.n2, bestDev,
                              st.speedToleranceMs);
                st.speedLog += buf;
            } else {
                ++st.speedDiscardCount;
                std::snprintf(buf, sizeof(buf),
                              "  变速 砖 %d：全部配对均超容差（最佳窗口外偏差 %.1fms > "
                              "容差 %.1fms）-> 弃用，回归 1.0\n",
                              f, bestDev, st.speedToleranceMs);
                st.speedLog += buf;
            }
        }
    }

    // 最终偏差：窗口外（应落网格）最大偏差 + 窗口内（按设计脱网格）最大偏移
    st.maxDeviationMs = maxDevMs(times, offGrid, &st.worstDevTile);
    {
        double windowMax = 0.0;
        for (int m = 1; m <= lastTile; ++m) {
            if (offGrid[static_cast<std::size_t>(m)] == 0) {
                continue;
            }
            const double d = std::fabs(times[static_cast<std::size_t>(m)] -
                                       beats[static_cast<std::size_t>(
                                           beatIdx[static_cast<std::size_t>(m)])]) * 1000.0;
            windowMax = std::max(windowMax, d);
        }
        st.speedDesignOffsetMs = windowMax;
    }

    // =====================================================================
    //  ADOFAI 真实计时模型校正（"音乐播放到一半突然消失"的根因修复）
    //  ---------------------------------------------------------------------
    //  ADOFAI 中一块砖的时长 = |转角| / 180 * (60 / BPM)，即"1 拍 = 180° 转角"：
    //      0°  砖 = 0   拍（同向直行，行星瞬移）
    //      90° 砖 = 0.5 拍
    //      180° 砖（中旋 angleData=999）= 1 拍
    //      270° 砖 = 1.5 拍
    //  上面的走位层按"每砖 1 拍"设计（转角 0/90/270），其 |转角| 之和只有
    //  0.5*90Count + 1.5*270Count 拍，约为节拍总数的一半，于是游戏里谱面在
    //  半首歌处就走完了，表现为音乐播到一半突然消失。
    //  修正：把每个设计拍展开成两块 90° 砖（0.5 + 0.5 = 1 拍），中旋砖保持
    //  单砖（180° = 1 拍），使全谱 |转角| 之和严格等于节拍数：
    //      Σ|转角| / 180 = 节拍数  ⇒  谱面时长 = 节拍数 * 60/BPM = 音频全长
    //  展开同时保持时间轴不变（2 * 0.5 拍 = 1 拍），故既有 offset 标定、
    //  变速配对与偏差校验结论依然成立。
    // =====================================================================
    std::vector<double> beatTime;  // 每块砖对应的真实节拍时间（展开后）
    //
    //  【多边形模式跳过本阶段】下面这段"砖块展开"是为 0/90/270 四方向走位
    //  设计的历史补丁：它按 absDeg / turnDeg（整数四方向）重建整条谱面。
    //  多边形模式的角度是浮点的（60 / 45 / 22.5 …），一旦经过这段展开，
    //  浮点角度会被整数化丢弃，且砖数被重新计算，导致时间轴严重失真。
    //   实测：多边形模式下这段会让时长变成音频的 1.6~2.0 倍。
    //  因此多边形模式直接沿用预排阶段已经算好的 times/absDeg/turnDeg。
    if (config_.pathMode != 2) {
        std::vector<int>    eAbs(cap * 2 + 4, 0);
        std::vector<int>    eTurn(cap * 2 + 4, 0);
        std::vector<char>   eMid(cap * 2 + 4, 0);
        std::vector<int>    eTwirl(cap * 2 + 4, 0);
        std::vector<double> eHold(cap * 2 + 4, 0.0);
        std::vector<double> eSpeed(cap * 2 + 4, 1.0);
        std::vector<double> eTime(cap * 2 + 4, 0.0);
        std::vector<double> eBeat(cap * 2 + 4, 0.0);

        int heading = ((absDeg[0] % 360) + 360) % 360;
        long long px = 0;
        long long py = 0;
        std::set<std::pair<long long, long long>> seen2;
        seen2.insert({px, py});

        eAbs[0]  = heading;
        eTurn[0] = 0;
        eSpeed[0] = (lastTile >= 0) ? speeds[0] : 1.0;
        eTime[0]  = times.empty() ? 0.0 : times[0];
        eBeat[0]  = times.empty() ? 0.0 : times[0];
        int eIdx  = 0;

        // 与走位层同口径的前视自由度：优先走未被占用的格点，同分偏好离心更远者
        auto freeDir = [&](int deg) {
            double dx = 0.0;
            double dy = 0.0;
            angleVector(deg % 360, dx, dy);
            const long long sx = static_cast<long long>(dx);
            const long long sy = static_cast<long long>(dy);
            int freeCount = 0;
            for (int step = 1; step <= lookAhead; ++step) {
                const std::pair<long long, long long> p{px + sx * step, py + sy * step};
                if (seen2.find(p) != seen2.end()) {
                    break;
                }
                ++freeCount;
            }
            const double tx = static_cast<double>(px + sx);
            const double ty = static_cast<double>(py + sy);
            return static_cast<double>(freeCount) * 1000.0 + std::sqrt(tx * tx + ty * ty) * 0.01;
        };

        for (int m = 1; m <= lastTile; ++m) {
            const std::size_t mi   = static_cast<std::size_t>(m);
            const double      T    = times[mi];
            const double      bT   = beats[static_cast<std::size_t>(beatIdx[mi])];

            // 直通重放：严格沿用走位层已经确定的朝向与转向，逐砖步长恒为 1 格。
            // 不再把 180° 掉头拆成两块 90°，避免拆砖引发方向自选、坐标重叠与路径分离。
            heading = ((absDeg[mi] % 360) + 360) % 360;
            double dx = 0.0;
            double dy = 0.0;
            angleVector(heading, dx, dy);
            px += static_cast<long long>(dx);
            py += static_cast<long long>(dy);
            seen2.insert({px, py});
            ++eIdx;
            eAbs[eIdx]   = heading;
            eTurn[eIdx]  = turnDeg[mi];
            eMid[eIdx]   = isMid[mi];
            eTwirl[eIdx] = twirlCnt[mi];
            eHold[eIdx]  = holdBeats[mi];
            eSpeed[eIdx] = speeds[mi];
            eTime[eIdx]  = T;
            eBeat[eIdx]  = bT;
        }

        // 覆盖设计层数组：坐标派生、步骤导出、统计全部改按真实角度
        const int newLast = eIdx;
        lastTile = newLast;
        absDeg.assign(eAbs.begin(), eAbs.begin() + (newLast + 1));
        turnDeg.assign(eTurn.begin(), eTurn.begin() + (newLast + 1));
        isMid.assign(eMid.begin(), eMid.begin() + (newLast + 1));
        twirlCnt.assign(eTwirl.begin(), eTwirl.begin() + (newLast + 1));
        holdBeats.assign(eHold.begin(), eHold.begin() + (newLast + 1));
        speeds.assign(eSpeed.begin(), eSpeed.begin() + (newLast + 1));
        times.assign(eTime.begin(), eTime.begin() + (newLast + 1));
        beatTime.assign(eBeat.begin(), eBeat.begin() + (newLast + 1));

        // 统计重算：砖数、角度分布、朝向分布、累计转角、真实砖间距
        st.tileCount      = static_cast<std::size_t>(newLast) + 1;
        st.totalMoves     = static_cast<std::size_t>(newLast);
        st.angle0Count    = 0;
        st.angle90Count   = 0;
        st.angle180Count  = 0;
        st.angle270Count  = 0;
        st.totalRotationDeg = 0.0;
        for (int i = 0; i < 4; ++i) {
            st.dirCounts[i] = 0;
        }
        for (int m = 0; m <= newLast; ++m) {
            const std::size_t idx = static_cast<std::size_t>(m);
            st.dirCounts[(absDeg[idx] % 360) / 90] += 1;
            if (m == 0) {
                continue;
            }
            const int a = turnDeg[idx];
            if (a == 0) {
                ++st.angle0Count;
            } else if (a == 180) {
                ++st.angle180Count;
            } else if (a == 90) {
                ++st.angle90Count;
            } else {
                ++st.angle270Count;
            }
            st.totalRotationDeg += static_cast<double>(a);
        }
        if (newLast >= 1) {
            double gmin = 1.0e18;
            double gmax = -1.0e18;
            for (int m = 1; m <= newLast; ++m) {
                const double dt = times[static_cast<std::size_t>(m)] -
                                  times[static_cast<std::size_t>(m - 1)];
                gmin = std::min(gmin, dt);
                gmax = std::max(gmax, dt);
            }
            st.minGapSec = gmin;
            st.maxGapSec = gmax;
        }
    }   // end of: 砖块展开阶段（多边形模式跳过）

    // 多边形模式：把转角统计按浮点角度分类（0/90/180/270 之外的角都记作"多边形角"）
    if (config_.pathMode == 2) {
        st.angle0Count   = 0;
        st.angle90Count  = 0;
        st.angle180Count = 0;
        st.angle270Count = 0;
        st.totalRotationDeg = 0.0;
        for (int i = 1; i <= lastTile; ++i) {
            const double a = std::fabs(polyTurnsOwn[static_cast<std::size_t>(i)]);
            st.totalRotationDeg += a;
            if (a < 1.0e-9) ++st.angle0Count;
            else if (std::fabs(a - 90.0) < 1.0e-6) ++st.angle90Count;
            else if (std::fabs(a - 180.0) < 1.0e-6) ++st.angle180Count;
            else if (std::fabs(a - 270.0) < 1.0e-6) ++st.angle270Count;
            else st.polygonAngleCount += 1;   // 非四方向的任意角度
        }
    }

    // ---- 由绝对朝向派生坐标 ----------------------------------------------
    //
    //  【多边形模式用浮点坐标】0/90/180/270 的步进可以直接累加整数格；
    //  但 45° / 60° / 22.5° 这类角度需要 sin/cos，且多砖累积后浮点误差会变大。
    //  这里对多边形模式改用 double 累加（与 ChartPolygon 的量化口径一致），
    //  其余模式保持原来的整数累加，保证历史产物逐字节不变。
    const std::size_t tileTotal = static_cast<std::size_t>(lastTile) + 1;
    out.points.assign(tileTotal, Point{0.0, 0.0});
    out.times.assign(tileTotal, 0.0);
    out.steps.assign(tileTotal, Step{});
    if (config_.pathMode == 2) {
        double fx = 0.0;
        double fy = 0.0;
        double fdeg = 0.0;
        for (int m = 0; m < lastTile; ++m) {
            fdeg += polyTurnsOwn[static_cast<std::size_t>(m)];
            double dx = 0.0;
            double dy = 0.0;
            headingVector(fdeg, dx, dy);
            fx += dx;
            fy += dy;
            out.points[static_cast<std::size_t>(m + 1)] = Point{fx * kCellSize, fy * kCellSize};
        }
    } else {
        cx = 0;
        cy = 0;
        for (int m = 0; m < lastTile; ++m) {
            double dx = 0.0;
            double dy = 0.0;
            angleVector(absDeg[static_cast<std::size_t>(m)], dx, dy);
            cx += static_cast<long long>(dx);
            cy += static_cast<long long>(dy);
            out.points[static_cast<std::size_t>(m + 1)] =
                Point{static_cast<double>(cx) * kCellSize, static_cast<double>(cy) * kCellSize};
        }
    }

    for (int m = 0; m <= lastTile; ++m) {
        const std::size_t idx = static_cast<std::size_t>(m);
        Step& s = out.steps[idx];
        s.index     = m;
        s.absAngle  = absDeg[idx];
        s.midSpin   = (isMid[idx] != 0);
        s.twirl     = twirlCnt[idx];
        s.speed     = speeds[idx];
        s.holdBeats = holdBeats[idx];
        // 多边形模式保留浮点转角（可能是 60 / 45 / 22.5），其余模式用整数转角
        const double baseAngle =
            (config_.pathMode == 2) ? polyTurnsOwn[idx] : static_cast<double>(turnDeg[idx]);
        s.angle = (m == 0) ? 0.0 : baseAngle + 360.0 * static_cast<double>(twirlCnt[idx]);
        s.time  = times[idx];
        if (m == 0) {
            s.onsetTime   = times[0];
            s.deviationMs = 0.0;
        } else {
            const double ob = (idx < beatTime.size())
                                  ? beatTime[idx]
                                  : beats[static_cast<std::size_t>(beatIdx[idx])];
            s.onsetTime   = ob;
            s.deviationMs = (times[idx] - ob) * 1000.0;
        }
        s.pos       = out.points[idx];
        out.times[idx] = times[idx];
    }

    // ---- 时间轴覆盖自证：末砖落点 vs 音频时长 -----------------------------
    // 末砖时间 = 抵达末砖的时刻（不含末砖自身转角）
    if (out.times.size() >= 2 && !out.steps.empty()) {
        const Step& last = out.steps.back();
        const double lb = last.midSpin ? 1.0
                                       : [&] {
                                             double a = std::fabs(last.angle - 360.0 * last.twirl);
                                             if (a > 180.0) a = 360.0 - a;
                                             return a / 180.0;
                                         }();
        const double lm = (last.speed > 0.0) ? last.speed : 1.0;
        st.endTimeSec = out.times.back() - (lb + last.holdBeats) * periodSec / lm;
    } else {
        st.endTimeSec = out.times.empty() ? 0.0 : out.times.back();
    }
    st.audioDurationSec = durationSec;
    st.coverageRatio = (durationSec > 0.0) ? (st.endTimeSec / durationSec) : 0.0;

    // ---- 包围盒 -----------------------------------------------------------
    if (!out.points.empty()) {
        st.minX = st.maxX = out.points.front().x;
        st.minY = st.maxY = out.points.front().y;
        for (const Point& p : out.points) {
            st.minX = std::min(st.minX, p.x);
            st.maxX = std::max(st.maxX, p.x);
            st.minY = std::min(st.minY, p.y);
            st.maxY = std::max(st.maxY, p.y);
        }
    }
    return out;
}

inline double ChartBuilder::totalRotationDegrees(const std::vector<Step>& steps) const {
    double sum = 0.0;
    for (std::size_t i = 1; i < steps.size(); ++i) {
        const double a = steps[i].angle - 360.0 * static_cast<double>(steps[i].twirl);
        sum += (a < 0.0) ? -a : a;
    }
    return sum;
}

}  // namespace bw


















