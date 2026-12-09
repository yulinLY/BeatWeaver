// ============================================================================
//  misc/probe/genTemplates.cpp  -  自动生成几何自洽的形状模板
//  ---------------------------------------------------------------------------
//  手推转角序列极易出错（首版 8 个模板里 4 个会撞到自己）。这里用构造法生成：
//    - 方环：走 n×n 正方形，边转角固定，必定闭合
//    - 螺旋：边长为 1,1,2,2,3,3... 的同向螺旋，向外扩张不回头
//    - 阶梯：每次"右转、前进 k"，朝一个对角方向斜走，不会自交
//    - 锯齿：前进 k、折返，但每段都换到一条新行，不会重叠
//  生成后立刻用 placeTemplate 在空场地上验证，只输出能完整落位的。
// ============================================================================
#include "BwCommon.h"
#include "ChartTemplate.h"

#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

// 用给定的"步序列"构造转角：steps[i] = 走多少格再转
// turnDir = +1 右转 / -1 左转
std::vector<int> buildBySteps(const std::vector<int>& steps, int turnDir) {
    std::vector<int> turns;
    const int t = (turnDir > 0) ? 90 : 270;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        turns.push_back(t);
        for (int k = 0; k < steps[i]; ++k) {
            turns.push_back(0);
        }
    }
    return turns;
}

// 验证：空场地上能否完整落位
bool validate(const std::vector<int>& turns) {
    std::set<std::pair<long long, long long>> empty;
    empty.insert({0, 0});
    bw::ShapeTemplate tpl{"probe", turns};
    const std::vector<int> got = bw::placeTemplate(empty, 0, 0, 0, tpl, 0);
    return got.size() == turns.size();
}

void emit(const char* name, const std::vector<int>& turns) {
    if (!validate(turns)) {
        std::printf("// [丢弃] %s 无法完整落位\n", name);
        return;
    }
    std::printf("        {\"%s\", {", name);
    for (std::size_t i = 0; i < turns.size(); ++i) {
        std::printf("%s%d", (i == 0 ? "" : ","), turns[i]);
    }
    std::printf("}},\n");
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::printf("// 以下是自动验证通过的模板\n");

    // 方环：4 条边，每边 n-1 格（起点已占一格）
    for (int n : {3, 4, 5}) {
        std::vector<int> steps;
        for (int e = 0; e < 4; ++e) steps.push_back(n - 1);
        char nm[32];
        std::snprintf(nm, sizeof(nm), "方环%d", n);
        emit(nm, buildBySteps(steps, +1));
    }

    // 大螺旋：边长 1,1,2,2,3,3,4,4 同向
    for (int layers : {3, 4}) {
        std::vector<int> steps;
        for (int k = 1; k <= layers; ++k) {
            steps.push_back(k);
            steps.push_back(k);
        }
        char nm[32];
        std::snprintf(nm, sizeof(nm), "螺旋%d", layers);
        emit(nm, buildBySteps(steps, +1));
        std::snprintf(nm, sizeof(nm), "反螺旋%d", layers);
        emit(nm, buildBySteps(steps, -1));
    }

    // 阶梯：交替"右转前进 k / 右转前进 k"，朝对角走且不回叠
    //   先用 1,1 构成标准楼梯，再用 2,2 加宽
    for (int a : {1, 2}) {
        std::vector<int> steps;
        int step = a;
        for (int k = 0; k < 6; ++k) {
            steps.push_back(step);
            step = (step == a) ? a : a;
        }
        char nm[32];
        std::snprintf(nm, sizeof(nm), "阶梯%d", a);
        emit(nm, buildBySteps(steps, +1));
    }

    // 长直冲刺 + 掉头折返（保留"爆发"段感），折返后错开一行避免重叠
    {
        std::vector<int> turns;
        for (int i = 0; i < 5; ++i) turns.push_back(0);   // 冲 4 格
        turns.push_back(90);
        turns.push_back(0);
        turns.push_back(90);
        for (int i = 0; i < 4; ++i) turns.push_back(0);   // 回冲
        emit("冲刺", turns);
    }

    // 紧凑锯齿：右转前进 2、右转前进 2，短周期
    {
        std::vector<int> steps;
        for (int k = 0; k < 6; ++k) steps.push_back(2);
        emit("紧凑锯齿", buildBySteps(steps, +1));
    }

    return 0;
}
