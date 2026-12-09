// ============================================================================
//  misc/probe/duration.cpp  -  精确计算谱面在游戏里的实际时长
//  ---------------------------------------------------------------------------
//  按 ADOFAI 的计时规则逐砖累加：
//    单砖耗时 = |angleData| / 180 拍   （0° 例外按 1 拍）
//    有 SetSpeed 时按当前倍率折算：
//    实际耗时 = 基础耗时 / bpmMultiplier
//  与音频时长对比，找出"音乐半途停止"的量化依据。
// ============================================================================
#include <windows.h>
#include "json.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) {
        std::printf("用法: duration.exe <level.adofai> [音频时长秒]\n");
        return 1;
    }

    std::ifstream f(argv[1]);
    if (!f) {
        std::printf("打不开: %s\n", argv[1]);
        return 1;
    }
    nlohmann::json j;
    f >> j;

    const double bpm     = j["settings"]["bpm"].get<double>();
    const double offsetS = j["settings"]["offset"].get<double>() / 1000.0;
    const double period  = 60.0 / bpm;

    // 收集 SetSpeed
    std::map<int, double> speeds;
    for (auto& a : j["actions"]) {
        if (a.contains("eventType") && a["eventType"] == "SetSpeed") {
            speeds[a["floor"].get<int>()] = a["bpmMultiplier"].get<double>();
        }
    }

    const auto& ang = j["angleData"];
    double      mult = 1.0;
    double      t    = offsetS;
    double      beats = 0.0;
    double      lastChangeSec = 0.0;

    for (std::size_t i = 0; i < ang.size(); ++i) {
        auto it = speeds.find(static_cast<int>(i));
        if (it != speeds.end()) {
            mult = it->second;
            lastChangeSec = t;
        }
        double v = std::fabs(ang[i].get<double>());
        // 999 = 中旋标记，按 1 拍处理
        double b = (v < 1e-9 || v >= 998.0) ? 1.0 : v / 180.0;
        beats += b;
        t += b * period / mult;
    }

    std::printf("BPM        : %.3f  (拍长 %.4f s)\n", bpm, period);
    std::printf("offset     : %.0f ms\n", offsetS * 1000.0);
    std::printf("砖数       : %zu\n", ang.size());
    std::printf("总拍数     : %.2f\n", beats);
    std::printf("SetSpeed   : %zu 条\n", speeds.size());
    std::printf("末次变速   : %.1f s\n", lastChangeSec);
    std::printf("谱面结束   : %.2f s\n", t);

    if (argc >= 3) {
        const double audio = std::atof(argv[2]);
        std::printf("音频时长   : %.2f s\n", audio);
        std::printf("差值       : %+.2f s  (%.1f%%)\n", t - audio,
                    (audio > 0) ? (t / audio * 100.0) : 0.0);
    }
    return 0;
}

