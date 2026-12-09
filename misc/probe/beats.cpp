// 计算模板组合能消耗多少拍，验证"装不满"假设
#include "BwCommon.h"
#include "ChartTemplate.h"
#include <cstdio>
#include <cmath>

int main(){
    SetConsoleOutputCP(CP_UTF8);
    const auto& lib = bw::shapeLibrary();
    std::printf("%-10s %5s %8s %s\n","模板","砖数","总拍数","说明");
    double tot=0;
    for(const auto& t: lib){
        double beats=0;
        for(int a: t.turns) beats += (a==0)?1.0:std::fabs((double)a)/180.0;
        tot+=beats;
        std::printf("%-10s %5zu %8.2f\n", t.name, t.turns.size(), beats);
    }
    std::printf("\n全部 %zu 个模板合计 %.2f 拍\n", lib.size(), tot);
    std::printf("全曲需要 434 拍 -> 需重复铺满 %.1f 轮\n", 434.0/tot);
    std::printf("\n若每个模板消耗约 %.1f 拍，434 拍需约 %.0f 段\n", tot/lib.size(), 434.0/(tot/lib.size()));
    return 0;
}
