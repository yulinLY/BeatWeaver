// ============================================================================
//  misc/probe/tplprobe.cpp  -  验证模板库本身是否几何自洽
//  ---------------------------------------------------------------------------
//  在完全空白的场地上，逐个模板测试：
//    1) 能否完整落位（不自交）
//    2) 落位后的形状（包围盒、转折数）
//    3) 落地后终点是否还有出路
//  这一步把"模板定义是否正确"与"落位调度是否正确"分开，避免混在一起排查。
// ============================================================================
#include "BwCommon.h"
#include "ChartTemplate.h"

#include <cstdio>
#include <set>
#include <string>
#include <utility>
#include <vector>

int main() {
    SetConsoleOutputCP(CP_UTF8);
    const auto& lib = bw::shapeLibrary();

    std::printf("%-12s %-22s %-10s %-10s %s\n", "模板", "转角序列", "落位数", "包围盒", "终点出路");
    std::printf("----------------------------------------------------------------------\n");

    for (const bw::ShapeTemplate& tpl : lib) {
        // 空白场地：只占起点
        std::set<std::pair<long long, long long>> empty;
        empty.insert({0, 0});

        const std::vector<int> got = bw::placeTemplate(empty, 0, 0, 0, tpl, 0);
        const bool full = (got.size() == tpl.turns.size());

        // 计算落位后的包围盒
        long long x = 0, y = 0, minX = 0, maxX = 0, minY = 0, maxY = 0;
        int heading = 0;
        static const long long dxs[4] = {0, 1, 0, -1};
        static const long long dys[4] = {-1, 0, 1, 0};
        std::set<std::pair<long long, long long>> occ;
        occ.insert({0, 0});
        for (int t : got) {
            heading = ((heading + t / 90) % 4 + 4) % 4;
            x += dxs[heading];
            y += dys[heading];
            occ.insert({x, y});
            minX = std::min(minX, x); maxX = std::max(maxX, x);
            minY = std::min(minY, y); maxY = std::max(maxY, y);
        }
        // 终点出路
        int exits = 0;
        for (int d = 0; d < 4; ++d) {
            if (occ.count({x + dxs[d], y + dys[d]}) == 0) ++exits;
        }

        std::string seq;
        for (std::size_t i = 0; i < tpl.turns.size() && i < 10; ++i) {
            seq += std::to_string(tpl.turns[i]);
            seq += (i + 1 < tpl.turns.size() && i < 9) ? "," : "";
        }
        if (tpl.turns.size() > 10) seq += ",...";

        char bbox[64];
        std::snprintf(bbox, sizeof(bbox), "%lldx%lld", maxX - minX, maxY - minY);

        std::printf("%-12s %-22s %2zu/%-2zu %-10s %d%s\n", tpl.name, seq.c_str(), got.size(),
                    tpl.turns.size(), bbox, exits, full ? "" : "   <== 无法完整落位!");
    }
    return 0;
}
