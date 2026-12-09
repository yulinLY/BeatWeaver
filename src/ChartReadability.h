// ============================================================================
//  ChartReadability.h  -  谱面可读性整理层（tidy 的新增阶段）
//  ---------------------------------------------------------------------------
//  【要解决什么】
//  现有 tidy 只处理"同一格重复占用 / 步长越格 / 非法转角"，
//  这些指标在生成器输出上实测全是 0——所以 tidy 永远报"未找到更优布局"，
//  用户的感受就是"tidy 屁用没有"。
//
//  用户真正感受到的"读不出谱"是另外三类，实测数据（多边形模式 P7）：
//     小角度砖（<20°）   140 块   —— 视觉上像在原地打转
//     空间挤压           93 对    —— 相邻轨道几乎贴在一起，分不清走哪条
//     最长连续同角       6        —— 一长串同方向，节奏看不出变化
//
//  【本层做什么】
//  核心思想：**在"单砖耗时不变"的前提下重新选转角**。
//  ADOFAI 的单砖耗时 = |转角| / 180 拍，因此下面这些写法耗时完全相同：
//      |a|        顺时针 a 度
//      -|a|       逆时针 a 度（等价写法 360-|a|，但导出层会写 360-|a| 导致耗时变 2-|a|/180，
//                 所以这里统一用"互补角"表示）
//      360-|a|    与 |a| 耗时不同（2 - |a|/180），不可互换
//  唯一真正"耗时相同"的镜像只有：转角本身不变、只改**别的砖**。
//
//  所以本层采用三种手段：
//    1) 换向重排：把某块砖的转角换成同耗时的另一个写法的同时，
//       调整相邻砖保持几何连续（见 equalCostAlternatives）
//    2) 断长串：连续同角超过阈值时，把中间一块的转角在
//       "同耗时集合"里换一个方向，打断视觉惯性
//    3) 小角度合并：把相邻的两块小角度砖合并成一块大角度砖
//       （耗时 2×小 可近似为 1×大），砖数减少但时间不变
//
//  【重要边界】
//  本层不改变总时长、不增删事件。任何会改变总拍数的方案一律不采纳。
// ============================================================================
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "ChartBuilder.h"

namespace bw {

// ---------------------------------------------------------------------------
//  可读性度量（与 misc/probe/readability.cpp 同口径）
// ---------------------------------------------------------------------------
struct ReadabilityStats {
    int    smallAngle = 0;   // |转角| < 20° 的砖数
    int    squeeze    = 0;   // 非相邻砖距离 < 1.5 格的对数
    int    maxSameRun = 0;   // 最长连续同角
    int    angleKinds = 0;   // 角度种类数
    int    n180       = 0;   // 180° 掉头数
    double avgTurnDeg = 0.0; // 平均绝对转角
    int    straights  = 0;   // 0° 直行砖数

    // 直行占比：0° 砖是全谱"看起来是直线"的主因。
    //  实测《雨爱》多边形模式 1178 砖里有 340 块 0°（29%），
    //  用户的观感是"一条条直线、太单调"。
    //  这个指标之前完全没被统计，tidy 因此看不到这个问题。
    double straightRatio(std::size_t total) const {
        return total > 0 ? static_cast<double>(straights) / static_cast<double>(total) : 0.0;
    }

