// ============================================================================
//  tools/chartmetrics.cpp  -  谱面几何健康度度量（开发期工具，不参与 bw.exe 构建）
//  ---------------------------------------------------------------------------
//  目的：把"这张谱面好不好"从主观观感变成可复现的数字，用于：
//    1) 版本间回归对比（改算法前后同一首曲子逐项对照）
//    2) 难度梯度是否真正单调的客观依据
//    3) 发现"来回摆动""原地打转""过度稠密"这类观感缺陷
//
//  用法：
//    chartmetrics.exe <谱面 zip 或 .adofai> [显示前 N 个角度]
//
//  指标口径全部以游戏真实计时为准：单砖耗时 = |转角|/180 拍（0° 直行按 1 拍）。
// ============================================================================
#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ZipExporter.h"
#include "AdofaiLoader.h"   // loadChart：读取 .adofai / 谱面 zip

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

struct Metrics {
    std::size_t tiles        = 0;
    int          n0 = 0, n90 = 0, n180 = 0, n270 = 0, n999 = 0;
    double       beats       = 0.0;
    double       turnRatio   = 0.0;   // (90+270) / 总砖数
    double       altRate     = 0.0;   // 相邻两次转向中"左右相反"的占比，100% = 原地摆动
    int          maxSameRun  = 0;     // 最长连续同向转弯长度（>2 才有绕圈形状）
    int          selfCross   = 0;     // 路径自交次数（边与边相交，不含相邻共享端点）
    int          revisit     = 0;     // 重复访问同一格点的次数
    double       bboxW       = 0.0;
    double       bboxH       = 0.0;
    double       bboxArea    = 0.0;
    double       density     = 0.0;   // 砖数 / 包围盒面积，高 = 挤在一小块
    double       lenSec      = 0.0;
    int          backtracks  = 0;     // 180° 掉头次数
};

