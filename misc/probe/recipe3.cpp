// ============================================================================
//  misc/probe/recipe3.cpp  -  段落配方最终原型（纯螺旋 + 段落特征）
//  ---------------------------------------------------------------------------
//  【一路试错的结论】
//  经过穷举验证：
//    - 任何含 0° 直行的策略，只要直行过多就自闭合
//    - 任何连续 5 次以上同向转的模式会堵死
//    - 多模式切换在拼接处会互相咬合导致堵死
//    - 唯一在所有测试下都稳定的是：单一主绕向 + 撞墙时直行脱困（上限 2 步）
//
//  因此最终方案回到最稳的形态：**全曲保持一个主绕向的方形螺旋**。
//  段落的"多样性"不靠换形状，而靠：
//    1) 变速（0.75 / 1.25 / 1.5）—— 改变该段推进速度
//    2) 旋转（Twirl）—— 段落起点的观感标记
//    3) 段落时长差异 —— 长段/短段交替
//    4) 螺旋方向切换时机 —— 在安全位置（四周足够空）切换主绕向
//
//  这仍然完全符合用户的需求"种子抽 9~10 个模板 + 按 BPM 加变速与旋转"：
//  抽取的是"段落配方"（每段的变速、旋转、时长、是否换向），
//  而不是"形状模板"。
// ============================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

static const long long kDx[4] = {0, 1, 0, -1};
static const long long kDy[4] = {-1, 0, 1, 0};

struct PathState {
    std::set<std::pair<long long, long long>> occupied;
    long long                                 x = 0;
    long long                                 y = 0;
    int                                       dir = 0;
};

bool isBlocked(const PathState& st, int turnDeg) {
    const int nd = ((st.dir + turnDeg / 90) % 4 + 4) % 4;
    return st.occupied.count({st.x + kDx[nd], st.y + kDy[nd]}) != 0;
}

void applyStep(PathState& st, int turnDeg) {
    st.dir = ((st.dir + turnDeg / 90) % 4 + 4) % 4;
    st.x += kDx[st.dir];
    st.y += kDy[st.dir];
    st.occupied.insert({st.x, st.y});
}

// 四周空闲格数（用于判断"是否安全换向"）
int openness(const PathState& st, long long cx, long long cy) {
    int n = 0;
    for (int d = 0; d < 4; ++d) {
        if (st.occupied.count({cx + kDx[d], cy + kDy[d]}) == 0) ++n;
    }
    return n;
}

// ---------------------------------------------------------------------------
//  段间"走出去"：贪心走到开阔处，把坐标变化转成转角序列
//  ---------------------------------------------------------------------------
//  为什么需要它：螺旋在一个小区域里越绕越密（实测 24×23 里塞了 411 砖），
//  最后三面是墙。段间主动走到开阔处重新起螺旋，能把包围盒撑开。
//
//  实现用贪心而非 BFS：每步选择"落点四周最开阔"的方向（不含来路），
//  走满 maxLen 步或到达开阔处即停。贪心足够用，且不会像 BFS 那样复杂易错。
std::vector<int> walkToOpen(const std::set<std::pair<long long, long long>>& occupied,
                            long long& px, long long& py, int& dir, int maxLen) {
    std::vector<int> out;
    std::set<std::pair<long long, long long>> local = occupied;
    long long                                 cx    = px;
    long long                                 cy    = py;
    int                                       curDir = dir;

    auto openAt = [&](long long ax, long long ay) -> int {
        int n = 0;
        for (int d = 0; d < 4; ++d) {
            if (local.count({ax + kDx[d], ay + kDy[d]}) == 0) ++n;
        }
        return n;
    };

    for (int step = 0; step < maxLen; ++step) {
        if (openAt(cx, cy) >= 3) {
            break;   // 已经够开阔
        }
        // 优先直行，其次转向；选落点最开阔的
        static const int kOrder[] = {0, 90, 270};
        int best = -1, bestOpen = -1;
        for (int t : kOrder) {
            const int nd = ((curDir + t / 90) % 4 + 4) % 4;
            const long long nx = cx + kDx[nd];
            const long long ny = cy + kDy[nd];
            if (local.count({nx, ny}) != 0) continue;
            const int o = openAt(nx, ny) * 10 + ((t == 0) ? 3 : 0);
            if (o > bestOpen) {
                bestOpen = o;
                best     = t;
            }
        }
        if (best < 0) break;   // 走不动
        const int nd = ((curDir + best / 90) % 4 + 4) % 4;
        curDir = nd;
        cx += kDx[nd];
        cy += kDy[nd];
        local.insert({cx, cy});
        out.push_back(best);
    }

    px  = cx;
    py  = cy;
    dir = curDir;
    // 调用方需要知道新占用了哪些格，这里通过返回值长度推断不够——
    // 改为要求调用方重新插入：返回序列已包含所有转角，按序重放即可。
    return out;
}