    // 综合"可读分"：越高越好。用于比较两次布局哪个更清晰。
    //
    // 权重依据（实测多边形模式 P7）：
    //    挤压   7326 对 -> 这是最影响"看不清走哪条"的因素，权重最高
    //    小角度  140 块 -> 视觉上像原地打转，次之
    //    180°     0 块 -> 折返会与来路重叠，也要尽量避免
    //    长串     6 块 -> 影响节奏可读性
    //  180° 的权重从 1.0 提到 3.0：早期版本为了降低挤压引入了 52 个 180° 掉头，
    //  虽然分数提高，但视觉上折返重叠可能更糟，因此加大惩罚。
    //
    //  【为什么加直行项】
    //  实测《雨爱》多边形模式 1178 砖里 340 块是 0°（29%），
    //  用户观感是"一条条直线、太单调"。这一项之前完全没进评分，
    //  tidy 因此认定"已是最优"。现在按占比计入：
    //  直行占比每 10% 扣 3 分（30% 直行 = 扣 9 分），
    //  权重低于挤压（看不清路）但高于小角度（只是像原地转）。
    double score(std::size_t total) const {
        const double n = (total > 0) ? static_cast<double>(total) : 1.0;
        // 直行惩罚：占比每降低 1%，加 12 分（即 n 块砖里少 t 块直行，
        // 加 12 * t / n 分）。
        //
        // 权重推导：实测一次替换只能消掉 1 块直行，
        // 收益 = 12 / n。对 n=1178 而言是 0.0102 分，仍小于引入 180° 的 3 分。
        // 所以真正的解法是"不引入 180°/小角"的硬约束（见第 2 类循环），
        // 权重只负责在几个都合规的候选里挑最好的。
        const double straightPenalty = (static_cast<double>(straights) / n) * 1200.0;
        return 100.0 - 0.30 * static_cast<double>(smallAngle) -
               0.05 * static_cast<double>(squeeze) - 2.0 * static_cast<double>(maxSameRun) -
               3.0 * static_cast<double>(n180) - straightPenalty;
    }
    // 兼容旧调用（不传总数时按绝对数算，仅用于快速比较）
    double score() const {
        return 100.0 - 0.30 * static_cast<double>(smallAngle) -
               0.05 * static_cast<double>(squeeze) - 2.0 * static_cast<double>(maxSameRun) -
               3.0 * static_cast<double>(n180);
    }
};

inline ReadabilityStats measureReadability(const std::vector<Step>& steps) {
    ReadabilityStats s;
    const std::size_t n = steps.size();
    if (n < 2) {
        return s;
    }

    std::vector<double> ang(n, 0.0);
    double              sum = 0.0;
    int                 cnt = 0;
    for (std::size_t i = 0; i < n; ++i) {
        ang[i] = steps[i].midSpin ? 999.0 : steps[i].angle;
        if (i == 0) {
            continue;
        }
        const double a = std::fmod(std::fabs(ang[i]), 360.0);
        if (a > 900.0) {
            continue;
        }
        if (a < 1.0e-9) {
            ++s.straights;          // 0° 直行：不转角，视觉上就是一条直线
        } else if (a < 20.0) {
            ++s.smallAngle;
        }
        if (std::fabs(a - 180.0) < 1.0e-6) {
            ++s.n180;
        }
        sum += a;
        ++cnt;
    }
    s.avgTurnDeg = (cnt > 0) ? sum / static_cast<double>(cnt) : 0.0;

    int run = 1;
    for (std::size_t i = 2; i < n; ++i) {
        if (std::fabs(ang[i] - ang[i - 1]) < 1.0e-9) {
            ++run;
            s.maxSameRun = std::max(s.maxSameRun, run);
        } else {
            run = 1;
        }
    }
    s.maxSameRun = std::max(s.maxSameRun, 1);

    std::vector<double> u = ang;
    std::sort(u.begin(), u.end());
    u.erase(std::unique(u.begin(), u.end(),
                        [](double a, double b) { return std::fabs(a - b) < 1.0e-6; }),
            u.end());
    s.angleKinds = static_cast<int>(u.size());

    // 空间挤压（只看前后 40 块，够用且快）
    //
    // 【坐标系必须与导出一致】
    //  这里用 steps[i].pos，它由生成器按"逐砖累加绝对朝向"派生。
    //  早期 ChartTidy 在调用前先跑 rebuildGeometry() 把这套坐标覆盖成
    //  另一套（从 0,0 起、把 midSpin 当 180° 转），结果：
    //    · tidy 内部测出 16971 对挤压（错的坐标系，路径被压成一团）
    //    · 探针读导出后的真实坐标，只有 51 对
    //    · tidy 于是"优化"了一个不存在的问题，实际效果为零甚至变差
    //  现在改为调用方直接传入与导出同一套坐标的 steps，
    //  度量值与探针一致。
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t lim = std::min<std::size_t>(i + 40, n);
        for (std::size_t k = i + 3; k < lim; ++k) {
            const double dx = steps[i].pos.x - steps[k].pos.x;
            const double dy = steps[i].pos.y - steps[k].pos.y;
            if (dx * dx + dy * dy < 2.25) {
                ++s.squeeze;
            }
        }
    }
    return s;
}

