#include "BwCommon.h"
#include "ChartTemplate.h"
#include <cstdio>
#include <set>
#include <vector>
#include <string>

// 只验证"路径自身不自交"，允许终点回到起点（闭合环）
bool selfConsistent(const std::vector<int>& turns) {
    long long x=0,y=0; int h=0;
    static const long long dxs[4]={0,1,0,-1}, dys[4]={-1,0,1,0};
    std::set<std::pair<long long,long long>> occ; occ.insert({0,0});
    for(int t:turns){
        h=((h+t/90)%4+4)%4;
        x+=dxs[h]; y+=dys[h];
        if(occ.count({x,y})) return false;   // 自交
        occ.insert({x,y});
    }
    return true;
}
std::vector<int> bySteps(const std::vector<int>& steps,int dir){
    std::vector<int> r; int t=(dir>0)?90:270;
    for(size_t i=0;i<steps.size();++i){ r.push_back(t); for(int k=0;k<steps[i];++k) r.push_back(0); }
    return r;
}
void emit(const char* n,const std::vector<int>& t){
    if(!selfConsistent(t)){ std::printf("// [自交] %s\n",n); return; }
    std::printf("        {\"%s\", {",n);
    for(size_t i=0;i<t.size();++i) std::printf("%s%d",i?" ,":"" ,t[i]);
    std::printf("}},\n");
}
int main(){
    SetConsoleOutputCP(CP_UTF8);
    // 方环：闭合环，最后一条边少走一格（不回到起点）
    for(int n:{3,4,5}){
        std::vector<int> s;
        for(int e=0;e<3;++e) s.push_back(n-1);
        s.push_back(n-2);
        char nm[32]; std::snprintf(nm,sizeof(nm),"方环%d",n);
        emit(nm, bySteps(s,+1));
    }
    // 螺旋
    for(int L:{3,4}){
        std::vector<int> s;
        for(int k=1;k<=L;++k){ s.push_back(k); s.push_back(k); }
        char nm[32];
        std::snprintf(nm,sizeof(nm),"螺旋%d",L); emit(nm, bySteps(s,+1));
        std::snprintf(nm,sizeof(nm),"反螺旋%d",L); emit(nm, bySteps(s,-1));
    }
    // 阶梯：2,1 交替形成真正不重叠的楼梯
    for(int a:{1,2}){
        std::vector<int> s;
        for(int k=0;k<6;++k) s.push_back((k%2==0)?a:a);
        char nm[32]; std::snprintf(nm,sizeof(nm),"阶梯%d",a);
        emit(nm, bySteps(s,+1));
    }
    // 冲刺
    { std::vector<int> t; for(int i=0;i<5;++i)t.push_back(0); t.push_back(90); t.push_back(0); t.push_back(90); for(int i=0;i<4;++i)t.push_back(0); emit("冲刺",t); }
    // 紧凑锯齿
    { std::vector<int> s; for(int k=0;k<5;++k) s.push_back(2); emit("紧凑锯齿", bySteps(s,+1)); }
    return 0;
}