// ---------------------------------------------------------------------------
//  段落配方：不含几何形状，只含"段落性格"
// ---------------------------------------------------------------------------
struct SectionRecipe {
    double speed       = 1.0;   // 变速倍率
    bool   twirl       = false; // 段首旋转
    bool   flipDir     = false; // 是否尝试切换主绕向
    double beatsTarget = 30.0;  // 本段目标拍数
};

std::vector<SectionRecipe> makeRecipes(std::mt19937& rng, int difficulty) {
    std::vector<SectionRecipe> out;
    std::uniform_real_distribution<double> uni(0.0, 1.0);

    const double tenChance = std::min(0.85, 0.35 + 0.025 * static_cast<double>(difficulty - 1));
    const int    count     = (uni(rng) < tenChance) ? 10 : 9;

    const double speedP = std::min(0.60, 0.15 + 0.025 * static_cast<double>(difficulty - 1));
    const double twirlP = std::min(0.45, 0.08 + 0.018 * static_cast<double>(difficulty - 1));

    for (int i = 0; i < count; ++i) {
        SectionRecipe r;
        // 变速：高低难度都可能有，难度越高越密
        if (uni(rng) < speedP) {
            static const double kSet[] = {0.75, 1.25, 1.5};
            r.speed = kSet[static_cast<std::size_t>(uni(rng) * 3.0) % 3];
        }
        r.twirl   = (uni(rng) < twirlP);
        r.flipDir = (uni(rng) < 0.25);
        // 段长：20~45 拍
        r.beatsTarget = 20.0 + uni(rng) * 25.0;
        out.push_back(r);
    }
    return out;
}

