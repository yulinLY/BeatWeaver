// 最小实验：只用"绕圈原语"，看能否铺满全曲
#include <cmath>
#include <cstdio>
#include <set>
#include <utility>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

int main(){
    SetConsoleOutputCP(CP_UTF8);
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    long long px=0,py=0; int pd=0;
    auto blocked=[&](int d){ int nd=((pd+d/90)%4+4)%4; return pv.count({px+dxs[nd],py+dys[nd]})!=0; };
    auto step=[&](int d){ pd=((pd+d/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py}); };

    // 策略：一直同向转（绕圈），撞墙就换方向；两向都撞就直行；全撞就停
    int turns=0, straights=0, stuck=0;
    for(int i=0;i<2000;++i){
        if(!blocked(90)){ step(90); ++turns; }
        else if(!blocked(270)){ step(270); ++turns; }
        else if(!blocked(0)){ step(0); ++straights; }
        else { stuck=1; std::printf("卡死在第 %d 步, 砖数 %zu\n", i, pv.size()); break; }
    }
    long long mnx=0,mxx=0,mny=0,mxy=0;
    for(auto&q:pv){ mnx=std::min(mnx,q.first); mxx=std::max(mxx,q.first); mny=std::min(mny,q.second); mxy=std::max(mxy,q.second); }
    std::printf("纯绕圈策略: 砖数 %zu, 转向 %d, 直行 %d, 包围盒 %lldx%lld\n", pv.size(),turns,straights,mxx-mnx,mxy-mny);
    std::printf("\n前 300 格占用图:\n");
    for(long long y=mny;y<=mxy && y<=mny+20;++y){
        for(long long x=mnx;x<=mxx && x<=mnx+50;++x) std::printf(pv.count({x,y})?"#":".");
        std::printf("\n");
    }
    return 0;
}
