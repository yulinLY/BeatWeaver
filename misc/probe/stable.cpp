// 验证：纯同向转 + 撞墙换向，在不同起点/朝向下都稳定
#include <cmath>
#include <cstdio>
#include <set>
#include <utility>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

int test(int startTurn, int maxSteps){
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    long long px=0,py=0; int pd=0;
    auto blocked=[&](int d){ int nd=((pd+d/90)%4+4)%4; return pv.count({px+dxs[nd],py+dys[nd]})!=0; };
    auto step=[&](int d){ pd=((pd+d/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py}); };
    int n=0;
    for(int i=0;i<maxSteps;++i){
        if(!blocked(startTurn)){ step(startTurn); ++n; }
        else if(!blocked(360-startTurn)){ step(360-startTurn); ++n; }
        else if(!blocked(0)){ step(0); ++n; }
        else break;
    }
    return (int)pv.size();
}
int main(){
    SetConsoleOutputCP(CP_UTF8);
    for(int t : {90,270}) for(int steps : {500,1000,2000,5000}){
        std::printf("起手%s转, 上限%5d 步 -> 实际铺 %5d 格\n", t==90?"右":"左", steps, test(t,steps));
    }
    return 0;
}
