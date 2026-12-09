// ============================================================================
//  misc/probe/polyverify.cpp  -  验证多边形模板的几何正确性
//  ---------------------------------------------------------------------------
//  关键验证项：
//    1) 正 n 边形走 n 步后是否精确回到起点（闭合性）
//    2) 长时间行走是否堵死
//    3) 耗时（拍数）与角度是否匹配 |turn|/180
// ============================================================================
#include "BwCommon.h"
#include "ChartPolygon.h"

#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

// 走一个完整循环，返回终点与起点的距离（0 = 精确闭合）
double closureError(const bw::PolygonTemplate& t) {
    bw::PolyState st;
    st.occupied.insert({0, 0});
    const std::vector<double> cycle = bw::polygonTurns(t);
    if (cycle.empty()) {
        return -1.0;
    }
    for (double turn : cycle) {
        bw::polyStep(st, turn);
    }
    return std::sqrt(st.x * st.x + st.y * st.y);
}

// 无限行走直到堵死，返回走的步数（走生产路径 walkPolygon）
int survivalSteps(const bw::PolygonTemplate& t, int maxSteps) {
    bw::PolyState st;
    st.occupied.insert({0, 0});
    // 用超大预算走，看能撑多久（预算耗尽不算死）
    const bw::PolygonWalkResult r = bw::walkPolygon(st, t, 1.0e9, 1.0);
    const int n = static_cast<int>(r.turns.size());
    return std::min(n, maxSteps);
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    const auto& lib = bw::polygonLibrary();

    std::printf("%-12s %5s %5s %6s %8s %10s %8s\n", "模板", "边数", "圈数", "外角°", "增长",
                "长走步数", "单砖拍");
    std::printf("------------------------------------------------------------------\n");

    int closureFails = 0;
    int deadEarly    = 0;

    for (const auto& t : lib) {
        // 闭合性：只对"完整正多边形"有意义（半多边形设计上就不闭合）
        const bool   isFullPoly = (t.halfTurnAt == 0);
        const double err        = isFullPoly ? closureError(t) : 0.0;
        // 实际行走：带扩张（与生产一致）
        const int    steps   = survivalSteps(t, 3000);
        const double outer   = 360.0 / static_cast<double>(t.sides);
        const int    grw     = bw::defaultGrowth(t);
        const double perTile = outer / 180.0;

        const bool closedOk = isFullPoly ? (err >= 0.0 && err < 1e-6) : true;
        if (!closedOk) ++closureFails;
        if (steps < 435) ++deadEarly;

        std::printf("%-12s %5d %5d %6.2f %8d %10d %8.4f%s%s\n", t.name, t.sides, t.loops,
                    outer, grw, steps, perTile, closedOk ? "" : " [不闭合]",
                    (steps >= 435) ? "" : " [早死]");
    }

    std::printf("\n闭合失败: %d 个\n", closureFails);
    std::printf("存活不足 435 砖: %d 个\n", deadEarly);
    const bool pass = (closureFails == 0) && (deadEarly == 0);
    std::printf("%s\n", pass ? "全部通过" : "存在问题");
    return pass ? 0 : 1;
}

