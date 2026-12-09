#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ChartTemplate.h"
#include "ChartPolygon.h"
#include "ZipExporter.h"
#include <cstdio>
#include <cmath>
#include <random>
#include <set>
int main(){
    SetConsoleOutputCP(CP_UTF8);
    const auto& lib = bw::polygonLibrary();
    std::printf("各模板单圈转角序列（验证是否含 45/60/22.5 等小数）:\n");
    for(size_t i=0;i<8 && i<lib.size();++i){
        const auto& t = lib[i];
        auto turns = bw::polygonTurns(t, bw::defaultGrowth(t));
        std::printf("  %-10s 边=%2d : ", t.name, t.sides);
        for(size_t k=0;k<turns.size() && k<10;++k) std::printf("%g ", turns[k]);
        std::printf("\n");
    }
    std::printf("\n八角的 cycle 长度与内容:\n");
    for(const auto& t : lib){
        if(std::string(t.name).find("八角") != std::string::npos){
            auto turns = bw::polygonTurns(t, 0);
            std::printf("  %-10s : ", t.name);
            for(double v : turns) std::printf("%g ", v);
            std::printf("\n");
        }
    }
    return 0;
}
