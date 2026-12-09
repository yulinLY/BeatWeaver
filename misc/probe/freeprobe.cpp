// ============================================================================
//  misc/probe/freeprobe.cpp  -  诊断 freeScore 是否会结构性惩罚"绕圈"
//  ---------------------------------------------------------------------------
//  疑问：形态库里的"螺旋/方形环绕"为什么从未生成？实测最长同向转弯恒为 1。
//  假设：freeScore 的主导项是"沿该方向连续未访问格数"。同向连续转会让路径
//        绕回自己附近 -> 前瞻变短 -> 分数低；左右交替摆每次都向外开拓新格
//        -> 前瞻最长 -> 分数永远更高。于是打分器结构性地选择了来回摆。
//  验证：构造几种典型局面，直接比较 turn-right 与 turn-left 的分数。
// ============================================================================
#include "BwCommon.h"
#include "ChartBuilder.h"

#include <cstdio>
#include <set>
#include <utility>
#include <vector>

namespace {

// 复刻 ChartBuilder 里的 freeScore：给定已访问集合、当前位置、当前朝向，
// 评估"向 deg 方向转过去"的分数
double freeScore(const std::set<std::pair<long long, long long>>& visited,
                 long long px, long long py, int baseDir, int deg, int lookAhead) {
    const int nd = (baseDir + deg / 90) % 4;
    long long sx = 0, sy = 0;
    {
        double dx = 0.0, dy = 0.0;
        bw::angleVector(nd * 90, dx, dy);
        sx = static_cast<long long>(dx);
        sy = static_cast<long long>(dy);
    }
    if (visited.count({px + sx, py + sy}) != 0) {
        return -1.0e9;
    }
    int freeCount = 0;
    for (int k = 1; k <= lookAhead; ++k) {
        if (visited.count({px + sx * k, py + sy * k}) != 0) break;
        ++freeCount;
    }
    const double tx = static_cast<double>(px + sx);
    const double ty = static_cast<double>(py + sy);
    return static_cast<double>(freeCount) * 1000.0 + std::sqrt(tx * tx + ty * ty) * 0.01;
}

void report(const char* label, const std::set<std::pair<long long, long long>>& visited,
            long long px, long long py, int baseDir, int lookAhead) {
    const double r = freeScore(visited, px, py, baseDir, 90, lookAhead);
    const double l = freeScore(visited, px, py, baseDir, 270, lookAhead);
    std::printf("%-34s 右转=%12.2f  左转=%12.2f  -> 选%s\n", label, r, l,
                (r >= l) ? "右转" : "左转");
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    const int lookAhead = 5;

    // 局面 A：开阔平地，当前位置 (0,0) 朝上。两侧都完全空白。
    // 预期：两者同分（对称）。决定哪个只看 >= 的偏向，与形态意图无关。
    {
        std::set<std::pair<long long, long long>> v;
        v.insert({0, 0});
        report("A 开阔平地（朝上，两侧全空）", v, 0, 0, 0, lookAhead);
    }

    // 局面 B：右侧被一道墙挡住，左侧开阔。
    // 预期：必须选左侧，否则撞墙。这是 freeScore 应有的职责。
    {
        std::set<std::pair<long long, long long>> v;
        v.insert({0, 0});
        for (int i = -3; i <= 8; ++i) v.insert({1, i});   // 右侧墙
        report("B 右侧有墙（朝上）", v, 0, 0, 0, lookAhead);
    }

    // 局面 C：正在绕圈途中——已经画了方形的三条边，现在该画第四条。
    // 路径：(0,0)->(0,-1)->(1,-1)->(1,-2)->(2,-2)，当前在 (2,-2) 朝右。
    // 若继续"向左转"(同向绕圈) 会走 (2,-3)，那是空的；
    // 若"向右转"(反向) 会走 (3,-2)，也是空的。
    // 两者前瞻长度相同 => freeScore 打平 => 全靠 >= 偏向决定，
    // 形态库里的螺旋意图因此被不起作用的平局规则吞掉。
    {
        std::set<std::pair<long long, long long>> v;
        const long long pts[5][2] = {{0, 0}, {0, -1}, {1, -1}, {1, -2}, {2, -2}};
        for (auto& p : pts) v.insert({p[0], p[1]});
        // 当前在 (2,-2)，朝右(1)；绕圈应继续左转(270)，反向是右转(90)
        report("C 方形绕圈途中（朝右）", v, 2, -2, 1, lookAhead);
    }

    // 局面 D：正是"来回摆"的典型局面——两侧都空，但内侧刚走过。
    // (0,0)->(0,-1) 现在朝上，左边 (=-1,-1) 空、右边 (=1,-1) 空，
    // 但 (-1,0) 这类内侧格子存在时，绕圈的左转会更快撞到已访问格。
    {
        std::set<std::pair<long long, long long>> v;
        // 走过一条往右的走廊
        for (int x = -4; x <= 0; ++x) v.insert({x, 0});
        v.insert({0, -1});   // 刚走上来
        report("D 走廊末端（朝上，内侧有历史）", v, 0, -1, 0, lookAhead);
    }

    std::printf("\n结论：平局时 >= 恒选 prefer，而 prefer 由形态决定；\n");
    std::printf("      但一旦两侧前瞻长度不同（绝大多数情况），形态意图就被完全忽略。\n");
    return 0;
}