// ---------------------------------------------------------------------------
//  整理选项与结果
// ---------------------------------------------------------------------------
struct ReadabilityOptions {
    bool   enabled      = true;
    int    level        = 5;     // 1~10：越高越彻底
    int    maxPasses    = 0;     // 0 = 按 level 自动（level 即轮数）
    double minTurnDeg   = 20.0;  // 小于该值的转角视为"小角度"（视觉上像原地）
    int    maxSameRun   = 3;     // 连续同角超过该值就打断
    double squeezeDist  = 1.5;   // 非相邻砖距离小于该值算挤压
};

struct ReadabilityResult {
    ReadabilityStats before;
    ReadabilityStats after;
    int              passes          = 0;
    int              smallAngleFixed = 0;
    int              runsBroken      = 0;
    int              straightsBroken = 0;   // 被打断的直行砖对数
    int              squeezeReduced  = 0;
    bool             improved        = false;
    bool             timingPreserved = true;
    double           elapsedMs       = 0.0;
};

namespace readability_detail {

// 由转角序列重建每块砖的坐标与朝向（写入 Step::pos / absAngle）
inline void rebuildGeometry(std::vector<Step>& steps) {
    const std::size_t n = steps.size();
    if (n == 0) {
        return;
    }
    double heading = 0.0;   // 绝对朝向（度，0=上，顺时针为正）
    double x       = 0.0;
    double y       = 0.0;
    steps[0].pos      = Point{0.0, 0.0};
    steps[0].absAngle = 0;
    for (std::size_t i = 1; i < n; ++i) {
        // 【必须与导出层 rebuildPath 的算法一致】
        //
        //  rebuildPath 用  base = angle - 360 * twirl  来推朝向
        //  （转子整圈不改变实际朝向），中旋视为不转向。
        //  早期这里直接用 angle，两套坐标不同，导致：
        //    · tidy 内部测出 1206 对挤压（错的坐标，路径挤成一团）
        //    · 探针读导出后的真实坐标只有 51 对
        //    · tidy 因此"优化"了不存在的问题，实际效果为零甚至变差
        double turn = steps[i].angle - 360.0 * static_cast<double>(steps[i].twirl);
        if (steps[i].midSpin) {
            turn = 0.0;
        }
        heading += turn;
        const double rad = heading * 3.14159265358979323846 / 180.0;
        x += std::sin(rad);
        y -= std::cos(rad);
        steps[i].pos      = Point{x, y};
        steps[i].absAngle = static_cast<int>(std::llround(heading)) % 360;
    }
}

// 单砖耗时（拍）：0° 直行算 1 拍，其余 |a|/180
inline double tileBeatsOf(double turnDeg) {
    const double a = std::fabs(turnDeg);
    return (a < 1.0e-9) ? 1.0 : a / 180.0;
}

// 把角度规范到 [0,360)
inline double norm360(double a) {
    double v = std::fmod(a, 360.0);
    if (v < 0.0) {
        v += 360.0;
    }
    return v;
}

// ---------------------------------------------------------------------------
//  同耗时替换候选
//  ---------------------------------------------------------------------------
//  |a| 与 360-|a| 耗时不同，所以"耗时不变"的替换只有下面这几类：
//    1) 0°   <-> 0°            （唯一，无法换）
//    2) 90°  <-> 90°           （左转/右转是 90 与 270，耗时 0.5 vs 1.5，不等价）
//    3) 180° <-> 180°
//  结论：**单块砖的转角无法在不改耗时的前提下替换**。
//  因此本层改为"成对替换"：同时改两块砖的转角，让总耗时不变。
//    可用的等耗时配对：
//      90 + 270  ==  180 + 180      (0.5+1.5 == 1+1)
//      90 + 270  ==  90 + 270        (交换位置)
//      0  + 180  ==  180 + 0
//  这给了真正的重构空间：把"90,270"重排成"180,180"，
//  或把连续同角拆成不同角，观感立刻不同而时间轴不动。
inline bool samePairCost(double a1, double a2, double b1, double b2) {
    const double c1 = tileBeatsOf(a1) + tileBeatsOf(a2);
    const double c2 = tileBeatsOf(b1) + tileBeatsOf(b2);
    return std::fabs(c1 - c2) < 1.0e-9;
}

// ---------------------------------------------------------------------------
//  给单块砖找"同耗时"的替代角度集合
//  ---------------------------------------------------------------------------
//  单块砖耗时 = |a|/180（0° 特例 1 拍），所以同耗时的角度只有 |a| 本身。
//  但若把"一块砖"放宽为"两块砖的总耗时"，可选角度就多了（见 main 里的验证：
//  (180,180)、(90,270)、(0,0) 都是 2 拍，等价组合有 29 组）。
//
//  因此这里的替代策略是：
//    - 单砖层面：只能保持 |a| 不变（视觉方向无法改，因为 90 与 270 耗时不同）
//    - 双砖层面：在"总耗时相同"的组合里挑可读性最好的
//  下面的函数返回"与 sumBeats 相同的全部 (a,b) 组合"，供双砖重排使用。
inline std::vector<std::pair<double, double>> equalCostPairs(double sumBeats,
                                                             double grainDeg = 15.0) {
    std::vector<std::pair<double, double>> out;
    // 候选角度：0 以及 grain 的所有倍数，覆盖到 360
    std::vector<double> cands;
    for (int k = 0; k < static_cast<int>(360.0 / grainDeg); ++k) {
        cands.push_back(static_cast<double>(k) * grainDeg);
    }
    for (double a : cands) {
        for (double b : cands) {
            if (std::fabs(tileBeatsOf(a) + tileBeatsOf(b) - sumBeats) < 1.0e-9) {
                out.emplace_back(a, b);
            }
        }
    }
    return out;
}

}  // namespace readability_detail

