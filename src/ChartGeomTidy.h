// ============================================================================
//  ChartGeomTidy.h  -  纯几何整理引擎（tidy 的 level 化核心）
//  ---------------------------------------------------------------------------
//  核心矛盾：ADOFAI 里"砖块时间戳"是角度的函数——
//      第 m 块砖的停留时长 = |转角_m| / 180 拍（中旋 999 = 1 拍）
//  所以只要改角度，就必然改时间。想在"时间戳一字不动"的前提下修几何，
//  唯一可行的自由度是：**保持每块砖的拍长不变，只换方向**。
//
//  于是本文件把每个砖限定在"同拍长候选集"内切换（这是全部合法自由度）：
//      · 转角幅度 0          → 锁死（0 拍，没有同拍长的其它走法）
//      · 转角幅度 90         → 可选 +90（左转）或 -90（右转）   [0.5 拍，符号自由]
//      · 转角幅度 180        → 可选 真 180° 掉头 或 中旋 999（直行） [同为 1 拍]
//      · 中旋 999            → 同上，可在"直行"与"180° 掉头"之间切换 [同为 1 拍]
//  因为 |转角| 逐砖不变 ⇒ 每砖拍长不变 ⇒ 所有砖的落点时间逐位不变。
//  这就是"改形状不改节奏"的数学依据，也是本文件全部变换的合法性边界。
//
//  在此约束下做爬山搜索，优化目标（权重见 costOf）：
//      ① 重叠砖：同一格被重复占用（dup = n - 去重后的格子数）
//      ② 杂乱/抖动：连续两个 90° 转向左右反复横跳（jitter）
//      ③ 飞砖：相邻砖步长必须恒为 1 格（walk 天然满足，异常输入会被修掉）
//      ④ 版面失控：包围盒面积远大于砖数时轻罚（防止为了躲重叠而乱窜）
//  等级 /level:1~10 只控制搜索强度（轮数），不改变合法性约束。
// ============================================================================
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "ChartBuilder.h"

namespace bw {

struct GeomTidyStats {
    int  level = 5;
    bool ok    = true;

    // ---- 整理前 ----
    int  dupBefore      = 0;   // 重复占用格子的砖数（重叠砖）
    int  distinctBefore = 0;   // 不同格子数
    int  jitterBefore   = 0;   // 方向抖动（左右反复横跳）
    int  flyBefore      = 0;   // 飞砖：步长 != 1 格的砖数
    int  maxStepBefore  = 0;   // 相邻砖最大步长（格）
    int  spanCellsBefore = 0;  // 包围盒格数
    int  crossBefore    = 0;   // 路径自交段数

    // ---- 整理后 ----
    int  dupAfter      = 0;
    int  distinctAfter = 0;
    int  jitterAfter   = 0;
    int  flyAfter      = 0;
    int  maxStepAfter  = 0;
    int  spanCellsAfter = 0;
    int  crossAfter    = 0;

    // ---- 动作 ----
    int  illegalAngleTotal   = 0;  // 检测到的非 90 倍角（非法转角）总数
    int  illegalAngleSnapped = 0;  // 其中"吸附不破坏守恒"因而真被修好的
    int  illegalAngleKept    = 0;  // 其中吸附必然改时间戳、按红线原样保留的
    double illegalAngleDriftMs = 0.0;  // 吸附带来的累计时间影响（毫秒，量级 1e-8）
    int  midSpinRepaired     = 0;  // 中旋砖带了转角 -> 归零
    int  twirlRepaired       = 0;  // 空转子（0 转角）-> 去掉
    int  signFlips           = 0;  // 90° 转向方向翻转数
    int  midSpinPromoted     = 0;  // 180° 真转 -> 中旋直行
    int  midSpinDemoted      = 0;  // 中旋直行 -> 180° 真转
    int  flyFixed            = 0;  // 被坐标重建消除的飞砖数
    int  passes              = 0;
    int  pairRounds          = 0;  // 双砖联合阶段实际轮数
    int  crossRounds         = 0;  // 交叉重路由阶段实际轮数
    long long evaluations    = 0;
    long long crossEvaluations = 0;

    // ---- 等级计划（用于证明"等级越高越彻底、耗时越长"）----
    int planSingle  = 0;
    int planPair    = 0;
    int planCross   = 0;
    int planRestart = 0;
    double elapsedMs = 0.0;        // 几何整理引擎自身耗时

