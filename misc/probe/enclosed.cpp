// 检查每个模板落位后，终点四周还有多少出路（无任何障碍时）
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <utility>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct T { const char* n; std::vector<int> t; };
double beats(const std::vector<int>& v){ double b=0; for(int a:v) b+=(a==0)?1.0:std::fabs((double)a)/180.0; return b; }

int main(){
    SetConsoleOutputCP(CP_UTF8);
    // 直接从库里的形状复制（与 ChartTemplate.h 一致）
    std::vector<T> lib = {
        {"方环3_R", {90,0,0,90,0,0,90,0,0,90,0}},
        {"方环4_R", {90,0,0,0,90,0,0,0,90,0,0,0,90,0,0}},
        {"螺旋3_R", {90,0,90,0,90,0,0,90,0,0,90,0,0,0,90,0,0,0}},
        {"螺旋4_R", {90,0,90,0,90,0,0,90,0,0,90,0,0,0,90,0,0,0,90,0,0,0,0,90,0,0,0,0}},
        {"冲刺4_R", {0,0,0,0,90,0,90,0,0,0}},
        {"冲刺6_R", {0,0,0,0,0,0,90,0,90,0,0,0,0,0}},
        {"回字5_R", {90,0,0,0,0,90,0,0,0,0,90,0,0,0,0,90,0,270,0,270,0}},
        {"锯齿2",   {90,0,0,270,0,0,90,0,0,270,0,0}},
        {"U型3_R",  {0,0,0,90,0,90,0,0,0}},
        {"U型5_R",  {0,0,0,0,0,90,0,90,0,0,0,0,0}},
        {"U型7_R",  {0,0,0,0,0,0,0,90,0,90,0,0,0,0,0,0,0}},
        {"三角2_R", {90,0,0,90,0,0,90,0}},
        {"三角3_R", {90,0,0,0,90,0,0,0,90,0,0}},
    };
    std::printf("%-10s %6s %6s %6s  %s\n","模板","拍数","终点出路","内部空格","判定");
    for(auto& s: lib){
        long long x=0,y=0; int h=0;
        static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
        std::set<std::pair<long long,long long>> occ; occ.insert({0,0});
        for(int a: s.t){ h=((h+a/90)%4+4)%4; x+=dxs[h]; y+=dys[h]; occ.insert({x,y}); }
        int exits=0;
        for(int d=0;d<4;++d) if(!occ.count({x+dxs[d],y+dys[d]})) ++exits;
        // 内部空格：包围盒内未被占用的格数
        long long mnx=0,mxx=0,mny=0,mxy=0;
        for(auto&q:occ){ mnx=std::min(mnx,q.first); mxx=std::max(mxx,q.first); mny=std::min(mny,q.second); mxy=std::max(mxy,q.second); }
        long long area=(mxx-mnx+1)*(mxy-mny+1);
        long long inner = area - (long long)occ.size();
        std::printf("%-10s %6.1f %6d %7lld  %s\n", s.n, beats(s.t), exits, inner,
            (exits>=2 && inner==0) ? "OK" : (inner>0 ? "有内部空洞" : "终点封死"));
    }
    return 0;
}
