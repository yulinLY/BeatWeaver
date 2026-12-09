// ============================================================================
//  main.cpp  -  BeatWeaver 命令行入口
//              阶段一（音频/BPM）+ 阶段二（步进序列）+ 阶段三（.adofai + zip）
//              + 阶段四（CLI11 参数化）+ 阶段五（终端 UI：ANSI 彩色 + 真实进度条）
//  流程：解析参数 -> 校验参数 -> 解码音频 -> 节拍检测 -> 节拍转步进序列
//        -> 导出 .adofai -> 打包 zip
//  注意：BW_AUDIOCORE_IMPL 让 miniaudio 的实现体只在本编译单元展开一次；
//        ZipExporter.h 内部展开 miniz 实现体（同样只在本编译单元）。
// ============================================================================
#define BW_AUDIOCORE_IMPL

#include "AudioCore.h"
#include "ChartBuilder.h"
#include "TerminalUI.h"
#include "ZipExporter.h"

#include "CLI11.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

// ---- 版本号（阶段四：-v/--version）----------------------------------------
constexpr const char* kVersionString = "BeatWeaver 0.5.0 (阶段四 CLI + 阶段五 终端 UI)";

std::string exeDirectory() {
    char        buffer[MAX_PATH] = {0};
    const DWORD len              = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    if (len == 0) {
        return std::string();
    }
    std::string       path(buffer, len);
    const std::size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? std::string() : path.substr(0, pos);
}

