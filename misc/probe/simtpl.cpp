// ============================================================================
//  misc/probe/simtpl.cpp  -  模拟模板走位调度，逐步打印失败原因
//  ---------------------------------------------------------------------------
//  与 ChartBuilder 的模板分支保持同一套逻辑，但输出每一步发生了什么：
//  模板完整落位 / 被截断 / 单步兜底 / 预算耗尽 / 三向堵死。
// ============================================================================
#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ChartTemplate.h"
#include "ZipExporter.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> store;
    std::vector<char*>       ptrs;
    bw::makeUtf8Argv(argc, argv, store, ptrs);

    const int difficulty = (ptrs.size() > 1) ? std::atoi(ptrs[1]) : 7;
    const unsigned seed  = (ptrs.size() > 2) ? static_cast<unsigned>(std::atoi(ptrs[2]))
                                             : 20261201u;

    bw::AudioData audio;
    std::string   err;
    if (!bw::loadAudio("misc/input.mp3", audio, err, [](std::size_t, std::size_t) {})) {
        std::printf("load fail: %s\n", err.c_str());
        return 1;
    }
    bw::DetectParams p;
    bw::BeatResult   br = bw::detectBeats(audio, p, [](int) {});
    const double     periodSec = 60.0 / br.bpm;
    const double     audioEnd  = audio.duration;
    const double     slot      = 0.5 * periodSec;
    const double     firstBeat = br.timestamps.front();

    const bw::DifficultyProfile prof = bw::makeDifficultyProfile(difficulty);
    const auto& lib = bw::shapeLibrary();

    // ---- 第 1 步：种子选样 ----
    std::mt19937 vRng(seed ^ 0x9E3779B9u);
    const bw::ShapeVocabulary vocab = bw::pickVocabulary(vRng, prof.difficulty);
    std::printf("词汇表( %zu 个): ", vocab.indices.size());
    for (std::size_t i = 0; i < vocab.indices.size(); ++i) {
        std::printf("%s%s", (i ? "," : ""), lib[vocab.indices[i]].name);
    }
    std::printf("\n");

    // ---- 第 2 步：切段 ----
    const double totalBeats = (audioEnd - firstBeat) / periodSec;
    std::mt19937 sRng(seed ^ 0x85EBCA6Bu);
    const std::vector<bw::ChartSection> sections =
        bw::planSections(sRng, prof.difficulty, totalBeats, vocab.indices.size());
    std::printf("段落数: %zu，总名义拍数 %.1f（音频 %.1f 拍）\n", sections.size(), totalBeats,
                totalBeats);
    {
        int nspd = 0, ntw = 0;
        for (const auto& s : sections) {
            if (s.speed != 1.0) ++nspd;
            if (s.twirl) ++ntw;
        }
        std::printf("其中变速段 %d，旋转段 %d\n", nspd, ntw);
    }

    // ---- 第 3 步：逐段落位 ----
    std::set<std::pair<long long, long long>> pv;
    long long px = 0, py = 0;
    pv.insert({px, py});
    int    pd  = 0;
    double cur = firstBeat;
    int    m   = 1;

    int placed = 0, clipped = 0, fallback = 0, deadEnd = 0, budget = 0, buffered = 0, escapes = 0;

    std::printf("\n段号  模板        砖数  状态      累计砖   累计拍\n");
    for (std::size_t si = 0; si < sections.size(); ++si) {
        const bw::ChartSection& sec = sections[si];
        const bw::ShapeTemplate& tpl = lib[vocab.indices[sec.vocabSlot % vocab.indices.size()]];

        // 段间连接：先把行星引到开阔处，再落模板
        std::vector<int> got;
        if (si > 0) {
            long long ox = px, oy = py;
            int       od = pd;
            const std::vector<int> esc = bw::escapeToOpen(pv, px, py, pd, 8, ox, oy, od);
            got = esc;
            ++escapes;
            if (got.empty()) {
                // 无处可去：直接尝试落模板
            }
        }

        const bw::PlacementResult pr = bw::placeTemplateSmart(pv, px, py, pd, tpl);
        std::vector<int>        tplPart = pr.turns;
        const char*             status = "";
        if (pr.complete) {
            ++placed;
            status = pr.buffered ? "完整*" : "完整";
        } else if (!tplPart.empty()) {
            if (pr.buffered) ++buffered;
            ++clipped;
            status = pr.buffered ? "截断*" : "截断";
        } else {
            const int t = bw::pickFallbackTurn(pv, px, py, pd);
            if (t < 0 && got.empty()) {
                ++deadEnd;
                std::printf("%4zu  %-10s %2zu  三向堵死\n", si, tpl.name, tpl.turns.size());
                break;
            }
            if (t >= 0) {
                tplPart.push_back(t);
            }
            ++fallback;
            status = "兜底";
        }
        got.insert(got.end(), tplPart.begin(), tplPart.end());

        std::size_t used = 0;
        for (std::size_t k = 0; k < got.size(); ++k) {
            const int    pk   = got[k];
            const double cost = (pk == 0) ? periodSec
                                          : std::fabs(static_cast<double>(pk)) / 180.0 * periodSec;
            const double mult = (sec.speed > 0.0) ? sec.speed : 1.0;
            if (cur + cost / mult > audioEnd + 1.0e-6) break;
            cur += cost / mult;
            ++m;
            ++used;
            pd = (pd + pk / 90) % 4;
            static const long long dxs[4] = {0, 1, 0, -1};
            static const long long dys[4] = {-1, 0, 1, 0};
            px += dxs[pd];
            py += dys[pd];
            pv.insert({px, py});
        }
        std::printf("%4zu  %-10s %2zu  %-8s %5d  %7.1f\n", si, tpl.name, tpl.turns.size(), status,
                    m, (cur - firstBeat) / periodSec);

        if (cur + slot * 0.5 >= audioEnd) {
            ++budget;
            std::printf("     预算用尽，收尾\n");
            break;
        }
        if (used == 0) {
            std::printf("     本段一块都没放下（预算不足），收尾\n");
            ++budget;
            break;
        }
    }

    std::printf("\n=== 汇总 ===\n");
    std::printf("砖数        %d\n", m);
    std::printf("覆盖        %.1f%%  (%.1f / %.1f 拍)\n",
                100.0 * (cur - firstBeat) / (audioEnd - firstBeat),
                (cur - firstBeat) / periodSec, (audioEnd - firstBeat) / periodSec);
    std::printf("完整落位    %d\n", placed);
    std::printf("截断        %d\n", clipped);
    std::printf("单步兜底    %d\n", fallback);
    std::printf("三向堵死    %d\n", deadEnd);
    std::printf("占用格点    %zu\n", pv.size());
    return 0;
}
