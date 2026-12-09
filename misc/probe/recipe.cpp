// ============================================================================
//  misc/probe/recipe.cpp  -  原型验证"段落配方"方案
//  ---------------------------------------------------------------------------
//  背景：整段模板落位在几何上走不通——任何非平凡形状都会围出封闭死区，
//        行星画完形状就困死（实测只能铺 67 格）。而最小原语"一直同向转、
//        撞墙换向"可以无限稳定铺满（5000 步不断）。
//
//  本原型验证：把"种子选样"从"选整段形状"改为"选段落配方"：
//    - 每段配方 = 绕向(R/L) + 臂长序列 + 变速倍率 + 是否有旋转
//    - 每段用贪心绕圈实现：沿臂长序列走，撞墙就自适应（换向或提前转弯）
//    - 臂长序列决定"绕多密"：臂短 = 碎步密集，臂长 = 直行冲刺
//
//  验证目标：能铺满全曲、无堵死、有绕圈感（连续同向转 >= 3）、有变速旋转。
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

constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------------------
//  段落配方：一段的"形状性格"
// ---------------------------------------------------------------------------
struct Recipe {
    bool             rightTurn = true;      // 主绕向：true 右旋 / false 左旋
    std::vector<int> arms;                  // 臂长序列（两次转弯间走几格直行）
    double           speed     = 1.0;       // 变速倍率
    bool             twirl     = false;     // 段首是否加一圈转子
};

// ---------------------------------------------------------------------------
//  种子生成配方库：抽 9~10 组段落配方
// ---------------------------------------------------------------------------
//  臂长模式决定观感：
//    - 递增  1,1,2,2,3,3...   方形螺旋（不断扩大的漩涡）
//    - 恒定  1,1,1,1...       密集方框
//    - 长短  3,1,3,1...       节奏感强的锯齿
//    - 冲刺  5,5,5,5...       长直线冲刺
//    - 递减  4,3,3,2,2,1...   收敛螺旋
std::vector<Recipe> makeRecipes(std::mt19937& rng, int difficulty) {
    std::vector<Recipe> out;
    std::uniform_real_distribution<double> uni(0.0, 1.0);

    // 抽取 9 或 10 组，难度越高越可能抽 10
    const double tenChance = std::min(0.85, 0.35 + 0.025 * static_cast<double>(difficulty - 1));
    const int    count = (uni(rng) < tenChance) ? 10 : 9;

    // 高难度偏向短臂（碎步密集），低难度偏向长臂（好读）
    const double denseBias = std::min(1.0, static_cast<double>(difficulty - 1) / 19.0);

    for (int i = 0; i < count; ++i) {
        Recipe r;
        r.rightTurn = (uni(rng) < 0.7);   // 右转偏置 70%，与既有口径一致

        // 臂长模式：0 递增 / 1 恒定 / 2 长短 / 3 冲刺 / 4 递减
        //
        // 【关键约束】臂长序列必须总体递增，否则螺旋会由外向内收拢，
        // 最后把行星困在中心再也出不来（实测：递减配方走完即三向堵死，
        // 第二段一开始就 0 步可走）。
        // 纯"一直同向转"之所以能铺 5000 格不断，正是因为它等价于
        // 递增螺旋——路径始终向外扩张，永远不会自我封闭。
        static const int kPatternCount = 4;
        int pat = static_cast<int>(uni(rng) * kPatternCount) % kPatternCount;
        // 高难度减少冲刺模式、增加碎步
        if (denseBias > 0.6 && pat == 3) pat = 1;

        const int baseLen = std::max(1, static_cast<int>(std::lround(3.0 - 1.5 * denseBias)));
        const int reps    = 4 + static_cast<int>(uni(rng) * 4.0);   // 4~7 条臂

        switch (pat) {
            case 0:   // 递增螺旋：1,1,2,2,3,3...（最稳定，向外扩张）
                for (int k = 0; k < reps; ++k) r.arms.push_back(1 + k / 2);
                break;
            case 1:   // 恒定短臂：baseLen 重复（密集方框，仍向外）
                for (int k = 0; k < reps; ++k) r.arms.push_back(baseLen);
                break;
            case 2:   // 长短交替但整体上行
                for (int k = 0; k < reps; ++k) r.arms.push_back((k % 2 == 0) ? 1 : baseLen + 1 + k / 2);
                break;
            default:  // 长臂冲刺（直行多，仍递增）
                for (int k = 0; k < reps; ++k) r.arms.push_back(2 + k / 2);
                break;
        }

        // 变速：约 40% 的段带变速；倍率按难度取
        if (uni(rng) < 0.40) {
            static const double kSet[] = {0.75, 1.25, 1.5};
            r.speed = kSet[static_cast<std::size_t>(uni(rng) * 3.0) % 3];
        }
        // 旋转：约 30% 的段首加转子
        r.twirl = (uni(rng) < 0.30);
        out.push_back(r);
    }
    return out;
}

