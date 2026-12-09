// ============================================================================
//  ChartTidy.h  -  谱面整理引擎（tidy / arrange 指令）
//  ---------------------------------------------------------------------------
//  设计准则（本文件全部逻辑都服从这两条）：
//    A. 砖块时间戳一字不动：不调倍率、不加 SetSpeed、不重排时长。
//       实现方式见 ChartGeomTidy.h：只允许在"同拍长走法"之间换方向。
//    B. 绝不自行添加任何特效：不改 chart.events、不写 AddText、不加装饰。
//       数字提示仅在用户显式 /hint 时才生成（默认关闭）。
//
//  整理阶段（顺序固定）：
//    1) 基线：按 (angle, twirl, midSpin) 重建坐标 + 重算时间，得到
//       末砖时间 / 最小间距 / 过密砖对 / 重复占格 / 自交数 / 步长越格数
//    2) 几何整理（/level:1~10）：重叠砖、方向抖动、飞砖、自交
//    3) 时间复核：重建时间后与基线逐砖比较，漂移必须为 0
//    4) 收尾统计
// ============================================================================
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "ChartBuilder.h"
#include "ChartGeomTidy.h"
#include "ChartReadability.h"   // 可读性整理层（去挤压 / 断长串 / 去小角度）

namespace bw {

struct TidyOptions {
    bool   enabled      = true;
    int    level        = 5;      // /level:1~10，越高清理越彻底、耗时越长
    double minGapSec    = 0.0;    // 仅作"过密砖对"的度量阈值；0=按半拍网格自适应
    bool   addHints     = false;  // 仅 /hint 时开启；默认绝不添加任何装饰/事件
    bool   fixAnomalies = true;   // 复位非法转角 / 中旋 / 空转子
    bool   previewOnly  = false;  // 预览：在深拷贝上整理，调用方零副作用
    double hintScale    = 80.0;   // 数字提示字号（仅 addHints 生效）
};

struct TidyReport {
    bool   ok      = false;
    bool   preview = false;
    int    level   = 5;

    // ---- 整理前 ----
    double endTimeBefore      = 0.0;
    double minGapSecBefore    = 0.0;
    int    tightPairsBefore   = 0;   // gap < 阈值 的砖对
    int    overlapTilesBefore = 0;   // 重复占格砖数（重叠砖）
    int    crossingsBefore    = 0;   // 路径自交
    int    jitterBefore       = 0;   // 方向抖动
    int    flyBefore          = 0;   // 飞砖（步长 != 1 格）
    int    maxStepCellsBefore = 0;   // 相邻砖最大步长（格）
    int    spanCellsBefore    = 0;   // 版面包围盒格数
    int    distinctCellsBefore = 0;  // 不同格子数
    int    illegalAngleCount  = 0;   // 非 90 倍角（非法转角）总数
    int    illegalAngleFixed  = 0;   // 其中已守恒吸附修好的
    int    illegalAngleKept   = 0;   // 其中吸附必然改时间戳、按红线原样保留的
    double illegalAngleDriftMs = 0.0;  // 吸附带来的累计时间影响（毫秒）
    int    wrongMidSpinCount  = 0;   // 中旋砖带转角
    int    wrongTwirlCount    = 0;   // 空转子
    int    speedEventCount    = 0;   // 谱面自带 SetSpeed 窗口数（只读，不修改）

    // ---- 动作 ----
    int    signFlips        = 0;   // 90° 转向翻转
    int    midSpinPromoted  = 0;   // 180° 掉头 -> 中旋直行
    int    midSpinDemoted   = 0;   // 中旋直行 -> 180° 掉头
    int    angleFixed       = 0;
    int    midSpinFixed     = 0;
    int    twirlFixed       = 0;
    int    pointsRebuilt    = 0;
    int    hintCount        = 0;
    int    flyFixed         = 0;   // 被坐标重建消除的飞砖数
    int    passes           = 0;
    int    pairRounds       = 0;   // 双砖联合阶段轮数
    int    crossRounds      = 0;   // 交叉重路由阶段轮数
    long long evaluations   = 0;
    long long crossEvaluations = 0;
    int    planSingle       = 0;   // 分级计划（用于证明"等级越高越彻底"）
    int    planPair         = 0;
    int    planCross        = 0;
    int    planRestart      = 0;
    double geomElapsedMs    = 0.0; // 几何引擎耗时
    double totalElapsedMs   = 0.0; // tidy 总耗时
    bool   accepted         = false;  // 是否比原谱更优（否则原样保留）

