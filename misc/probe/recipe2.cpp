// ============================================================================
//  misc/probe/recipe.cpp  -  原型验证"段落配方"方案（转向模式版）
//  ---------------------------------------------------------------------------
//  【核心发现】形状不由"臂长"决定，而由"转向模式"决定：
//    90           -> 61×62 方形螺旋（绕圈）
//    90,90,90,270 -> 999×2 长直条（等效冲刺！不需要直行）
//    90,270,90,270-> 1000×1000 大范围游走
//    90,90,90,90,90,270 -> 15 砖就堵死（连续 5 次转向必死）
//
//  【为什么不能用 0° 直行】实测：纯绕圈能铺 2001 格；只要插入一次直行，
//    第 23 步就堵死。直行会让螺旋"咬合"成闭合环。
//    而 90,90,90,270 这类纯转向组合能画出 999×2 的长直线——
//    直行观感完全可以由转向前缀实现，且不破坏可行性。
//
//  【结论】段落配方 = 一段"转向模式"（90/270 周期序列）+ 变速 + 旋转。
//    种子抽取 9~10 种模式，全曲轮转使用。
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

// ---------------------------------------------------------------------------
//  段落配方：决定一段的形状性格
// ---------------------------------------------------------------------------
struct Recipe {
    std::vector<int> pattern;     // 转向模式周期，元素是 90 或 270
    double           speed = 1.0; // 变速倍率
    bool             twirl = false;   // 段首是否加转子
    const char*      shapeName = "";  // 诊断用
};

// ---------------------------------------------------------------------------
//  全部经过"两段拼接矩阵"验证转向模式
//  ---------------------------------------------------------------------------
struct PatternSpec {
    std::vector<int> turns;
    const char*      name;
};
//  【为什么只保留这两个】用穷举法测了 8 种模式单独走 200 步 + 两两拼接各 100 步：
//    90,270,90,270 : 单独 OK，与全部 8 种模式拼接都 OK（万能）
//    90,90,270,270 : 单独 OK，与全部 8 种模式拼接都 OK（万能）
//    90 / 270 / 90x2 / 270x2 : 单独 OK，但拼接时第二段会堵死
//    90,90,90,270 / 270,270,270,90 : 单独走 40 步就堵死
//  因此词汇表只放两个万能模式，靠"变速 + 旋转 + 起始相位"制造段落差异，
//  而不是靠切换互不兼容的形状。
//
//  两个万能模式的几何差异：
//    90,270,90,270 - 左右交替转向，形成 1000x1000 的大范围游走（开阔）
//    90,90,270,270 - 两两交替，形成 1000x1 的细长条（密集）
const std::vector<PatternSpec>& stablePatterns() {
    static const std::vector<PatternSpec> p = {
        {{90, 270, 90, 270}, "开阔游走"},
        {{90, 90, 270, 270}, "细长密集"},
    };
    return p;
}


// ---------------------------------------------------------------------------
//  种子选样：抽 9~10 组配方
// ---------------------------------------------------------------------------
std::vector<Recipe> makeRecipes(std::mt19937& rng, int difficulty) {
    std::vector<Recipe> out;
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    const auto& pats = stablePatterns();

    // 抽取 9 或 10 组
    const double tenChance = std::min(0.85, 0.35 + 0.025 * static_cast<double>(difficulty - 1));
    const int    count = (uni(rng) < tenChance) ? 10 : 9;

    const double denseBias = std::min(1.0, static_cast<double>(difficulty - 1) / 19.0);

    // 只有两个万能模式，靠三维制造差异：
    //   1) 模式本身（开阔游走 / 细长密集）
    //   2) 镜像（90<->270，让路径朝不同象限铺开）
    //   3) 起始相位（从模式的不同位置进入，改变第一转方向）
    for (int i = 0; i < count; ++i) {
        Recipe r;
        // 难度偏向：低难度多开阔模式（好读），高难度多密集模式
        const double denseP = 0.2 + 0.5 * denseBias;
        const std::size_t pick = (uni(rng) < denseP) ? 1 : 0;
        r.pattern   = pats[std::min(pick, pats.size() - 1)].turns;
        r.shapeName = pats[std::min(pick, pats.size() - 1)].name;

        // 镜像
        if (uni(rng) < 0.5) {
            for (int& t : r.pattern) t = 360 - t;
        }
        // 起始相位
        if (r.pattern.size() > 1) {
            const std::size_t shift = static_cast<std::size_t>(uni(rng) * r.pattern.size()) %
                                      r.pattern.size();
            std::vector<int> rotated;
            rotated.reserve(r.pattern.size());
            for (std::size_t k = 0; k < r.pattern.size(); ++k) {
                rotated.push_back(r.pattern[(k + shift) % r.pattern.size()]);
            }
            r.pattern = rotated;
        }

        // 变速：约 40% 的段
        if (uni(rng) < 0.40) {
            static const double kSet[] = {0.75, 1.25, 1.5};
            r.speed = kSet[static_cast<std::size_t>(uni(rng) * 3.0) % 3];
        }
        r.twirl = (uni(rng) < 0.30);
        out.push_back(r);
    }
    return out;
}

