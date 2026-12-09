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
    std::set<std::pair<long long,long long>> pv; pv.insert({0,0});
    long long px=0,py=0; int pd=0;
    auto blk=[&](int d){ int nd=((pd+d/90)%4+4)%4; return pv.count({px+dxs[nd],py+dys[nd]})!=0; };
    auto stp=[&](int d){ pd=((pd+d/90)%4+4)%4; px+=dxs[pd]; py+=dys[pd]; pv.insert({px,py}); };
    // 纯绕圈，但加"每4次转后冲1步"
    int spiral=0, dashLeft=0;
    for(int i=0;i<500;++i){
        int ch=0;
        if(dashLeft>0 && !blk(0)){ ch=0; --dashLeft; }
        else if(!blk(90)){ ch=90; ++spiral; if(spiral>=4){ dashLeft=1; spiral=0; } }
        else if(!blk(270)){ ch=270; }
        else if(!blk(0)){ ch=0; }
        else { std::printf("堵死于第%d步 @(%lld,%lld) 朝向%d 砖%zu\n",i,px,py,pd,pv.size()); break; }
        stp(ch);
    }
    // 纯绕圈对照
    std::set<std::pair<long long,long long>> pv2; pv2.insert({0,0});
    long long qx=0,qy=0; int qd=0;
    auto blk2=[&](int d){ int nd=((qd+d/90)%4+4)%4; return pv2.count({qx+dxs[nd],qy+dys[nd]})!=0; };
    auto stp2=[&](int d){ qd=((qd+d/90)%4+4)%4; qx+=dxs[qd]; qy+=dys[qd]; pv2.insert({qx,qy}); };
    int n2=0;
    for(int i=0;i<500;++i){
        if(!blk2(90)){ stp2(90); ++n2; }
        else if(!blk2(270)){ stp2(270); ++n2; }
        else if(!blk2(0)){ stp2(0); ++n2; }
        else break;
    }
    std::printf("带冲刺: 砖%zu   纯绕圈: 砖%zu\n", pv.size(), pv2.size());
    long long mnx=0,mxx=0,mny=0,mxy=0;
    for(auto&q:pv){ mnx=std::min(mnx,q.first); mxx=std::max(mxx,q.first); mny=std::min(mny,q.second); mxy=std::max(mxy,q.second); }
    std::printf("带冲刺包围盒 %lldx%lld:\n",mxx-mnx,mxy-mny);
    for(long long y=mny;y<=mxy;++y){ for(long long x=mnx;x<=mxx;++x) std::printf(pv.count({x,y})?"#":"."); std::printf("\n"); }
    return 0;
}
