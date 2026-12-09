// 穷举：哪些模式能连续使用（多段拼接）而不堵死
// 测试方法：用一个模式走 50 砖，再用另一个模式走 50 砖，看能否完成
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

static const long long kDx[4]={0,1,0,-1}, kDy[4]={-1,0,1,0};

struct St {
    std::set<std::pair<long long,long long>> occ;
    long long x=0,y=0; int dir=0;
    bool blk(int t) const { int nd=((dir+t/90)%4+4)%4; return occ.count({x+kDx[nd],y+kDy[nd]})!=0; }
    void step(int t){ dir=((dir+t/90)%4+4)%4; x+=kDx[dir]; y+=kDy[dir]; occ.insert({x,y}); }
};

// 走 n 步，模式周期循环；返回实际走了几步
int walk(St& s, const std::vector<int>& pat, int n){
    int cursor=0, dashRun=0, done=0;
    for(int i=0;i<n;++i){
        int want=pat[cursor%pat.size()];
        int ch=-1;
        if(!s.blk(want)){ ch=want; dashRun=0; }
        else if(dashRun<2 && !s.blk(0)){ ch=0; ++dashRun; }
        else if(!s.blk(360-want)){ ch=360-want; dashRun=0; }
        else break;
        ++cursor;
        s.step(ch); ++done;
    }
    return done;
}

int main(){
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::pair<std::string,std::vector<int>>> pats = {
        {"90",{90}}, {"270",{270}},
        {"90x2",{90,90}}, {"270x2",{270,270}},
        {"90,90,90,270",{90,90,90,270}},
        {"270,270,270,90",{270,270,270,90}},
        {"90,270,90,270",{90,270,90,270}},
        {"90,90,270,270",{90,90,270,270}},
    };
    std::printf("%-16s 单独走200步\n", "模式");
    for(auto& p: pats){
        St s; s.occ.insert({0,0});
        int n=walk(s,p.second,200);
        std::printf("%-16s %3d %s\n", p.first.c_str(), n, n>=200?"OK":"堵死");
    }
    std::printf("\n两段拼接（各100步）: A -> B\n");
    std::printf("%-16s", "A\\B");
    for(auto& q: pats) std::printf("%-8s", q.first.c_str());
    std::printf("\n");
    for(auto& p: pats){
        std::printf("%-16s", p.first.c_str());
        for(auto& q: pats){
            St s; s.occ.insert({0,0});
            int a=walk(s,p.second,100);
            int b=walk(s,q.second,100);
            std::printf("%-8s", (a>=100&&b>=100)?"OK":(a>=100?"A_OK":"死"));
        }
        std::printf("\n");
    }
    return 0;
}