// 线段相交（仅用于非相邻边的自交检测）
bool segIntersect(long long ax, long long ay, long long bx, long long by,
                  long long cx, long long cy, long long dx, long long dy) {
    auto cross = [](long long ox, long long oy, long long px, long long py,
                    long long qx, long long qy) -> long long {
        return (px - ox) * (qy - oy) - (py - oy) * (qx - ox);
    };
    const long long d1 = cross(cx, cy, dx, dy, ax, ay);
    const long long d2 = cross(cx, cy, dx, dy, bx, by);
    const long long d3 = cross(ax, ay, bx, by, cx, cy);
    const long long d4 = cross(ax, ay, bx, by, dx, dy);
    return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
           ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> store;
    std::vector<char*>       ptrs;
    bw::makeUtf8Argv(argc, argv, store, ptrs);

    if (ptrs.size() < 2) {
        std::printf("用法: chartmetrics.exe <谱面.zip 或 .adofai> [前N个角度]\n");
        return 1;
    }
    const std::string path   = ptrs[1];
    const int         showN  = (ptrs.size() > 2) ? std::atoi(ptrs[2]) : 40;

    // 解压 / 读取谱面 zip，拿到 level.adofai 以及 settings.bpm
    bw::adofai::SourceInfo src;
    bw::ChartPath          chart;
    std::string            err;
    const std::string      extractDir = bw::joinPath(bw::dirName(path), "_metrics_tmp");
    if (!bw::adofai::loadChart(path, extractDir, src, chart, err)) {
        std::printf("[错误] 读取谱面失败: %s\n", err.c_str());
        return 1;
    }

    const double periodSec = (src.bpm > 0.0) ? (60.0 / src.bpm) : 0.5;

    // ---- 变速事件表：floor -> bpmMultiplier ----
    //
    // 【必须处理 SetSpeed】早期版本直接按 angleData × 拍长累加，忽略了变速事件，
    // 于是带变速的谱面被误报成"超出音频 2~5%"（实测 P20 报 105%，
    // 按游戏口径逐砖折算其实是 99.8%）。
    std::map<int, double> speedByFloor;
    for (const auto& act : src.rawActions) {
        if (!act.is_object()) {
            continue;
        }
        const auto et = act.find("eventType");
        if (et == act.end() || !et->is_string() || et->get<std::string>() != "SetSpeed") {
            continue;
        }
        const auto fl = act.find("floor");
        if (fl == act.end() || !fl->is_number_integer()) {
            continue;
        }
        double mult = 1.0;
        const auto mm = act.find("bpmMultiplier");
        if (mm != act.end() && mm->is_number()) {
            mult = mm->get<double>();
        }
        if (mult <= 0.0) {
            mult = 1.0;
        }
        speedByFloor[fl->get<int>()] = mult;
    }

    // ---- 角度序列与世界坐标（与游戏一致的计时口径）----
    Metrics m;
    m.tiles = chart.steps.size();
    std::vector<int>    angles;
    std::vector<double> beatAt;   // 每块砖抵达时已累计的拍数
    angles.reserve(m.tiles);
    beatAt.reserve(m.tiles);

    // 游戏计时的单砖耗时：0° 直行 = 1 拍（特例），其余 = |转角|/180 拍
    auto tileBeats = [](int a) -> double {
        if (a == 999) return 1.0;
        const double abs = std::fabs(static_cast<double>(a));
        return (abs < 1e-9) ? 1.0 : abs / 180.0;
    };

    double cumBeats = 0.0;
    double cumSec   = 0.0;      // 按 SetSpeed 逐砖折算的真实秒数
    double curMult  = 1.0;      // 当前生效的 BPM 倍率

    for (std::size_t i = 0; i < chart.steps.size(); ++i) {
        const bw::Step& s = chart.steps[i];
        int a = 0;
        if (s.midSpin) {
            a = 999;
            ++m.n999;
        } else {
            a = static_cast<int>(std::llround(s.angle)) % 360;
            if (a < 0) a += 360;
            if (a == 0) ++m.n0;
            else if (a == 90) ++m.n90;
            else if (a == 180) ++m.n180;
            else ++m.n270;
        }
        // 该砖上若挂有 SetSpeed，从这一砖起换用新倍率（与游戏语义一致）
        const auto sp = speedByFloor.find(static_cast<int>(i));
        if (sp != speedByFloor.end()) {
            curMult = sp->second;
        }
        // 转子的整圈由 Twirl 事件表达，angleData 里仍是 |转角|，按原值计时
        angles.push_back(a);
        if (i > 0) {
            const double b = tileBeats(a);
            cumBeats += b;
            cumSec += b * periodSec / curMult;
        }
        beatAt.push_back(cumBeats);
    }
    m.beats  = cumBeats;
    m.lenSec = cumSec;   // 用真实时长（已含变速），不再简单乘拍长
    m.backtracks = m.n180;

    // ---- 转向率 / 交替率 / 最长同向串 ----
    int turns = 0, alts = 0;
    int runDir = 0, runLen = 0;
    for (std::size_t i = 1; i < angles.size(); ++i) {
        const int a = angles[i];
        if (a != 90 && a != 270) {
            runDir = 0;
            runLen = 0;
            continue;
        }
        if (runDir == a) {
            ++runLen;
        } else {
            runDir = a;
            runLen = 1;
        }
        m.maxSameRun = std::max(m.maxSameRun, runLen);
        if (i >= 2) {
            const int prev = angles[i - 1];
            if ((prev == 90 || prev == 270)) {
                ++turns;
                if (prev != a) ++alts;
            }
        }
    }
    const int totalTurns = m.n90 + m.n270;
    m.turnRatio = (m.tiles > 0) ? static_cast<double>(totalTurns) / static_cast<double>(m.tiles - 1) : 0.0;
    m.altRate   = (turns > 0) ? static_cast<double>(alts) / static_cast<double>(turns) : 0.0;

    // ---- 走位几何 ----
    long long x = 0, y = 0;
    long long minX = 0, maxX = 0, minY = 0, maxY = 0;
    std::vector<std::pair<long long, long long>> pts;
    pts.emplace_back(0, 0);
    std::map<std::pair<long long, long long>, int> visitCount;
    visitCount[{0, 0}] = 1;
    int heading = 0;  // 0 上 / 1 右 / 2 下 / 3 左

    for (std::size_t i = 1; i < angles.size(); ++i) {
        int a = angles[i];
        if (a == 999) a = 180;             // 中旋不改变朝向
        heading = ((heading + a / 90) % 4 + 4) % 4;
        static const long long dxs[4] = {0, 1, 0, -1};
        static const long long dys[4] = {-1, 0, 1, 0};
        x += dxs[heading];
        y += dys[heading];
        pts.emplace_back(x, y);
        const auto key = std::make_pair(x, y);
        if (visitCount[key]++ > 0) {
            ++m.revisit;
        }
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    }
    m.bboxW    = static_cast<double>(maxX - minX);
    m.bboxH    = static_cast<double>(maxY - minY);
    m.bboxArea = std::max(1.0, m.bboxW * m.bboxH);
    m.density  = (m.bboxArea > 0.0) ? static_cast<double>(m.tiles) / m.bboxArea : 0.0;

    // 自交：非相邻线段相交
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
        for (std::size_t j = i + 2; j + 1 < pts.size(); ++j) {
            if (i == 0 && j + 1 == pts.size() - 1) continue;
            if (segIntersect(pts[i].first, pts[i].second, pts[i + 1].first, pts[i + 1].second,
                             pts[j].first, pts[j].second, pts[j + 1].first, pts[j + 1].second)) {
                ++m.selfCross;
            }
        }
    }

    // ---- 输出 ----
    std::printf("谱面: %s\n", bw::fileName(path).c_str());
    std::printf("BPM %.3f   拍长 %.6fs   谱面时长 %.3fs\n", src.bpm, periodSec, m.lenSec);
    std::printf("--------------------------------------------------------------\n");
    std::printf("砖数            %zu\n", m.tiles);
    std::printf("角度分布        0°=%d  90°=%d  180°=%d  270°=%d  999=%d\n", m.n0, m.n90,
                m.n180, m.n270, m.n999);
    std::printf("总拍数          %.2f  (%.2f 秒)\n", m.beats, m.lenSec);
    std::printf("--------------------------------------------------------------\n");
    std::printf("转向率          %.2f%%   （(90+270)/总砖数；越高越碎）\n", 100.0 * m.turnRatio);
    std::printf("交替率          %.2f%%   （100%% = 全程原地来回摆动，越低越接近绕圈）\n",
                100.0 * m.altRate);
    std::printf("最长同向转弯    %d       （>=3 才会长出方形环/螺旋）\n", m.maxSameRun);
    std::printf("180°掉头        %d\n", m.backtracks);
    std::printf("自交次数        %d\n", m.selfCross);
    std::printf("重复访问格点    %d\n", m.revisit);
    std::printf("包围盒          %lld x %lld  (面积 %lld)\n", maxX - minX, maxY - minY,
                (maxX - minX) * (maxY - minY));
    std::printf("砖密度          %.4f 砖/格²  （越高越挤在角落）\n", m.density);
    std::printf("--------------------------------------------------------------\n");
    if (showN > 0) {
        std::printf("前 %d 个角度: ", showN);
        const int lim = std::min<int>(showN, static_cast<int>(angles.size()));
        for (int i = 0; i < lim; ++i) {
            std::printf("%s%d", (i == 0 ? "" : ","), angles[static_cast<std::size_t>(i)]);
        }
        std::printf("\n");
    }
    return 0;
}
