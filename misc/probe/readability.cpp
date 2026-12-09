// ============================================================================
//  misc/probe/readability.cpp  -  谱面可读性诊断
//  ---------------------------------------------------------------------------
//  现有 tidy 只检测"同一格重复占用 / 步长越格 / 非法转角"，
//  但用户实际感受到的"读不出谱"是另一组问题：
//
//    1) 视觉挤压：路径在空间上反复靠近自己（相邻几条轨道几乎贴在一起）
//    2) 角度跳变：相邻两砖方向突变过大，视线跟丢
//    3) 长时间同角：连续多块砖同方向，节奏看不清
//    4) 极小夹角：单砖转角很小（如 12°），视觉上像在原地
//    5) 180° 掉头：路径直接折返，轨道重叠
//
//  本工具量化这五项，作为 tidy 升级的依据与回归指标。
// ============================================================================
#define BW_AUDIOCORE_IMPL
#include "AudioCore.h"
#include "BwCommon.h"
#include "ZipExporter.h"
#include "AdofaiLoader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

struct Report {
    std::size_t tiles = 0;
    int  n180      = 0;   // 180° 掉头数
    int  maxSameRun = 0;  // 最长连续同角
    int  smallAngle = 0;  // |转角| < 20° 的砖数
    int  squeeze   = 0;   // 空间挤压对数（非相邻砖距离 < 1.5 格）
    int  minSqueezeDist10 = 1000;  // 最近的非相邻距离（×10）
    double avgTurn = 0.0;
    int  angleKinds = 0;
    std::string angles;
};

Report analyze(const bw::ChartPath& chart) {
    Report r;
    const std::size_t n = chart.steps.size();
    r.tiles = n;
    if (n < 2) {
        return r;
    }

    std::vector<double> ang;
    ang.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        double a = chart.steps[i].midSpin ? 999.0 : chart.steps[i].angle;
        ang.push_back(a);
    }

    // 1) 180° 掉头 / 小角度 / 平均转角
    double sum = 0.0;
    for (std::size_t i = 1; i < n; ++i) {
        const double a = std::fabs(ang[i]);
        if (a > 900.0) continue;
        const double norm = std::fmod(a, 360.0);
        if (std::fabs(norm - 180.0) < 1e-6) ++r.n180;
        if (norm < 20.0 && norm > 1e-9) ++r.smallAngle;
        sum += norm;
    }
    r.avgTurn = sum / static_cast<double>(n - 1);

    // 2) 最长连续同角
    int run = 1;
    for (std::size_t i = 2; i < n; ++i) {
        if (std::fabs(ang[i] - ang[i - 1]) < 1e-9) {
            ++run;
            r.maxSameRun = std::max(r.maxSameRun, run);
        } else {
            run = 1;
        }
    }
    r.maxSameRun = std::max(r.maxSameRun, 1);

    // 3) 角度种类
    std::vector<double> u = ang;
    std::sort(u.begin(), u.end());
    u.erase(std::unique(u.begin(), u.end(),
                        [](double a, double b) { return std::fabs(a - b) < 1e-6; }),
            u.end());
    r.angleKinds = static_cast<int>(u.size());

    // 4) 空间挤压：用 Step::pos（构造器已派生好坐标）
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t lim = std::min<std::size_t>(i + 40, n);
        for (std::size_t k = i + 3; k < lim; ++k) {
            const double dx = chart.steps[i].pos.x - chart.steps[k].pos.x;
            const double dy = chart.steps[i].pos.y - chart.steps[k].pos.y;
            const double d2 = dx * dx + dy * dy;
            if (d2 < 2.25) {   // 1.5 格
                ++r.squeeze;
                r.minSqueezeDist10 = std::min(r.minSqueezeDist10,
                                              static_cast<int>(std::lround(std::sqrt(d2) * 10.0)));
            }
        }
    }
    return r;
}

void print(const char* name, const Report& r) {
    std::printf("%-10s 砖 %4zu ｜ 180° %3d ｜ 最长同角 %2d ｜ 小角度 %3d ｜ "
                "空间挤压 %4d 对 ｜ 角度种类 %2d ｜ 平均转角 %.1f°\n",
                name, r.tiles, r.n180, r.maxSameRun, r.smallAngle, r.squeeze, r.angleKinds,
                r.avgTurn);
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) {
        std::printf("用法: readability.exe <谱面.zip> [<谱面2.zip> ...]\n");
        return 1;
    }

    std::vector<std::string> store;
    std::vector<char*>       ptrs;
    bw::makeUtf8Argv(argc, argv, store, ptrs);

    for (int i = 1; i < static_cast<int>(ptrs.size()); ++i) {
        const std::string path = ptrs[i];
        bw::adofai::SourceInfo src;
        bw::ChartPath          chart;
        std::string            err;
        const std::string      tmp = bw::joinPath(bw::dirName(path), "_rd_tmp");
        if (!bw::adofai::loadChart(path, tmp, src, chart, err)) {
            std::printf("%-10s 读取失败: %s\n", bw::fileName(path).c_str(), err.c_str());
            continue;
        }
        print(bw::fileName(path).c_str(), analyze(chart));
    }
    return 0;
}
