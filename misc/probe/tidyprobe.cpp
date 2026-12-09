// ============================================================================
//  misc/probe/tidyprobe.cpp  -  验证可读性整理层的实际效果
//  ---------------------------------------------------------------------------
//  读入真实谱面，跑 tidyReadability，对比整理前后的可读性指标，
//  并验证总拍数逐位不变（这是硬红线）。
// ============================================================================
#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ZipExporter.h"
#include "AdofaiLoader.h"
#include "ChartReadability.h"

#include <cstdio>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) {
        std::printf("用法: tidyprobe.exe <谱面.zip> [level]\n");
        return 1;
    }
    std::vector<std::string> store;
    std::vector<char*>       ptrs;
    bw::makeUtf8Argv(argc, argv, store, ptrs);

    const std::string path = ptrs[1];
    const int         lvl  = (ptrs.size() > 2) ? std::atoi(ptrs[2]) : 5;

    bw::adofai::SourceInfo src;
    bw::ChartPath          chart;
    std::string            err;
    const std::string      tmp = bw::joinPath(bw::dirName(path), "_tp_tmp");
    if (!bw::adofai::loadChart(path, tmp, src, chart, err)) {
        std::printf("读取失败: %s\n", err.c_str());
        return 1;
    }

    // 载入后重建几何，保证 pos 与 angle 一致
    bw::readability_detail::rebuildGeometry(chart.steps);

    bw::ReadabilityOptions opt;
    opt.level = lvl;

    const bw::ReadabilityResult r = bw::tidyReadability(chart.steps, opt, src.bpm);

    auto show = [](const char* tag, const bw::ReadabilityStats& s) {
        std::printf("%s 小角度 %3d ｜ 挤压 %4d ｜ 最长同角 %2d ｜ 180° %3d ｜ 角度种类 %2d ｜ "
                    "平均 %.1f° ｜ 分数 %.1f\n",
                    tag, s.smallAngle, s.squeeze, s.maxSameRun, s.n180, s.angleKinds, s.avgTurnDeg,
                    s.score());
    };

    std::printf("谱面: %s  砖 %zu  level %d\n", bw::fileName(path).c_str(), chart.steps.size(),
                lvl);
    show("  整理前", r.before);
    show("  整理后", r.after);
    std::printf("  轮数 %d ｜ 打断长串 %d ｜ 挤压减少 %d ｜ 耗时 %.1f ms ｜ 总拍数保持: %s\n",
                r.passes, r.runsBroken, r.squeezeReduced, r.elapsedMs,
                r.timingPreserved ? "是" : "否");
    std::printf("  结论: %s\n", r.improved ? "已改善" : "无改善");
    return r.timingPreserved ? 0 : 2;
}
