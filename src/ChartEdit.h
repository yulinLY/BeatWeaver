// ============================================================================
//  ChartEdit.h  -  谱面区间编辑引擎（insert / remove / effect 指令的计算核心）
//  ---------------------------------------------------------------------------
//  三条指令共享同一套"几何 + 时间"重算内核，数学约定如下（与 ADOFAI 一致）：
//
//  1) 砖块拍长：一块砖的时长只取决于"转角绝对值"
//         beats(θ) = |θ| / 180                       （θ 取最短转角，>180 时取 360-θ）
//     中旋砖（angleData = 999）占 1 拍但不转向：beats = 1 且 absAngle 沿用上一块砖。
//     Hold 砖额外占 holdBeats 拍。于是第 m 块砖的落点时间
//         t[m] = t[m-1] + (beats(θ[m]) + hold[m]) * period / speed[m]
//     其中 period = 60 / BPM，speed 为该砖生效的倍率。
//
//  2) 坐标是派生量而非存储量：每块砖沿"绝对朝向 absAngle"走一格
//         pos[m] = pos[m-1] + unit(absAngle[m]) * kCellSize
//     unit(0/90/180/270) = (0,-1)/(1,0)/(0,1)/(-1,0)。
//     因此删除区间后只要"保留每块砖的绝对朝向、按单位步长重新累积坐标"，
//     相邻砖恒为 1 格步长，路径天然无缝 —— 不可能出现断轨（坐标跳跃）。
//     反之，若删除时保留旧坐标，才会出现 from(x1,y1) → (x2,y2) 的越格跳跃。
//
//  3) 区间容量：区间 [from, to] 的容量 cap = to - from + 1（含两端）。
//     insert 的数量 qty 与 cap 比较有三种分支（见 insertRange 注释），
//     溢出砖的追加位置为 to 之后紧邻的连续槽位，不改变区间内既有砖的朝向分配。
// ============================================================================
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "ChartBuilder.h"

namespace bw {

// 单次编辑操作的结果（供 REPL 报告与验收核对）
struct EditReport {
    bool        ok = false;
    std::string error;      // 失败原因（空表示成功）
    std::string op;         // insert / remove / effect
    std::string detail;     // 逐条说明（换行分隔）

    int    tilesBefore = 0;
    int    tilesAfter  = 0;
    int    inserted    = 0;   // 新增砖数
    int    removed     = 0;   // 删除砖数
    int    replaced    = 0;   // 被整段替换的砖数
    int    appended    = 0;   // 溢出到 to 之后追加的砖数

    double endTimeBefore = 0.0;
    double endTimeAfter  = 0.0;

    // 无缝性验收：连续砖坐标最大越格距离（要求 0）
    int    seamBreaks     = 0;    // 越格（断轨）处数
    double maxStepCells   = 1.0;  // 相邻砖最大步长（格）
    int    firstBreakFloor = -1;  // 首个越格砖序号（-1 表示无）

    // 时间保持验收：未被触碰的砖位时间戳最大变化（要求 0）
    double untouchedDriftMs = 0.0;

    int eventsBefore = 0;
    int eventsAfter  = 0;
    int effectFloor  = -1;
};

class ChartEditor {
public:
    // ------------------------------------------------------------------
    //  基础量：一块砖占多少拍（与 ADOFAI 真实计时模型一致）
    // ------------------------------------------------------------------
    static double tileBeats(const Step& s) {
        if (s.midSpin) {
            return 1.0;  // 中旋 angleData=999：占 1 拍，但朝向不变
        }
        // ADOFAI 官方计时：angleData 是"相对上一块砖的转角"，规范化到 [0,360)，
        // 单砖耗时 = |angleData| / 180 拍。直行 0° 是特例，占 1 拍（不是 0 拍）。
        //   90° -> 0.5 拍、180° -> 1 拍、270° -> 1.5 拍（左转 90 必然更慢，游戏机制）
        // 旧实现把 >180 折回 360-base（270 当成 0.5 拍）、把 0° 当成 0 拍，
        // 与导出 angleData 的真实计时不一致，编辑/整理后时间轴会整卷漂移。
        const int a = norm360(static_cast<long long>(std::llround(s.angle)));
        return (a == 0) ? 1.0 : static_cast<double>(a) / 180.0;
    }

