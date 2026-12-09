#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "RhythmDensity.h"
#include "ChartBuilder.h"
#include "ZipExporter.h"
#include <cstdio>
#include <cmath>
int main(){
    SetConsoleOutputCP(CP_UTF8);
    bw::AudioData audio; std::string err;
    bw::loadAudio("D:/yingyue/杨丞琳 - 雨爱.mp3", audio, err, [](std::size_t,std::size_t){});
    bw::DetectParams dp; bw::BeatResult br = bw::detectBeats(audio, dp, [](int){});
    bw::RhythmParams rp; auto rr = bw::analyzeRhythm(audio, rp);
    std::printf("音频 %.1f s | 节奏点 %zu | 首点 %.3f | 末点 %.3f\n",
        audio.duration, rr.points.size(), rr.points.front(), rr.points.back());
    // 节奏点覆盖到哪里
    std::printf("最后 5 个节奏点: ");
    for(size_t i=rr.points.size()>=5?rr.points.size()-5:0;i<rr.points.size();++i)
        std::printf("%.2f ", rr.points[i]);
    std::printf("\n");
    return 0;
}