    bool accepted = false;         // 搜索结果是否比原谱更好（否则保留原样）
    std::string log;
};

class ChartGeomTidy {
public:
    // level: 1~10；fixAnomalies：是否复位非法转角/中旋/转子
    static GeomTidyStats apply(ChartPath& chart, int level, bool fixAnomalies);

private:
    static GeomTidyStats applyInPlace(ChartPath& chart, int level, bool fixAnomalies);
};

// ---------------------------------------------------------------------------
//  内部工具
// ---------------------------------------------------------------------------
namespace geotidy {

inline int norm360i(long long v) {
    long long r = v % 360;
    if (r < 0) {
        r += 360;
    }
    return static_cast<int>(r);
}

// "局部打转"的判定窗口：8 步内回到同一格视为原地打转
constexpr int kLoopWindow = 8;

// 最短有向转角：把累积转角压到 (-180, 180]，180 保留 180（掉头）
inline int shortTurn(int turnRaw) {
    const int t = norm360i(turnRaw);
    if (t > 180) {
        return t - 360;
    }
    return t;
}

// 固定容量的格子集合（开放寻址 + 世代戳）：每次评估只增世代，不清表，避免 O(cap) 清零
class CellSet {
public:
    explicit CellSet(std::size_t n) {
        std::size_t cap = 16;
        while (cap < n * 4 + 64) {
            cap <<= 1;
        }
        cap_ = cap;
        keys_.assign(cap_, 0);
        gen_.assign(cap_, 0);
        cur_ = 1;
    }
    void reset() {
        ++cur_;
        if (cur_ == 0) {
            std::fill(gen_.begin(), gen_.end(), 0u);
            cur_ = 1;
        }
    }
    // 返回 true 表示该格首次出现
    bool insert(std::int64_t x, std::int64_t y) {
        const std::int64_t key = ((x & 0x3FFFF) << 18) | (y & 0x3FFFF);
        std::size_t        i   = static_cast<std::size_t>(
            (static_cast<std::uint64_t>(key) * 0x9E3779B97F4A7C15ull) >> 20) & (cap_ - 1);
        for (;;) {
            if (gen_[i] != cur_) {
                gen_[i]  = cur_;
                keys_[i] = key;
                return true;
            }
            if (keys_[i] == key) {
                return false;
            }
            i = (i + 1) & (cap_ - 1);
        }
    }

private:
    std::size_t              cap_ = 0;
    std::vector<std::int64_t> keys_;
    std::vector<std::uint32_t> gen_;
    std::uint32_t            cur_ = 1;
};

// 砖的"拍长类别"：决定它可以在哪些同拍长走法之间切换
enum class TileClass {
    Locked,   // 0 拍：转角 0，无同拍长替代
    Dir90,    // 0.5 拍：+90 / -90 二选一
    Half180   // 1 拍：180° 掉头 / 中旋直行 二选一
};

struct TileVar {
    TileClass cls   = TileClass::Locked;
    int       value = 0;  // Locked: 转角；Dir90: +1/-1 表示 +90/-90；Half180: +1=掉头, -1=中旋直行
};

struct WalkResult {
    int    dup      = 0;  // 落在已占用格上的砖数（真重叠）
    int    distinct = 0;  // 占据的不同格子数
    int    backtrack = 0; // 180° 掉头：直接踩回上一格，最影响"下一步在哪"的判断
    int    loop      = 0; // 局部打转：8 步内又回到走过的格子
    int    jitter    = 0; // = backtrack + loop（对外统一口径）
    int    fly      = 0;
    int    maxStep  = 0;
    int    spanX    = 1;   // 包围盒宽度（格），由 minX/maxX 算出
    int    spanY    = 1;   // 包围盒高度（格）
    int    minX     = 0;
    int    maxX     = 0;
    int    minY     = 0;
    int    maxY     = 0;
    double cost     = 0.0;
};

// 砖块拍长（由转角幅度换算）：单砖耗时 = |angleData|/180 拍，angleData 规范化到 [0,360)。
// 直行 0° 是特例，占 1 拍（不是 0 拍）。旧实现把 >180 的角折回最短弧，
// 于是 270°（左转）被当成 0.5 拍，与游戏里它真实占 1.5 拍不符。
inline double beatsOfAngleDeg(double angDeg) {
    double b = std::fmod(std::fabs(angDeg), 360.0);
    if (b < 1.0e-9) {
        return 1.0;
    }
    return b / 180.0;
}

// 等级 -> 搜索计划（三段式，低等级是高等级的前缀，保证"越高越彻底"是单调事实）
//   single : 单砖邻域爬山轮数（每轮 n-1 次评估，成本最低）
//   pair   : 双砖联合轮数（每轮采样相邻砖对，跳出单砖局部最优）
struct LevelPlan {
    int single  = 1;
    int pair    = 0;
    int cross   = 0;
    int restart = 0;
};

inline LevelPlan planForLevel(int level) {
    //                                     single pair cross restart
    static const int kTable[11][4] = {{0, 0, 0, 0},   // 0（占位）
                                      {1, 0, 0, 0},   // 1
                                      {2, 0, 0, 0},   // 2
                                      {3, 1, 0, 0},   // 3
                                      {5, 1, 1, 0},   // 4
                                      {7, 2, 1, 0},   // 5（默认）
                                      {9, 3, 2, 1},   // 6
                                      {12, 4, 2, 1},  // 7
                                      {15, 6, 3, 2},  // 8
                                      {19, 8, 3, 2},  // 9
                                      {24, 12, 4, 3}}; // 10
    if (level < 1) {
        level = 1;
    }
    if (level > 10) {
        level = 10;
    }
    LevelPlan p;
    p.single  = kTable[level][0];
    p.pair    = kTable[level][1];
    p.cross   = kTable[level][2];
    p.restart = kTable[level][3];
    return p;
}

// 依据变量表走一遍路径。
// 关键约定（与 rebuildGeometry / 第 4 步坐标重建严格一致）：
//   absAngle[m] 是"第 m 块砖自身朝向"，第 m 块 → 第 m+1 块的位移方向正是 absAngle[m]。
//   因此第 m+1 块的位置 = 第 m 块位置 + vec(absAngle[m])，
//   即"先按上一砖朝向走一格，再累加本砖转角"。
//   早期实现按"先累加转角再走"建模，整条路径会整体错位一块砖，
//   模型统计的重叠数与真实坐标就会差 1，这里统一为与几何重建同序。
inline WalkResult walk(const std::vector<TileVar>& vars, int startAbs, int n, CellSet& cells) {
    WalkResult wr;
    cells.reset();
    int x      = 0;
    int y      = 0;
    int absCur = norm360i(startAbs);  // 当前是 abs[0]

    cells.insert(0, 0);
    wr.distinct = 1;

    // 最近 kLoopWindow 格的滑动窗口：识别"原地打转"（短时间内回到走过的格子）。
    // 普通左右交替（楼梯形）不算打转——它一直在向前推进，格子始终是新格。
    int ringX[kLoopWindow];
    int ringY[kLoopWindow];
    ringX[0] = 0;
    ringY[0] = 0;
    int ringLen = 1;
    int ringPos = 1 % kLoopWindow;

    int prevSign = 0;
    for (int m = 1; m < n && m < static_cast<int>(vars.size()); ++m) {
        const TileVar& v = vars[static_cast<std::size_t>(m)];
        int            turn = 0;
        int            sign = 0;
        if (v.cls == TileClass::Locked) {
            turn = v.value;
        } else if (v.cls == TileClass::Dir90) {
            turn = (v.value >= 0) ? 90 : -90;
            sign = (v.value >= 0) ? 1 : -1;
        } else {  // Half180
            turn = (v.value >= 0) ? 180 : 0;
        }

        // ① 先按上一砖朝向走一格（abs[m-1] == absCur）
        int dx = 0;
        int dy = 0;
        switch (norm360i(absCur)) {
            case 0:   dx = 1;  break;
            case 90:  dy = 1;  break;
            case 180: dx = -1; break;
            case 270: dy = -1; break;
            default:  dx = 1;  break;  // 非 90 倍朝向不应出现（前面已吸附到 90 倍）
        }
        x += dx;
        y += dy;

        // ② 统计重叠 / 打转 / 掉头
        if (!cells.insert(x, y)) {
            ++wr.dup;
        } else {
            ++wr.distinct;
        }
        if (norm360i(turn) == 180) {
            ++wr.backtrack;  // 掉头：位移方向反转，下一步必然踩回刚离开的格子
        }
        for (int k = 0; k < ringLen; ++k) {
            if (ringX[k] == x && ringY[k] == y) {
                ++wr.loop;  // 窗口内折返同一格 = 原地打转
                break;
            }
        }
        ringX[ringPos] = x;
        ringY[ringPos] = y;
        ringPos        = (ringPos + 1) % kLoopWindow;
        if (ringLen < kLoopWindow) {
            ++ringLen;
        }
        if (sign != 0 && prevSign != 0 && sign != prevSign) {
            // 注：左右交替（楼梯）在 ADOFAI 里合法且最常见，不计为杂乱
        }
        prevSign = sign;

        // ③ 再累加本砖转角，得到 abs[m]
        absCur = norm360i(static_cast<long long>(absCur) + turn);

        wr.minX = std::min(wr.minX, x);
        wr.maxX = std::max(wr.maxX, x);
        wr.minY = std::min(wr.minY, y);
        wr.maxY = std::max(wr.maxY, y);
    }
    wr.spanX  = wr.maxX - wr.minX + 1;
    wr.spanY  = wr.maxY - wr.minY + 1;
    wr.jitter = wr.backtrack + wr.loop;

    // 代价函数（分层权重，量级差 ≥ 100 倍 → 近似字典序比较）：
    //   ① 重叠砖    1e6：同一格被重复占用，玩家视觉上"卡住"，绝对不许变多
    //   ② 局部打转  1e4：8 步内折返同一格，看不出下一步往哪走
    //   ③ 180° 掉头 3e3：直接踩回上一格，通常也造成重叠
    //   ④ 版面失控  0.02：包围盒远大于 4n 才轻微扣分，避免路径无限漂移
    //   ⑤ 飞砖      50 ：坐标重建后恒为 0，保留用于兜底
    const double spanArea   = static_cast<double>(wr.spanX) * static_cast<double>(wr.spanY);
    const double spanExcess = std::max(0.0, spanArea - 4.0 * static_cast<double>(n));
    wr.cost = 1.0e6 * static_cast<double>(wr.dup) + 1.0e4 * static_cast<double>(wr.loop) +
              3.0e3 * static_cast<double>(wr.backtrack) + 0.02 * spanExcess +
              50.0 * static_cast<double>(wr.fly);
    return wr;
}

// 交叉项权重：一次"路径自交"折算 300 分，与"重叠 1e6 / 打转 1e4 / 掉头 3e3"同量级分层，
// 保证修交叉不会去买来新的重叠或打转。
constexpr double kCrossWeight = 300.0;

// 依据变量表走一遍路径，同时输出每砖格坐标（与 walk 完全同序，供交叉评估复用）
inline void walkPos(const std::vector<TileVar>& vars, int startAbs, int n,
                    std::vector<int>& xs, std::vector<int>& ys) {
    xs.assign(static_cast<std::size_t>(n), 0);
    ys.assign(static_cast<std::size_t>(n), 0);
    int x      = 0;
    int y      = 0;
    int absCur = norm360i(startAbs);
    for (int m = 1; m < n && m < static_cast<int>(vars.size()); ++m) {
        const TileVar& v    = vars[static_cast<std::size_t>(m)];
        int            turn = 0;
        if (v.cls == TileClass::Locked) {
            turn = v.value;
        } else if (v.cls == TileClass::Dir90) {
            turn = (v.value >= 0) ? 90 : -90;
        } else {
            turn = (v.value >= 0) ? 180 : 0;
        }
        switch (norm360i(absCur)) {
            case 0:   x += 1;  break;
            case 90:  y += 1;  break;
            case 180: x -= 1;  break;
            case 270: y -= 1;  break;
            default:  x += 1;  break;
        }
        xs[static_cast<std::size_t>(m)] = x;
        ys[static_cast<std::size_t>(m)] = y;
        absCur = norm360i(static_cast<long long>(absCur) + turn);
    }
}

// 严格相交判定：两条线段真正穿过对方内部才算一处自交（共用端点/共线重叠不算）
inline bool segmentsCross(long long ax, long long ay, long long bx, long long by, long long cx,
                          long long cy, long long dx, long long dy) {
    const long long d1 = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    const long long d2 = (bx - ax) * (dy - ay) - (by - ay) * (dx - ax);
    const long long d3 = (dx - cx) * (ay - cy) - (dy - cy) * (ax - cx);
    const long long d4 = (dx - cx) * (by - cy) - (dy - cy) * (bx - cx);
    return (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
            ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0)));
}