bool fileExists(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    const DWORD attr = GetFileAttributesA(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool dirExists(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    const DWORD attr = GetFileAttributesA(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::string fileName(const std::string& path) {
    const std::size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

std::string dirName(const std::string& path) {
    const std::size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? std::string() : path.substr(0, pos);
}

bool isAbsolutePath(const std::string& p) {
    if (p.size() >= 2 && p[1] == ':') {
        return true;
    }
    return !p.empty() && (p[0] == '\\' || p[0] == '/');
}

std::string toLowerCopy(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// Windows 的 char** argv 使用系统 ANSI 代码页（简体中文为 GBK），这里统一转成 UTF-8，
// 保证中文路径与中文错误信息不乱码。转换只发生在参数文本上，不影响默认值逻辑。
void makeUtf8Argv(int argc, char** argv, std::vector<std::string>& store,
                  std::vector<char*>& ptrs) {
    store.clear();
    ptrs.clear();
    store.reserve(static_cast<std::size_t>(argc > 0 ? argc : 1));
    for (int i = 0; i < argc; ++i) {
        const std::string src = (argv != nullptr && argv[i] != nullptr) ? argv[i] : "";
        std::string       utf8 = src;
        const int         wideLen = MultiByteToWideChar(CP_ACP, 0, src.c_str(), -1, nullptr, 0);
        if (wideLen > 0) {
            std::wstring wide(static_cast<std::size_t>(wideLen - 1), L'\0');
            if (MultiByteToWideChar(CP_ACP, 0, src.c_str(), -1, &wide[0], wideLen) > 0) {
                const int u8Len = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0,
                                                      nullptr, nullptr);
                if (u8Len > 0) {
                    std::string tmp(static_cast<std::size_t>(u8Len - 1), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, &tmp[0], u8Len, nullptr,
                                        nullptr);
                    utf8 = tmp;
                }
            }
        }
        store.push_back(utf8);
    }
    ptrs.reserve(store.size());
    for (std::string& s : store) {
        ptrs.push_back(&s[0]);
    }
}

bool endsWithNoCase(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) {
        return false;
    }
    return toLowerCopy(s.substr(s.size() - suffix.size())) == toLowerCopy(suffix);
}

// 逐级创建目录（已存在则跳过）
bool ensureDirectory(const std::string& path) {
    if (path.empty() || dirExists(path)) {
        return true;
    }
    std::string acc;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const char c = path[i];
        acc.push_back(c);
        const bool boundary = (c == '\\' || c == '/');
        if (!boundary && i + 1 != path.size()) {
            continue;
        }
        std::string cur = acc;
        while (!cur.empty() && (cur.back() == '\\' || cur.back() == '/')) {
            cur.pop_back();
        }
        if (cur.size() == 2 && cur[1] == ':') {
            continue;
        }
        if (cur.empty() || dirExists(cur)) {
            continue;
        }
        CreateDirectoryA(cur.c_str(), nullptr);
    }
    return dirExists(path);
}

std::string joinPath(const std::string& base, const std::string& leaf) {
    if (base.empty()) {
        return leaf;
    }
    const char last = base.back();
    if (last == '\\' || last == '/') {
        return base + leaf;
    }
    return base + "\\" + leaf;
}

// 目录可写性探测：写入并删除一个探针文件
bool dirWritable(const std::string& dir, const std::string& probePath) {
    if (dir.empty() || !dirExists(dir) || probePath.empty()) {
        return false;
    }
    std::FILE* fp = std::fopen(probePath.c_str(), "wb");
    if (fp == nullptr) {
        return false;
    }
    std::fputc('x', fp);
    std::fclose(fp);
    std::remove(probePath.c_str());
    return true;
}

// 难度解析：P1~P20 与 1~20 等价；非法返回 0
int parseDifficultyText(const std::string& text) {
    std::string raw = text;
    if (!raw.empty() && (raw[0] == 'P' || raw[0] == 'p')) {
        raw = raw.substr(1);
    }
    if (raw.empty()) {
        return 0;
    }
    for (const char c : raw) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return 0;
        }
    }
    const int v = std::atoi(raw.c_str());
    if (v < bw::kMinDifficulty || v > bw::kMaxDifficulty) {
        return 0;
    }
    return v;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);  // 保证中文 / 进度条方块字符正常显示

    // argv 统一转为 UTF-8（Windows 上 CRT 给的是系统 ANSI 代码页）
    std::vector<std::string> argsUtf8;
    std::vector<char*>       argsPtr;
    makeUtf8Argv(argc, argv, argsUtf8, argsPtr);
    const int    argcUtf8 = static_cast<int>(argsPtr.size());
    char** const argvUtf8 = argsPtr.empty() ? nullptr : argsPtr.data();

    // ---- 阶段四：CLI11 参数 ----------------------------------------------
    std::string inputPath = "misc/input.mp3";
    std::string zipOut    = "output.zip";
    std::string coverIn;
    std::string workDir;
    std::string artist         = "BeatWeaver";
    std::string author         = "BeatWeaver";
    std::string desc           = "BeatWeaver auto chart";
    std::string difficultyText = std::to_string(bw::kDefaultDifficulty);
    std::string effectsName;

    unsigned int seed = bw::kDefaultRandomSeed;

    bool verbose  = false;
    bool noSpecial = false;
    bool noTwirl   = false;
    bool noMidSpin = false;
    bool noSpeed   = false;
    bool noHold    = false;
    bool noEffects = false;
    bool noColor   = false;
    bool noProgress = false;

    CLI::App app{
        "BeatWeaver - 冰与火之舞谱面生成器（命令行版：音频分析 + 步进序列 + .adofai 导出 + zip 打包）"};
    app.set_version_flag("-v,--version", std::string(kVersionString));

    app.add_option("-i,--input", inputPath, "输入音频文件路径（默认 misc/input.mp3）");
    app.add_option("-o,--output", zipOut,
                   "输出 zip 路径（相对路径按 exe 所在目录解析，默认 output.zip）");
    auto* diffOpt = app.add_option("-d,--difficulty", difficultyText,
                                   "难度 P1~P20（也接受 1~20，默认 P7）");
    diffOpt->check([](const std::string& v) -> std::string {
        if (parseDifficultyText(v) == 0) {
            return "难度必须是 P1~P20 或 1~20，收到: " + v;
        }
        return std::string();
    });
    app.add_option("-s,--seed", seed, "走位随机种子（默认 20261201）");
    app.add_flag("--no-special", noSpecial, "关闭全部特殊砖（转子 / 中旋 / 变速 / 长按）");
    app.add_flag("--no-twirl", noTwirl, "关闭转子");
    app.add_flag("--no-midspin", noMidSpin, "关闭中旋");
    app.add_flag("--no-speed", noSpeed, "关闭变速");
    app.add_flag("--no-hold", noHold, "关闭长按");
    app.add_flag("--no-effects", noEffects, "关闭视角 / 轨道 / 滤镜事件（壁纸事件保留）");
    app.add_flag("--no-color", noColor, "禁用 ANSI 彩色输出（脚本 / 日志重定向用）");
    app.add_flag("--no-progress", noProgress, "禁用进度条，改为逐行阶段完成信息（脚本调用用）");
    app.add_option("-c,--cover", coverIn, "自定义封面 PNG（传 JPG 会警告并回退为自动生成）");
    app.add_option("--effects", effectsName, "【预留】特效方案名称，当前仅解析并提示");
    app.add_option("--artist", artist, "谱面演出者（写入 settings.artist）");
    app.add_option("--author", author, "谱面作者（写入 settings.author）");
    app.add_option("--desc", desc, "谱面描述（写入 settings.levelDesc）");
    app.add_option("--workdir", workDir, "中间产物目录（level.adofai / cover.png 落盘位置）");
    app.add_flag("-V,--verbose", verbose,
                 "打印诊断信息（角度分布、特殊砖明细、事件统计等）；注意 -v 已用于 --version");

    try {
        app.parse(argcUtf8, argvUtf8);
    } catch (const CLI::CallForHelp& e) {
        std::printf("%s", app.help().c_str());
        return 0;
    } catch (const CLI::CallForVersion& e) {
        std::printf("%s\n", e.what());
        return 0;
    } catch (const CLI::ParseError& e) {
        bw::TerminalUI parseUi;
        parseUi.init(!noColor, false);
        parseUi.err(std::string("[参数错误] ") + e.what());
        parseUi.err("使用 bw.exe -h 查看参数说明。");
        return 1;
    }

    // ---- 阶段五：终端 UI 初始化（VT 显式开启，失败自动降级无色）----------
    bw::TerminalUI ui;
    ui.init(!noColor, !noProgress);
    ui.setStageTotal(5);

    // ---- 阶段四：参数校验（错误红色 + 退出码非 0）------------------------
    if (parseDifficultyText(difficultyText) == 0) {
        ui.err("[参数错误] 难度必须是 P1~P20 或 1~20，收到: " + difficultyText);
        return 1;
    }
    const int difficulty = parseDifficultyText(difficultyText);

    // 输入：优先当前工作目录，失败回退 exe 目录；都不存在则报错
    std::string path = inputPath;
    if (!fileExists(path)) {
        const std::string fallback = joinPath(exeDirectory(), inputPath);
        if (fileExists(fallback)) {
            path = fallback;
        }
    }
    if (!fileExists(path)) {
        ui.err("[参数错误] 输入音频文件不存在: " + inputPath);
        return 1;
    }

    // 输出扩展名必须是 .zip
    if (!endsWithNoCase(zipOut, ".zip")) {
        ui.err("[参数错误] 输出文件扩展名必须是 .zip，收到: " + zipOut);
        return 1;
    }

    // 输出：相对路径一律按 exe 目录解析，保证默认落在 D:\BeatWeaver\output.zip
    const std::string exeDir  = exeDirectory();
    const std::string zipPath = isAbsolutePath(zipOut) ? zipOut : joinPath(exeDir, zipOut);

    // 输出目录必须存在且可写（不存在则先创建）
    const std::string zipDir = dirName(zipPath);
    const std::string outDir = zipDir.empty() ? exeDir : zipDir;
    if (!ensureDirectory(outDir) || !dirWritable(outDir, joinPath(outDir, "__bw_write_probe.tmp"))) {
        ui.err("[参数错误] 输出路径所在目录不可写: " + outDir);
        return 1;
    }

    // 中间产物目录
    std::string buildDir = workDir.empty() ? joinPath(exeDir, "misc\\stage3_build") : workDir;
    if (!isAbsolutePath(buildDir)) {
        buildDir = joinPath(exeDir, buildDir);
    }
    if (!ensureDirectory(buildDir)) {
        ui.err("[参数错误] 无法创建中间产物目录: " + buildDir);
        return 1;
    }

    // --cover：只支持 PNG（当前无图像转码库），非 PNG 黄色警告并回退自动生成
    std::string coverSource;
    if (!coverIn.empty()) {
        if (!endsWithNoCase(coverIn, ".png")) {
            ui.warn("[警告] --cover 只支持 PNG（当前无图像转码库，无法转码 JPG），已回退为自动生成封面: " +
                    coverIn);
        } else if (!fileExists(coverIn)) {
            ui.warn("[警告] --cover 指定的封面文件不存在，已回退为自动生成封面: " + coverIn);
        } else {
            coverSource = coverIn;
        }
    }

    // --effects：预留参数，只解析并提示，不改变任何行为
    if (!effectsName.empty()) {
        ui.warn("[预留参数] --effects 预留参数，当前使用默认特效方案（收到: " + effectsName + "）");
    }

    // ---- 阶段五视频诊断：VT 降级状态（verbose 时可见）---------------------
    if (verbose) {
        ui.stage("\n--- 终端 UI 状态 ---");
        ui.plain(std::string("stdout 是 TTY: ") + (ui.stdoutIsTty() ? "是" : "否") +
                 "，VT 处理: " + (ui.vtEnabled() ? "已启用" : "不可用/已降级") +
                 "，颜色: " + (ui.colorEnabled() ? "开启" : "关闭") +
                 "，进度条: " + (ui.progressEnabled() ? "开启" : "关闭"));
    }

    // ---- 阶段一：解码音频（进度 = miniaudio 已解码帧数 / 总帧数）---------
    ui.beginStage("正在解码音频...");
    bw::AudioData audio;
    std::string   error;
    const bool loaded = bw::loadAudio(
        path, audio, error, [&ui](std::size_t done, std::size_t total) {
            if (total > 0) {
                ui.setStagePercent(static_cast<int>((done * 100) / total));
            }
        });
    if (!loaded) {
        ui.endStage(0);
        ui.err("[AudioCore] 加载失败: " + path + " (" + error + ")");
        return 1;
    }
    ui.endStage(100);
    ui.plain("[AudioCore] 成功加载: " + fileName(path) +
             ", 采样率: " + std::to_string(audio.sampleRate) + "Hz");

    // ---- 阶段一：节拍检测（进度 = onset FFT 帧 / BPM 扫描 / 相位搜索）----
    ui.beginStage("正在分析节拍...");
    bw::DetectParams params;
    const bw::BeatResult beat = bw::detectBeats(audio, params, [&ui](int percent) {
        ui.setStagePercent(percent);
    });
    if (beat.bpm <= 0.0) {
        ui.endStage(0);
        ui.err("[AudioCore] BPM 检测失败：音频过短或节拍不明显");
        return 2;
    }
    ui.endStage(100);

    char lineBuf[512];
    std::snprintf(lineBuf, sizeof(lineBuf), "[AudioCore] 检测到 BPM: %.1f", beat.bpm);
    ui.plain(lineBuf);
    std::snprintf(lineBuf, sizeof(lineBuf), "[AudioCore] 提取到 %llu 个节拍点！",
                  static_cast<unsigned long long>(beat.timestamps.size()));
    ui.plain(lineBuf);

    if (verbose) {
        const double gridSpan = static_cast<double>(beat.timestamps.size()) * beat.periodSec;
        const double diffGrid = gridSpan - audio.duration;
        ui.stage("\n--- 阶段一诊断 ---");
        std::snprintf(lineBuf, sizeof(lineBuf), "样本数: %llu, 声道: 单声道, 时长: %.3f s",
                      static_cast<unsigned long long>(audio.samples.size()), audio.duration);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "FFT 窗长: %d, 帧移: %d, 包络帧率: %.3f Hz, 帧数: %llu", params.frameSize,
                      params.hopSize, beat.frameRate,
                      static_cast<unsigned long long>(beat.envelopeFrames));
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "BPM(精扫): %.3f, 拍长: %.6f s, 第一拍: %.3f s",
                      beat.bpm, beat.periodSec, beat.firstBeatSec);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "onset 强峰数: %llu（吸附窗口 ±%.0f ms）",
                      static_cast<unsigned long long>(beat.onsetTimes.size()),
                      params.snapRatio * beat.periodSec * 1000.0);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "节拍点数 x 拍长 = %.3f s, 音频时长 = %.3f s, 偏差 = %+.3f s", gridSpan,
                      audio.duration, diffGrid);
        ui.plain(lineBuf);
    }

    // ---- 阶段二：节拍 -> 步进序列（角度为主动数据，坐标为派生）------------
    bw::ChartConfig chartConfig;
    chartConfig.songName   = fileName(path);
    chartConfig.artist     = artist;
    chartConfig.bpm        = beat.bpm;
    chartConfig.offsetSec  = beat.firstBeatSec;
    chartConfig.difficulty = difficulty;
    chartConfig.seed       = seed;

    const bool specialOn = !noSpecial;
    chartConfig.enableSpecialTiles = specialOn;
    chartConfig.enableTwirl        = specialOn && !noTwirl;
    chartConfig.enableMidSpin      = specialOn && !noMidSpin;
    chartConfig.enableSpeed        = specialOn && !noSpeed;
    chartConfig.enableHold         = specialOn && !noHold;

    const bw::ChartBuilder chartBuilder(chartConfig);
    ui.beginStage("正在计算轨道...");
    const bw::ChartPath chart = chartBuilder.buildPath(
        beat.timestamps, audio.duration, beat.bpm, difficulty,
        [&ui](int done, int total) {
            if (total > 0) {
                ui.setStagePercent((done * 100) / total);
            }
        });
    ui.endStage(100);

    const bw::ChartPathStats& st = chart.stats;

    std::snprintf(lineBuf, sizeof(lineBuf),
                  "[ChartBuilder] 随机种子 %u, 难度 P%d, 特殊砖: %s, 转向策略: 右转为主(70%%)",
                  st.seed, st.difficulty, specialOn ? "开启(转子/中旋/变速/长按)" : "关闭");
    ui.plain(lineBuf);

    {
        std::string headText;
        const std::size_t headCount = std::min<std::size_t>(10, chart.points.size());
        char              ptBuf[64];
        for (std::size_t i = 0; i < headCount; ++i) {
            std::snprintf(ptBuf, sizeof(ptBuf), "%s(%.1f, %.1f)", (i == 0 ? "" : " -> "),
                          chart.points[i].x, chart.points[i].y);
            headText += ptBuf;
        }
        if (chart.points.size() > headCount) {
            headText += " -> ...";
        }
        ui.plain(headText);
    }

    std::snprintf(lineBuf, sizeof(lineBuf),
                  "[ChartBuilder] 共 %llu 块砖 / %llu 次移动，防呆转向 %d 次，180°折返 %d 次",
                  static_cast<unsigned long long>(st.tileCount),
                  static_cast<unsigned long long>(st.totalMoves), st.forcedTurnCount,
                  st.total180Count());
    ui.plain(lineBuf);

    std::snprintf(lineBuf, sizeof(lineBuf),
                  "[ChartBuilder] 转角分布: 0°直行 %d / 90°右转 %d / 180°掉头 %d / 270°左转 %d，"
                  "累计旋转 %.0f°",
                  st.angle0Count, st.angle90Count, st.angle180Count, st.angle270Count,
                  st.totalRotationDeg);
    ui.plain(lineBuf);

    std::snprintf(lineBuf, sizeof(lineBuf),
                  "[ChartBuilder] 特殊砖: 转子 %d 块 / 中旋 %d 块 / 变速 %d 段(尝试 %d, 弃用 %d) / "
                  "长按 %d 块",
                  st.twirlCount, st.midSpinCount, st.speedAppliedCount, st.speedAttemptCount,
                  st.speedDiscardCount, st.holdCount);
    ui.plain(lineBuf);

    std::snprintf(lineBuf, sizeof(lineBuf),
                  "[ChartBuilder] 时间校验: offset %d ms, 基准最大偏差 %.1f ms, 变速后窗口外最大偏差 "
                  "%.1f ms（容差 %.1f ms）, 窗口内设计偏移 %.1f ms, 最差砖 #%d",
                  static_cast<int>(std::lround(st.offsetSec * 1000.0)), st.baseMaxDeviationMs,
                  st.maxDeviationMs, st.speedToleranceMs, st.speedDesignOffsetMs, st.worstDevTile);
    ui.plain(lineBuf);

    if (verbose) {
        ui.stage("\n--- 阶段二诊断 ---");
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "难度档位: P%d（1~20），内部分数 %.2f", st.difficulty, st.turnProbability);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "每步转向概率: %.2f, 前视格数: %d, 格长: %.1f, 连续同向上限: %d",
                      st.turnProbability, st.lookAhead, bw::kCellSize, bw::kMaxStraightMoves);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "特殊砖频率: 转子间隔 %d 格 / 中旋间隔 %d 格 / 长按间隔 %d 格 / "
                      "变速段落粒度 %d 格 / 变速窗口间隔 %d 格 / 长按2拍概率 %.2f",
                      st.twirlInterval, st.midSpinInterval, st.holdInterval, st.speedParagraphTiles,
                      st.speedGapTiles, st.doubleHoldProbability);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "方向分布: 上 %d / 右 %d / 下 %d / 左 %d（合计 %llu 次移动）",
                      st.dirCounts[0], st.dirCounts[1], st.dirCounts[2], st.dirCounts[3],
                      static_cast<unsigned long long>(st.totalMoves));
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "包围盒: x 范围 [%.1f, %.1f] 宽 %.1f, y 范围 [%.1f, %.1f] 高 %.1f", st.minX,
                      st.maxX, st.maxX - st.minX, st.minY, st.maxY, st.maxY - st.minY);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "防呆A(连续%d次同向强制转弯): 命中 %d 次，其中退化为180°: %d 次",
                      bw::kMaxStraightMoves, st.forcedTurnCount, st.forcedTurnBack180);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "防呆B(间隔 < %.2f s 强制折返): 命中 %d 次",
                      bw::kBacktrackGapSec, st.backtrack180Count);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "180° 折返合计: %d 次 = 防呆A退化 %d + 防呆B强制 %d",
                      st.total180Count(), st.forcedTurnBack180, st.backtrack180Count);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "节拍间隔: 最小 %.3f s, 最大 %.3f s, 越界丢弃: %llu",
                      st.minGapSec, st.maxGapSec,
                      static_cast<unsigned long long>(st.droppedBeats));
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "撞点改道: %d 次", st.avoidClashCount);
        ui.plain(lineBuf);
        if (!st.speedLog.empty()) {
            ui.plain("变速插入日志:");
            ui.plain(st.speedLog);
        }
        if (!chart.points.empty()) {
            const bw::Point& last = chart.points.back();
            std::snprintf(lineBuf, sizeof(lineBuf), "末点坐标: (%.1f, %.1f), 落点时间: %.3f s",
                          last.x, last.y, chart.times.back());
            ui.plain(lineBuf);
            bool allFinite = true;
            for (const bw::Point& p : chart.points) {
                if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
                    allFinite = false;
                    break;
                }
            }
            ui.plain(std::string("坐标有限性自检: ") +
                     (allFinite ? "全部为有限值（无 NaN/Inf）" : "发现非法值！"));
        }

        // 防呆规则自检：合成一段密集卡点（0.08 s 间隔 x 24 拍）
        std::vector<double> probeBeats;
        for (int k = 0; k < 24; ++k) {
            probeBeats.push_back(1.0 + 0.08 * static_cast<double>(k));
        }
        const bw::ChartPath probe = chartBuilder.buildPath(probeBeats, 0.0, beat.bpm);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "防呆B自检(0.08s 间隔 x 24 拍): 180°折返 %d 次, 防呆转向 %d 次",
                      probe.stats.backtrack180Count, probe.stats.forcedTurnCount);
        ui.plain(lineBuf);
    }

    // ---- 阶段三：.adofai 生成 + 打包 --------------------------------------
    bw::ChartExportOptions opt;
    opt.zipPath       = zipPath;
    opt.audioPath     = path;
    opt.songInLevel   = fileName(path);
    opt.songFilename  = fileName(path);
    opt.coverSource   = coverSource;
    opt.artist        = artist;
    opt.author        = author;
    opt.levelName     = desc;
    opt.workDir       = buildDir;
    opt.bpm           = beat.bpm;
    opt.offsetMs      = st.offsetSec * 1000.0;
    opt.durationSec   = audio.duration;
    opt.enableEffects = !noEffects;
    opt.coverWidth    = 1920;
    opt.coverHeight   = 1080;

    if (verbose) {
        // 预演一次 JSON 构建，用于展示事件统计（不落盘、不影响后续导出）
        bw::ZipExporter       previewer(zipPath);
        bw::ChartExportResult preview;
        const std::string     json = previewer.buildLevelJson(chart, opt, preview);
        ui.stage("\n--- 阶段三诊断 ---");
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "angleData 长度: %d（= 砖数 %d）, 其中中旋 999 共 %d 个", preview.tileCount,
                      preview.tileCount, preview.midSpinInAngles);
        ui.plain(lineBuf);
        ui.plain("前 20 个角度值: " + preview.anglePreview);
        std::snprintf(lineBuf, sizeof(lineBuf), "actions 总数: %d", preview.eventTotal);
        ui.plain(lineBuf);
        for (const auto& kv : preview.eventCounts) {
            char evBuf[128];
            std::snprintf(evBuf, sizeof(evBuf), "  事件 %-18s x %d", kv.first.c_str(), kv.second);
            ui.plain(evBuf);
        }
        std::snprintf(lineBuf, sizeof(lineBuf), "level.adofai 序列化大小: %llu 字节",
                      static_cast<unsigned long long>(json.size()));
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "封面: %s（%dx%d, 节拍竖条 %llu 根）",
                      coverSource.empty() ? "程序自动生成" : "使用用户指定文件", opt.coverWidth,
                      opt.coverHeight,
                      static_cast<unsigned long long>(chart.times.size()));
        ui.plain(lineBuf);
        ui.plain("打包清单: level.adofai + " + opt.songInLevel + " + cover.png");
    }

    bw::ZipExporter   exporter(zipPath);
    const std::string zipName = fileName(zipPath);

    // 阶段五：进度挂真实工作量
    //   生成谱面 -> exportChart 内部 buildLevelJson 完成时结束
    //   打包     -> miniz 实际已写入字节 / 条目总字节
    ui.beginStage("正在生成谱面...");
    auto progress = [&ui](const char* stage) {
        if (std::strcmp(stage, "json") == 0) {
            ui.endStage(100);
            ui.plain("[ZipExporter] 谱面 JSON 生成完毕。");
        } else if (std::strcmp(stage, "pack") == 0) {
            ui.beginStage("正在打包 zip...");
        } else if (std::strcmp(stage, "done") == 0) {
            ui.endStage(100);
        }
    };
    auto byteProgress = [&ui](std::size_t done, std::size_t total) {
        if (total > 0) {
            ui.setStagePercent(static_cast<int>((done * 100) / total));
        }
    };

    const bw::ChartExportResult res = exporter.exportChart(chart, opt, progress, byteProgress);
    if (!res.ok) {
        ui.err("[ZipExporter] 打包失败: " + res.error);
        return 4;
    }

    ui.ok("[SUCCESS] 全流程完成，请把 " + zipName + " 拖进游戏测试！");
    return 0;
}