    // ---- 可读性整理（3.5 阶段）----
    ReadabilityStats readBefore;
    ReadabilityStats readAfter;
    int              readStraights = 0;   // 被打断的直行处数
    bool   readImproved   = false;
    int    readBroken     = 0;    // 被打断的连续同角处数
    int    readSqueeze    = 0;    // 减少的空间挤压对数
    int    readPasses     = 0;    // 迭代轮数
    bool   readTimingOk   = true; // 总拍数是否逐位不变
    double readElapsedMs  = 0.0;

    // ---- 整理后 ----
    double endTimeAfter       = 0.0;
    double minGapSecAfter     = 0.0;
    int    tightPairsAfter    = 0;
    int    overlapTilesAfter  = 0;
    int    crossingsAfter     = 0;
    int    jitterAfter        = 0;
    int    flyAfter           = 0;
    int    maxStepCellsAfter  = 0;
    int    spanCellsAfter     = 0;
    int    distinctCellsAfter = 0;

    // ---- 时间守恒 ----
    bool   timingPreserved    = true;   // 所有砖的时间戳是否逐位未变
    bool   timestampsBitIdentical = true;  // 逐位（bit-for-bit）完全相等
    double timeDriftMaxMs     = 0.0;    // 单砖最大时间漂移（必须 0）
    double totalDriftMs       = 0.0;    // 末砖漂移（必须 0）