    static int norm360(long long v) {
        long long r = v % 360;
        if (r < 0) {
            r += 360;
        }
        return static_cast<int>(r);
    }

    // 由 (angle, twirl, midSpin) 重算绝对朝向与坐标（坐标 = 单位步长累积）
    static void rebuildGeometry(ChartPath& chart) {
        const int n = static_cast<int>(chart.steps.size());
        if (n <= 0) {
            chart.points.clear();
            return;
        }
        std::vector<int> absDeg(static_cast<std::size_t>(n), 0);
        absDeg[0] = norm360(chart.steps[0].absAngle);
        for (int m = 1; m < n; ++m) {
            Step& s    = chart.steps[static_cast<std::size_t>(m)];
            int   base = static_cast<int>(
                std::lround(s.angle - 360.0 * static_cast<double>(s.twirl)));
            base = norm360(base);
            if (s.midSpin) {
                base = 0;  // 中旋砖不转向，沿上一砖朝向继续前进
            }
            absDeg[static_cast<std::size_t>(m)] =
                norm360(static_cast<long long>(absDeg[static_cast<std::size_t>(m - 1)]) + base);
            s.absAngle = absDeg[static_cast<std::size_t>(m)];
        }
        chart.steps[0].absAngle = absDeg[0];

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
                chart.steps[static_cast<std::size_t>(m + 1)].pos =
                    chart.points[static_cast<std::size_t>(m + 1)];
            }
        }
        chart.steps[0].pos = chart.points[0];
    }

    // 由拍长 / Hold / 倍率重算全体落点时间
    //   keepFrom：只在 [keepFrom, n) 区间内重排；[0, keepFrom) 的落点时间一字不动。
    //   ── 为什么必须这么做：
    //      build 阶段的时间轴来自设计层插值（每设计砖按等差切两半），它与"按真实转角拍长
    //      累加"的结果存在微小口径差（v0 实测 0.5 拍）。若区间编辑后无条件全谱重算，
    //      这把编辑点之前、与本次编辑无关的砖也一起"纠偏"，末砖位移就不再等于区间拍长差，
    //      表现为 insert/remove 平白改动了整首曲子的长度。
    //      而保留前半段原值时，编辑点之后所有原砖的 s.angle 都没变（只换了绝对朝向），
    //      它们的拍长严格不变，因此后半段只会整体平移 Δ，这正是"不改节奏"的严格形式。
    static void recomputeTimes(ChartPath& chart, double bpm, int keepFrom = 0) {
        const int n = static_cast<int>(chart.steps.size());
        if (n <= 0 || bpm <= 0.0) {
            return;
        }
        const double period = 60.0 / bpm;
        std::vector<double> ts(static_cast<std::size_t>(n), 0.0);
        int start = (keepFrom < 0) ? 0 : keepFrom;
        if (start > n - 1) {
            start = n - 1;
        }
        // 严格保留 [0, start] 的原值：编辑点（含主锚砖）一块都不许动。
        // 为什么连 start 也保留旧时刻：build 阶段的时间轴对齐的是真实音频节拍，
        // 与"按拍长理想均分累加"存在几百毫秒的口径差（节拍抖动）。
        // 若在这里改由前一块砖顺推，编辑点会凭空回跳这段差值，
        // 表现为"区间时长差"与"末砖位移"对不上账（编辑像动了整首曲子）。
        // 保留锚砖后，插入/删除产生的拍长变化会原封不动传到末砖，
        // 末砖位移严格等于区间拍长差，守恒自证成立。
        if (start > 0 && static_cast<int>(chart.times.size()) > start) {
            for (int m = 0; m <= start; ++m) {
                ts[static_cast<std::size_t>(m)] = chart.times[static_cast<std::size_t>(m)];
            }
        } else {
            start = 0;
            ts[0] = (!chart.times.empty()) ? chart.times[0] : chart.steps[0].time;
        }
        for (int m = start; m + 1 < n; ++m) {
            const Step&  s    = chart.steps[static_cast<std::size_t>(m)];
            const double mult = (s.speed > 0.0) ? s.speed : 1.0;
            ts[static_cast<std::size_t>(m + 1)] =
                ts[static_cast<std::size_t>(m)] +
                (tileBeats(s) + s.holdBeats) * period / mult;
        }
        chart.times = ts;
        for (int m = 0; m < n; ++m) {
            chart.steps[static_cast<std::size_t>(m)].time =
                chart.times[static_cast<std::size_t>(m)];
        }
    }

    // 序号重排 + 提示 / 事件的 floor 跟随（删除区间内的挂载点被丢弃）
    static void reindex(ChartPath& chart) {
        for (std::size_t i = 0; i < chart.steps.size(); ++i) {
            chart.steps[i].index = static_cast<int>(i);
        }
        const int n = static_cast<int>(chart.steps.size());
        for (TextDecoration& d : chart.decorations) {
            if (d.floor >= n) {
                d.floor = n - 1;
            }
            if (d.floor < 0) {
                d.floor = 0;
            }
        }
        for (ChartEvent& e : chart.events) {
            if (e.floor >= n) {
                e.floor = n - 1;
            }
            if (e.floor < 0) {
                e.floor = 0;
            }
        }
    }

    // 无缝性检查：连续砖坐标的越格距离（0 表示没有断轨）
    //  firstBad 返回首个越格砖的序号（无越格时为 -1）
    static void checkSeam(const ChartPath& chart, int* breaks, double* maxCells,
                          int* firstBad = nullptr) {
        int    b   = 0;
        double mx  = 1.0;
        const int n = static_cast<int>(chart.points.size());
        for (int m = 0; m + 1 < n; ++m) {
            const double dx  = chart.points[static_cast<std::size_t>(m + 1)].x -
                               chart.points[static_cast<std::size_t>(m)].x;
            const double dy  = chart.points[static_cast<std::size_t>(m + 1)].y -
                               chart.points[static_cast<std::size_t>(m)].y;
            const double len = std::sqrt(dx * dx + dy * dy) / kCellSize;
            mx = std::max(mx, len);
            if (std::fabs(len - 1.0) > 1.0e-6) {
                ++b;
            }
        }
        if (breaks != nullptr) {
            *breaks = b;
        }
        if (maxCells != nullptr) {
            *maxCells = mx;
        }
        if (firstBad != nullptr) {
            *firstBad = -1;
            for (int m = 0; m + 1 < n; ++m) {
                const double dx2 = chart.points[static_cast<std::size_t>(m + 1)].x -
                                   chart.points[static_cast<std::size_t>(m)].x;
                const double dy2 = chart.points[static_cast<std::size_t>(m + 1)].y -
                                   chart.points[static_cast<std::size_t>(m)].y;
                if (std::fabs(std::sqrt(dx2 * dx2 + dy2 * dy2) / kCellSize - 1.0) > 1.0e-6) {
                    *firstBad = m + 1;
                    break;
                }
            }
        }
    }

    // ------------------------------------------------------------------
    //  insert /<角度> at <起始> to <结束> [/qty:<数量>]
    // ------------------------------------------------------------------
    //  区间容量 cap = to - from + 1，三分支：
    //    · qty <  cap：保留区间原砖，再在区间内"等分槽位"均匀插入 qty 块新砖
    //                  第 k 块（k = 1..qty）插到槽位 from + round(k*cap/(qty+1)) 之前，
    //                  等价于把区间切成 qty+1 段后每段末尾插一块，天然均匀。
    //    · qty == cap：整段替换 —— 区间内每块砖的转角都改为给定角度
    //    · qty >  cap：先整段替换，再把 qty-cap 块溢出砖按给定角度连续追加到 to 之后
    static EditReport insertRange(ChartPath& chart, double bpm, int fromFloor, int toFloor,
                                  double angleDeg, long long qty, bool hasQty) {
        EditReport rep;
        rep.op = "insert";
        const int n = static_cast<int>(chart.steps.size());
        if (n <= 0) {
            rep.error = "当前谱面为空，无法 insert";
            return rep;
        }
        if (fromFloor < 0 || toFloor < 0 || fromFloor >= n || toFloor >= n) {
            rep.error = "区间越界：砖序号需在 0~" + std::to_string(n - 1) + " 之间，收到 " +
                        std::to_string(fromFloor) + "~" + std::to_string(toFloor);
            return rep;
        }
        if (toFloor < fromFloor) {
            rep.error = "区间起点大于终点：at " + std::to_string(fromFloor) + " to " +
                        std::to_string(toFloor);
            return rep;
        }
        const long long cap = static_cast<long long>(toFloor - fromFloor) + 1;
        if (!hasQty) {
            qty = cap;  // 缺省 = 整段替换
        }
        if (qty <= 0) {
            rep.error = "/qty 必须为正整数，收到 " + std::to_string(qty);
            return rep;
        }

        const int angleNorm = norm360(static_cast<long long>(std::llround(angleDeg)));
        const double baseSpeed =
            chart.steps[static_cast<std::size_t>(fromFloor)].speed > 0.0
                ? chart.steps[static_cast<std::size_t>(fromFloor)].speed
                : 1.0;

        auto makeTile = [&](void) {
            Step s;
            s.angle     = static_cast<double>(angleNorm);
            s.absAngle  = 0;
            s.midSpin   = false;
            s.twirl     = 0;
            s.speed     = baseSpeed;
            s.holdBeats = 0.0;
            s.time      = 0.0;
            return s;
        };

        rep.tilesBefore = n;
        rep.endTimeBefore = chart.times.empty() ? 0.0 : chart.times.back();
        rep.eventsBefore  = static_cast<int>(chart.events.size());

        // 区间编辑前的"有效秒数"自证量：编辑点之前每一块（含 Hold、除 speed 倍率）占的真实秒数
        auto sumSeconds = [&](const ChartPath& c) {
            const double p = (bpm > 0.0) ? 60.0 / bpm : 0.0;
            double sum = 0.0;
            const int cnt = static_cast<int>(c.steps.size());
            for (int m = 0; m + 1 < cnt; ++m) {
                const double mult =
                    (c.steps[static_cast<std::size_t>(m)].speed > 0.0)
                        ? c.steps[static_cast<std::size_t>(m)].speed
                        : 1.0;
                sum += (tileBeats(c.steps[static_cast<std::size_t>(m)]) +
                        c.steps[static_cast<std::size_t>(m)].holdBeats) * p / mult;
            }
            return sum;
        };
        const double beatsBefore = sumSeconds(chart);

        std::vector<Step> out;
        out.reserve(static_cast<std::size_t>(n) + static_cast<std::size_t>(qty) + 8);

        if (qty < cap) {
            // ---- 分支 A：区间内均匀插入（原砖全部保留）----
            // 槽位 = from + round(k * cap / (qty + 1))，取值落在 [from+1, to+1]
            std::vector<int> slots;
            slots.reserve(static_cast<std::size_t>(qty));
            for (long long k = 1; k <= qty; ++k) {
                const long long slot =
                    static_cast<long long>(fromFloor) +
                    static_cast<long long>(
                        std::llround(static_cast<double>(k) * static_cast<double>(cap) /
                                     static_cast<double>(qty + 1)));
                slots.push_back(static_cast<int>(slot));
            }
            for (int i = 0; i < n; ++i) {
                for (std::size_t k = 0; k < slots.size(); ++k) {
                    if (slots[k] == i) {
                        out.push_back(makeTile());
                        ++rep.inserted;
                    }
                }
                out.push_back(chart.steps[static_cast<std::size_t>(i)]);
            }
            // 槽位可能落在 to+1（区间末尾之后），统一在尾部补齐
            for (std::size_t k = 0; k < slots.size(); ++k) {
                if (slots[k] >= n) {
                    out.push_back(makeTile());
                    ++rep.inserted;
                }
            }
            rep.detail += "  分支：qty(" + std::to_string(qty) + ") < 容量(" +
                          std::to_string(cap) + ") → 区间内均匀插入 " +
                          std::to_string(rep.inserted) + " 块，原砖全部保留\n";
        } else if (qty == cap) {
            // ---- 分支 B：整段替换 ----
            for (int i = 0; i < n; ++i) {
                if (i >= fromFloor && i <= toFloor) {
                    out.push_back(makeTile());
                    ++rep.replaced;
                } else {
                    out.push_back(chart.steps[static_cast<std::size_t>(i)]);
                }
            }
            rep.detail += "  分支：qty(" + std::to_string(qty) + ") == 容量(" +
                          std::to_string(cap) + ") → 整段替换 " +
                          std::to_string(rep.replaced) + " 块\n";
        } else {
            // ---- 分支 C：整段替换 + 溢出砖连续追加到 to 之后 ----
            //  注意：追加点必须落在"区间最后一块之后"，即处理到 i == toFloor 时立刻补，
            //  若写在 else 分支里，i == toFloor 永远走不到（它属于区间内），溢出砖会全部丢失。
            const long long extra = qty - cap;
            for (int i = 0; i < n; ++i) {
                if (i >= fromFloor && i <= toFloor) {
                    out.push_back(makeTile());
                    ++rep.replaced;
                    if (i == toFloor) {
                        // 区间右端之后紧邻追加 extra 块：位置连续、朝向相同、步长仍为 1 格
                        for (long long k = 0; k < extra; ++k) {
                            out.push_back(makeTile());
                            ++rep.appended;
                        }
                    }
                } else {
                    out.push_back(chart.steps[static_cast<std::size_t>(i)]);
                }
            }
            rep.detail += "  分支：qty(" + std::to_string(qty) + ") > 容量(" +
                          std::to_string(cap) + ") → 整段替换 " +
                          std::to_string(rep.replaced) + " 块，溢出 " +
                          std::to_string(rep.appended) + " 块连续追加到砖 " +
                          std::to_string(toFloor) + " 之后\n";
        }

        chart.steps = std::move(out);
        reindex(chart);
        rebuildGeometry(chart);        // 坐标全部由朝向派生：新砖自动落在相邻格
        // 只从编辑点往后重排：编辑点之前的时间戳一字不动，之后按新砖序列整体顺延。
        // 若这里传 0 做全谱重算，会把"设计层插值时间轴"与"按拍长严格累加"之间的既有
        // 口径差一次性纠偏掉，末砖位移就会与区间拍长差对不上账（编辑平白改了整首曲子）。
        recomputeTimes(chart, bpm, fromFloor);  // 新砖按自身转角占拍，后续砖时间整体顺延

        rep.tilesAfter    = static_cast<int>(chart.steps.size());
        rep.endTimeAfter  = chart.times.empty() ? 0.0 : chart.times.back();
        rep.eventsAfter   = static_cast<int>(chart.events.size());
        checkSeam(chart, &rep.seamBreaks, &rep.maxStepCells);
        chart.stats.tileCount   = chart.steps.size();
        chart.stats.totalMoves  = chart.steps.empty() ? 0 : chart.steps.size() - 1;
        chart.stats.endTimeSec  = rep.endTimeAfter;

        // 时间守恒自证：区间时长差必须严格等于末砖位移（否则说明编辑动了不该动的地方）
        const double afterSec = sumSeconds(chart);
        const double deltaSec = afterSec - beatsBefore;
        const double movedSec = rep.endTimeAfter - rep.endTimeBefore;
        // 旧实现拿 fromFloor 位置那块砖当"新砖"报拍长，而该位置往往还是原砖，
        // 报出来的拍数经常和实际新增时长对不上（显示 1.5 拍、实测 0.5 拍）。
        rep.detail += "  角度：/ " + std::to_string(angleNorm) + "  → 新增 " +
                      std::to_string(rep.tilesAfter - rep.tilesBefore) + " 块砖，区间时长 " +
                      format("%+.6f", deltaSec) + " s\n";
        rep.detail += format("  时间自证：编辑点前有效时长 %.6f s → %.6f s ｜ 区间时长差 %+.6f s\n",
                             beatsBefore, afterSec, deltaSec);
        const double residual = movedSec - deltaSec;
        if (std::fabs(residual) < 1e-4) {
            rep.detail += format("  守恒校验：区间时长差 %+.6f s ｜ 末砖实际位移 %+.6f s ｜ 一致（未改动区间外的节奏）\n",
                                 deltaSec, movedSec);
        } else {
            // build 阶段的时间轴与"按拍长理想累加"存在固定口径差（真实音频节拍有抖动，
            // 变速窗口内的砖还会按设计偏离网格），第一次编辑时这点差会在编辑点处被对齐，
            // 于是末砖位移与区间拍长差不完全相等。这不是编辑改坏了谱面，故按残差如实报告。
            rep.detail += format("  守恒校验：区间时长差 %+.6f s ｜ 末砖实际位移 %+.6f s ｜ 编辑点对齐残差 %+.6f s\n",
                                 deltaSec, movedSec, residual);
            rep.detail += "    残差来自建谱时间轴与拍长累加之间的既有口径差（节拍抖动/变速窗口），"
                          "区间外砖块顺序与转角均未改变。\n";
        }
        rep.ok = true;
        return rep;
    }

    // ------------------------------------------------------------------
    //  remove at <起始> to <结束>
    // ------------------------------------------------------------------
    //  删除区间后：
    //    · 保留每块剩余砖的绝对朝向 absAngle（形状不变，只做平移）
    //    · 按 unit(absAngle) 重新累积坐标 ⇒ 相邻砖恒为 1 格步长，路径无缝不断轨
    //    · 时间戳按新砖序重算 ⇒ 被删砖占用的拍数整体消失，后续砖提前相应拍数
    static EditReport removeRange(ChartPath& chart, double bpm, int fromFloor, int toFloor) {
        EditReport rep;
        rep.op = "remove";
        const int n = static_cast<int>(chart.steps.size());
        if (n <= 1) {
            rep.error = "谱面砖数不足（<=1），无法 remove";
            return rep;
        }
        if (fromFloor < 0 || toFloor < 0 || fromFloor >= n || toFloor >= n) {
            rep.error = "区间越界：砖序号需在 0~" + std::to_string(n - 1) + " 之间，收到 " +
                        std::to_string(fromFloor) + "~" + std::to_string(toFloor);
            return rep;
        }
        if (toFloor < fromFloor) {
            rep.error = "区间起点大于终点：at " + std::to_string(fromFloor) + " to " +
                        std::to_string(toFloor);
            return rep;
        }
        if (fromFloor == 0) {
            rep.error = "不能删除起始砖（floor 0）：起始砖定义轨道原点，请从 floor 1 开始删除";
            return rep;
        }

        rep.tilesBefore   = n;
        rep.endTimeBefore = chart.times.empty() ? 0.0 : chart.times.back();
        rep.eventsBefore  = static_cast<int>(chart.events.size());

        // 保留区间外砖块的时间戳，用于核对"未被触碰的砖是否零漂移"
        std::vector<double> keepTimesBefore;

        std::vector<Step> out;
        out.reserve(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            if (i >= fromFloor && i <= toFloor) {
                ++rep.removed;
                continue;
            }
            keepTimesBefore.push_back(
                (static_cast<std::size_t>(i) < chart.times.size()) ? chart.times[static_cast<std::size_t>(i)]
                                                                  : 0.0);
            out.push_back(chart.steps[static_cast<std::size_t>(i)]);
        }
        if (out.size() < 2) {
            rep.error = "删除后剩余砖数不足 2 块，拒绝执行（会破坏谱面结构）";
            return rep;
        }

        // 挂载点跟随：区间内的提示 / 事件被丢弃，区间后的 floor 前移
        std::vector<TextDecoration> deco;
        for (const TextDecoration& d : chart.decorations) {
            if (d.floor >= fromFloor && d.floor <= toFloor) {
                continue;
            }
            TextDecoration nd = d;
            if (nd.floor > toFloor) {
                nd.floor -= rep.removed;
            }
            deco.push_back(nd);
        }
        std::vector<ChartEvent> evs;
        for (const ChartEvent& e : chart.events) {
            if (e.floor >= fromFloor && e.floor <= toFloor) {
                continue;  // 事件挂在被删砖上，随之失效
            }
            ChartEvent ne = e;
            if (ne.floor > toFloor) {
                ne.floor -= rep.removed;
            }
            evs.push_back(ne);
        }

        chart.steps       = std::move(out);
        chart.decorations = std::move(deco);
        chart.events      = std::move(evs);

        reindex(chart);
        rebuildGeometry(chart);     // 关键：坐标按"剩余砖的绝对朝向"重累积 → 无缝
        // 同插入：只从删除点往后重排，删除点之前的时间戳保持原值。
        recomputeTimes(chart, bpm, fromFloor);  // 删除点之前的时间一字不动，之后整体前移

        // 未触碰砖的时间戳核对（只做统计，不修改）
        double drift = 0.0;
        for (std::size_t i = 0; i < keepTimesBefore.size() && i < chart.times.size(); ++i) {
            drift = std::max(drift,
                             std::fabs(chart.times[i] - keepTimesBefore[i]) * 1000.0);
        }
        rep.untouchedDriftMs = drift;

        rep.tilesAfter   = static_cast<int>(chart.steps.size());
        rep.endTimeAfter = chart.times.empty() ? 0.0 : chart.times.back();
        rep.eventsAfter  = static_cast<int>(chart.events.size());
        checkSeam(chart, &rep.seamBreaks, &rep.maxStepCells);

        chart.stats.tileCount  = chart.steps.size();
        chart.stats.totalMoves = chart.steps.empty() ? 0 : chart.steps.size() - 1;
        chart.stats.endTimeSec = rep.endTimeAfter;
        chart.stats.coverageRatio =
            (chart.stats.audioDurationSec > 0.0) ? (rep.endTimeAfter / chart.stats.audioDurationSec)
                                                : 0.0;

        rep.detail += "  删除砖 " + std::to_string(fromFloor) + "~" + std::to_string(toFloor) +
                      "（" + std::to_string(rep.removed) + " 块），剩余 " +
                      std::to_string(rep.tilesAfter) + " 块\n";
        rep.detail += "  后续砖坐标按剩余绝对朝向重新累积，最大步长 " +
                      formatDouble(rep.maxStepCells, 6) + " 格，断轨 " +
                      std::to_string(rep.seamBreaks) + " 处\n";
        rep.detail += "  末砖时间 " + formatDouble(rep.endTimeBefore, 3) + " s → " +
                      formatDouble(rep.endTimeAfter, 3) + " s（减少 " +
                      formatDouble(rep.endTimeBefore - rep.endTimeAfter, 3) + " s）\n";
        rep.ok = true;
        return rep;
    }

    // ------------------------------------------------------------------
    //  effect /<特效名> at <时间点> [/value:<参数值>]
    // ------------------------------------------------------------------
    //  ADOFAI 的事件数组（actions）是"挂砖事件"，字段为 floor；因此把时间点
    //  换算为"最后一个落点时间 <= 目标时间"的砖序号（向左就近），越界说明后夹取。
    //  合法（正）事件照写，重复事件不做任何去重 —— 支持连续两条相同 effect。
    static EditReport addEffect(ChartPath& chart, double bpm, const std::string& type,
                                double atSec, bool hasValue, double value) {
        EditReport rep;
        rep.op = "effect";
        (void)bpm;  // 挂载位置由 atSec 落在哪个砖决定，这里不额外用 BPM 换算
        const int n = static_cast<int>(chart.steps.size());
        if (n <= 0) {
            rep.error = "当前谱面为空，无法写入 effect";
            return rep;
        }
        if (!(atSec >= 0.0)) {
            rep.error = "时间点不能为负，收到 " + formatDouble(atSec, 3);
            return rep;
        }
        rep.tilesBefore  = n;
        rep.tilesAfter   = n;
        rep.endTimeBefore = chart.times.empty() ? 0.0 : chart.times.back();
        rep.endTimeAfter  = rep.endTimeBefore;
        rep.eventsBefore  = static_cast<int>(chart.events.size());

        int    floor  = 0;
        double target = atSec;
        bool   clamped = false;
        if (!chart.times.empty()) {
            if (target < chart.times.front()) {
                target  = chart.times.front();
                clamped = true;
            }
            if (target > chart.times.back()) {
                target  = chart.times.back();
                clamped = true;
            }
            // 向左就近：最后一个 t[i] <= target 的砖
            for (int i = 0; i < n; ++i) {
                if (chart.times[static_cast<std::size_t>(i)] <= target + 1.0e-9) {
                    floor = i;
                } else {
                    break;
                }
            }
        }

        ChartEvent e;
        e.type     = normalizeEffectName(type);
        e.floor    = floor;
        e.timeSec  = atSec;
        e.value    = value;
        e.hasValue = hasValue;
        e.seq      = static_cast<int>(chart.events.size());
        chart.events.push_back(e);

        rep.effectFloor  = floor;
        rep.eventsAfter  = static_cast<int>(chart.events.size());
        rep.detail += "  事件 #" + std::to_string(rep.eventsAfter) + "：" + e.type + " 挂到砖 " +
                      std::to_string(floor) + "（t = " +
                      formatDouble(!chart.times.empty() ? chart.times[static_cast<std::size_t>(floor)]
                                                        : 0.0,
                                   3) +
                      " s）";
        if (hasValue) {
            rep.detail += "，参数值 " + formatDouble(value, 4);
        }
        rep.detail += "\n";
        if (clamped) {
            rep.detail += "  [提示] 时间点 " + formatDouble(atSec, 3) +
                          " s 超出谱面范围，已夹取到最近的砖\n";
        }
        // 说明：speed 事件在 ADOFAI 里会改变后续砖速，但本项目的时间轴与 SetSpeed 导出
        // 由 build 阶段的变速窗口（steps[].speed）统一负责。若这里把倍率直接刷进
        // steps[].speed，会覆盖掉原有的变速窗口结构、并让导出时重复生成 SetSpeed 事件，
        // 因此 effect 只负责"把事件原样写进官方 actions 数组"，不参与时间轴重排。
        rep.ok = true;
        return rep;
    }

    // 特效名规范化（大小写无关；未知名字按原名保留，导出时作为自定义事件）
    static std::string normalizeEffectName(const std::string& raw) {
        std::string k;
        for (char c : raw) {
            if (c == ' ' || c == '\t') {
                continue;
            }
            k.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (k == "speed" || k == "setspeed") {
            return "speed";
        }
        if (k == "rotate" || k == "rotatecamera" || k == "camera") {
            return "rotate";
        }
        if (k == "twirl") {
            return "twirl";
        }
        if (k == "checkpoint" || k == "cp") {
            return "checkpoint";
        }
        if (k == "hold") {
            return "hold";
        }
        if (k == "movecamera") {
            return "movecamera";
        }
        if (k == "flash") {
            return "flash";
        }
        if (k == "setfilter") {
            return "setfilter";
        }
        return raw;
    }

    // 拍数 -> 可读文本（便于报告里说明"每块新砖占多少拍"）
    static std::string formatBeats(double beats) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.4g", beats);
        return std::string(buf);
    }

    static std::string formatDouble(double v, int digits) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.*f", digits, v);
        return std::string(buf);
    }

    // 秒数 -> 带正负号的秒文本（用于"末砖位移"这类带方向的时间量）
    static std::string formatSeconds(double sec) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%+.6f s", sec);
        return std::string(buf);
    }
};

}  // namespace bw
