// ============================================================================
//  misc/probe/rhythmprobe.cpp  -  验证节奏密度分析
//  ---------------------------------------------------------------------------
//  对比：BPM 网格节拍点（434）vs 新的节奏点（按音节/音符）
// ============================================================================
#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "RhythmDensity.h"
#include "ZipExporter.h"

#include <cstdio>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> store;
    std::vector<char*>       ptrs;
    bw::makeUtf8Argv(argc, argv, store, ptrs);

    const std::string path = (ptrs.size() > 1) ? ptrs[1] : "misc/input.mp3";

    bw::AudioData audio;
    std::string   err;
    if (!bw::loadAudio(path, audio, err, [](std::size_t, std::size_t) {})) {
        std::printf("加载失败: %s\n", err.c_str());
        return 1;
    }
    std::printf("音频: %s  %.2f s  %d Hz\n", bw::fileName(path).c_str(), audio.duration,
                audio.sampleRate);

    // 基线：现有 BPM 网格
    bw::DetectParams dp;
    const bw::BeatResult br = bw::detectBeats(audio, dp, [](int) {});
    std::printf("\n[现有] BPM %.3f ｜ 节拍点 %zu ｜ 平均 %.2f 个/秒\n", br.bpm,
                br.timestamps.size(),
                br.timestamps.size() / (audio.duration > 0 ? audio.duration : 1.0));

    // 新：节奏密度分析
    bw::RhythmParams rp;
    const bw::RhythmResult rr = bw::analyzeRhythm(audio, rp);
    std::printf("\n[新] 节奏点 %zu ｜ 平均 %.2f 个/秒 ｜ 最密 %.0f 个/秒\n", rr.points.size(),
                rr.avgDensity, rr.peakDensity);
    std::printf("     人声段 %d ｜ 乐器段 %d ｜ 人声时长占比 %.1f%%\n", rr.voiceSegments,
                rr.musicSegments, rr.voiceRatio * 100.0);

    std::printf("\n分段明细（前 20 段）:\n");
    for (std::size_t i = 0; i < rr.segments.size() && i < 20; ++i) {
        const auto& s = rr.segments[i];
        std::printf("  %6.2f ~ %6.2f s  %-4s 置信 %.2f  节奏点 %3d  (%.2f 个/秒)\n", s.startSec,
                    s.endSec, s.isVoice ? "人声" : "乐器", s.voiceScore, s.pointCount,
                    (s.endSec > s.startSec) ? s.pointCount / (s.endSec - s.startSec) : 0.0);
    }

    std::printf("\n节奏点间隔分布:\n");
    if (rr.points.size() > 1) {
        std::vector<double> gaps;
        for (std::size_t i = 1; i < rr.points.size(); ++i) {
            gaps.push_back(rr.points[i] - rr.points[i - 1]);
        }
        std::sort(gaps.begin(), gaps.end());
        std::printf("  最小 %.3f ｜ 25%% %.3f ｜ 中位 %.3f ｜ 75%% %.3f ｜ 最大 %.3f\n",
                    gaps.front(), gaps[gaps.size() / 4], gaps[gaps.size() / 2],
                    gaps[gaps.size() * 3 / 4], gaps.back());
    }
    return 0;
}
