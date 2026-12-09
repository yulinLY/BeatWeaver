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
    long long px=0,py=0; int pd=0; double cur=br.timestamps.front(); int m=1;
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    auto consume=[&](const std::vector<int>& seq,double mult){
        for(int pk:seq){
            double cost=(pk==0)?periodSec:std::fabs((double)pk)/180.0*periodSec;
            if(cur+cost/mult>audioEnd+1e-6) return false;
            cur+=cost/mult; ++m;
            pd=((pd+pk/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py});
        }
        return true;
    };
    // 循环：段号无限，词汇表轮转，直到填满或连续失败
    int consecFail=0; size_t si=0; int maxSec=200;
    while(m<4000 && cur<audioEnd-1e-6 && si<maxSec && consecFail<8){
        const auto& sec=sections[si%sections.size()];
        const auto& tpl=lib[vocab.indices[sec.vocabSlot%vocab.indices.size()]];
        size_t before=(size_t)m;
        long long ox=px,oy=py; int od=pd;
        auto esc=bw::escapeToOpen(pv,px,py,pd,8,ox,oy,od);
        if(!consume(esc,sec.speed)) break;
        auto pr=bw::placeTemplateSmart(pv,px,py,pd,tpl);
        if(pr.turns.empty()){
            int t=bw::pickFallbackTurn(pv,px,py,pd);
            if(t<0) break;
            consume({t},sec.speed);
        } else {
            if(!consume(pr.turns,sec.speed)) break;
        }
        if((size_t)m==before) ++consecFail; else consecFail=0;
        ++si;
    }
    std::printf("实际段数 %zu, 砖数 %d, 覆盖 %.1f%% (%.1f / %.1f 拍)\n", si, m,
        100.0*(cur-br.timestamps.front())/(audioEnd-br.timestamps.front()),
        (cur-br.timestamps.front())/periodSec,(audioEnd-br.timestamps.front())/periodSec);
    std::printf("占用格点 %zu\n", pv.size());
    return 0;
}
