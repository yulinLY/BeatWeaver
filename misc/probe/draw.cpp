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
#include <map>
int main(int argc,char**argv){
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> store; std::vector<char*> ptrs;
    bw::makeUtf8Argv(argc,argv,store,ptrs);
    bw::AudioData audio; std::string err;
    bw::loadAudio("misc/input.mp3", audio, err, [](std::size_t,std::size_t){});
    bw::DetectParams p; bw::BeatResult br=bw::detectBeats(audio,p,[](int){});
    const double periodSec=60.0/br.bpm;
    const double audioEnd=audio.duration;
    const auto& lib=bw::shapeLibrary();
    std::mt19937 vRng(20261201u ^ 0x9E3779B9u);
    auto vocab=bw::pickVocabulary(vRng,7);
    std::mt19937 sRng(20261201u ^ 0x85EBCA6Bu);
    const double totalBeats=(audioEnd-br.timestamps.front())/periodSec;
    auto sections=bw::planSections(sRng,7,totalBeats,vocab.indices.size());

    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    long long px=0,py=0; int pd=0; double cur=br.timestamps.front(); int m=1;
    for(size_t si=0; si<3 && si<sections.size(); ++si){
        const auto& sec=sections[si];
        const auto& tpl=lib[vocab.indices[sec.vocabSlot%vocab.indices.size()]];
        std::printf("--- 段 %zu: %s (%zu 砖, %.1f 拍) 当前位置(%lld,%lld) 朝向%d ---\n",
            si,tpl.name,tpl.turns.size(),tpl.beats(),px,py,pd);
        auto got=bw::placeTemplateGreedy(pv,px,py,pd,tpl);
        std::printf("    落位 %zu/%zu\n", got.size(), tpl.turns.size());
        for(size_t k=0;k<got.size();++k){
            int pk=got[k];
            static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
            pd=((pd+pk/90)%4+4)%4;
            px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py});
            if(k<6 || got.size()<=8) std::printf("      [%zu] turn=%d -> (%lld,%lld)\n",k,pk,px,py);
        }
    }
    // 画占用图
    long long mnx=0,mxx=0,mny=0,mxy=0;
    for(auto&q:pv){ if(q.first<mnx)mnx=q.first; if(q.first>mxx)mxx=q.first; if(q.second<mny)mny=q.second; if(q.second>mxy)mxy=q.second; }
    std::printf("\n占用图 (x %lld..%lld, y %lld..%lld):\n",mnx,mxx,mny,mxy);
    for(long long y=mny;y<=mxy;++y){ for(long long x=mnx;x<=mxx;++x) std::printf(pv.count({x,y})?"#":"."); std::printf("\n"); }
    return 0;
}