// ---------------------------------------------------------------------------
//  按配方走一段：贪心绕圈 + 撞墙自适应
// ---------------------------------------------------------------------------
struct PathState {
    std::set<std::pair<long long, long long>> occupied;
    long long                                 x = 0;
    long long                                 y = 0;
    int                                       dir = 0;   // 0 上 / 1 右 / 2 下 / 3 左
};

static const long long kDx[4] = {0, 1, 0, -1};
static const long long kDy[4] = {-1, 0, 1, 0};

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

//  返回本段实际走的转角序列
//
//  【关键设计：为什么不能"转一次走几步"】
//  实测：把臂长当作"转弯之间走几格直行"会让路径在局部绕成闭合矩形，
//  几步之内就把行星封死在中心（段 0 走 15 步即三向堵死，段 1 一步都走不了）。
//  而纯"一直同向转"能铺 5000 格不断——因为每转一次就换方向，螺旋不断向外扩张，
//  永远不会自我闭合。
//
//  因此本实现改为"螺旋扩张 + 周期性冲刺"：
//    - 主体：一直同向转（等价于每格都转 90°，形成不断扩大的方形螺旋）
//    - 冲刺：每绕满 spiralTurns 次（即大致扩张一圈后），才走一段直行
//      此时行星位于螺旋外圈，直行不会撞上自己，观感上出现"长直线"
//  直行段的长度由臂长配方控制，绕向由配方控制。
std::vector<int> walkRecipe(PathState& st, const Recipe& r, double budgetBeats,
                            double periodSec, std::vector<double>* speeds) {
    std::vector<int> out;
    const int        mainTurn = r.rightTurn ? 90 : 270;
    const int        backTurn = 360 - mainTurn;

    double      usedBeats = 0.0;
    int         spiralStep = 0;      // 自上次冲刺以来转了几次
    int         dashLeft   = 0;      // 当前冲刺还剩几格
    std::size_t armIdx     = 0;

    // 每绕满 4 次转（大致一圈）就允许一次冲刺
    const int turnsPerDash = 4;

    int guard = 0;
    while (usedBeats < budgetBeats && guard++ < 8000) {
        int chosen = 0;

        if (dashLeft > 0 && !isBlocked(st, 0)) {
            // ---- 冲刺中：继续直行 ----
            chosen = 0;
            --dashLeft;
        } else if (!isBlocked(st, mainTurn)) {
            // ---- 主体：同向转（绕圈）----
            chosen = mainTurn;
            ++spiralStep;
            // 绕满一圈后，按配方安排一次冲刺
            if (spiralStep >= turnsPerDash && dashLeft == 0) {
                const int arm = r.arms[armIdx % r.arms.size()];
                if (arm > 0) {
                    dashLeft = std::min(arm, 4);   // 冲刺长度上限 4，避免冲出太远
                    ++armIdx;
                }
                spiralStep = 0;
            }
        } else if (!isBlocked(st, backTurn)) {
            // 主绕向撞墙：反向绕（保持在边界内扩张）
            chosen = backTurn;
        } else if (!isBlocked(st, 0)) {
            chosen = 0;   // 两向都撞：直行脱困
        } else {
            std::printf("    [诊断] 三向堵死 @(%lld,%lld) 朝向%d, 已走%.1f/%.1f拍, 步数%zu\n",
                        st.x, st.y, st.dir, usedBeats, budgetBeats, out.size());
            break;
        }

        // ---- 时间预算核对 ----
        const double costBeats =
            (chosen == 0) ? 1.0 : std::fabs(static_cast<double>(chosen)) / 180.0;
        const double mult = (r.speed > 0.0) ? r.speed : 1.0;
        if ((usedBeats + costBeats) / mult > budgetBeats / mult + 1.0e-9) {
            break;   // 本段预算用尽
        }

        applyStep(st, chosen);
        out.push_back(chosen);
        if (speeds != nullptr) {
            speeds->push_back(mult);
        }
        usedBeats += costBeats;
        (void)periodSec;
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
    const double   totalBeats = audioSec / periodSec;   // ≈433.8 拍

    std::mt19937 rng(seed ^ 0x9E3779B9u);
    const std::vector<Recipe> recipes = makeRecipes(rng, difficulty);

    std::printf("难度 P%d, 种子 %u\n", difficulty, seed);
    std::printf("配方库（%zu 组）:\n", recipes.size());
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        const Recipe& r = recipes[i];
        std::printf("  [%zu] 绕向%s 臂长{", i, r.rightTurn ? "右" : "左");
        for (std::size_t k = 0; k < r.arms.size(); ++k) {
            std::printf("%s%d", k ? "," : "", r.arms[k]);
        }
        std::printf("} 变速%.2f 旋转%s\n", r.speed, r.twirl ? "是" : "否");
    }

    // ---- 按配方铺满全曲 ----
    PathState st;
    st.occupied.insert({0, 0});

    // 段数：每段约 30 拍，总段数 ≈ 总拍数 / 30
    const int    segCount = std::max(6, static_cast<int>(std::lround(totalBeats / 30.0)));
    const double perSeg   = totalBeats / static_cast<double>(segCount);

    std::vector<int>    allTurns;
    std::vector<double> allSpeeds;
    double              elapsedBeats = 0.0;

    for (int s = 0; s < segCount; ++s) {
        const Recipe& r = recipes[static_cast<std::size_t>(s) % recipes.size()];
        std::vector<int>    turns;
        std::vector<double> spd;
        turns = walkRecipe(st, r, perSeg, periodSec, &spd);
        double segBeatsDbg = 0.0;
        for (int t : turns) segBeatsDbg += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
        std::printf("  段%d: 配方%zu, 走%zu步 %.1f拍, 终点(%lld,%lld)朝向%d\n",
                    s, static_cast<std::size_t>(s) % recipes.size(), turns.size(), segBeatsDbg,
                    st.x, st.y, st.dir);
        if (turns.empty()) {
            std::printf("第 %d 段无产出，中止\n", s);
            break;
        }
        for (int t : turns) allTurns.push_back(t);
        for (double v : spd) allSpeeds.push_back(v);
        // 每段实际消耗拍数
        double segBeats = 0.0;
        for (int t : turns) segBeats += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
        elapsedBeats += segBeats;
        if (elapsedBeats >= totalBeats - 1.0) {
            std::printf("第 %d 段后拍数已够\n", s);
            break;
        }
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

    // 交替率与最长同向串
    int turns = 0, alts = 0, maxRun = 0, runLen = 0, runDir = 0;
    for (std::size_t i = 1; i < allTurns.size(); ++i) {
        const int a = allTurns[i];
        if (a == 90 || a == 270) {
            if (runDir == a) ++runLen;
            else { runDir = a; runLen = 1; }
            maxRun = std::max(maxRun, runLen);
            const int prev = allTurns[i - 1];
            if (prev == 90 || prev == 270) {
                ++turns;
                if (prev != a) ++alts;
            }
        } else {
            runDir = 0;
            runLen = 0;
        }
    }

    // 自交与重复访问
    long long cx = 0, cy = 0;
    int       h  = 0;
    std::set<std::pair<long long, long long>> occ;
    occ.insert({0, 0});
    int revisit = 0;
    long long mnx = 0, mxx = 0, mny = 0, mxy = 0;
    for (std::size_t i = 1; i < allTurns.size(); ++i) {
        h = ((h + allTurns[i] / 90) % 4 + 4) % 4;
        cx += kDx[h];
        cy += kDy[h];
        if (occ.count({cx, cy}) != 0) ++revisit;
        occ.insert({cx, cy});
        mnx = std::min(mnx, cx); mxx = std::max(mxx, cx);
        mny = std::min(mny, cy); mxy = std::max(mxy, cy);
    }

    int speedSegs = 0, twirlSegs = 0;
    for (const auto& r : recipes) {
        if (r.speed != 1.0) ++speedSegs;
        if (r.twirl) ++twirlSegs;
    }

    std::printf("\n=== 结果 ===\n");
    std::printf("砖数        %zu\n", allTurns.size() + 1);
    std::printf("总拍数      %.1f / %.1f  (%.1f%%)\n", beats, totalBeats, 100.0 * beats / totalBeats);
    std::printf("谱面时长    %.1f s / %.1f s\n", beats * periodSec, audioSec);
    std::printf("角度分布    0°=%d 90°=%d 180°=%d 270°=%d\n", n0, n90, n180, n270);
    std::printf("转向率      %.1f%%\n", 100.0 * (n90 + n270 + n180) / std::max<std::size_t>(1, allTurns.size()));
    std::printf("交替率      %.1f%%  (100%%=来回摆)\n", turns ? 100.0 * alts / turns : 0.0);
    std::printf("最长同向转  %d  (>=3 即绕圈)\n", maxRun);
    std::printf("重复访问    %d\n", revisit);
    std::printf("包围盒      %lld x %lld\n", mxx - mnx, mxy - mny);
    std::printf("变速段      %d / %zu\n", speedSegs, recipes.size());
    std::printf("旋转段      %d / %zu\n", twirlSegs, recipes.size());
    return 0;
}