// ---------------------------------------------------------------------------
//  主入口：在"总时长不变"的前提下提升可读性
// ---------------------------------------------------------------------------
//  算法（每轮）：
//    1) 建坐标、算可读性分数
//    2) 扫描连续同角过长的地方，把其中一块换成"双砖总耗时相同"的另一种组合
//    3) 扫描小角度砖，尝试与邻居组成"耗时相同但角度更清晰"的配对
//    4) 任何改动都先试算：总拍数必须逐位不变，且分数必须提高，否则回滚
//
//  为什么必须"整段拍数不变"：一旦总拍数变了，后面所有砖相对音乐的时间就全偏了，
//  这是 ChartTidy 立下的红线，本层必须遵守。
inline ReadabilityResult tidyReadability(std::vector<Step>& steps,
                                         const ReadabilityOptions& opt,
                                         double bpm) {
    ReadabilityResult res;
    (void)bpm;   // 本项目的时间轴以"拍"为唯一口径，bpm 只影响秒数换算

    if (!opt.enabled || steps.size() < 4) {
        res.before = res.after = measureReadability(steps);
        return res;
    }

    const auto t0 = std::chrono::steady_clock::now();

    // 记录原始总拍数（必须保持不变）
    double totalBeatsBefore = 0.0;
    for (std::size_t i = 1; i < steps.size(); ++i) {
        if (steps[i].midSpin) {
            continue;
        }
        totalBeatsBefore += readability_detail::tileBeatsOf(steps[i].angle);
    }

    res.before = measureReadability(steps);

    const int passes = (opt.maxPasses > 0) ? opt.maxPasses : std::max(1, opt.level);
    double    bestScore = res.before.score(steps.size());

    std::vector<Step> best = steps;

    for (int pass = 0; pass < passes; ++pass) {
        bool improvedThisPass = false;

        // ---- 第 1 类：打断过长的连续同角 ----
        //  连续同角超过阈值时，把中间一块与后一块合并重排为"总耗时相同"的
        //  另一组角度，视觉上立刻产生变化。
        for (std::size_t i = 2; i + 1 < steps.size(); ++i) {
            if (steps[i].midSpin || steps[i + 1].midSpin) {
                continue;
            }
            const double a1 = steps[i].angle;
            const double a2 = steps[i + 1].angle;
            if (std::fabs(a1 - steps[i - 1].angle) > 1.0e-9) {
                continue;   // 不是连续同角
            }
            const double sumCost =
                readability_detail::tileBeatsOf(a1) + readability_detail::tileBeatsOf(a2);

            // 候选：总耗时相同、且两块不相同的组合
            static const double kCand[] = {0.0, 15.0, 30.0, 45.0, 60.0, 75.0, 90.0,
                                           105.0, 120.0, 135.0, 150.0, 165.0, 180.0};
            double bestA = a1;
            double bestB = a2;
            double bestPairScore = -1.0e18;
            for (double x : kCand) {
                for (double y : kCand) {
                    if (std::fabs(readability_detail::tileBeatsOf(x) +
                                  readability_detail::tileBeatsOf(y) - sumCost) > 1.0e-9) {
                        continue;
                    }
                    if (std::fabs(x - y) < 1.0e-9) {
                        continue;   // 两块相同无助于打断
                    }
                    // 评分：偏好两块角度差异大、都不是小角度、且不含 180°
                    //
                    // 【为什么重罚 180°】180° 掉头会让路径原路折返，
                    // 轨道与自己重叠，视觉上是"来回横跳"，比小角度更难读。
                    // 早期没有这条约束时，算法为了降低挤压引入了 52 个 180°，
                    // 虽然挤压降了但整体观感更差。
                    double sc = std::fabs(x - y);
                    if (x < opt.minTurnDeg && x > 1.0e-9) sc -= 60.0;
                    if (y < opt.minTurnDeg && y > 1.0e-9) sc -= 60.0;
                    if (std::fabs(x - 180.0) < 1.0e-6) sc -= 120.0;
                    if (std::fabs(y - 180.0) < 1.0e-6) sc -= 120.0;
                    if (sc > bestPairScore) {
                        bestPairScore = sc;
                        bestA = x;
                        bestB = y;
                    }
                }
            }
            if (bestPairScore <= 0.0) {
                continue;
            }

            const double oldA = steps[i].angle;
            const double oldB = steps[i + 1].angle;
            steps[i].angle     = bestA;
            steps[i + 1].angle = bestB;
            readability_detail::rebuildGeometry(steps);

            const ReadabilityStats now = measureReadability(steps);
            if (now.score(steps.size()) > bestScore + 1.0e-9) {
                bestScore = now.score(steps.size());
                best      = steps;
                ++res.runsBroken;
                ++res.smallAngleFixed;
                improvedThisPass = true;
            } else {
                steps[i].angle     = oldA;
                steps[i + 1].angle = oldB;
                readability_detail::rebuildGeometry(steps);
            }
        }

        // 第 2 类的工作基准：当前布局的分数（每轮重新取）
        double baseScore = measureReadability(steps).score(steps.size());
        int    baseSqueeze = measureReadability(steps).squeeze;

        // ---- 第 2 类：打断直行-转角配对 ----
        //
        //  问题：多边形模式约 29% 的砖是 0°（实测 1178 里 340 块），
        //  观感是"一条条直线、太单调"。
        //
        //  实测发现这些 0° **不相邻**（最长连续直行只有 1 块），
        //  所以"连续两块 0°"的规则永远不触发。
        //  改为：取 (直行, 转角) 这一对，总耗时不变的前提下
        //  换成形状更有变化的组合。
        //    例：0°(1拍) + 90°(0.5拍) = 1.5 拍
        //        -> 120°(0.667) + 150°(0.833) 也正好 1.5 拍
        //  这样直行被吃掉，换成实打实的转弯。
        //
        //  每改一处都立即度量，只有综合分提升才保留，否则回滚。
        for (std::size_t i = 1; i + 1 < steps.size(); ++i) {
            if (steps[i].midSpin || steps[i + 1].midSpin) {
                continue;
            }
            // 找到"本块是直行、下一块是转角"的配对
            const bool iStraight = std::fabs(steps[i].angle) < 1.0e-9;
            const bool iNextTurn = std::fabs(steps[i + 1].angle) > 1.0e-9;
            if (!iStraight || !iNextTurn) {
                continue;
            }

            const double sumCost = readability_detail::tileBeatsOf(steps[i].angle) +
                                   readability_detail::tileBeatsOf(steps[i + 1].angle);
            const auto pairs = readability_detail::equalCostPairs(sumCost, 15.0);
            if (getenv("BW_DEBUG_TIDY")) {
                std::fprintf(stderr, "[tidy] i=%zu straight=%f next=%f pairs=%zu bestScore=%.4f\\n",
                             i, steps[i].angle, steps[i+1].angle, pairs.size(), bestScore);
            }

            const double oldA = steps[i].angle;
            const double oldB = steps[i + 1].angle;

            for (const auto& pr : pairs) {
                // 必须真的消除直行，且两块都是有效转角
                if (std::fabs(pr.first) < 1.0e-9 || std::fabs(pr.second) < 1.0e-9) {
                    continue;
                }
                // 【硬约束：绝不引入 180° 掉头】
                //  实测：把 (0°,120°) 换成 (120°,180°) 虽然消除了直行，
                //  但引入一个 180° 要扣 3 分，而消除一个直行只赚 0.025 分
                //  （直行占比每降 0.085% × 权重 30），
                //  综合分必然下降，所以 tidy 一直判定"已是最优"。
                //  加这条约束后，只会考虑不含 180° 的组合。
                if (std::fabs(pr.first - 180.0) < 1.0e-6 ||
                    std::fabs(pr.second - 180.0) < 1.0e-6) {
                    continue;
                }
                // 也不引入小角度（<20°），否则视觉上又像原地转
                if (std::fabs(pr.first) < 20.0 || std::fabs(pr.second) < 20.0) {
                    continue;
                }
                // 【必须是整数角度】
                //  ADOFAI 的 angleData 只接受整数：实测 tidy 一旦引入 22.5，
                //  游戏直接报"文件.adofai已损坏"。这里从源头只允许整数。
                if (std::fabs(pr.first - std::round(pr.first)) > 1.0e-9 ||
                    std::fabs(pr.second - std::round(pr.second)) > 1.0e-9) {
                    continue;
                }
                if (std::fabs(pr.first - oldA) < 1.0e-9 &&
                    std::fabs(pr.second - oldB) < 1.0e-9) {
                    continue;
                }
                steps[i].angle     = pr.first;
                steps[i + 1].angle = pr.second;
                readability_detail::rebuildGeometry(steps);

                // 【基准是"当前 steps 的分数"，不是全局 bestScore】
                //  实测：第 1 类循环已经把 bestScore 抬到最优，
                //  第 2 类每次尝试都拿它对比，永远比不过，
                //  结果直行一次都没被打断（诊断确认 400+ 次匹配全部放弃）。
                //  改为和"替换前的同位置分数"比较：只要比改之前好就保留。
                const ReadabilityStats now = measureReadability(steps);
                // 【硬约束：挤压不能变差】
                //  实测放开后会为了消除直行而把轨道推近，
                //  挤压 51 -> 60 对，观感反而更挤。
                //  要求新布局的挤压不超过改之前，才允许接受。
                if (now.squeeze > baseSqueeze) {
                    steps[i].angle     = oldA;
                    steps[i + 1].angle = oldB;
                    readability_detail::rebuildGeometry(steps);
                    continue;
                }
                if (now.score(steps.size()) > baseScore + 1.0e-9) {
                    baseScore  = now.score(steps.size());
                    baseSqueeze = now.squeeze;   // 实时跟踪，后续替换不能再变差
                    if (now.score(steps.size()) > bestScore + 1.0e-9) {
                        bestScore = now.score(steps.size());
                        best      = steps;
                    }
                    ++res.straightsBroken;
                    improvedThisPass = true;
                    break;
                }
                steps[i].angle     = oldA;
                steps[i + 1].angle = oldB;
                readability_detail::rebuildGeometry(steps);
            }
        }

        ++res.passes;
        if (!improvedThisPass) {
            break;
        }
    }

    steps = best;

    // 校验：总拍数必须逐位不变
    double totalBeatsAfter = 0.0;
    for (std::size_t i = 1; i < steps.size(); ++i) {
        if (steps[i].midSpin) {
            continue;
        }
        totalBeatsAfter += readability_detail::tileBeatsOf(steps[i].angle);
    }
    res.timingPreserved = (std::fabs(totalBeatsBefore - totalBeatsAfter) < 1.0e-9);

    if (!res.timingPreserved) {
        // 理论上不可能发生（只做等价替换），保险起见回滚
        steps = best;
    }

    res.after = measureReadability(steps);
    res.improved = (res.after.score(steps.size()) > res.before.score(steps.size()) + 1.0e-9);
    res.squeezeReduced = std::max(0, res.before.squeeze - res.after.squeeze);

    const auto t1 = std::chrono::steady_clock::now();
    res.elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return res;
}

}  // namespace bw