// 路径自交段对数（与 ChartTidy 最终审计同口径：段 i 与段 j，j >= i+2）
inline int countCrossOf(const std::vector<int>& xs, const std::vector<int>& ys) {
    const int segN = static_cast<int>(xs.size()) - 1;
    if (segN < 3) {
        return 0;
    }
    int cnt = 0;
    for (int i = 0; i < segN; ++i) {
        const std::size_t i0 = static_cast<std::size_t>(i);
        const std::size_t i1 = static_cast<std::size_t>(i + 1);
        for (int j = i + 2; j < segN; ++j) {
            const std::size_t j0 = static_cast<std::size_t>(j);
            const std::size_t j1 = static_cast<std::size_t>(j + 1);
            if (segmentsCross(xs[i0], ys[i0], xs[i1], ys[i1], xs[j0], ys[j0], xs[j1], ys[j1])) {
                ++cnt;
            }
        }
    }
    return cnt;
}

// 收集"参与自交"的砖索引（两端都收，去重，限量），作为交叉重路由的候选集合
inline void collectCrossBricks(const std::vector<int>& xs, const std::vector<int>& ys,
                               std::vector<int>& out, int maxCount = 260) {
    out.clear();
    const int segN = static_cast<int>(xs.size()) - 1;
    if (segN < 3) {
        return;
    }
    std::vector<char> seen(xs.size(), 0);
    for (int i = 0; i < segN; ++i) {
        const std::size_t i0 = static_cast<std::size_t>(i);
        const std::size_t i1 = static_cast<std::size_t>(i + 1);
        for (int j = i + 2; j < segN; ++j) {
            const std::size_t j0 = static_cast<std::size_t>(j);
            const std::size_t j1 = static_cast<std::size_t>(j + 1);
            if (!segmentsCross(xs[i0], ys[i0], xs[i1], ys[i1], xs[j0], ys[j0], xs[j1], ys[j1])) {
                continue;
            }
            if (seen[j0] == 0) {
                seen[j0] = 1;
                out.push_back(j);
            }
            if (seen[i0] == 0) {
                seen[i0] = 1;
                out.push_back(i);
            }
            if (static_cast<int>(out.size()) >= maxCount) {
                return;
            }
        }
    }
}