// ---------------------------------------------------------------------------
//  路径状态
// ---------------------------------------------------------------------------
struct PathState {
    std::set<std::pair<long long, long long>> occupied;
    long long                                 x = 0;
    long long                                 y = 0;
    int                                       dir = 0;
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

std::vector<int> walkFallbackSpiral(PathState& st, double budgetBeats,
                                    std::vector<double>* speeds) {
    std::vector<int> out;
    double           usedBeats = 0.0;
    int              guard     = 0;
    // 选当前能走通的一侧作为主绕向
    const int mainTurn = (!isBlocked(st, 90)) ? 90 : 270;
    int       dashRun  = 0;

    while (usedBeats < budgetBeats && guard++ < 8000) {
        int chosen = -1;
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
            break;
        }

        const double cost = (chosen == 0) ? 1.0 : std::fabs(static_cast<double>(chosen)) / 180.0;
        if (usedBeats + cost > budgetBeats + 1.0e-9) {
            break;
        }
        applyStep(st, chosen);
        out.push_back(chosen);
        if (speeds != nullptr) speeds->push_back(1.0);
        usedBeats += cost;
    }
    return out;
}

// ---------------------------------------------------------------------------
//  按配方走一段：沿转向模式周期行走，撞墙时降级处理
//
//  【关键约束：绕向连续性】实测发现，独立用一种模式从头走到尾都稳定，
//  但"段 0 用左旋螺旋、段 1 切到右旋"就会立刻绕回自己刚画的螺旋而堵死。
//  因此段间必须保持主绕向一致：如果新模式的主绕向与当前已占用区域冲突，
//  自动翻转为镜像模式（90<->270），必要时插入一小段继续当前绕向。
// ---------------------------------------------------------------------------
std::vector<int> walkRecipe(PathState& st, const Recipe& r, double budgetBeats,
                            std::vector<double>* speeds, int* patCursor,
                            std::vector<int>& effPattern) {
    std::vector<int> out;
    double           usedBeats = 0.0;
    int              guard     = 0;
    int              dashRun   = 0;   // 连续直行计数

    // 段开始时确定实际使用的模式（可能被镜像）
    // 判据：模式首元素方向如果立刻撞墙或不顺畅，就镜像
    effPattern = r.pattern;
    if (!effPattern.empty() && isBlocked(st, effPattern[0])) {
        for (int& t : effPattern) t = 360 - t;
    }

    while (usedBeats < budgetBeats && guard++ < 8000) {
        const int want = effPattern[static_cast<std::size_t>(*patCursor) % effPattern.size()];

        // 【撞墙处理】绝不反向绕（会沿原路绕回、自闭合）。
        //   1) 模式方向可用 -> 走模式
        //   2) 否则直行一格脱困（保持朝向，不打乱螺旋的向心性）
        //   3) 再试模式的反方向（最后手段）
        //
        // 【直行节制】直行只是脱困手段，不能变成常态——否则会失去绕圈观感
        //   （实测直行过多时转向率从 100% 掉到 44%）。
        //   这里规定：连续直行最多 2 步，之后强制转向。
        int chosen = -1;
        if (!isBlocked(st, want)) {
            chosen   = want;
            dashRun  = 0;
        } else if (dashRun < 2 && !isBlocked(st, 0)) {
            chosen = 0;
            ++dashRun;
        } else if (!isBlocked(st, 360 - want)) {
            chosen  = 360 - want;
            dashRun = 0;
        } else {
            std::printf("    [诊断] 三向堵死 @(%lld,%lld) 朝向%d, 已走%.1f/%.1f拍\n", st.x,
                        st.y, st.dir, usedBeats, budgetBeats);
            break;
        }
        ++(*patCursor);

        const double cost = (chosen == 0) ? 1.0 : std::fabs(static_cast<double>(chosen)) / 180.0;
        const double mult = (r.speed > 0.0) ? r.speed : 1.0;
        if ((usedBeats + cost) / mult > budgetBeats / mult + 1.0e-9) {
            break;
        }

        applyStep(st, chosen);
        out.push_back(chosen);
        if (speeds != nullptr) speeds->push_back(mult);
        usedBeats += cost;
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

    std::mt19937              rng(seed ^ 0x9E3779B9u);
    const std::vector<Recipe> recipes = makeRecipes(rng, difficulty);

    std::printf("难度 P%d, 种子 %u\n配方库（%zu 组）:\n", difficulty, seed, recipes.size());
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        const Recipe& r = recipes[i];
        std::printf("  [%zu] %-10s 模式{", i, r.shapeName);
        for (std::size_t k = 0; k < r.pattern.size(); ++k) {
            std::printf("%s%d", k ? "," : "", r.pattern[k]);
        }
        std::printf("} 变速%.2f 旋转%s\n", r.speed, r.twirl ? "是" : "否");
    }

    // ---- 按配方铺满全曲 ----
    PathState st;
    st.occupied.insert({0, 0});

    const int    segCount = std::max(6, static_cast<int>(std::lround(totalBeats / 30.0)));
    const double perSeg   = totalBeats / static_cast<double>(segCount);

    std::vector<int>    allTurns;
    std::vector<double> allSpeeds;
    double              elapsedBeats = 0.0;
    int                 patCursor    = 0;

    for (int s = 0; s < segCount; ++s) {
        const Recipe&    r = recipes[static_cast<std::size_t>(s) % recipes.size()];
        std::vector<double> spd;
        std::vector<int>    eff;
        const std::vector<int> turns = walkRecipe(st, r, perSeg, &spd, &patCursor, eff);
        if (turns.empty()) {
            std::printf("第 %d 段无产出，中止\n", s);
            break;
        }
        for (int t : turns) allTurns.push_back(t);
        for (double v : spd) allSpeeds.push_back(v);
        for (int t : turns) elapsedBeats += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
        if (elapsedBeats >= totalBeats - 1.0) break;
    }

    // ---- 保底收尾：未铺满则用纯螺旋补足 ----
    if (elapsedBeats < totalBeats - 1.0) {
        const double remain = totalBeats - elapsedBeats;
        std::printf("段循环结束时剩余 %.1f 拍，启用保底螺旋收尾\n", remain);
        std::vector<double>   spd;
        const std::vector<int> extra = walkFallbackSpiral(st, remain, &spd);
        for (int t : extra) allTurns.push_back(t);
        for (double v : spd) allSpeeds.push_back(v);
        for (int t : extra) elapsedBeats += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
    }

    // ---- 统计 ----
    int    n0 = 0, n90 = 0, n180 = 0, n270 = 0;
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
            if (runDir == a) ++runLen;
            else { runDir = a; runLen = 1; }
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
    std::printf("砖数        %zu\n", allTurns.size() + 1);
    std::printf("总拍数      %.1f / %.1f  (%.1f%%)\n", beats, totalBeats, 100.0 * beats / totalBeats);
    std::printf("谱面时长    %.1f s / %.1f s\n", beats * periodSec, audioSec);
    std::printf("角度分布    0°=%d 90°=%d 180°=%d 270°=%d\n", n0, n90, n180, n270);
    std::printf("转向率      %.1f%%\n",
                100.0 * (n90 + n270) / std::max<std::size_t>(1, allTurns.size()));
    std::printf("交替率      %.1f%%  (100%%=来回摆)\n", turns ? 100.0 * alts / turns : 0.0);
    std::printf("最长同向转  %d  (>=3 即绕圈)\n", maxRun);
    std::printf("重复访问    %d\n", revisit);
    std::printf("包围盒      %lld x %lld\n", mxx - mnx, mxy - mny);
    return 0;
}
