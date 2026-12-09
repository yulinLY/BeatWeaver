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
    std::mt19937 vRng(20261201u ^ 0x9E3779B9u);
    auto vocab=bw::pickVocabulary(vRng,7);
    std::mt19937 sRng(20261201u ^ 0x85EBCA6Bu);
    auto sections=bw::planSections(sRng,7,(audioEnd-br.timestamps.front())/periodSec,vocab.indices.size());

    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    long long px=0,py=0; int pd=0; double cur=br.timestamps.front();
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    for(size_t si=0; si<5; ++si){
        const auto& sec=sections[si];
        const auto& tpl=lib[vocab.indices[sec.vocabSlot%vocab.indices.size()]];
        auto got=bw::placeTemplateGreedy(pv,px,py,pd,tpl);
        std::printf("段%zu %-9s pos(%lld,%lld) 朝向%d | 模板首转角=%d 落位%zu/%zu\n",
            si,tpl.name,px,py,pd,tpl.turns[0],got.size(),tpl.turns.size());
        if(got.size()<tpl.turns.size()){
            // 手工重演到断点
            std::set<std::pair<long long,long long>> loc=pv;
            long long x=px,y=py; int h=pd;
            for(size_t k=0;k<got.size();++k){ h=((h+got[k]/90)%4+4)%4; x+=dxs[h]; y+=dys[h]; loc.insert({x,y}); }
            int nh=((h+tpl.turns[got.size()]/90)%4+4)%4;
            long long nx=x+dxs[nh], ny=y+dys[nh];
            std::printf("      断点: 在第%zu步, 下一转角=%d 目标(%lld,%lld) 已占=%d\n",
                got.size(), tpl.turns[got.size()], nx, ny, (int)loc.count({nx,ny}));
            std::printf("      断点位置四周: 上%d 右%d 下%d 左%d\n",
                (int)loc.count({x,y-1}),(int)loc.count({x+1,y}),(int)loc.count({x,y+1}),(int)loc.count({x-1,y}));
        }
        for(int pk: got){
            h: ;
            pd=((pd+pk/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py});
        }
    }
    return 0;
}