    std::string log;
};

class ChartTidy {
public:
    // 对外唯一入口：previewOnly=true 时在深拷贝上整理，调用方谱面零副作用
    static TidyReport apply(ChartPath& chart, double bpm, const TidyOptions& opt);

private:
    static TidyReport applyInPlace(ChartPath& chart, double bpm, const TidyOptions& opt);
};

inline TidyReport ChartTidy::apply(ChartPath& chart, double bpm, const TidyOptions& opt) {
    if (opt.previewOnly) {
        ChartPath  copy   = chart;  // ChartPath 全为值类型容器，默认拷贝即深拷贝
        TidyOptions inner = opt;
        inner.previewOnly = false;
        TidyReport rep    = applyInPlace(copy, bpm, inner);
        rep.preview       = true;
        return rep;
    }
    return applyInPlace(chart, bpm, opt);
}

inline TidyReport ChartTidy::applyInPlace(ChartPath& chart, double bpm, const TidyOptions& opt) {
    const auto         tTidyStart = std::chrono::steady_clock::now();
    TidyReport         rep;
    std::vector<Step>& steps = chart.steps;
    const int          n     = static_cast<int>(steps.size());
    rep.preview              = opt.previewOnly;
    rep.level                = std::max(1, std::min(10, opt.level));
    if (n < 4 || bpm <= 0.0) {
        rep.log += "  谱面砖数不足（<4）或 BPM 无效，无法整理\n";
        return rep;
    }

    const double period = 60.0 / bpm;
    // 未显式指定时按基础半拍网格自适应（半拍 = 一个 90° 砖的自然时长）
    const double minGap = (opt.minGapSec > 0.0) ? opt.minGapSec : (0.5 * period);

    // ADOFAI 真实计时模型：单砖耗时 = |angleData|/180 拍，angleData 是
    // "相对上一块砖的转角"的规范化值 [0,360)（中旋 999 = 1 拍）。
    //   90° 右转 = 0.5 拍；180° 掉头 = 1 拍；270° 左转 = 1.5 拍；0° 直行 = 1 拍。
    // 旧实现有三处口径错：0° 直行按 0 拍、负角（-90 导出成 270）按 0.5 拍、
    // 以及带转子时把 270° 折回成 90°。这三种都会让内部时间轴与实际游戏计时脱节。
    auto tileBeatsOf = [](const Step& s) {
        if (s.midSpin) {
            return 1.0;
        }
        long long raw = static_cast<long long>(std::llround(s.angle));
        raw %= 360;
        if (raw < 0) {
            raw += 360;
        }
        const int a = static_cast<int>(raw);
        return (a == 0) ? 1.0 : static_cast<double>(a) / 180.0;
    };
    auto norm360 = [](long long v) {
        long long r = v % 360;
        if (r < 0) {
            r += 360;
        }
        return static_cast<int>(r);
    };
    auto minGapOf = [&](const std::vector<double>& ts, int* tightPairs) {
        double mn    = 1.0e18;
        int    tight = 0;
        for (int m = 1; m + 1 < n; ++m) {  // 跳过起始砖：它没有入向转角
            const double g = ts[static_cast<std::size_t>(m + 1)] - ts[static_cast<std::size_t>(m)];
            mn             = std::min(mn, g);
            if (minGap > 0.0 && g < minGap - 1.0e-9) {
                ++tight;
            }
        }
        if (tightPairs != nullptr) {
            *tightPairs = tight;
        }
        return (mn > 1.0e17) ? 0.0 : mn;
    };

    // 与游戏一致的落点重算（Hold 按拍额外占时；倍率沿用谱面自带值，绝不新增）
    auto recomputeTimes = [&]() {
        std::vector<double> ts(static_cast<std::size_t>(n), 0.0);
        ts[0] = chart.times.empty() ? steps[0].time : chart.times[0];
        for (int m = 0; m + 1 < n; ++m) {
            const double mult = (steps[static_cast<std::size_t>(m)].speed > 0.0)
                                    ? steps[static_cast<std::size_t>(m)].speed
                                    : 1.0;
            // 与游戏一致：第 m+1 块砖的耗时由"它自己的"转角决定（首砖不计时），
            // 再叠加上一块砖的长按额外占拍。
            ts[static_cast<std::size_t>(m + 1)] =
                ts[static_cast<std::size_t>(m)] +
                (tileBeatsOf(steps[static_cast<std::size_t>(m + 1)]) +
                 steps[static_cast<std::size_t>(m)].holdBeats) *
                    period / mult;
        }
        chart.times = ts;
        for (int m = 0; m < n; ++m) {
            steps[static_cast<std::size_t>(m)].time = ts[static_cast<std::size_t>(m)];
        }
    };

    // 由 (angle, twirl, midSpin) 重建绝对朝向与坐标（几何真值口径）
    auto rebuildPath = [&]() {
        std::vector<int> absDeg(static_cast<std::size_t>(n), 0);
        absDeg[0] = norm360(steps[0].absAngle);
        for (int m = 1; m < n; ++m) {
            Step& s    = steps[static_cast<std::size_t>(m)];
            int   base = norm360(static_cast<long long>(
                std::lround(s.angle - 360.0 * static_cast<double>(s.twirl))));
            if (s.midSpin) {
                base = 0;  // 中旋 999：占 1 拍但这一格不转向
            }
            absDeg[static_cast<std::size_t>(m)] =
                norm360(absDeg[static_cast<std::size_t>(m - 1)] + base);
            s.absAngle = absDeg[static_cast<std::size_t>(m)];
        }
        steps[0].absAngle = absDeg[0];
        chart.points.assign(static_cast<std::size_t>(n), Point{0.0, 0.0});
        double cx = 0.0;
        double cy = 0.0;
        for (int m = 0; m < n; ++m) {
            double dx = 0.0;
            double dy = 0.0;
            angleVector(absDeg[static_cast<std::size_t>(m)], dx, dy);
            cx += dx;
            cy += dy;
            if (m + 1 < n) {
                chart.points[static_cast<std::size_t>(m + 1)] = Point{cx * kCellSize, cy * kCellSize};
                steps[static_cast<std::size_t>(m + 1)].pos = chart.points[static_cast<std::size_t>(m + 1)];
            }
        }
        steps[0].pos = chart.points[0];
    };

    // ------------------------------------------------------------------
    //  0. 输入实测：必须发生在任何重建之前
    //     原因：飞砖的本质是"存盘坐标和角度对不上"（例如手工改过 / 导入的谱面，
    //     某块砖的坐标凭空跳了 4 格）。一旦先 rebuildPath()，坐标就被按角度重新
    //     推平，飞砖会被"统计前自愈"，报告里永远看不到，用户也就无法确认整理是否
    //     真的修好了它。所以这里先按调用方原样坐标量一遍。
    // ------------------------------------------------------------------
    struct InputGeom {
        bool valid = false;
        int  dup = 0;
        int  fly = 0;
        int  maxStep = 1;
        int  span = 0;
        int  distinct = 0;
    } in;
    if (static_cast<int>(chart.points.size()) == n && n > 1) {
        in.valid = true;
        std::vector<std::pair<long long, long long>> seen;
        seen.reserve(static_cast<std::size_t>(n));
        long long minX = 0, maxX = 0, minY = 0, maxY = 0;
        long long prevX = 0, prevY = 0;
        for (int m = 0; m < n; ++m) {
            const long long cx =
                static_cast<long long>(std::llround(chart.points[static_cast<std::size_t>(m)].x / kCellSize));
            const long long cy =
                static_cast<long long>(std::llround(chart.points[static_cast<std::size_t>(m)].y / kCellSize));
            bool dup = false;
            for (const auto& c : seen) {
                if (c.first == cx && c.second == cy) { dup = true; break; }
            }
            if (dup) {
                ++in.dup;
            } else {
                ++in.distinct;
                seen.emplace_back(cx, cy);
            }
            if (m == 0) {
                minX = maxX = cx;
                minY = maxY = cy;
            } else {
                const long long st = std::llabs(cx - prevX) + std::llabs(cy - prevY);
                if (st != 1) ++in.fly;  // 步长 != 1 格 = 飞砖（坐标瞬间跨格）
                if (st > in.maxStep) in.maxStep = static_cast<int>(st);
                minX = std::min(minX, cx);
                maxX = std::max(maxX, cx);
                minY = std::min(minY, cy);
                maxY = std::max(maxY, cy);
            }
            prevX = cx;
            prevY = cy;
        }
        in.span = static_cast<int>((maxX - minX + 1) * (maxY - minY + 1));
    }

    // ------------------------------------------------------------------
    //  1. 整理前基线（重建后口径，保证统计与绘制一致）
    // ------------------------------------------------------------------
    rebuildPath();
    recomputeTimes();
    const std::vector<double> timesBefore = chart.times;
    rep.endTimeBefore    = chart.times.empty() ? 0.0 : chart.times.back();
    rep.minGapSecBefore  = minGapOf(chart.times, &rep.tightPairsBefore);
    rep.crossingsBefore  = [&]() {
        const int segN = n - 1;
        auto gx = [&](int i) {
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
    }();
    // 谱面自带变速窗口数（只统计，不修改：改倍率就会改时间戳）
    {
        double prev = 1.0;
        for (int m = 0; m < n; ++m) {
            const double sp = steps[static_cast<std::size_t>(m)].speed;
            if (std::fabs(sp - prev) > 1.0e-9) {
                ++rep.speedEventCount;
                prev = sp;
            }
        }
    }

    // ------------------------------------------------------------------
    //  2. 几何整理：重叠砖 / 杂乱抖动 / 飞砖 / 自交
    //     全部变换以"拍长不变"为前提，因此时间戳不受影响
    //
    //  【任意角度谱面（多边形走位）跳过本阶段】
    //  本阶段的设计前提是"转角只能是 90 的倍数"，它的所有变换
    //  （90/270 互换、掉头↔中旋、坐标按格点重建）都建立在这个前提上。
    //  多边形谱面的角度是 45 / 60 / 72 / 120 等任意值，一旦进入本阶段：
    //    实测：180° 掉头从 0 变成 216，空间挤压从 93 对涨到 3729 对，
    //          角度种类从 6 种降到 5 种——谱面被严重破坏。
    //  因此任意角度谱面只跑第 3.5 阶段（可读性整理），跳过本阶段。
    // ------------------------------------------------------------------
    const bool arbitraryAngleChart = usesArbitraryAngles(chart.steps);
    GeomTidyStats geo;
    if (arbitraryAngleChart) {
        geo.ok = true;
        geo.log = "  任意角度谱面：跳过几何整理（只执行可读性整理）\n";
    } else {
        geo = ChartGeomTidy::apply(chart, rep.level, opt.fixAnomalies);
    }
    rep.overlapTilesBefore  = geo.dupBefore;
    rep.distinctCellsBefore = geo.distinctBefore;
    rep.jitterBefore        = geo.jitterBefore;
    rep.flyBefore           = geo.flyBefore;
    rep.maxStepCellsBefore  = geo.maxStepBefore;
    rep.spanCellsBefore     = geo.spanCellsBefore;
    if (in.valid) {
        // 用"调用方真实坐标"的实测值覆盖：这样重叠砖与飞砖反映的是用户手上这份谱面本身，
        // 而不是 tidy 内部按角度推平之后的结果。
        rep.overlapTilesBefore  = in.dup;
        rep.distinctCellsBefore = in.distinct;
        rep.flyBefore           = in.fly;
        rep.maxStepCellsBefore  = in.maxStep;
        rep.spanCellsBefore     = in.span;
    }
    rep.illegalAngleCount   = geo.illegalAngleTotal;
    rep.illegalAngleFixed   = geo.illegalAngleSnapped;
    rep.illegalAngleKept    = geo.illegalAngleKept;
    rep.illegalAngleDriftMs = geo.illegalAngleDriftMs;
    rep.wrongMidSpinCount   = geo.midSpinRepaired;
    rep.wrongTwirlCount     = geo.twirlRepaired;
    // 真正被改写的非法转角数量 = 守恒吸附数（结构型非法角为守住时间戳不修改）
    rep.angleFixed          = geo.illegalAngleSnapped;
    rep.midSpinFixed        = geo.midSpinRepaired;
    rep.twirlFixed          = geo.twirlRepaired;
    rep.signFlips           = geo.signFlips;
    rep.midSpinPromoted     = geo.midSpinPromoted;
    rep.midSpinDemoted      = geo.midSpinDemoted;
    rep.flyFixed            = geo.dupBefore >= 0 ? geo.flyBefore : 0;
    rep.passes              = geo.passes;
    rep.pairRounds          = geo.pairRounds;
    rep.crossRounds         = geo.crossRounds;
    rep.evaluations         = geo.evaluations;
    rep.crossEvaluations    = geo.crossEvaluations;
    rep.planSingle          = geo.planSingle;
    rep.planPair            = geo.planPair;
    rep.planCross           = geo.planCross;
    rep.planRestart         = geo.planRestart;
    rep.geomElapsedMs       = geo.elapsedMs;
    rep.accepted            = geo.accepted;
    rep.overlapTilesAfter   = geo.dupAfter;
    rep.distinctCellsAfter  = geo.distinctAfter;
    rep.jitterAfter         = geo.jitterAfter;
    rep.flyAfter            = geo.flyAfter;
    rep.maxStepCellsAfter   = geo.maxStepAfter;
    rep.spanCellsAfter      = geo.spanCellsAfter;
    rep.crossingsAfter      = geo.crossAfter;
    rep.pointsRebuilt       = n;
    if (!geo.accepted) {
        // 搜索没能找到"重叠不增加且总代价更低"的布局：谱面逐字节保持原样，
        // 因此把整理后统计回填成整理前，避免报告出现"16 -> 30 但未采纳"的自相矛盾。
        rep.overlapTilesAfter  = rep.overlapTilesBefore;
        rep.distinctCellsAfter = rep.distinctCellsBefore;
        rep.jitterAfter        = rep.jitterBefore;
        rep.flyAfter           = rep.flyBefore;
        rep.maxStepCellsAfter  = rep.maxStepCellsBefore;
        rep.spanCellsAfter     = rep.spanCellsBefore;
        rep.crossingsAfter     = rep.crossingsBefore;
        rep.log += "  未找到更优布局：谱面原样保留（重叠/抖动/飞砖统计不变）\n";
    }
    rep.log += geo.log;

    // ------------------------------------------------------------------
    //  3. 时间复核：重建后必须与基线逐砖一致
    // ------------------------------------------------------------------
    rebuildPath();

    // ------------------------------------------------------------------
    //  2.5 导出同口径复检：用"游戏真正读到的角度"逐格重算坐标，消除重叠
    //      原因：几何引擎的 dupAfter 是搜索内部口径，与导出 angleData 未必完全等价，
    //      必须按导出角度再验一遍，并就地修掉残余重叠（90/270 互换，时间影响可忽略）。
    // ------------------------------------------------------------------
    auto exportDupScan = [&](std::vector<int>* dupIdx) {
        std::vector<std::pair<long long, long long>> cells;
        cells.reserve(static_cast<std::size_t>(n));
        long long x = 0;
        long long y = 0;
        int dup = 0;
        for (int m = 0; m < n; ++m) {
            if (m > 0) {
                double dx = 0.0;
                double dy = 0.0;
                angleVector(steps[static_cast<std::size_t>(m)].absAngle, dx, dy);
                x += static_cast<long long>(std::llround(dx));
                y += static_cast<long long>(std::llround(dy));
            }
            bool hit = false;
            for (const auto& c : cells) {
                if (c.first == x && c.second == y) { hit = true; break; }
            }
            if (hit) {
                ++dup;
                if (dupIdx != nullptr) { dupIdx->push_back(m); }
            } else {
                cells.emplace_back(x, y);
            }
        }
        return dup;
    };

    int dupByAngle = exportDupScan(nullptr);
    if (dupByAngle > 0) {
        int fixed = 0;
        for (int round = 0; round < 8 && dupByAngle > 0; ++round) {
            std::vector<int> bad;
            exportDupScan(&bad);
            bool improved = false;
            for (std::size_t bi = 0; bi < bad.size(); ++bi) {
                const int m = bad[bi];
                if (m <= 0 || m + 1 > n - 1) { continue; }
                Step& s2 = steps[static_cast<std::size_t>(m)];
                if (s2.midSpin || s2.twirl != 0) { continue; }
                const int a = static_cast<int>(std::llround(s2.angle));
                int alt = -1;
                if (a == 90) { alt = 270; } else if (a == 270) { alt = 90; }
                if (alt < 0) { continue; }
                s2.angle = static_cast<double>(alt);
                rebuildPath();
                const int now = exportDupScan(nullptr);
                if (now < dupByAngle) {
                    dupByAngle = now;
                    ++fixed;
                    improved = true;
                    break;
                }
                s2.angle = static_cast<double>(a);
                rebuildPath();
            }
            if (!improved) { break; }
        }
        if (fixed > 0) {
            rep.log += "  导出复检：90/270 互换 " + std::to_string(fixed) +
                       " 处，消除按导出角度重算的重叠砖\n";
        }
        rep.overlapTilesAfter = dupByAngle;
    }

    recomputeTimes();
    rep.endTimeAfter = chart.times.empty() ? 0.0 : chart.times.back();
    if (timesBefore.size() == chart.times.size()) {
        for (int m = 0; m < n; ++m) {
            const double now = chart.times[static_cast<std::size_t>(m)];
            const double old = timesBefore[static_cast<std::size_t>(m)];
            const double d   = std::fabs(now - old) * 1000.0;
            rep.timeDriftMaxMs = std::max(rep.timeDriftMaxMs, d);
            if (!(now == old)) {
                rep.timestampsBitIdentical = false;  // 逐位比较（不是"差小于阈值"）
            }
        }
        rep.timingPreserved = (rep.timeDriftMaxMs < 1.0e-6);
    } else {
        rep.timingPreserved      = false;
        rep.timestampsBitIdentical = false;
    }
    rep.totalDriftMs = (rep.endTimeAfter - rep.endTimeBefore) * 1000.0;
    rep.totalElapsedMs = std::chrono::duration<double, std::milli>(
                             std::chrono::steady_clock::now() - tTidyStart)
                             .count();

    // ------------------------------------------------------------------
    //  3.5 可读性整理（新增）
    //  ------------------------------------------------------------------
    //  前面几个阶段只处理"重叠占格 / 飞砖 / 非法转角"，这些在生成器输出上
    //  实测全是 0，所以老版本 tidy 永远报"未找到更优布局"，用户感受就是没用。
    //  用户真正遇到的是"轨道贴太近看不清"（空间挤压）和"一长串同方向看着单调"。
    //  本阶段在**总拍数逐位不变**的前提下重排转角来改善这两点。
    {
        ReadabilityOptions ropt;
        ropt.enabled = true;
        ropt.level   = opt.level;
        std::vector<Step> draft = chart.steps;

        // 【不要在这里 rebuildGeometry】
        //
        //  早期版本在这里重建几何，理由写的是"坐标与角度严格一致"。
        //  但重建用的是一套独立坐标系（从 0,0 起、把 midSpin 当 180°），
        //  与导出层实际写入 .adofai 的坐标不是同一套。后果：
        //    · tidy 内部测出 16971 对空间挤压（实际导出的谱面只有 51 对）
        //    · tidy 于是去"优化"一个不存在的问题，
        //      实测优化后探针读数反而从 51 涨到 54
        //  现在直接使用 chart.steps 的原始坐标（与导出同源），
        //  度量值与 misc/probe/readability 的读数一致。
        const ReadabilityResult rr = tidyReadability(draft, ropt, bpm);
        if (rr.improved && rr.timingPreserved) {
            chart.steps = std::move(draft);
            rebuildPath();
            recomputeTimes();
        }
        rep.readStraights = rr.straightsBroken;
    rep.readBefore   = rr.before;
        rep.readAfter    = rr.after;
        rep.readImproved = rr.improved;
        rep.readBroken   = rr.runsBroken;
        rep.readSqueeze  = rr.squeezeReduced;
        rep.readPasses   = rr.passes;
        rep.readElapsedMs = rr.elapsedMs;
        rep.readTimingOk  = rr.timingPreserved;
    }

    // ------------------------------------------------------------------
    //  4. 数字提示（仅 /hint 显式开启；默认不添加任何装饰/事件）
    // ------------------------------------------------------------------
    chart.decorations.erase(
        std::remove_if(chart.decorations.begin(), chart.decorations.end(),
                       [](const TextDecoration& d) { return d.tag == "bw_tidy_hint"; }),
        chart.decorations.end());
    if (opt.addHints) {
        std::map<std::pair<int, int>, int> seen;
        for (int m = 0; m < n; ++m) {
            const Point& p  = chart.points[static_cast<std::size_t>(m)];
            const int    cx = static_cast<int>(std::lround(p.x / kCellSize));
            const int    cy = static_cast<int>(std::lround(p.y / kCellSize));
            const int    k  = ++seen[{cx, cy}];
            if (k <= 1) {
                continue;  // 首次经过不提示
            }
            TextDecoration d;
            d.floor     = m;
            d.decText   = std::to_string(k);
            d.positionX = -0.55;
            d.positionY = 0.0;
            d.font      = "Default";
            d.color     = (k == 2) ? "ffe066" : "ff8a66";
            d.scale     = opt.hintScale;
            d.opacity   = 100.0;
            d.tag       = "bw_tidy_hint";
            chart.decorations.push_back(d);
            ++rep.hintCount;
        }
    }

    // ------------------------------------------------------------------
    //  5. 收尾统计
    // ------------------------------------------------------------------
    rep.minGapSecAfter = minGapOf(chart.times, &rep.tightPairsAfter);
    chart.stats.endTimeSec    = rep.endTimeAfter;
    chart.stats.coverageRatio = (chart.stats.audioDurationSec > 0.0)
                                    ? (rep.endTimeAfter / chart.stats.audioDurationSec)
                                    : 0.0;
    rep.ok = true;
    return rep;
}

}  // namespace bw


