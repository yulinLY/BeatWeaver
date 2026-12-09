// 最小复现：段0 纯 {270} 走 31 拍预算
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
    static const long long kDx[4]={0,1,0,-1}, kDy[4]={-1,0,1,0};
    std::set<std::pair<long long,long long>> occ; occ.insert({0,0});
    long long x=0,y=0; int dir=0;
    auto isBlocked=[&](int t){ int nd=((dir+t/90)%4+4)%4; return occ.count({x+kDx[nd],y+kDy[nd]})!=0; };
    auto apply=[&](int t){ dir=((dir+t/90)%4+4)%4; x+=kDx[dir]; y+=kDy[dir]; occ.insert({x,y}); };
    double used=0;
    for(int i=0;i<40;++i){
        int want=270;
        int chosen=-1;
        if(!isBlocked(want)) chosen=want;
        else if(!isBlocked(360-want)) chosen=360-want;
        else if(!isBlocked(0)) chosen=0;
        else { std::printf("堵死 @i=%d (%lld,%lld) dir=%d\n",i,x,y,dir); break; }
        double cost=(chosen==0)?1.0:std::fabs((double)chosen)/180.0;
        if(used+cost>31.1){ std::printf("预算用尽 at i=%d used=%.1f\n",i,used); break; }
        apply(chosen); used+=cost;
        std::printf("i=%2d chosen=%3d -> (%3lld,%3lld) dir=%d used=%.1f\n",i,chosen,x,y,dir,used);
    }
    return 0;
}
