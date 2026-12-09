#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "json.hpp"
#include <fstream>
#include <windows.h>
using json = nlohmann::json;
int main(int argc, char** argv){
    SetConsoleOutputCP(CP_UTF8);
    std::ifstream f("output/_t.json");
    // 直接从 zip 解出的 adofai 读
    std::ifstream in("output/_lvl.adofai");
    if(!in){ std::printf("need file\n"); return 1; }
    json j; in >> j;
    const double bpm = j["settings"]["bpm"].get<double>();
    const double T = 60.0/bpm;
    std::map<int,double> sp;
    for(auto& a : j["actions"]) {
        if(a.contains("eventType") && a["eventType"]=="SetSpeed")
            sp[a["floor"].get<int>()] = a["bpmMultiplier"].get<double>();
    }
    double mult=1.0, tot=0.0, beats=0.0;
    int over10=0, over5=0;
    auto& ang = j["angleData"];
    double mx=0.0;
    for(size_t i=1;i<ang.size();++i){
        auto it = sp.find((int)i);
        if(it!=sp.end()) mult = it->second;
        double v = std::fabs(ang[i].get<double>());
        double b = (v<1e-9)?1.0:v/180.0;
        beats += b;
        double dt = b*T/mult;
        mx = std::max(mx,dt);
        tot += dt;
        if(mult>10.0-1e-9) ++over10;
        if(mult>5.0) ++over5;
    }
    std::printf("BPM %.2f 拍长 %.4f\n", bpm, T);
    std::printf("砖 %zu  总拍 %.1f  总时长 %.1f s\n", ang.size(), beats, tot);
    std::printf("最大单砖耗时 %.3f s\n", mx);
    std::printf("倍率>=10 的砖 %d 块, 倍率>5 的 %d 块\n", over10, over5);
    return 0;
}

