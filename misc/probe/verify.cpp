// ============================================================================
//  misc/probe/verify.cpp  -  用真实音频参数验证 ChartTemplate.h 的最终实现
//  ---------------------------------------------------------------------------
//  与 ChartBuilder 将采用的逻辑一致：
//    种子抽 9~10 组配方 -> 逐段行走（按段步数换算拍数）-> 统计覆盖率
// ============================================================================
#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ChartTemplate.h"
#include "ZipExporter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {

double turnBeats(int t) {
    return (t == 0) ? 1.0 : std::fabs(static_cast<double>(t)) / 180.0;
}

struct Stats {
    int       tiles = 0;
    double    beats = 0.0;
    int       n0 = 0, n90 = 0, n180 = 0, n270 = 0;
    double    turnRatio = 0.0, altRate = 0.0;
    int       maxRun = 0;
    int       revisit = 0;
    long long bw = 0, bh = 0;
    int       sections = 0;
    bool      dead = false;
};

Stats runCase(int difficulty, unsigned seed, double totalBeats) {
    std::mt19937               rng(seed ^ 0x9E3779B9u);
    const std::vector<bw::SectionRecipe> recipes =
        bw::makeSectionRecipes(rng, difficulty);

    bw::PathState st;
    st.occupied.insert({0, 0});

    std::vector<int>    allTurns;
    std::vector<double> allSpeeds;
    double              elapsed = 0.0;
    int                 secIdx  = 0;
    int                 cursor  = 0;

    while (elapsed < totalBeats - 0.5 && secIdx < 300) {
        const bw::SectionRecipe& r = recipes[static_cast<std::size_t>(secIdx) % recipes.size()];
        const double budget = totalBeats - elapsed;
        const bw::SectionWalkResult wr = bw::walkSection(st, r, cursor, budget);
        cursor += static_cast<int>(wr.turns.size());
        if (wr.turns.empty()) {
            break;
        }
        for (std::size_t k = 0; k < wr.turns.size(); ++k) {
            elapsed += turnBeats(wr.turns[k]);
            allTurns.push_back(wr.turns[k]);
            allSpeeds.push_back(wr.speeds[k]);
        }
        ++secIdx;
        if (wr.dead) {
            break;
        }
    }

    Stats s;
    s.sections = secIdx;
    s.tiles    = static_cast<int>(allTurns.size()) + 1;

    for (int t : allTurns) {
        if (t == 0) { ++s.n0; s.beats += 1.0; }
        else if (t == 90) { ++s.n90; s.beats += 0.5; }
        else if (t == 180) { ++s.n180; s.beats += 1.0; }
        else { ++s.n270; s.beats += 1.5; }
    }
    s.turnRatio = allTurns.empty() ? 0.0
                                   : 100.0 * (s.n90 + s.n270 + s.n180) /
                                         static_cast<double>(allTurns.size());

    int turns = 0, alts = 0, runDir = 0, runLen = 0;
    for (std::size_t i = 1; i < allTurns.size(); ++i) {
        const int a = allTurns[i];
        if (a == 90 || a == 270) {
            if (runDir == a) ++runLen;
            else { runDir = a; runLen = 1; }
            s.maxRun = std::max(s.maxRun, runLen);
            const int prev = allTurns[i - 1];
            if (prev == 90 || prev == 270) { ++turns; if (prev != a) ++alts; }
        } else { runDir = 0; runLen = 0; }
    }
    s.altRate = turns ? 100.0 * alts / turns : 0.0;

    // 几何复核
    static const long long dxs[4] = {0, 1, 0, -1};
    static const long long dys[4] = {-1, 0, 1, 0};
    long long cx = 0, cy = 0; int h = 0;
    std::set<std::pair<long long, long long>> occ; occ.insert({0, 0});
    long long mnx = 0, mxx = 0, mny = 0, mxy = 0;
    for (int t : allTurns) {
        h = ((h + t / 90) % 4 + 4) % 4;
        cx += dxs[h]; cy += dys[h];
        if (occ.count({cx, cy})) ++s.revisit;
        occ.insert({cx, cy});
        mnx = std::min(mnx, cx); mxx = std::max(mxx, cx);
        mny = std::min(mny, cy); mxy = std::max(mxy, cy);
    }
    s.bw = mxx - mnx;
    s.bh = mxy - mny;
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> store;
    std::vector<char*>       ptrs;
    bw::makeUtf8Argv(argc, argv, store, ptrs);

    bw::AudioData audio;
    std::string   err;
    if (!bw::loadAudio("misc/input.mp3", audio, err, [](std::size_t, std::size_t) {})) {
        std::printf("load fail: %s\n", err.c_str());
        return 1;
    }
    bw::DetectParams p;
    bw::BeatResult   br = bw::detectBeats(audio, p, [](int) {});
    const double     periodSec  = 60.0 / br.bpm;
    const double     totalBeats = audio.duration / periodSec;

    std::printf("音频 %.3f s, BPM %.3f, 总拍数 %.1f\n\n", audio.duration, br.bpm, totalBeats);

    const unsigned seeds[] = {20261201u, 111u, 222u, 333u, 444u, 555u};
    int            failCover = 0;
    int            failRevisit = 0;

    std::printf("%-6s %-10s %8s %7s %7s %7s %7s %6s %s\n", "难度", "种子", "覆盖率", "砖数",
                "转向率", "交替率", "最长同向", "重复", "包围盒");
    for (int d : {1, 4, 7, 10, 13, 16, 20}) {
        for (unsigned s : seeds) {
            const Stats st = runCase(d, s, totalBeats);
            const double cov = 100.0 * st.beats / totalBeats;
            if (cov < 95.0) ++failCover;
            if (st.revisit > 0) ++failRevisit;
            std::printf("P%-5d %-10u %7.1f%% %7d %6.1f%% %6.1f%% %7d %6d %lldx%lld\n", d, s, cov,
                        st.tiles, st.turnRatio, st.altRate, st.maxRun, st.revisit, st.bw, st.bh);
        }
    }

    std::printf("\n覆盖率 <95%% 的用例: %d / 42\n", failCover);
    std::printf("存在重复访问的用例: %d / 42\n", failRevisit);
    std::printf("%s\n", (failCover == 0 && failRevisit == 0) ? "通过" : "未通过");
    return (failCover == 0 && failRevisit == 0) ? 0 : 1;
}
