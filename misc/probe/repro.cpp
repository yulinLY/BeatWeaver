// 直接在 ChartBuilder 之外复现：段预算 totalBeats/segmentCount × segmentCount 应等于 totalBeats
#include "BwCommon.h"
#include "ChartPolygon.h"
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <utility>
#include <vector>

int main(){
    SetConsoleOutputCP(CP_UTF8);
    const double periodSec = 60.0/109.96;
    const double audioEnd  = 237.258;
    const double firstBeat = 0.557;
    const double totalBeats = (audioEnd - firstBeat)/periodSec;
    const auto& lib = bw::polygonLibrary();

    std::mt19937 rng(20261201u ^ 0x5DEECE66u);
    std::vector<size_t> picked;
    for(size_t i=0;i<9;++i) picked.push_back(i%lib.size());

    const size_t segmentCount = std::max<size_t>(picked.size()*2, 8);
    const double segBudget = totalBeats/(double)segmentCount;

    std::printf("总拍数=%.1f  段数=%zu  每段预算=%.2f  总预算=%.1f\n",
        totalBeats, segmentCount, segBudget, segBudget*(double)segmentCount);

    bw::PolyState poly; poly.occupied.insert(bw::quantize(0,0));
    double cur = firstBeat;
    double consumedBeats = 0.0;
    size_t segIdx=0;
    while(cur < audioEnd - periodSec*0.5 && segIdx < segmentCount){
        const auto& pt = lib[picked[segIdx % picked.size()]];
        auto pr = bw::walkPolygon(poly, pt, segBudget, 1.0);
        if(pr.turns.empty()) break;
        for(size_t k=0;k<pr.turns.size();++k){
            const double pk = pr.turns[k];
            const double cost = bw::tileBeatsOf(pk)*periodSec;
            if(cur + cost > audioEnd + 1e-6) break;
            cur += cost;
            consumedBeats += bw::tileBeatsOf(pk);
        }
        ++segIdx;
    }
    std::printf("段循环结束: 段数=%zu 消耗拍数=%.1f  cur=%.1fs\n", segIdx, consumedBeats, cur);
    std::printf("按游戏口径时长 = %.1fs （音频 237.3s）\n", consumedBeats*periodSec);
    return 0;
}
