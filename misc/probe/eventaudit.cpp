// ============================================================================
//  misc/probe/eventaudit.cpp  -  谱面事件审计
//  ---------------------------------------------------------------------------
//  检查一份 .adofai 里所有 action 的类型和字段是否合法。
//  合法清单来自：
//    · 真实谱面样本（D:/yingyue/III_ADOFAI/*.adofai）
//    · ADOFAI 官方编辑器文档
//
//  用法: eventaudit.exe <level.adofai>
//  退出码 0 = 全部合规
// ============================================================================
#include <windows.h>
#include "json.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
//  合法事件白名单：类型 -> 必需字段（含 floor / eventType）
// ---------------------------------------------------------------------------
static const std::map<std::string, std::vector<std::string>>& whitelist() {
    static const std::map<std::string, std::vector<std::string>> w = {
        // 来自真实谱面样本
        {"MoveCamera",
         {"floor", "eventType", "position", "rotation", "zoom", "duration", "angleOffset"}},
        {"Bloom", {"floor", "eventType", "threshold", "intensity", "duration", "angleOffset"}},
        {"ShakeScreen",
         {"floor", "eventType", "intensity", "intensityTo", "intensityToDuration", "duration",
          "angleOffset"}},
        {"Flash", {"floor", "eventType", "color", "opacity", "duration", "angleOffset"}},
        {"Twirl", {"floor", "eventType"}},
        // 来自官方文档 + 真实谱面样例（dogstep.adofai / gr.adofai）
        {"SetSpeed",
         {"floor", "eventType", "speedType", "beatsPerMinute", "bpmMultiplier", "angleOffset"}},
    };
    return w;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) {
        std::printf("用法: eventaudit.exe <level.adofai>\n");
        return 1;
    }

    std::ifstream f(argv[1]);
    if (!f) {
        std::printf("打不开: %s\n", argv[1]);
        return 1;
    }
    nlohmann::json j;
    try {
        f >> j;
    } catch (const std::exception& e) {
        std::printf("JSON 解析失败: %s\n", e.what());
        return 1;
    }

    const int tileCount = static_cast<int>(j.value("angleData", nlohmann::json::array()).size());
    std::printf("砖数: %d\n", tileCount);

    if (!j.contains("actions")) {
        std::printf("没有 actions 字段\n");
        return 0;
    }

    const auto&                                               wl = whitelist();
    std::map<std::string, int>                                typeCount;
    std::map<int, std::vector<std::string>>                   floorTypes;
    std::vector<std::string>                                  problems;

    for (const auto& a : j["actions"]) {
        if (!a.is_object()) {
            problems.push_back("action 不是对象");
            continue;
        }
        if (!a.contains("eventType")) {
            problems.push_back("action 缺少 eventType");
            continue;
        }
        const std::string type  = a["eventType"].get<std::string>();
        const int         floor = a.value("floor", -1);
        ++typeCount[type];
        floorTypes[floor].push_back(type);

        // 1) 类型必须在白名单
        auto it = wl.find(type);
        if (it == wl.end()) {
            problems.push_back("未知事件类型: " + type);
            continue;
        }

        // 2) floor 范围
        if (floor < 0 || floor >= tileCount) {
            problems.push_back(type + " 的 floor 越界: " + std::to_string(floor));
        }

        // 3) 字段必须与白名单完全一致（多一个少一个都算）
        std::vector<std::string> got;
        for (auto& kv : a.items()) {
            got.push_back(kv.key());
        }
        std::sort(got.begin(), got.end());
        std::vector<std::string> want = it->second;
        std::sort(want.begin(), want.end());
        if (got != want) {
            std::string msg = type + " 字段不符\n      期望: ";
            for (auto& s : want) msg += s + " ";
            msg += "\n      实际: ";
            for (auto& s : got) msg += s + " ";
            problems.push_back(msg);
        }
    }

    // 4) 同一 floor 多个同类型事件（MoveCamera 等可以并存，
    //    但完全重复的同类型同参数可疑）
    for (auto& kv : floorTypes) {
        std::map<std::string, int> cnt;
        for (auto& t : kv.second) ++cnt[t];
        for (auto& c : cnt) {
            if (c.second > 3) {
                problems.push_back("floor " + std::to_string(kv.first) + " 上 " + c.first +
                                   " 出现 " + std::to_string(c.second) + " 次（可能叠加过多）");
            }
        }
    }

    std::printf("\n事件类型统计:\n");
    for (auto& kv : typeCount) {
        std::printf("  %-16s x %d\n", kv.first.c_str(), kv.second);
    }

    if (problems.empty()) {
        std::printf("\n全部合规 ✔\n");
        return 0;
    }

    std::printf("\n发现 %zu 个问题:\n", problems.size());
    for (const auto& p : problems) {
        std::printf("  ✗ %s\n", p.c_str());
    }
    return 1;
}
