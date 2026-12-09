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
int main(int argc,char**argv){
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> store; std::vector<char*> ptrs;
    bw::makeUtf8Argv(argc,argv,store,ptrs);
    bw::AudioData audio; std::string err;
    bw::loadAudio("misc/input.mp3", audio, err, [](std::size_t,std::size_t){});
    bw::DetectParams p; bw::BeatResult br=bw::detectBeats(audio,p,[](int){});
    const double periodSec=60.0/br.bpm, audioEnd=audio.duration;
    const auto& lib=bw::shapeLibrary();
    std::printf("库内模板数: %zu\n", lib.size());
    std::mt19937 vRng(20261201u ^ 0x9E3779B9u);
    auto vocab=bw::pickVocabulary(vRng,7);
    std::printf("词汇表数: %zu\n", vocab.indices.size());
    std::mt19937 sRng(20261201u ^ 0x85EBCA6Bu);
    auto sections=bw::planSections(sRng,7,(audioEnd-br.timestamps.front())/periodSec,vocab.indices.size());
    std::printf("段落数: %zu\n", sections.size());
    // 检查每段模板的 turns 是否非空
    for(size_t i=0;i<3 && i<sections.size();++i){
        const auto& tpl=lib[vocab.indices[sections[i].vocabSlot % vocab.indices.size()]];
        std::printf("段%zu -> %s, turns=%zu\n", i, tpl.name, tpl.turns.size());
    }
    // 直接检查 pickFallbackTurn 在开阔地的行为
    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    std::printf("\n开阔地 pd=0 兜底: %d (期望 90 或 270)\n", bw::pickFallbackTurn(pv,0,0,0));
    std::printf("开阔地 pd=2 兜底: %d\n", bw::pickFallbackTurn(pv,0,0,2));
    return 0;
}