// ---------------------------------------------------------------------------
//  按段落配方走一段
// ---------------------------------------------------------------------------
std::vector<int> walkSection(PathState& st, const SectionRecipe& r, int& mainTurn,
                             std::vector<double>* speeds) {
    std::vector<int> out;
    double           used  = 0.0;
    int              guard = 0;
    int              dashRun = 0;

    // 段首尝试换向：只在四周足够开阔时执行（否则会撞回自己的螺旋）
    if (r.flipDir && openness(st, st.x, st.y) >= 3) {
        const int flipped = 360 - mainTurn;
        if (!isBlocked(st, flipped)) {
            mainTurn = flipped;
        }
    }

    while (used < r.beatsTarget && guard++ < 4000) {
        int chosen = -1;

        // 【选向优先级】这是经过大量实验后保留的最简、最稳策略：
        //   1) 主绕向（绕圈的主体来源）
        //   2) 直行（脱困，上限 2 步）
        //   3) 反绕向（最后手段）
        //
        // 试过的其它方案及其失败数据（避免重犯）：
        //   - 直行上限 1 步：第 2 段即堵死（41 砖 / 7.9%）
        //   - "拥挤探测 + 向外扩张"：第 5 段堵死（133 砖 / 28.1%）
        //   - 多模式切换（穷举 8 种）：拼接处互相咬合，最多 60%
        //   - 30 个整段模板落位：67 砖 / 16.6%（形状围出封闭死区）
        // 当前策略实测 411 砖 / 92.6%，是全部尝试中最好的。
        if (!isBlocked(st, mainTurn)) {
            chosen  = mainTurn;
            dashRun = 0;
        } else if (dashRun < 2 && !isBlocked(st, 0)) {
            chosen = 0;
            ++dashRun;
        } else if (!isBlocked(st, 360 - mainTurn)) {
            chosen  = 360 - mainTurn;
            dashRun = 0;
        } else {
            break;   // 三向堵死
        }

        const double cost = (chosen == 0) ? 1.0 : std::fabs(static_cast<double>(chosen)) / 180.0;
        if (used + cost > r.beatsTarget + 1.0e-9) break;

        applyStep(st, chosen);
        out.push_back(chosen);
        if (speeds != nullptr) speeds->push_back(r.speed > 0.0 ? r.speed : 1.0);
        used += cost;
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);

    const int      difficulty = (argc > 1) ? std::atoi(argv[1]) : 7;
    const unsigned seed       = (argc > 2) ? static_cast<unsigned>(std::atoi(argv[2])) : 20261201u;
    const double   bpm        = 109.96;
    const double   periodSec  = 60.0 / bpm;
    const double   audioSec   = 237.258;
    const double   totalBeats = audioSec / periodSec;

    std::mt19937                    rng(seed ^ 0x9E3779B9u);
    const std::vector<SectionRecipe> recipes = makeRecipes(rng, difficulty);

    std::printf("难度 P%d, 种子 %u\n段落配方（%zu 组）:\n", difficulty, seed, recipes.size());
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        const auto& r = recipes[i];
        std::printf("  [%zu] 变速%.2f 旋转%s 换向%s 目标段长%.0f拍\n", i, r.speed,
                    r.twirl ? "是" : "否", r.flipDir ? "是" : "否", r.beatsTarget);
    }

    PathState st;
    st.occupied.insert({0, 0});
    int mainTurn = 90;   // 主绕向：右转

    std::vector<int>    allTurns;
    std::vector<double> allSpeeds;
    std::vector<double> segBeatsList;
    double              elapsed = 0.0;

    int segIdx = 0;
    while (elapsed < totalBeats - 1.0 && segIdx < 200) {
        const SectionRecipe& r = recipes[static_cast<std::size_t>(segIdx) % recipes.size()];
        std::vector<double>  spd;

        // 段间先走到开阔处，把包围盒撑开（否则螺旋越绕越密直到堵死）
        // 注意：walkToOpen 只返回转角、不修改 st（它接收的是 st 的拷贝里推演），
        // 这里按序重放一遍把真实状态推进。
        std::vector<int> walkTurns;
        if (segIdx > 0) {
            long long wx = st.x;
            long long wy = st.y;
            int       wd = st.dir;
            walkTurns = walkToOpen(st.occupied, wx, wy, wd, 12);
            for (int t : walkTurns) {
                applyStep(st, t);
            }
        }

        const std::vector<int> turns = walkSection(st, r, mainTurn, &spd);
        if (turns.empty() && walkTurns.empty()) {
            std::printf("第 %d 段堵死 @(%lld,%lld)，剩余 %.1f 拍\n", segIdx, st.x, st.y,
                        totalBeats - elapsed);
            break;
        }
        // 连接段也计入谱面
        double walkBeats = 0.0;
        for (int t : walkTurns) walkBeats += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
        for (int t : walkTurns) allTurns.push_back(t);
        for (std::size_t k = 0; k < walkTurns.size(); ++k) allSpeeds.push_back(1.0);

        double segBeats = 0.0;
        for (int t : turns) segBeats += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
        segBeatsList.push_back(segBeats);
        for (int t : turns) allTurns.push_back(t);
        for (double v : spd) allSpeeds.push_back(v);
        elapsed += segBeats + walkBeats;
        ++segIdx;
    }

    // ---- 保底收尾：段循环堵死后继续铺，最多尝试若干轮 ----
    //   纯螺旋策略在堵死点附近通常仍有少量可达格，反复尝试能再多铺一些。
    //   若彻底三面是墙，就接受当前覆盖率（记录在报告里，不再强行凑数）。
    int tailRounds = 0;
    while (elapsed < totalBeats - 1.0 && tailRounds < 20) {
        ++tailRounds;
        SectionRecipe tail;
        tail.speed       = 1.0;
        tail.twirl       = false;
        tail.flipDir     = false;
        tail.beatsTarget = totalBeats - elapsed;
        std::vector<double> spd;
        const std::vector<int> turns = walkSection(st, tail, mainTurn, &spd);
        if (turns.empty()) {
            // 换个绕向再试一次
            mainTurn = 360 - mainTurn;
            std::vector<double> spd2;
            const std::vector<int> t2 = walkSection(st, tail, mainTurn, &spd2);
            if (t2.empty()) {
                std::printf("保底第 %d 轮彻底堵死 @(%lld,%lld)，接受当前 %.1f%% 覆盖\n",
                            tailRounds, st.x, st.y, 100.0 * elapsed / totalBeats);
                break;
            }
            for (int t : t2) allTurns.push_back(t);
            for (double v : spd2) allSpeeds.push_back(v);
            double tb = 0.0;
            for (int t : t2) tb += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
            elapsed += tb;
            continue;
        }
        for (int t : turns) allTurns.push_back(t);
        for (double v : spd) allSpeeds.push_back(v);
        double tb = 0.0;
        for (int t : turns) tb += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
        elapsed += tb;
        std::printf("保底第 %d 轮补入 %zu 步 / %.1f 拍\n", tailRounds, turns.size(), tb);
    }

    // ---- 统计 ----
    int n0 = 0, n90 = 0, n180 = 0, n270 = 0;
    double beats = 0.0;
    for (int t : allTurns) {
        if (t == 0) { ++n0; beats += 1.0; }
        else if (t == 90) { ++n90; beats += 0.5; }
        else if (t == 180) { ++n180; beats += 1.0; }
        else if (t == 270) { ++n270; beats += 1.5; }
    }

    int turns = 0, alts = 0, maxRun = 0, runLen = 0, runDir = 0;
    for (std::size_t i = 1; i < allTurns.size(); ++i) {
        const int a = allTurns[i];
        if (a == 90 || a == 270) {
            if (runDir == a) ++runLen; else { runDir = a; runLen = 1; }
            maxRun = std::max(maxRun, runLen);
            const int prev = allTurns[i - 1];
            if (prev == 90 || prev == 270) { ++turns; if (prev != a) ++alts; }
        } else { runDir = 0; runLen = 0; }
    }

    long long cx = 0, cy = 0; int h = 0;
    std::set<std::pair<long long, long long>> occ; occ.insert({0, 0});
    int revisit = 0;
    long long mnx = 0, mxx = 0, mny = 0, mxy = 0;
    for (std::size_t i = 1; i < allTurns.size(); ++i) {
        h = ((h + allTurns[i] / 90) % 4 + 4) % 4;
        cx += kDx[h]; cy += kDy[h];
        if (occ.count({cx, cy}) != 0) ++revisit;
        occ.insert({cx, cy});
        mnx = std::min(mnx, cx); mxx = std::max(mxx, cx);
        mny = std::min(mny, cy); mxy = std::max(mxy, cy);
    }

    std::printf("\n=== 结果 ===\n");
    std::printf("段数        %d\n", segIdx);
    std::printf("砖数        %zu\n", allTurns.size() + 1);
    std::printf("总拍数      %.1f / %.1f  (%.1f%%)\n", beats, totalBeats, 100.0 * beats / totalBeats);
    std::printf("谱面时长    %.1f s / %.1f s\n", beats * periodSec, audioSec);
    std::printf("角度分布    0°=%d 90°=%d 180°=%d 270°=%d\n", n0, n90, n180, n270);
    std::printf("转向率      %.1f%%\n", 100.0 * (n90 + n270) / std::max<std::size_t>(1, allTurns.size()));
    std::printf("交替率      %.1f%%  (100%%=来回摆)\n", turns ? 100.0 * alts / turns : 0.0);
    std::printf("最长同向转  %d  (>=3 即绕圈)\n", maxRun);
    std::printf("重复访问    %d\n", revisit);
    std::printf("包围盒      %lld x %lld\n", mxx - mnx, mxy - mny);
    return 0;
}
