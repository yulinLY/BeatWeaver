#include "BwCommon.h"
#include "ChartPolygon.h"
#include <cmath>
#include <cstdio>
#include <set>
#include <utility>

int main(){
    SetConsoleOutputCP(CP_UTF8);
    const auto& lib = bw::polygonLibrary();
    std::printf("%-12s %10s %10s %8s  %s\n","模板","给定预算","实际消耗","砖数","最大角度");
    for(const auto& t : lib){
        bw::PolyState st; st.occupied.insert(bw::quantize(0,0));
        const double budget = 50.0;
        auto r = bw::walkPolygon(st, t, budget, 1.0);
        double mx = 0.0;
        for(double a : r.turns) mx = std::max(mx, std::fabs(a));
        std::printf("%-12s %10.1f %10.1f %8zu  %8.1f°%s\n",
            t.name, budget, r.beats, r.turns.size(), mx,
            (r.beats > budget + 1e-6) ? "  <== 超预算!" : "");
    }
    return 0;
}
