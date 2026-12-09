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

int run(const std::vector<int>& pat, long long& bw, long long& bh){
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    long long px=0,py=0; int pd=0;
    auto blk=[&](int d){ int nd=((pd+d/90)%4+4)%4; return pv.count({px+dxs[nd],py+dys[nd]})!=0; };
    auto stp=[&](int d){ pd=((pd+d/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py}); };
    for(int i=0;i<2000;++i){
        int d=pat[(size_t)i % pat.size()];
        if(!blk(d)){ stp(d); }
        else if(!blk(360-d)){ stp(360-d); }
        else if(!blk(0)){ stp(0); }
        else break;
    }
    long long mnx=0,mxx=0,mny=0,mxy=0;
    for(auto&q:pv){ mnx=std::min(mnx,q.first); mxx=std::max(mxx,q.first); mny=std::min(mny,q.second); mxy=std::max(mxy,q.second); }
    bw=mxx-mnx; bh=mxy-mny;
    return (int)pv.size();
}
int main(){
    SetConsoleOutputCP(CP_UTF8);
    std::printf("模式                    砖数   包围盒      形态\n");
    std::vector<std::vector<int>> pats = {
        {90},{270},
        {90,90,90,270},{90,270,270,270},{270,270,270,90},{270,90,90,90},
        {90,90,90,90,270},{90,90,90,270,270},
        {90,90,270,270},{90,270,90,270},
        {90,90,90,90,90,270},{90,90,90,90,270,270,270},
    };
    for(auto& p: pats){
        long long bw=0,bh=0;
        int n=run(p,bw,bh);
        std::string s;
        for(size_t i=0;i<p.size();++i){ s+=std::to_string(p[i]); if(i+1<p.size()) s+=","; }
        const char* shape = (n>500) ? "稳定" : "堵死";
        std::printf("%-22s %5d  %4lldx%-4lld %s\n", s.c_str(), n, bw, bh, shape);
    }
    return 0;
}
