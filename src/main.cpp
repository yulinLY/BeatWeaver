// ============================================================================
//  main.cpp  -  BeatWeaver 入口（模式选择器）
//  ---------------------------------------------------------------------------
//  两种运行形态：
//    1) 无参数启动  -> 交互式终端 REPL：`bw>` 提示符循环，逐条指令操作工作区
//                      （add / list / select / remove / build / export / set /
//                        info / help / exit），指令参数用 cmd 风格 /键:值 与 /开关
//    2) 带参数启动  -> 一次性 CLI（与原行为一致），执行完直接退出
//                      （bw.exe -i misc\input.mp3 -o out.zip -d P12）
//
//  注意：BW_AUDIOCORE_IMPL 让 miniaudio 的实现体只在本编译单元展开一次；
//        ZipExporter.h 内部展开 miniz 实现体（同样只在本编译单元）。
// ============================================================================
#define BW_AUDIOCORE_IMPL

#include "AudioCore.h"
#include "ChartBuilder.h"
#include "TerminalUI.h"
#include "ZipExporter.h"
#include "AdofaiLoader.h"  // 依赖 ZipExporter 已展开的 miniz 实现

#include "BwCommon.h"
#include "OneShot.h"
#include "CommandStack.h"  // 撤销 / 重做：整份快照，挂在 REPL 指令分发入口
#include "Repl.h"

#include <string>
#include <vector>

int main(int argc, char** argv) {
    // 控制台输出统一 UTF-8，保证中文与进度条方块字符正常显示（输入代码页保持系统默认）
    SetConsoleOutputCP(CP_UTF8);

    // argv 统一转为 UTF-8（Windows 上 CRT 给的是系统 ANSI 代码页）
    std::vector<std::string> argsUtf8;
    std::vector<char*>       argsPtr;
    bw::makeUtf8Argv(argc, argv, argsUtf8, argsPtr);

    // 无参数 = 交互式终端；带参数 = 原一次性 CLI（-h / -v 也走该分支）
    if (argc <= 1) {
        bw::Repl repl;
        return repl.run();
    }

    return bw::runOneShot(static_cast<int>(argsPtr.size()),
                          argsPtr.empty() ? nullptr : argsPtr.data());
}
