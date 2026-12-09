#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ChartTemplate.h"
#include "ChartPolygon.h"
#include "ZipExporter.h"
#include <cstdio>
#include <cmath>
#include <map>
#include <set>
int main(){
    SetConsoleOutputCP(CP_UTF8);
    const auto& lib = bw::polygonLibrary();
    for(const auto& t : lib){
        if(std::string(t.name).find("八角正") == std::string::npos) continue;
        bw::PolyState st; st.occupied.insert(bw::quantize(0,0));
        auto r = bw::walkPolygon(st, t, 40.0, 1.0);
        std::map<double,int> hist;
        for(double v : r.turns) hist[std::fabs(v)]++;
        std::printf("八角正 走 %zu 步 %.1f 拍，角度分布:\n", r.turns.size(), r.beats);
        for(auto&kv:hist) std::printf("   %6.1f° x %d\n", kv.first, kv.second);
    }
    return 0;
}
