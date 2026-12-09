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
    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    long long px=0,py=0; int pd=0;
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    auto consume=[&](const std::vector<int>& seq){
        for(int pk:seq){ pd=((pd+pk/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py}); }
    };
    // 无时间限制，看能铺多少
    int placed=0,clipped=0,fallback=0,dead=0;
    for(int si=0; si<300; ++si){
        const auto& tpl=lib[vocab.indices[si%vocab.indices.size()]];
        long long ox=px,oy=py; int od=pd;
        auto esc=bw::escapeToOpen(pv,px,py,pd,8,ox,oy,od);
        consume(esc);
        auto pr=bw::placeTemplateSmart(pv,px,py,pd,tpl);
        if(pr.complete) ++placed;
        else if(!pr.turns.empty()) ++clipped;
        else {
            int t=bw::pickFallbackTurn(pv,px,py,pd);
            if(t<0){ ++dead; std::printf("第%d段三向堵死, 砖数%d\n",si,(int)pv.size()); break; }
            consume({t}); ++fallback; continue;
        }
        consume(pr.turns);
    }
    std::printf("无限时间下: 占用格点 %zu, 完整%d 截断%d 兜底%d 堵死%d\n", pv.size(), placed,clipped,fallback,dead);
    long long mnx=0,mxx=0,mny=0,mxy=0;
    for(auto&q:pv){ mnx=std::min(mnx,q.first); mxx=std::max(mxx,q.first); mny=std::min(mny,q.second); mxy=std::max(mxy,q.second); }
    std::printf("包围盒 %lld x %lld\n", mxx-mnx, mxy-mny);
    return 0;
}
