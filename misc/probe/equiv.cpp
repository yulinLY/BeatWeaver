#include <cmath>
#include <cstdio>
#include <vector>
#include <algorithm>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

double beats(double a){ double v=std::fabs(a); return (v<1e-9)?1.0:v/180.0; }

int main(){
    SetConsoleOutputCP(CP_UTF8);
    // 枚举 0..360 步进 15 度，找所有"两块砖耗时和相等"的组合
    std::printf("两块砖耗时等价组合（用于在不改时间轴的前提下重排）:\n");
    std::vector<double> angs;
    for(int a=0;a<360;a+=15) angs.push_back((double)a);
    angs.push_back(22.5); angs.push_back(45); angs.push_back(60); angs.push_back(12);
    std::sort(angs.begin(),angs.end());

    // 只列出与 (90,270) / (180,180) 等价的组合
    auto findEq=[&](double a,double b){
        std::printf("\n  (%g, %g) 共 %.4f 拍，等价组合:\n", a,b,beats(a)+beats(b));
        int n=0;
        for(double x:angs) for(double y:angs){
            if(std::fabs(beats(x)+beats(y)-(beats(a)+beats(b)))<1e-9 &&
               !(std::fabs(x-a)<1e-9 && std::fabs(y-b)<1e-9)){
                if(n++<8) std::printf("    (%g, %g)\n", x, y);
            }
        }
        std::printf("    共 %d 组\n", n);
    };
    findEq(180,180);
    findEq(90,270);
    findEq(0,180);
    findEq(60,120);
    return 0;
}
