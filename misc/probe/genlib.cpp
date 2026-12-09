// ============================================================================
//  misc/probe/genlib.cpp  -  程序生成 30 个形状模板，只输出验证通过的
//  ---------------------------------------------------------------------------
//  为什么必须程序生成：首版手推的 8 个模板里 4 个会撞到自己（如"阶梯"走两步
//  就绕回原处）。手推转角序列极易出错，尤其是"看起来对但实际自交"的情况。
//
//  本程序用构造法生成 6 个形状族，每个候选都跑一遍自交检测：
//    路径从 (0,0) 朝向朝上出发，逐个转角前进一格；
//    若某步落点已经走过 => 自交 => 淘汰。
//
//  输出：可直接粘进 ChartTemplate.h 的 C++ 初始化列表。
// ============================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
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

struct Shape {
    std::string      name;
    std::vector<int> turns;
};

// ---- 几何验证：路径自身不自交 ----
bool selfConsistent(const std::vector<int>& turns) {
    long long x = 0, y = 0;
    int       h = 0;   // 0 上 / 1 右 / 2 下 / 3 左
    static const long long dxs[4] = {0, 1, 0, -1};
    static const long long dys[4] = {-1, 0, 1, 0};
    std::set<std::pair<long long, long long>> occ;
    occ.insert({0, 0});
    for (int t : turns) {
        if (t != 0 && t != 90 && t != 270) return false;
        h = ((h + t / 90) % 4 + 4) % 4;
        x += dxs[h];
        y += dys[h];
        if (occ.count({x, y}) != 0) {
            return false;   // 自交
        }
        occ.insert({x, y});
    }
    return true;
}

// ---- 出口通畅性：终点必须有足够出路，且不能紧邻起点 ----
//
// 这是模板能否"接续"的关键判据。教训来自实测：
//   闭合/近闭合的模板（方环、回字）走完后终点紧贴起点，下一个模板的第一步
//   往往正好指回刚走过的路径，第 2 段就截断、第 4 段起全部兜底、
//   第 11 段三向堵死，覆盖只有 16.7%。
// 判据：
//   1) 终点四周至少 2 个方向空闲（1 个不够，容易被下一段立刻撞上）
//   2) 终点不能与起点相邻（相邻说明形状闭合了，出口被自己堵住）
bool hasOpenExit(const std::vector<int>& turns) {
    long long x = 0, y = 0;
    int       h = 0;
    static const long long dxs[4] = {0, 1, 0, -1};
    static const long long dys[4] = {-1, 0, 1, 0};
    std::set<std::pair<long long, long long>> occ;
    occ.insert({0, 0});
    for (int t : turns) {
        h = ((h + t / 90) % 4 + 4) % 4;
        x += dxs[h];
        y += dys[h];
        occ.insert({x, y});
    }
    int exits = 0;
    for (int d = 0; d < 4; ++d) {
        if (occ.count({x + dxs[d], y + dys[d]}) == 0) ++exits;
    }
    // 终点到起点的曼哈顿距离
    const long long dist = std::llabs(x) + std::llabs(y);
    return exits >= 2 && dist >= 2;
}

