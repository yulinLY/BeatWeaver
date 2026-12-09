#include <cmath>
#include <cstdio>
#include <set>
#include <utility>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
int main(){
    SetConsoleOutputCP(CP_UTF8);
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    // 方案A: 纯同向转
    // 方案B: 每K次转后，允许"两个连续的90"——其实是同向继续转，本质一样
    // 方案C: 允许 0° 直行但要求"直行只在螺旋最外圈"——用深度判断
    // 这里验证：交替 90/90/270 之类能否增加形态多样性又不堵死
    struct T{ const char* n; int pat[8]; int patLen; };
    T tests[] = {
        {"纯90", {90}, 1},
        {"纯270", {270}, 1},
        {"90,90,270", {90,90,270}, 3},
        {"90,270,270", {90,270,270}, 3},
        {"90,90,90,270", {90,90,90,270}, 4},
        {"90,0,90", {90,0,90}, 3},
    };
    for(auto& t: tests){
        std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
        long long px=0,py=0; int pd=0;
        auto blk=[&](int d){ int nd=((pd+d/90)%4+4)%4; return pv.count({px+dxs[nd],py+dys[nd]})!=0; };
        auto stp=[&](int d){ pd=((pd+d/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py}); };
        int n=0;
        for(int i=0;i<2000;++i){
            int d=t.pat[i%t.patLen];
            if(!blk(d)){ stp(d); ++n; }
            else if(!blk(360-d)){ stp(360-d); ++n; }
            else if(!blk(0)){ stp(0); ++n; }
            else break;
        }
        long long mnx=0,mxx=0,mny=0,mxy=0;
        for(auto&q:pv){ mnx=std::min(mnx,q.first); mxx=std::max(mxx,q.first); mny=std::min(mny,q.second); mxy=std::max(mxy,q.second); }
        std::printf("%-14s 砖%5zu 包围盒%3lldx%-3lld\n", t.n, pv.size(), mxx-mnx, mxy-mny);
    }
    return 0;
}
