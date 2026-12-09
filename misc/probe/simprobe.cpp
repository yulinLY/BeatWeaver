// ============================================================================
//  misc/probe/simprobe.cpp  -  在真实时间预算下模拟模板落位，统计失败原因
//  ---------------------------------------------------------------------------
//  复刻 ChartBuilder 模板分支的落位调度，但把每一步的决策原因打出来：
//  到底是"模板放不下"、"兜底无路"、还是"预算判定提前退出"。
// ============================================================================
#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ChartTemplate.h"
#include "ZipExporter.h"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> store;
    std::vector<char*>       ptrs;
    bw::makeUtf8Argv(argc, argv, store, ptrs);

    bw::AudioData audio;
    std::string   err;
    if (!bw::loadAudio("misc/input.mp3", audio, err, [](std::size_t, std::size_t) {})) {
        std::printf("load fail\n");
        return 1;
    }
    bw::DetectParams p;
    bw::BeatResult   br = bw::detectBeats(audio, p, [](int) {});
    const double     periodSec = 60.0 / br.bpm;
    const double     audioEnd  = audio.duration;
    const double     slot      = 0.5 * periodSec;

    const auto&     lib = bw::shapeLibrary();
    std::mt19937    rng(20261201u);
    std::uniform_real_distribution<double> uni(0.0, 1.0);

    std::set<std::pair<long long, long long>> pv;
    long long px = 0, py = 0;
    pv.insert({px, py});
    int    pd  = 0;
    double cur = br.timestamps.front();
    int    m   = 1;

    int tplOk = 0, tplFail = 0, fallback = 0, deadEnd = 0, budgetStop = 0;
    int openFail = 0;

    while (cur + slot * 0.5 < audioEnd && m < 4000) {
        std::vector<int> pending;
        const std::size_t pick = static_cast<std::size_t>(uni(rng) * lib.size()) % lib.size();
        const bw::ShapeTemplate& tpl = lib[pick];

        for (int variant = 0; variant < 2 && pending.empty(); ++variant) {
            bw::ShapeTemplate cand = tpl;
            if (variant == 1) {
                for (int& t : cand.turns) {
                    if (t == 90) t = 270;
                    else if (t == 270) t = 90;
                }
            }
            const std::vector<int> got = bw::placeTemplate(pv, px, py, pd, cand, 0);
            if (got.size() == cand.turns.size()) pending = got;
        }
        if (!pending.empty()) {
            ++tplOk;
        } else {
            ++tplFail;
            static const int kOrder[] = {90, 0, 270};
            int best = -1, bestScore = -1;
            for (int t : kOrder) {
                const std::vector<int> one =
                    bw::placeTemplate(pv, px, py, pd, bw::ShapeTemplate{"one", {t}}, 0);
                if (one.empty()) continue;
                const int nd = ((pd + t / 90) % 4 + 4) % 4;
                static const long long exs[4] = {0, 1, 0, -1};
                static const long long eys[4] = {-1, 0, 1, 0};
                const long long nx = px + exs[nd], ny = py + eys[nd];
                int open = 0;
                for (int d = 0; d < 4; ++d)
                    if (pv.count({nx + exs[d], ny + eys[d]}) == 0) ++open;
                if (open > bestScore) { bestScore = open; best = t; }
            }
            if (best < 0) {
                ++deadEnd;
                std::printf("[死胡同] 砖 %d 时三个方向全被占用，生成中止\n", m);
                break;
            }
            ++fallback;
            pending.push_back(best);
        }

        bool budgetHit = false;
        for (std::size_t i = 0; i < pending.size(); ++i) {
            const int    pk   = pending[i];
            const double cost = (pk == 0) ? periodSec
                                          : std::fabs(static_cast<double>(pk)) / 180.0 * periodSec;
            if (cur + cost > audioEnd + 1.0e-6) { budgetHit = true; break; }
            cur += cost;
            ++m;
            pd = (pd + pk / 90) % 4;
            static const long long dxs[4] = {0, 1, 0, -1};
            static const long long dys[4] = {-1, 0, 1, 0};
            px += dxs[pd];
            py += dys[pd];
            pv.insert({px, py});
        }
        if (budgetHit) {
            ++budgetStop;
            std::printf("[预算耗尽] 砖 %d，cur=%.2fs / audioEnd=%.2fs\n", m, cur, audioEnd);
            break;
        }
    }

    std::printf("\n=== 统计 ===\n");
    std::printf("最终砖数        %d\n", m);
    std::printf("覆盖时长        %.2f s / %.2f s (%.1f%%)\n", cur, audioEnd, 100.0 * cur / audioEnd);
    std::printf("模板完整落位     %d 次\n", tplOk);
    std::printf("模板落位失败     %d 次\n", tplFail);
    std::printf("  其中走单步兜底 %d 次\n", fallback);
    std::printf("死胡同中止次数   %d\n", deadEnd);
    std::printf("预算耗尽中止     %d\n", budgetStop);
    std::printf("占用格点数       %zu\n", pv.size());
    return 0;
}
