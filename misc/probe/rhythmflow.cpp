#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "RhythmDensity.h"
#include "ChartBuilder.h"
#include "ZipExporter.h"
#include <cstdio>
int main(){
    SetConsoleOutputCP(CP_UTF8);
    bw::AudioData audio; std::string err;
    bw::loadAudio("misc/input.mp3", audio, err, [](std::size_t,std::size_t){});
    bw::DetectParams dp; bw::BeatResult br = bw::detectBeats(audio, dp, [](int){});
    bw::RhythmParams rp; auto rr = bw::analyzeRhythm(audio, rp);
    std::printf("BPM网格 %zu 个, 节奏点 %zu 个\n", br.timestamps.size(), rr.points.size());
    std::printf("节奏点前 10 个间隔: ");
    for(size_t i=1;i<=10 && i<rr.points.size();++i) std::printf("%.3f ", rr.points[i]-rr.points[i-1]);
    std::printf("\n");
    // 用节奏点走 buildPath
    bw::ChartConfig cfg; cfg.bpm=br.bpm; cfg.difficulty=7; cfg.seed=20261201u; cfg.rhythmMode=1;
    bw::ChartBuilder cb(cfg);
    auto path = cb.buildPath(rr.points, audio.duration, br.bpm, 7);
    std::printf("节奏点模式生成: 砖 %zu, 末砖时间 %.2f s\n", path.steps.size(),
        path.times.empty()?0.0:path.times.back());
    // 对照
    bw::ChartConfig cfg2; cfg2.bpm=br.bpm; cfg2.difficulty=7; cfg2.seed=20261201u;
    bw::ChartBuilder cb2(cfg2);
    auto p2 = cb2.buildPath(br.timestamps, audio.duration, br.bpm, 7);
    std::printf("BPM网格模式生成: 砖 %zu, 末砖时间 %.2f s\n", p2.steps.size(),
        p2.times.empty()?0.0:p2.times.back());
    return 0;
}
