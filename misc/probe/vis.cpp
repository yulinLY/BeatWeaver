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
int main(){
    SetConsoleOutputCP(CP_UTF8);
    const auto& lib=bw::shapeLibrary();
    std::mt19937 vRng(20261201u ^ 0x9E3779B9u);
    auto vocab=bw::pickVocabulary(vRng,7);
    std::printf("词汇表: "); for(auto i:vocab.indices) std::printf("%s ",lib[i].name); std::printf("\n\n");
    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    long long px=0,py=0; int pd=0;
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    auto consume=[&](const std::vector<int>& seq){
        for(int pk:seq){ pd=((pd+pk/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py}); }
    };
    std::set<std::pair<long long,long long>> startPts;
    for(int si=0; si<40; ++si){
        const auto& tpl=lib[vocab.indices[si%vocab.indices.size()]];
        startPts.insert({px,py});
        long long ox=px,oy=py; int od=pd;
        auto esc=bw::escapeToOpen(pv,px,py,pd,8,ox,oy,od);
        consume(esc);
        auto pr=bw::placeTemplateSmart(pv,px,py,pd,tpl);
        if(pr.turns.empty()){
            int t=bw::pickFallbackTurn(pv,px,py,pd);
            if(t<0){ std::printf("段%d (%s) 堵死 @(%lld,%lld) 朝向%d\n",si,tpl.name,px,py,pd); break; }
            consume({t}); continue;
        }
        consume(pr.turns);
        std::printf("段%d %-9s 落%zu/%zu 终点(%lld,%lld)\n",si,tpl.name,pr.turns.size(),tpl.turns.size(),px,py);
    }
    long long mnx=0,mxx=0,mny=0,mxy=0;
    for(auto&q:pv){ mnx=std::min(mnx,q.first); mxx=std::max(mxx,q.first); mny=std::min(mny,q.second); mxy=std::max(mxy,q.second); }
    std::printf("\n占用图:\n");
    for(long long y=mny-1;y<=mxy+1;++y){
        for(long long x=mnx-1;x<=mxx+1;++x){
            if(pv.count({x,y})) std::printf("#");
            else if(x==px&&y==py) std::printf("@");
            else std::printf(".");
        }
        std::printf("\n");
    }
    return 0;
}