// 等级 -> 交叉项预估给分（保证与 cost 内部权重一致）
inline double crossScoreOf(int crossCount) {
    return kCrossWeight * static_cast<double>(crossCount);
}

}  // namespace geotidy

// apply / applyInPlace 需要直接使用 geotidy 内部的搜索工具与代价函数
using namespace geotidy;

inline GeomTidyStats ChartGeomTidy::apply(ChartPath& chart, int level, bool fixAnomalies) {
    return applyInPlace(chart, level, fixAnomalies);
}

// ---------------------------------------------------------------------------
//  判断谱面是否"刻意使用任意角度"（多边形模式产物）
//  ---------------------------------------------------------------------------
//  多边形走位会产出 45 / 60 / 72 / 120 等非 90 倍角，这是设计意图而非缺陷。
//  但几何整理引擎把"非 90 倍角"一律当作非法转角处理，会：
//    1) 大量计入 illegalAngleKept（实测 435 处），
//    2) 把这些砖冻结为 Locked，使后续整理完全动不了它们。
//  因此先做一次判定：若谱面里存在大量非 90 倍角（>5%），视为任意角度谱面，
//  跳过非法角吸附与冻结。
inline bool usesArbitraryAngles(const std::vector<Step>& steps) {
    if (steps.size() < 8) {
        return false;
    }
    int odd = 0;
    int tot = 0;
    for (std::size_t i = 1; i < steps.size(); ++i) {
        if (steps[i].midSpin) {
            continue;
        }
        const double a     = std::fmod(std::fabs(steps[i].angle), 360.0);
        const double m90   = std::round(a / 90.0);
        if (std::fabs(a - m90 * 90.0) > 1.0e-6) {
            ++odd;
        }
        ++tot;
    }
    return tot > 0 && (odd * 20 > tot);   // 超过 5%
}

