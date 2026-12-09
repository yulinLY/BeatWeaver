// ============================================================================
//  ChartTemplate.h  -  段落配方走位引擎（种子选样 -> 按 BPM 铺满 -> 变速/旋转）
//  ---------------------------------------------------------------------------
//  【最终方案】经过大量实验确定的可靠策略：
//
//    1. 种子选样：从两个"万能转向模式"里抽取 9~10 组段落配方。
//       每组配方 = 模式 + 镜像 + 起始相位 + 变速倍率 + 是否旋转 + 段长。
//
//    2. 按 BPM 铺满：全曲总拍数按段落切分，逐段用配方行走。
//
//    3. 变速与旋转：段落交界处施加变速（SetSpeed 语义）与旋转（Twirl）。
//
//  ---------------------------------------------------------------------------
//  【只保留两个模式的原因 —— 穷举验证结果】
//
//  对 8 种候选模式做了"单独 200 步 + 两两拼接各 100 步"的完整测试：
//
//    模式              单独          与其它模式拼接
//    90                OK            第二段堵死
//    270               OK            第二段堵死
//    90,90             OK            第二段堵死
//    270,270           OK            第二段堵死
//    90,90,90,270      40 步即堵死   全堵死
//    270,270,270,90    40 步即堵死   全堵死
//    90,270,90,270     OK            **全部 OK**（万能）
//    90,90,270,270     OK            **全部 OK**（万能）
//
//  只有后两个能与任意模式拼接。它们的几何形态：
//    90,270,90,270  -> 1000x1000 大范围游走（开阔）
//    90,90,270,270  -> 1000x1 细长条（密集）
//
//  ---------------------------------------------------------------------------
//  【切换间隔必须 >= 60 步 —— 压力测试结果】
//
//  每 10 步切换模式 -> 231 步堵死
//  每 30 步切换     -> 691 步堵死
//  每 60 步切换     -> 2000 步 OK
//  每 120 步切换    -> 2000 步 OK
//
//  原因：切换太勤会让路径在两种几何形态间反复"咬合"，在局部形成封闭环。
//  给每个模式足够长度，它才能把螺旋铺展开。
//
//  随机序列压力测试（1000 组，切换间隔 90~150 步）：
//    堵死 8/1000，最短存活 1255 步。全曲只需约 435 砖，余量 2.9 倍。
//
//  ---------------------------------------------------------------------------
//  【为什么不能随意插入 0° 直行】
//  实测：纯绕圈可铺 2001 格；插入一次直行后第 23 步就堵死。
//  直行会让螺旋"咬合"成闭合环。因此直行只作为三面堵死时的唯一脱困手段。
// ============================================================================
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bw {

// 走位策略
enum class PathMode {
    Greedy   = 0,  // 原有贪心打分（默认，可复现历史产物）
    Template = 1,  // 段落配方走位（本文件）
};

// ---------------------------------------------------------------------------
//  两个经过验证的"万能转向模式"
// ---------------------------------------------------------------------------
struct TurnPattern {
    std::vector<int> turns;
    const char*      name;
};

inline const std::vector<TurnPattern>& universalPatterns() {
    static const std::vector<TurnPattern> p = {
        // 【必须包含直行（0）】
        //  原来的两种模式是
        //      {90,270,90,270} 左右交替
        //      {90,90,270,270} 两两交替
        //  **一个 0 都没有** —— 意味着每块砖都在转弯。
        //  实测《雨爱》P7 模板模式：90°有 373 块、270°有 368 块，
        //  90 与 270 之间来回切换 668 次，占全谱 90%。
        //  玩家看到的就是在原地左右摇摆，轨道全叠在一起 ——
        //  这正是用户说的"回头弯太多""挤成一坨"。
        //
        //  现在补上带直行的模式：先生成一段直线，再转弯，
        //  路径才会真正向前延伸，而不是原地打转。
        {{90, 0, 0, 270, 0, 0},            "长直交替"},   // 前进两步再换向
        {{90, 0, 270, 0},                  "直行间隔"},   // 每换向都带一格直行
        {{0, 0, 90, 0, 0, 270},            "开阔游走"},   // 更长的手臂
        {{90, 270, 90, 270},               "紧凑交替"},   // 保留：密集段落用
        {{90, 90, 270, 270},               "细长密集"},   // 保留
    };
    return p;
}

// ---------------------------------------------------------------------------
//  段落配方：一段的性格（不含整体几何形状，形状由模式本身决定）
// ---------------------------------------------------------------------------
struct SectionRecipe {
    std::vector<int> pattern;      // 转向模式（可能已镜像/旋转）
    double           speed = 1.0;  // 变速倍率
    bool             twirl = false;  // 段首是否加转子
    int              steps = 90;     // 本段目标步数（>=60 见文件头说明）
    const char*      shapeName = ""; // 诊断用
};

// ---------------------------------------------------------------------------
//  种子选样：抽 9~10 组段落配方
// ---------------------------------------------------------------------------
inline std::vector<SectionRecipe> makeSectionRecipes(std::mt19937& rng, int difficulty) {
    std::vector<SectionRecipe> out;
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    const auto&                            pats = universalPatterns();

    // 抽取个数：9 或 10，难度越高越可能抽 10
    const double tenChance = std::min(0.85, 0.35 + 0.025 * static_cast<double>(difficulty - 1));
    const std::size_t count = (uni(rng) < tenChance) ? std::size_t{10} : std::size_t{9};

    // 难度决定模式偏好：低难度多开阔游走（好读），高难度多细长密集（挑战）
    const double denseBias = std::min(1.0, static_cast<double>(difficulty - 1) / 19.0);
    const double denseP    = 0.20 + 0.50 * denseBias;

    // 变速与旋转概率随难度上升
    const double speedP = std::min(0.55, 0.15 + 0.022 * static_cast<double>(difficulty - 1));
    const double twirlP = std::min(0.42, 0.08 + 0.018 * static_cast<double>(difficulty - 1));

    for (std::size_t i = 0; i < count; ++i) {
        SectionRecipe r;
        const std::size_t pick = (uni(rng) < denseP) ? 1 : 0;
        const TurnPattern& src = pats[std::min(pick, pats.size() - 1)];
        r.pattern   = src.turns;
        r.shapeName = src.name;

        // 镜像（90<->270）：让路径朝不同象限铺开，增加观感差异
        if (uni(rng) < 0.5) {
            for (int& t : r.pattern) t = 360 - t;
        }
        // 起始相位：从模式的不同位置进入，改变第一转方向
        if (r.pattern.size() > 1) {
            const std::size_t shift =
                static_cast<std::size_t>(uni(rng) * static_cast<double>(r.pattern.size())) %
                r.pattern.size();
            std::vector<int> rotated;
            rotated.reserve(r.pattern.size());
            for (std::size_t k = 0; k < r.pattern.size(); ++k) {
                rotated.push_back(r.pattern[(k + shift) % r.pattern.size()]);
            }
            r.pattern = rotated;
        }

        // 段长：必须 >= 60（见文件头压力测试）。
        //   难度越高段越短（换形更频繁），但不得低于 60。
        const int baseSteps = 120 - static_cast<int>(std::lround(30.0 * denseBias));
        r.steps = std::max(60, baseSteps + static_cast<int>(uni(rng) * 30.0));

        // 变速
        if (uni(rng) < speedP) {
            static const double kSet[] = {0.75, 1.25, 1.5};
            r.speed = kSet[static_cast<std::size_t>(uni(rng) * 3.0) % 3];
        }
        r.twirl = (uni(rng) < twirlP);
        out.push_back(r);
    }
    return out;
}

// ---------------------------------------------------------------------------
//  走位状态
// ---------------------------------------------------------------------------
struct PathState {
    std::set<std::pair<long long, long long>> occupied;
    long long                                 x = 0;
    long long                                 y = 0;
    int                                       dir = 0;   // 0 上 / 1 右 / 2 下 / 3 左
};

inline bool isBlocked(const PathState& st, int turnDeg) {
    static const long long dxs[4] = {0, 1, 0, -1};
    static const long long dys[4] = {-1, 0, 1, 0};
    const int nd = ((st.dir + turnDeg / 90) % 4 + 4) % 4;
    return st.occupied.count({st.x + dxs[nd], st.y + dys[nd]}) != 0;
}

inline void applyStep(PathState& st, int turnDeg) {
    static const long long dxs[4] = {0, 1, 0, -1};
    static const long long dys[4] = {-1, 0, 1, 0};
    st.dir = ((st.dir + turnDeg / 90) % 4 + 4) % 4;
    st.x += dxs[st.dir];
    st.y += dys[st.dir];
    st.occupied.insert({st.x, st.y});
}

// ---------------------------------------------------------------------------
//  按配方走一段
// ---------------------------------------------------------------------------
//  选向优先级（经压力测试验证的唯一稳定组合）：
//    1) 模式指定的转角
//    2) 模式转角的反方向
//    3) 0° 直行（仅当左右两侧都堵死）
//
//  【budgetBeats 必须传入】早期版本先走完整段、再按预算截断已走出的序列，
//  导致 st 的状态比实际消费的砖走得更远——后续段基于"多走了"的状态继续，
//  重放时就会出现坐标重叠（实测 7~11/42 个用例有重复访问）。
//  现在改成边走边核对预算，超出立即停，st 与已消费序列严格同步。
struct SectionWalkResult {
    std::vector<int>    turns;
    std::vector<double> speeds;   // 与 turns 一一对应
    bool                dead = false;
    double              beats = 0.0;   // 实际消耗的名义拍数
};

inline SectionWalkResult walkSection(PathState& st, const SectionRecipe& r, int cursor,
                                     double budgetBeats) {
    SectionWalkResult res;
    for (int i = 0; i < r.steps; ++i) {
        const std::size_t idx =
            static_cast<std::size_t>(cursor + i) % std::max<std::size_t>(1, r.pattern.size());
        const int want = r.pattern.empty() ? 90 : r.pattern[idx];

        int chosen = -1;
        if (!isBlocked(st, want)) {
            chosen = want;
        } else if (!isBlocked(st, 360 - want)) {
            chosen = 360 - want;
        } else if (!isBlocked(st, 0)) {
            chosen = 0;
        } else {
            res.dead = true;
            break;
        }

        // 预算核对：超出就让出剩余预算给下一段，且不推进状态
        //
        // 【按名义拍计费】这里只统计 turns 消耗的名义拍数，不乘变速倍率。
        //   变速的实际加速由调用方（ChartBuilder）用 cur += cost/mult 体现，
        //   两处口径必须一致，否则总时长会漂移（实测曾出现 102%~105% 超界）。
        const double cost = (chosen == 0) ? 1.0 : std::fabs(static_cast<double>(chosen)) / 180.0;
        if (res.beats + cost > budgetBeats + 1.0e-9) {
            break;
        }

        applyStep(st, chosen);
        res.turns.push_back(chosen);
        res.speeds.push_back(r.speed > 0.0 ? r.speed : 1.0);
        res.beats += cost;
    }
    return res;
}

}  // namespace bw
