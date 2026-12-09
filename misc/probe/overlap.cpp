// 检测谱面的砖块重合：把角度按游戏口径转成坐标，统计重复落点
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

int main(int argc,char**argv){
    SetConsoleOutputCP(CP_UTF8);
    if(argc<2){ std::printf("用法: overlap.exe <角度列表,逗号分隔>\n"); return 1; }
    std::vector<double> angles;
    {
        std::string s=argv[1]; std::string cur;
        for(size_t i=0;i<=s.size();++i){
            char c=(i<s.size())?s[i]:',';
            if(c==','){ if(!cur.empty()){ angles.push_back(std::atof(cur.c_str())); cur.clear(); } }
            else cur.push_back(c);
        }
    }
    // ADOFAI: angleData[i] 是相对转角；位置 = 累加单位方向
    double x=0,y=0,abs=0;
    std::map<std::pair<long long,long long>,int> hits;
    std::map<double,int> angHist;
    int overlaps=0;
    hits[{0,0}]=1;
    for(size_t i=1;i<angles.size();++i){
        double a=angles[i];
        if(a==999){ /* 中旋不改变朝向 */ }
        else abs += a;
        const double rad = (90.0 - abs) * 3.14159265358979 / 180.0;  // 0度=上
        x += std::cos(rad);
        y += std::sin(rad);
        // 按 1e-3 量化（砖块间距为 1）
        auto key=std::make_pair((long long)std::llround(x*1000), (long long)std::llround(y*1000));
        if(hits.count(key)){ ++overlaps; }
        hits[key]++;
        angHist[a]++;
    }
    std::printf("砖数 %zu，不同位置 %zu，重合 %d 次\n", angles.size(), hits.size(), overlaps);
    std::printf("角度种类 %zu 种\n", angHist.size());
    int shown=0;
    for(auto&kv:angHist){ if(shown++<20) std::printf("  %g° x%d\n", kv.first, kv.second); }
    if(angHist.size()>20) std::printf("  ...\n");
    return 0;
}
