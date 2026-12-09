#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "RhythmDensity.h"
#include "ZipExporter.h"
#include <cstdio>
#include <cmath>
#include <vector>
int main(){
    SetConsoleOutputCP(CP_UTF8);
    bw::AudioData audio; std::string err;
    bw::loadAudio("misc/input.mp3", audio, err, [](std::size_t,std::size_t){});
    bw::RhythmParams rp;
    auto rr = bw::analyzeRhythm(audio, rp);
    std::printf("找出最大的间隔:\n");
    std::vector<std::pair<double,size_t>> gaps;
    for(size_t i=1;i<rr.points.size();++i) gaps.push_back({rr.points[i]-rr.points[i-1], i});
    std::sort(gaps.begin(),gaps.end(),[](auto&a,auto&b){return a.first>b.first;});
    for(size_t k=0;k<6 && k<gaps.size();++k){
        auto&g=gaps[k];
        double t0=rr.points[g.second-1], t1=rr.points[g.second];
        std::printf("  %.3f ~ %.3f s  间隔 %.3f s\n", t0, t1, g.first);
        // 该区间是哪一段
        for(auto&s:rr.segments){
            if(s.startSec<=t0 && s.endSec>=t0) std::printf("      落在 %s 段 (%.1f~%.1f, 置信%.2f)\n",
                s.isVoice?"人声":"乐器", s.startSec,s.endSec,s.voiceScore);
        }
    }
    return 0;
}