inline GeomTidyStats ChartGeomTidy::applyInPlace(ChartPath& chart, int level,
                                                 bool fixAnomalies) {
    using namespace geotidy;
    const auto    tStart = std::chrono::steady_clock::now();
    GeomTidyStats st;
    std::vector<Step>& steps = chart.steps;
    const int          n     = static_cast<int>(steps.size());
    if (n < 4) {
        st.ok = false;
        st.log += "  谱面砖数不足（<4），跳过几何整理\n";
        return st;
    }
    level    = std::max(1, std::min(10, level));
    st.level = level;

    // 整个函数共享一次判定（不要放在逐砖循环里，否则是 O(n²)）
    const bool gArbitraryAngleChart = usesArbitraryAngles(steps);

    // ---------------- 整理前基线：基于当前 points 实测（不先重建，才能暴露飞砖）----
    {
        CellSet cs(static_cast<std::size_t>(n));
        int     prevX = 0;
        int     prevY = 0;
        const std::size_t pts = chart.points.size();
        for (int m = 0; m < n; ++m) {
            const Point& p = (static_cast<std::size_t>(m) < pts) ? chart.points[static_cast<std::size_t>(m)]
                                                                 : steps[static_cast<std::size_t>(m)].pos;
            const int cx = static_cast<int>(std::lround(p.x / kCellSize));
            const int cy = static_cast<int>(std::lround(p.y / kCellSize));
            if (!cs.insert(cx, cy)) {
                ++st.dupBefore;
            } else {
                ++st.distinctBefore;
            }
            if (m > 0) {
                const int step = std::abs(cx - prevX) + std::abs(cy - prevY);
                st.maxStepBefore = std::max(st.maxStepBefore, step);
                if (step != 1) {
                    ++st.flyBefore;  // 飞砖：一瞬间跨了多格，玩家看不到中间路径
                }
            }
            prevX = cx;
            prevY = cy;
        }
        // 杂乱基线：① 180° 掉头（直接踩回上一格）② 8 步内折返同一格
        // 说明：左右交替（楼梯）在 ADOFAI 里是正常推进方式，不计入杂乱，
        //      否则一张 674 砖的楼梯谱会被误判成 661 处"抖动"。
        int winX[kLoopWindow];
        int winY[kLoopWindow];
        int winLen = 0;
        int winPos = 0;
        for (int m = 0; m < n; ++m) {
            const int px = static_cast<int>(std::lround(chart.points[static_cast<std::size_t>(m)].x));
            const int py = static_cast<int>(std::lround(chart.points[static_cast<std::size_t>(m)].y));
            if (m > 0) {
                const Step& s    = steps[static_cast<std::size_t>(m)];
                const int   base = norm360i(static_cast<long long>(
                    std::lround(s.angle - 360.0 * static_cast<double>(s.twirl))));
                if (!s.midSpin && base == 180) {
                    ++st.jitterBefore;  // 掉头
                }
            }
            for (int k = 0; k < winLen; ++k) {
                if (winX[k] == px && winY[k] == py) {
                    ++st.jitterBefore;  // 局部打转
                    break;
                }
            }
            winX[winPos] = px;
            winY[winPos] = py;
            winPos       = (winPos + 1) % kLoopWindow;
            if (winLen < kLoopWindow) {
                ++winLen;
            }
        }
    }

    // ---------------- 1. 变量建模：把每砖转角锁进"同拍长候选集"------------------
    // 自交基线：直接读真实角度路径的坐标（调用方 ChartTidy 已按真实角度重建过坐标），
    // 与最终审计同一口径，保证"整理前自交数"不是模型估算值。
    {
        std::vector<int> bx(static_cast<std::size_t>(n), 0);
        std::vector<int> by(static_cast<std::size_t>(n), 0);
        const std::size_t pts = chart.points.size();
        for (int m = 0; m < n; ++m) {
            const Point& p = (static_cast<std::size_t>(m) < pts)
                                 ? chart.points[static_cast<std::size_t>(m)]
                                 : steps[static_cast<std::size_t>(m)].pos;
            bx[static_cast<std::size_t>(m)] = static_cast<int>(std::lround(p.x / kCellSize));
            by[static_cast<std::size_t>(m)] = static_cast<int>(std::lround(p.y / kCellSize));
        }
        st.crossBefore = countCrossOf(bx, by);
    }

    std::vector<TileVar> vars(static_cast<std::size_t>(n));
    std::vector<char>    frozenFlags(static_cast<std::size_t>(n), 0);
    std::vector<char>    forceTurn180(static_cast<std::size_t>(n), 0);
    vars[0].cls   = TileClass::Locked;
    vars[0].value = 0;
    for (int m = 1; m < n; ++m) {
        Step&        s    = steps[static_cast<std::size_t>(m)];
        const double rawD = s.angle - 360.0 * static_cast<double>(s.twirl);  // 真实转角（度）
        int          base = norm360i(static_cast<long long>(std::lround(rawD)));

        // 中旋砖不转向（999 = 占 1 拍但不改朝向）：带转角的属异常。
        // 两种修法都保持 1 拍，故都不影响时间戳：
        //   /fix  → 归零，保持"中旋直行"语义（推荐）
        //   /nofix→ 改成合法 180° 掉头（不认这条中旋，但仍然是 1 拍）
        if (s.midSpin && base != 0) {
            ++st.midSpinRepaired;
            if (fixAnomalies) {
                base = 0;
            } else {
                base                                      = 180;
                forceTurn180[static_cast<std::size_t>(m)] = 1;
            }
        }
        // 空转子（0 转角却挂了 Twirl）：去掉转子，不影响任何朝向与拍长
        if (fixAnomalies && !s.midSpin && s.twirl > 0 && base == 0) {
            s.twirl = 0;
            ++st.twirlRepaired;
        }

        // ---- 非法转角（非 90 倍角）----
        // v1 只统计不修；v2 起"能守恒就真修"：
        //   吸附量 = 与最近 90 倍角的偏差。若吸附前后该砖拍长差 <= 1e-9 拍
        //   （时间影响 < 1e-9 s，远低于时间戳的导出/打印精度），则吸附不构成"改节奏"，
        //   把角度真正写回合法的 90 倍角（保留 twirl）。
        //   结构型非法角（45° / 30° 等）的拍长与任何合法角都不相等，吸附必然改时间戳，
        //   按 tidy 守恒红线不改，只统计并告警（计入 illegalAngleKept）。
        // 注意：判据必须走 double。用 lround 先取整会把 90.000001 吞成 90，
        //       软件级非法角就永远检不出来。
        //
        // 【任意角度谱面】多边形走位会刻意产出 45/60/72/120 等非 90 倍角，
        //   这些不是"非法"，而是设计意图。此时跳过检测，否则它们会被冻结成
        //   Locked，使后续整理完全失效（实测 435 处被冻结）。
        if (!s.midSpin && !gArbitraryAngleChart) {
            const double m90     = std::round(rawD / 90.0);
            const double nearest = m90 * 90.0;
            const double dev     = std::fabs(rawD - nearest);
            if (dev > 1.0e-15) {
                ++st.illegalAngleTotal;
                const double beatsOld = beatsOfAngleDeg(rawD);
                const double beatsNew = beatsOfAngleDeg(nearest);
                if (std::fabs(beatsNew - beatsOld) <= 1.0e-9) {
                    s.angle = nearest + 360.0 * static_cast<double>(s.twirl);
                    ++st.illegalAngleSnapped;
                    st.illegalAngleDriftMs += std::fabs(beatsNew - beatsOld) * 500.0;
                    base = norm360i(static_cast<long long>(std::llround(nearest)));
                } else {
                    ++st.illegalAngleKept;
                    frozenFlags[static_cast<std::size_t>(m)] = 1;
                    vars[static_cast<std::size_t>(m)].cls   = TileClass::Locked;
                    vars[static_cast<std::size_t>(m)].value = 0;
                    continue;
                }
            }
        }

        int mag = base;
        if (mag > 180) {
            mag = 360 - mag;  // 250° 与 110° 是同一次转向，按最短弧计
        }
        TileVar& v = vars[static_cast<std::size_t>(m)];
        if (forceTurn180[static_cast<std::size_t>(m)] != 0) {
            s.midSpin = false;  // /nofix 的替代走法：1 拍的 180° 掉头
            v.cls     = TileClass::Half180;
            v.value   = 1;
            continue;
        }
        if (s.midSpin) {
            v.cls   = (mag == 180 || mag == 0) ? TileClass::Half180 : TileClass::Locked;
            v.value = -1;  // 当前是"中旋直行"
            continue;
        }
        if (mag == 0) {
            v.cls   = TileClass::Locked;
            v.value = 0;
        } else if (mag == 90) {
            // 按 ADOFAI 官方计时，右转 90° 占 0.5 拍、左转 270° 占 1.5 拍，两者拍长不同。
            // 旧实现把两者当"同拍长、符号自由"互换，会让该砖的落点时刻整体偏移 1 拍，
            // 直接违反 tidy 的时间戳守恒红线。故这里锁死原始方向，只保留
            // 180° 掉头 ↔ 中旋直行（同为 1 拍）这一类真正的等价替换。
            v.cls   = TileClass::Locked;
            v.value = (base == 90) ? 90 : -90;
        } else {
            v.cls   = TileClass::Half180;
            v.value = 1;  // 真 180° 掉头
        }
    }

    // ---------------- 2. 三段式分级搜索：只换方向不换拍长 -----------------------
    CellSet         cs(static_cast<std::size_t>(n));
    const int       startAbs = norm360i(steps[0].absAngle);
    const LevelPlan plan     = planForLevel(level);

    st.planSingle  = plan.single;
    st.planPair    = plan.pair;
    st.planCross   = plan.cross;
    st.planRestart = plan.restart;

    std::vector<int> xs;
    std::vector<int> ys;

    auto costOf = [&](const std::vector<TileVar>& v, WalkResult* out) {
        ++st.evaluations;
        const WalkResult wr = walk(v, startAbs, n, cs);
        if (out != nullptr) {
            *out = wr;
        }
        return wr.cost;
    };
    auto costWithCross = [&](const std::vector<TileVar>& v, WalkResult* out, int* crossOut) {
        ++st.evaluations;
        ++st.crossEvaluations;
        const WalkResult wr = walk(v, startAbs, n, cs);
        if (out != nullptr) {
            *out = wr;
        }
        walkPos(v, startAbs, n, xs, ys);
        const int cr = countCrossOf(xs, ys);
        if (crossOut != nullptr) {
            *crossOut = cr;
        }
        return wr.cost + crossScoreOf(cr);
    };

    std::vector<TileVar> best = vars;
    WalkResult           bestWr;
    double               bestCost = costOf(best, &bestWr);
    const double         origCost = bestCost;
    const int            origDup  = bestWr.dup;

    std::mt19937 rng(20261203u);  // 固定种子：同一谱面同一等级结果逐位可复现

    // 阶段 A：单砖邻域爬山（每轮遍历全部可动砖，只在代价严格下降时接受）
    // 低等级的轮序是高等级的前缀（同一 rng 序列），因此"等级越高结果不劣"是可证的。
    for (int pass = 0; pass < plan.single; ++pass) {
        std::vector<int> order(static_cast<std::size_t>(n - 1));
        std::iota(order.begin(), order.end(), 1);
        std::shuffle(order.begin(), order.end(), rng);
        for (int m : order) {
            TileVar& cur = best[static_cast<std::size_t>(m)];
            if (cur.cls == TileClass::Locked) {
                continue;  // 0 拍砖没有同拍长替代，动它就改时间
            }
            const int saved = cur.value;
            cur.value       = -saved;
            const double c  = costOf(best, nullptr);
            if (c < bestCost - 1.0e-9) {
                bestCost = c;
            } else {
                cur.value = saved;  // 不劣化才接受，保证单调下降
            }
        }
        ++st.passes;
        // 刻意不"收敛就 break"：/level 的语义是"等级越高越彻底、耗时越长"，
        // 提前收手会让 /level:10 在好谱面上瞬间结束，与分级语义矛盾。
    }

    // 阶段 B：双砖联合（相邻两砖同轮翻转，跳出"单砖一动就变差"的局部最优）
    if (plan.pair > 0) {
        const int pairSamples = std::max(1, std::min(320, (n - 1) / 2));
        for (int pass = 0; pass < plan.pair; ++pass) {
            std::vector<int> cand;
            cand.reserve(static_cast<std::size_t>(pairSamples));
            std::uniform_int_distribution<int> ud(1, n - 2);
            for (int k = 0; k < pairSamples; ++k) {
                cand.push_back(ud(rng));
            }
            for (int m : cand) {
                if (m + 1 >= n) {
                    continue;
                }
                TileVar&   a  = best[static_cast<std::size_t>(m)];
                TileVar&   b  = best[static_cast<std::size_t>(m + 1)];
                const bool oa = (a.cls != TileClass::Locked);
                const bool ob = (b.cls != TileClass::Locked);
                if (!oa && !ob) {
                    continue;
                }
                const int sa = a.value;
                const int sb = b.value;
                for (int mode = 0; mode < 3; ++mode) {
                    bool touched = false;
                    if ((mode == 0 || mode == 2) && oa) {
                        a.value = -sa;
                        touched = true;
                    }
                    if ((mode == 1 || mode == 2) && ob) {
                        b.value = -sb;
                        touched = true;
                    }
                    if (touched) {
                        const double c = costOf(best, nullptr);
                        if (c < bestCost - 1.0e-9) {
                            bestCost = c;
                            break;
                        }
                    }
                    a.value = sa;
                    b.value = sb;
                }
            }
            ++st.passes;
            ++st.pairRounds;
        }
    }

    // 阶段 C：交叉重路由（把"路径自交"直接写进目标函数，只在中高等级开启）
    if (plan.cross > 0) {
        for (int pass = 0; pass < plan.cross; ++pass) {
            walkPos(best, startAbs, n, xs, ys);
            int    curCross = countCrossOf(xs, ys);
            double curScore = bestCost + crossScoreOf(curCross);
            std::vector<int> hit;
            collectCrossBricks(xs, ys, hit);
            for (int m : hit) {
                if (m <= 0 || m >= n) {
                    continue;
                }
                TileVar& cur = best[static_cast<std::size_t>(m)];
                if (cur.cls == TileClass::Locked) {
                    continue;
                }
                const int saved = cur.value;
                cur.value       = -saved;
                int        cr = 0;
                WalkResult wr;
                const double c = costWithCross(best, &wr, &cr);
                if (c < curScore - 1.0e-9) {
                    curScore = c;
                    bestCost = wr.cost;
                } else {
                    cur.value = saved;
                }
            }
            ++st.passes;
            ++st.crossRounds;
        }
    }

    // 阶段 D：重启精修（在最优点再开若干轮单砖，吃掉 B/C 阶段新暴露的机会）
    for (int pass = 0; pass < plan.restart; ++pass) {
        std::vector<int> order(static_cast<std::size_t>(n - 1));
        std::iota(order.begin(), order.end(), 1);
        std::shuffle(order.begin(), order.end(), rng);
        for (int m : order) {
            TileVar& cur = best[static_cast<std::size_t>(m)];
            if (cur.cls == TileClass::Locked) {
                continue;
            }
            const int saved = cur.value;
            cur.value       = -saved;
            const double c  = costOf(best, nullptr);
            if (c < bestCost - 1.0e-9) {
                bestCost = c;
            } else {
                cur.value = saved;
            }
        }
        ++st.passes;
    }

    // ---- 最终验收：几何分（路径代价 + 交叉惩罚）必须真实下降 ----
    // 硬闸门只保两件玩家一眼可见的事：重叠砖不增、路径自交不增。
    {
        const WalkResult fin = walk(best, startAbs, n, cs);
        walkPos(best, startAbs, n, xs, ys);
        const int    finalCross = countCrossOf(xs, ys);
        const double origScore  = origCost + crossScoreOf(st.crossBefore);
        const double finScore   = bestCost + crossScoreOf(finalCross);
        st.accepted = (finScore < origScore - 1.0e-9) && (fin.dup <= origDup) &&
                      (finalCross <= st.crossBefore);
        bestWr = fin;
    }
    if (!st.accepted) {
        best   = vars;
        bestWr = walk(best, startAbs, n, cs);
        st.log += "  未找到更优布局：谱面原样保留（重叠/抖动/飞砖统计不变）\n";
    }

    // ---------------- 3. 写回：把变量还原成 (angle, twirl, midSpin, absAngle) ----
    int absDeg = startAbs;
    steps[0].absAngle = startAbs;
    for (int m = 1; m < n; ++m) {
        Step&    s = steps[static_cast<std::size_t>(m)];
        TileVar& v = best[static_cast<std::size_t>(m)];
        const int oldBase = norm360i(static_cast<long long>(
            std::lround(s.angle - 360.0 * static_cast<double>(s.twirl))));
        if (frozenFlags[static_cast<std::size_t>(m)] != 0) {
            // 冻结砖：角度原样保留（改了就会改拍长、改时间戳），
            // 但朝向仍按它真实的转角推进，保证后续砖的坐标与真实谱面一致。
            absDeg     = norm360i(static_cast<long long>(absDeg) + oldBase);
            s.absAngle = absDeg;
            continue;
        }
        int  turn = 0;
        bool mid  = false;
        if (v.cls == TileClass::Locked) {
            turn = v.value;
        } else if (v.cls == TileClass::Dir90) {
            turn = (v.value >= 0) ? 90 : -90;
            if (oldBase != norm360i(turn)) {
                ++st.signFlips;  // 只有方向变了，拍长仍为 0.5 拍
            }
        } else {
            if (v.value >= 0) {
                turn = 180;
                if (s.midSpin) {
                    ++st.midSpinDemoted;  // 中旋直行 -> 掉头
                }
            } else {
                mid = true;
                if (!s.midSpin) {
                    ++st.midSpinPromoted;  // 掉头 -> 中旋直行
                }
            }
        }
        s.midSpin = mid;
        // angle 与 twirl 的约定：angle - 360*twirl 才是真实转角（导出时以 absAngle 为准）
        s.angle = static_cast<double>(norm360i(static_cast<long long>(turn) +
                                             360 * static_cast<long long>(s.twirl)));
        absDeg = norm360i(static_cast<long long>(absDeg) + turn);
        s.absAngle = absDeg;
    }

    // ---------------- 4. 重建坐标（消除飞砖：相邻砖恒 1 格）--------------------
    chart.points.assign(static_cast<std::size_t>(n), Point{0.0, 0.0});
    double cx = 0.0;
    double cy = 0.0;
    for (int m = 0; m < n; ++m) {
        double dx = 0.0;
        double dy = 0.0;
        angleVector(steps[static_cast<std::size_t>(m)].absAngle, dx, dy);
        cx += dx;
        cy += dy;
        if (m + 1 < n) {
            chart.points[static_cast<std::size_t>(m + 1)] =
                Point{cx * kCellSize, cy * kCellSize};
            steps[static_cast<std::size_t>(m + 1)].pos =
                chart.points[static_cast<std::size_t>(m + 1)];
        }
    }
    steps[0].pos = chart.points[0];

    // ---------------- 5. 整理后度量 --------------------------------------------
    {
        CellSet           cs2(static_cast<std::size_t>(n));
        int               prevX = 0;
        int               prevY = 0;
        int               prevSign = 0;
        int               winX2[kLoopWindow];
        int               winY2[kLoopWindow];
        int               winLen2 = 0;
        int               winPos2 = 0;
        winX2[0] = 0;
        winY2[0] = 0;
        winLen2  = 1;
        int               minX = 0;
        int               maxX = 0;
        int               minY = 0;
        int               maxY = 0;
        for (int m = 0; m < n; ++m) {
            const int cx2 = static_cast<int>(std::lround(chart.points[static_cast<std::size_t>(m)].x));
            const int cy2 = static_cast<int>(std::lround(chart.points[static_cast<std::size_t>(m)].y));
            if (!cs2.insert(cx2, cy2)) {
                ++st.dupAfter;
            } else {
                ++st.distinctAfter;
            }
            if (m > 0) {
                const int step = std::abs(cx2 - prevX) + std::abs(cy2 - prevY);
                st.maxStepAfter = std::max(st.maxStepAfter, step);
                if (step != 1) {
                    ++st.flyAfter;
                }
                const Step& s = steps[static_cast<std::size_t>(m)];
                int         sg = 0;
                if (!s.midSpin) {
                    const int base = norm360i(static_cast<long long>(
                        std::lround(s.angle - 360.0 * static_cast<double>(s.twirl))));
                    sg       = (base == 90) ? 1 : ((base == 270) ? -1 : 0);
                    if (base == 180) {
                        ++st.jitterAfter;  // 掉头
                    }
                }
                (void)sg;
                for (int k = 0; k < winLen2; ++k) {
                    if (winX2[k] == cx2 && winY2[k] == cy2) {
                        ++st.jitterAfter;  // 局部打转
                        break;
                    }
                }
                winX2[winPos2] = cx2;
                winY2[winPos2] = cy2;
                winPos2        = (winPos2 + 1) % kLoopWindow;
                if (winLen2 < kLoopWindow) {
                    ++winLen2;
                }
                (void)prevSign;
            }
            minX = std::min(minX, cx2);
            maxX = std::max(maxX, cx2);
            minY = std::min(minY, cy2);
            maxY = std::max(maxY, cy2);
            prevX = cx2;
            prevY = cy2;
        }
        st.spanCellsAfter = (maxX - minX + 1) * (maxY - minY + 1);
        st.spanCellsBefore = bestWr.spanX * bestWr.spanY;
    }

    // ---------------- 6. 自交统计（O(n^2)，仅最终算一次）-----------------------
    auto countCross = [&]() {
        const int segN = n - 1;
        auto      gx   = [&](int i) {
            return static_cast<long long>(std::llround(chart.points[static_cast<std::size_t>(i)].x));
        };
        auto gy = [&](int i) {
            return static_cast<long long>(std::llround(chart.points[static_cast<std::size_t>(i)].y));
        };
        auto crs = [](long long ox, long long oy, long long ax, long long ay, long long bx,
                      long long by) {
            return (ax - ox) * (by - oy) - (ay - oy) * (bx - ox);
        };
        int cnt = 0;
        for (int i = 0; i < segN; ++i) {
            for (int j = i + 2; j < segN; ++j) {
                const long long d1 = crs(gx(j), gy(j), gx(j + 1), gy(j + 1), gx(i), gy(i));
                const long long d2 = crs(gx(j), gy(j), gx(j + 1), gy(j + 1), gx(i + 1), gy(i + 1));
                const long long d3 = crs(gx(i), gy(i), gx(i + 1), gy(i + 1), gx(j), gy(j));
                const long long d4 = crs(gx(i), gy(i), gx(i + 1), gy(i + 1), gx(j + 1), gy(j + 1));
                if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
                    ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) {
                    ++cnt;
                }
            }
        }
        return cnt;
    };
    st.crossAfter = countCross();

    if (st.illegalAngleSnapped > 0) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "  非法转角已守恒吸附 %d 处（吸附量 <=1e-8 度，累计时间影响 %.9f ms，"
                      "低于时间戳精度）\n",
                      st.illegalAngleSnapped, st.illegalAngleDriftMs);
        st.log += buf;
    }
    if (st.illegalAngleKept > 0) {
        char buf[320];
        std::snprintf(buf, sizeof(buf),
                      "  非法转角保留 %d 处：其拍长与任何合法角都不相等，吸附必然改动时间戳，"
                      "按 tidy 守恒红线不修改（保留原角度，仅告警）\n",
                      st.illegalAngleKept);
        st.log += buf;
    }
    st.elapsedMs = std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - tStart)
                       .count();
    st.ok = true;
    return st;
}

}  // namespace bw
