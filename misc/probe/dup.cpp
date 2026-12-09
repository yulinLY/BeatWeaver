#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ChartTemplate.h"
#include "ZipExporter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <string>
#include <vector>
int main(){
    SetConsoleOutputCP(CP_UTF8);
    // 复现 P1/种子333（已知有1次重复）
    std::mt19937 rng(333u ^ 0x9E3779B9u);
    auto recipes = bw::makeSectionRecipes(rng, 1);
    bw::PathState st; st.occupied.insert({0,0});
    int secIdx=0, cursor=0;
    std::vector<std::pair<long long,long long>> trail; trail.push_back({0,0});
    double beats=0;
    while(secIdx<20){
        const auto& r = recipes[secIdx % recipes.size()];
        auto wr = bw::walkSection(st, r, cursor);
        cursor += (int)wr.turns.size();
        if(wr.turns.empty()) break;
        // 追踪
        for(int t: wr.turns){
            static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
            long long nx=trail.back().first, ny=trail.back().second;
            (void)nx;(void)ny;
            beats += (t==0)?1.0:std::fabs((double)t)/180.0;
        }
        ++secIdx;
        if(wr.dead) break;
    }
    // 直接重放并检测重复
    std::set<std::pair<long long,long long>> occ; occ.insert({0,0});
    long long x=0,y=0; int d=0;
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    std::mt19937 rng2(333u ^ 0x9E3779B9u);
    auto rec2 = bw::makeSectionRecipes(rng2, 1);
    bw::PathState st2; st2.occupied.insert({0,0});
    int si=0, cur2=0; int step=0;
    while(si<20){
        const auto& r = rec2[si % rec2.size()];
        for(int i=0;i<r.steps;++i){
            size_t idx=(size_t)(cur2+i)%std::max<size_t>(1,r.pattern.size());
            int want=r.pattern.empty()?90:r.pattern[idx];
            int chosen=-1;
            if(!bw::isBlocked(st2,want)) chosen=want;
            else if(!bw::isBlocked(st2,360-want)) chosen=360-want;
            else if(!bw::isBlocked(st2,0)) chosen=0;
            else break;
            d=((d+chosen/90)%4+4)%4;
            x+=dxs[d]; y+=dys[d]; ++step;
            if(occ.count({x,y})){
                std::printf("重复! 段%d 步%d 位置(%lld,%lld) 转角%d 砖数%zu\n",si,step,x,y,chosen,occ.size());
                std::printf("  当前朝向%d\n", d);
            }
            occ.insert({x,y});
        }
        cur2 += r.steps;
        ++si;
        if(si>15) break;
    }
    std::printf("总步数 %d, 占用格点 %zu\n", step, occ.size());
    return 0;
}