// ---- 拍数：0°=1 拍、90°=0.5 拍、270°=1.5 拍 ----
double beats(const std::vector<int>& turns) {
    double b = 0.0;
    for (int t : turns) b += (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
    return b;
}

// ---- 由"步序列"构造转角：先转 turn，再前进 steps[i] 格 ----
std::vector<int> bySteps(const std::vector<int>& steps, int turn) {
    std::vector<int> r;
    for (int s : steps) {
        r.push_back(turn);
        for (int k = 0; k < s; ++k) r.push_back(0);
    }
    return r;
}

// ---- 镜像：90 <-> 270 ----
std::vector<int> mirror(const std::vector<int>& turns) {
    std::vector<int> r = turns;
    for (int& t : r) {
        if (t == 90) t = 270;
        else if (t == 270) t = 90;
    }
    return r;
}

std::vector<Shape> g_all;

void add(const std::string& name, const std::vector<int>& turns) {
    if (turns.empty()) return;
    if (!selfConsistent(turns)) {
        std::printf("// [淘汰] %s 自交\n", name.c_str());
        return;
    }
    if (!hasOpenExit(turns)) {
        std::printf("// [淘汰] %s 出口不畅（终点封死或紧贴起点）\n", name.c_str());
        return;
    }
    g_all.push_back({name, turns});
}

void addPair(const std::string& base, const std::vector<int>& turns) {
    add(base + "_R", turns);
    add(base + "_L", mirror(turns));
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);

    // ================= 族 1：方环（开放版，绕圈但不停口）=================
    //  关键设计：走三条边形成"匚"字形，然后**向外延伸**而不是收口。
    //  闭合的方环终点会紧贴起点，把下一步方向堵死（实测导致第 2 段就截断）。
    //  开放版保留"连续 3 次同向转弯"的绕圈观感，同时终点朝外，可直接接续。
    for (int n : {3, 4, 5}) {
        std::vector<int> steps;
        for (int e = 0; e < 3; ++e) steps.push_back(n - 1);
        // 不收第四条边，改为向外伸出一段（直行），让终点远离起点
        std::vector<int> t = bySteps(steps, 90);
        for (int i = 0; i < 2; ++i) t.push_back(0);   // 向外伸出 2 格
        char nm[32];
        std::snprintf(nm, sizeof(nm), "方环%d", n);
        addPair(nm, t);
    }

    // ================= 族 2：螺旋（边长递进）=================
    for (int layers : {3, 4}) {
        std::vector<int> steps;
        for (int k = 1; k <= layers; ++k) {
            steps.push_back(k);
            steps.push_back(k);
        }
        char nm[32];
        std::snprintf(nm, sizeof(nm), "螺旋%d", layers);
        addPair(nm, bySteps(steps, 90));
    }

    // ================= 族 3：冲刺（长直 + 折返）=================
    for (int run : {4, 6}) {
        std::vector<int> t;
        for (int i = 0; i < run; ++i) t.push_back(0);   // 冲 run-1 格
        t.push_back(90);
        t.push_back(0);
        t.push_back(90);
        for (int i = 0; i < run - 1; ++i) t.push_back(0);   // 回冲
        char nm[32];
        std::snprintf(nm, sizeof(nm), "冲刺%d", run);
        addPair(nm, t);
    }

    // ================= 族 4：回字（外环套内环）=================
    //  正确构造：外框走三条边后，用一条短边拐进内部，再反向绕内框。
    //  关键是内框起点必须在外框留出的空位上。
    for (int outer : {5, 6}) {
        // 外框：三条边各 outer-1 格，形成 U 形开口朝上
        std::vector<int> steps;
        for (int e = 0; e < 3; ++e) steps.push_back(outer - 1);
        std::vector<int> t = bySteps(steps, 90);
        // 拐入内部：右转一次 + 走 1 格（进到内圈），再左转两次绕内框
        t.push_back(90);
        t.push_back(0);
        t.push_back(270);
        t.push_back(0);
        t.push_back(270);
        t.push_back(0);
        char nm[32];
        std::snprintf(nm, sizeof(nm), "回字%d", outer);
        addPair(nm, t);
    }

    // ================= 族 5：锯齿（紧凑往返，每段换行）=================
    //  交替右转/左转，但每次前进 2 格，并且偏移一格避免重叠
    for (int len : {2, 3}) {
        std::vector<int> t;
        for (int k = 0; k < 4; ++k) {
            t.push_back((k % 2 == 0) ? 90 : 270);   // 左右交替转
            for (int i = 0; i < len; ++i) t.push_back(0);
        }
        char nm[32];
        std::snprintf(nm, sizeof(nm), "锯齿%d", len);
        add(nm, t);
    }

    // ================= 族 6：阶梯（之字形斜走）=================
    //  正确构造：每次"右转 + 前进 k"，但相邻两次的前进方向相差 90°，
    //  路径沿对角线爬升。k 必须为 1 才不会跨过相邻行（否则自交）。
    //  为了让阶梯更长更有节奏，用"右转前进1、左转前进1"交替，
    //  这样会在两行之间来回但不重叠（因为每次都换到新一行）。
    for (int reps : {4, 6}) {
        std::vector<int> t;
        // 之字形：右转->前进1->左转->前进1->左转->前进1... 形成锯齿上升
        t.push_back(90);
        t.push_back(0);
        for (int i = 0; i < reps; ++i) {
            t.push_back(270);   // 左转
            t.push_back(0);     // 前进 1
            t.push_back(270);   // 再左转，形成 U 型折返
            t.push_back(0);
            t.push_back(90);    // 右转回到主方向
            t.push_back(0);
        }
        char nm[32];
        std::snprintf(nm, sizeof(nm), "阶梯%d", reps);
        add(nm, t);
    }

    // ================= 族 7：U 型折返（长直去 + 长直回）=================
    //  中间留一格偏移避免重叠：去程 n 格，右转 1 格，再右转，回程 n 格
    for (int n : {3, 5, 7}) {
        std::vector<int> t;
        for (int i = 0; i < n; ++i) t.push_back(0);   // 去程
        t.push_back(90);
        t.push_back(0);                                // 偏移一格
        t.push_back(90);
        for (int i = 0; i < n; ++i) t.push_back(0);   // 回程
        char nm[32];
        std::snprintf(nm, sizeof(nm), "U型%d", n);
        addPair(nm, t);
    }

    // ================= 族 8：紧凑三角（同向三转）=================
    //  三次同向转 + 短直行，形成三角轮廓，比方环更小巧
    for (int side : {2, 3}) {
        std::vector<int> t;
        for (int k = 0; k < 3; ++k) {
            t.push_back(90);
            const int len = (k == 2) ? side - 1 : side;   // 最后一条边收一格
            for (int i = 0; i < len; ++i) t.push_back(0);
        }
        char nm[32];
        std::snprintf(nm, sizeof(nm), "三角%d", side);
        addPair(nm, t);
    }

    // ================= 族 9：双圈（连续绕两个小方框）=================
    //  一个方框绕完直接接下一个，中间用一格直行隔开
    for (int side : {3, 4}) {
        std::vector<int> one = bySteps({side - 1, side - 1, side - 1}, 90);
        std::vector<int> t   = one;
        t.push_back(0);                        // 隔一格
        std::vector<int> two = bySteps({side - 1, side - 1, side - 1}, 90);
        t.insert(t.end(), two.begin(), two.end());
        char nm[32];
        std::snprintf(nm, sizeof(nm), "双圈%d", side);
        addPair(nm, t);
    }

    // ================= 输出 =================
    std::printf("// 共生成并验证通过 %zu 个模板\n", g_all.size());
    std::printf("    static const std::vector<ShapeTemplate> lib = {\n");
    for (const Shape& s : g_all) {
        std::printf("        {\"%s\", {", s.name.c_str());
        for (std::size_t i = 0; i < s.turns.size(); ++i) {
            std::printf("%s%d", (i == 0 ? "" : ","), s.turns[i]);
        }
        std::printf("}},   // %.1f 拍\n", beats(s.turns));
    }
    std::printf("    };\n");

    std::printf("\n// ---- 各模板拍数统计 ----\n");
    double tot = 0.0;
    for (const Shape& s : g_all) {
        std::printf("// %-10s %2zu 砖  %6.1f 拍\n", s.name.c_str(), s.turns.size(), beats(s.turns));
        tot += beats(s.turns);
    }
    std::printf("// 合计 %.1f 拍，平均 %.1f 拍\n", tot,
                g_all.empty() ? 0.0 : tot / static_cast<double>(g_all.size()));
    return 0;
}
