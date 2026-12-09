// ============================================================================
//  OneShot.h  -  BeatWeaver 一次性命令行模式（原 main.cpp 流程，行为保持不变）
//  ---------------------------------------------------------------------------
//  触发条件：bw.exe 带任意命令行参数启动（如 bw.exe -i a.mp3 -o out.zip -d P12）。
//  流程：CLI11 解析 -> 参数校验 -> 解码音频 -> 节拍检测 -> 步进序列
//        -> .adofai 生成 -> zip 打包 -> 退出（不进入 REPL）。
//  说明：本文件只做参数到核心库的编排，AudioCore / ChartBuilder / ZipExporter
//        的算法与上一阶段验收版本完全一致，保证 P7 默认产物字节不变。
// ============================================================================
#pragma once

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "BwCommon.h"
#include <filesystem>


#include "AudioConvert.h"   // 音频转 OGG（冰与火官方推荐格式）
#include "ChartTidy.h"
#include "Workspace.h"
#include "RhythmDensity.h"   // 节奏密度分析（人声按音节 / 纯音乐按音符）

#include "CLI11.hpp"

namespace bw {

// argc/argv 必须已是 UTF-8（由 main.cpp 的 makeUtf8Argv 转换过）
// ---------------------------------------------------------------------------
//  读取 AI 生成的事件文件
//  ---------------------------------------------------------------------------
//  格式：一个 JSON 数组 [ {...}, {...} ]，或每行一个 JSON 对象。
//  界面侧生成完 AI 指令后会写成这个文件，这里读进来交给导出层并入谱面。
//  读不到或解析失败时返回空，不阻塞正常生成。
inline std::vector<std::string> loadAiEvents(const std::string& path, bool verbose) {
    std::vector<std::string> out;
    if (path.empty()) {
        return out;
    }
    std::ifstream f(utf8ToWide(path).c_str());
    if (!f) {
        if (verbose) {
            std::printf("[AI] 事件文件打不开: %s\n", path.c_str());
        }
        return out;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string text = ss.str();
    if (text.empty()) {
        return out;
    }

    namespace oj = nlohmann;
    oj::json doc = oj::json::parse(text, nullptr, false);
    if (!doc.is_discarded()) {
        if (doc.is_array()) {
            for (auto& e : doc) {
                out.push_back(e.dump());
            }
        } else if (doc.is_object()) {
            out.push_back(doc.dump());
        }
    }
    if (out.empty()) {
        // 退化为按行解析
        std::stringstream ls(text);
        std::string       line;
        while (std::getline(ls, line)) {
            if (line.empty()) {
                continue;
            }
            oj::json e = oj::json::parse(line, nullptr, false);
            if (!e.is_discarded()) {
                out.push_back(e.dump());
            }
        }
    }
    if (verbose) {
        std::printf("[AI] 读入 %zu 条 AI 特效事件\n", out.size());
    }
    return out;
}
// ---------------------------------------------------------------------------
//  准备打包用的音频：统一转成 OGG
//  ---------------------------------------------------------------------------
//  ADOFAI 官方推荐 .ogg，mp3 在游戏里可能播到一半断掉（用户实测：
//  "听雨的声……啪一下没了"，而文件、时长、谱面全都正常）。
//  这里在打包前把音频转成 OGG；转不了就退回原格式并明确警告，不阻断生成。
struct PreparedAudio {
    std::string audioPath;    // 实际打包的音频
    std::string levelSong;    // settings.song 用的文件名
    bool        converted = false;
};

inline PreparedAudio prepareAudioForZip(const std::string& songPath, const std::string& workDir,
                                        bool verbose, TerminalUI& ui) {
    PreparedAudio out;
    out.audioPath = songPath;
    out.levelSong = fileName(songPath);

    if (isOggFile(songPath)) {
        if (verbose) {
            ui.plain("[Audio] 已是 OGG，直接打包");
        }
        return out;
    }

    // 转码目标：工作目录下，与原文件同主名
    std::filesystem::path src = std::filesystem::u8path(songPath);
    std::string stem = src.stem().u8string();
    std::string outPath = workDir + "/" + stem + ".ogg";

    ui.beginStage("正在把音频转成 OGG（冰与火官方推荐格式）...");
    OggConvertResult r = convertToOgg(songPath, outPath, 6);
    ui.endStage(100);

    if (r.ok) {
        out.audioPath = r.oggPath;
        out.levelSong = std::filesystem::u8path(r.oggPath).filename().u8string();
        out.converted = true;
        ui.plain("[Audio] 已转为 OGG: " + out.levelSong);
    } else {
        ui.warn("[Audio] 转 OGG 失败，将使用原格式打包");
        ui.warn("[Audio] 冰与火对 mp3 支持不佳，播放可能中断");
        ui.plain("[Audio] 原因: " + r.error);
    }
    return out;
}
inline int runOneShot(int argc, char** argv) {
    // ---- 阶段四：CLI11 参数 ----------------------------------------------
    std::string inputPath = "misc/input.mp3";
    std::vector<std::string> aiEvents;   // AI 生成的特效事件（解析参数后加载）
        std::string zipOut    = "output.zip";
    std::string coverIn;
    std::string workDir;
    std::string artist         = "BeatWeaver";
    std::string author         = "BeatWeaver";
    std::string desc           = "BeatWeaver auto chart";
    std::string difficultyText = std::to_string(kDefaultDifficulty);
    std::string effectsName;
    std::string openPath;   // --open：直接打开 .adofai / zip 并导出（不做生成）
    std::string batchDir;   // --batch：批量处理一个目录下的音频（多首 × 多难度）

    unsigned int seed = kDefaultRandomSeed;

    bool verbose    = false;
    // 特殊砖与特效默认全部关闭：只有显式 --special/--twirl/--midspin/--speed/--hold/--effects
    // 才会写入 Hold / Twirl / SetSpeed / 视角 / 轨道 / 滤镜 / 壁纸事件，零输入时 actions 必为空。
    bool special    = false;
    bool twirl      = false;
    bool midspin    = false;
    bool speed      = false;
    bool hold       = false;
    bool effects    = false;
    // 谱面整理：默认关闭。开启后在生成流程末尾跑 ChartTidy。
    bool tidyOn     = true;   // 默认开启：见下方 --no-tidy 的说明
    // AI 生成的特效事件文件（每行一个 ADOFAI 事件 JSON）。由界面侧写入。
    std::string aiActionsFile;
    bool noColor    = false;
    bool noProgress = false;
    bool rhythmModeOn = false;   // --rhythm：按音节/音符密度排砖（默认关闭）

    CLI::App app{
        "BeatWeaver - 冰与火之舞谱面生成器（一次性命令行模式：音频分析 + 步进序列 + .adofai 导出 + "
        "zip 打包）；不带任何参数运行则进入交互式终端 bw>"};
    app.set_version_flag("-v,--version", std::string(kAppVersion) + " (一次性命令行模式)");

    app.add_option("-i,--input", inputPath, "输入音频文件路径（默认 misc/input.mp3）");
    auto* outOpt = app.add_option("-o,--output", zipOut,
                   "输出 zip 路径（相对路径按 exe 所在目录解析，默认 output.zip）");
    auto* diffOpt = app.add_option("-d,--difficulty", difficultyText,
                                   "难度 P1~P20（也接受 1~20，默认 P7）");
    diffOpt->check([](const std::string& v) -> std::string {
        if (parseDifficultyText(v) != 0) {
            return std::string();
        }
        // --batch 下 -d 可以是清单：P1,P7 / 1,7 / P1-P5
        std::vector<int> probe;
        std::string      probeError;
        if (parseDifficultyList(v, probe, probeError)) {
            return std::string();
        }
        return "难度必须是 P1~P20 或 1~20（--batch 可用 P1,P7 或 P1-P5），收到: " + v;
    });
    app.add_option("-s,--seed", seed, "走位随机种子（默认 20261201）");
    app.add_flag("--special", special, "开启特殊砖总开关（默认关闭）");
    app.add_flag("--twirl", twirl, "生成转子（需同时 --special）");
    app.add_flag("--midspin", midspin, "生成中旋（需同时 --special）");
    app.add_flag("--speed", speed, "生成变速 SetSpeed（需同时 --special）");
    app.add_flag("--hold", hold, "生成长按 Hold（需同时 --special）");
    std::string pathModeText = "greedy";
    app.add_option("--path", pathModeText,
                   "走位策略：greedy（默认，逐步打分）/ template（段落配方，种子抽 9~10 组）"
                   " / polygon（多边形循环，支持任意角度：四角/六角/八角/十角/十二角等）");
    app.add_flag("--effects", effects, "生成视角 / 轨道 / 滤镜 / 壁纸事件（默认关闭）");
    // 只分析音频、不生成谱面：输出 JSON 供界面喂给 AI
    bool analyzeOnly = false;
    bool tidyOff = false;
    app.add_flag("--analyze-only", analyzeOnly,
                 "只分析音频并输出 JSON（BPM/时长/节奏点/人声占比），不生成谱面");

    app.add_flag("--tidy", tidyOn,
                 "生成后自动整理谱面：打断直行段与过长同角串"
                 "（保持总拍数逐位不变，默认开启）");
    app.add_flag("--no-tidy", tidyOff,
                 "关闭自动整理（默认开启）");
    app.add_option("--ai-actions", aiActionsFile,
                   "AI 生成的特效事件文件（JSON 数组或每行一个事件对象），"
                   "由界面调 AI 后写入，这里只负责并入谱面");
    app.add_flag("--no-color", noColor, "禁用 ANSI 彩色输出（脚本 / 日志重定向用）");
    app.add_flag("--no-progress", noProgress, "禁用进度条，改为逐行阶段完成信息（脚本调用用）");
    app.add_flag("--rhythm", rhythmModeOn,
                 "节奏密度模式：人声段按音节、纯音乐段按音符排砖（默认按 BPM 网格每拍一块）");
    app.add_option("--open", openPath,
                   "打开已有 .adofai 或谱面 zip，并原样导出（不做生成；与 -i 互斥）");
    app.add_option("--batch", batchDir,
                   "批量处理：指定一个音频目录，逐首逐难度生成并导出（-d 支持 P1,P7 与 P1-P5）");
    app.add_option("-c,--cover", coverIn, "自定义封面 PNG（传 JPG 会警告并回退为自动生成）");
    app.add_option("--effect-preset", effectsName, "【预留】特效方案名称，当前仅解析并提示");
    app.add_option("--artist", artist, "谱面演出者（写入 settings.artist）");
    app.add_option("--author", author, "谱面作者（写入 settings.author）");
    app.add_option("--desc", desc, "谱面描述（写入 settings.levelDesc）");
    app.add_option("--workdir", workDir, "中间产物目录（level.adofai / cover.png 落盘位置）");
    app.add_flag("-V,--verbose", verbose,
                 "打印诊断信息（角度分布、特殊砖明细、事件统计等）；注意 -v 已用于 --version");

    try {
        // 参数归一化：容忍 cmd 风格与长名短横写法（-seed:1234 / -seed 1234 /
        // -difficulty:P12），统一转成 CLI11 的 --长名[=值]，避免 -s 与 -seed
        // 这类短名/长名混淆被误解析。
        std::vector<std::string> rawArgs;
        rawArgs.reserve(static_cast<std::size_t>(argc) * 2);
        if (argc > 1) {
            rawArgs.emplace_back(argv[0]);
        }
        const std::vector<std::pair<std::string, std::string>> kAlias = {
            {"i", "input"},        {"o", "output"},        {"d", "difficulty"},
            {"s", "seed"},         {"c", "cover"},         {"v", "version"},
            {"verbose", "verbose"},{"input", "input"},     {"output", "output"},
            {"difficulty", "difficulty"}, {"seed", "seed"}, {"cover", "cover"},
            {"artist", "artist"},  {"author", "author"},   {"desc", "desc"},
            {"workdir", "workdir"},{"effects", "effects"}, {"version", "version"},
            {"no-special", "no-special"}, {"no-twirl", "no-twirl"},
            {"no-midspin", "no-midspin"}, {"no-speed", "no-speed"},
            {"no-hold", "no-hold"},       {"no-effects", "no-effects"},
            {"no-color", "no-color"},     {"no-progress", "no-progress"},
            {"open", "open"},         {"batch", "batch"}};
        for (int i = 1; i < argc; ++i) {
            std::string       tok = argv[i] ? argv[i] : "";
            const std::size_t sep = tok.find_first_of(":=");
            if (tok.size() > 2 && tok[0] == '-' && tok[1] != '-') {
                const std::string head =
                    tok.substr(1, sep == std::string::npos ? std::string::npos : sep - 1);
                const std::string key = toLowerCopy(head);
                bool              hit = false;
                for (const auto& kv : kAlias) {
                    if (kv.first == key) {
                        rawArgs.push_back("--" + kv.second);
                        if (sep != std::string::npos) {
                            rawArgs.push_back(tok.substr(sep + 1));
                        }
                        hit = true;
                        break;
                    }
                }
                if (hit) {
                    continue;
                }
            }
            rawArgs.push_back(tok);
        }

        std::vector<char*> normArgv;
        normArgv.reserve(rawArgs.size());
        for (std::string& s : rawArgs) {
            normArgv.push_back(&s[0]);
        }
        app.parse(static_cast<int>(normArgv.size()), normArgv.data());

        // AI 生成的特效事件：解析完参数后立刻读入（文件不存在则跳过）
        aiEvents = loadAiEvents(aiActionsFile, verbose);
    } catch (const CLI::CallForHelp&) {
        std::printf("%s", app.help().c_str());
        return 0;
    } catch (const CLI::CallForVersion& e) {
        std::printf("%s\n", e.what());
        return 0;
    } catch (const CLI::ParseError& e) {
        TerminalUI parseUi;
        parseUi.init(!noColor, false);
        parseUi.err(std::string("[参数错误] ") + e.what());
        parseUi.err("使用 bw.exe -h 查看参数说明；或直接运行 bw.exe（不带参数）进入交互式终端。");
        return 1;
    }

    // ---- 阶段五：终端 UI 初始化（VT 显式开启，失败自动降级无色）----------
    TerminalUI ui;
    ui.init(!noColor, !noProgress);
    ui.setStageTotal(5);

    // ---- 阶段四：参数校验（错误红色 + 退出码非 0）------------------------
    const bool batchMode = !batchDir.empty();
    if (!batchMode && parseDifficultyText(difficultyText) == 0) {
        ui.err("[参数错误] 难度必须是 P1~P20 或 1~20，收到: " + difficultyText);
        return 1;
    }
    const int difficulty = batchMode ? kDefaultDifficulty : parseDifficultyText(difficultyText);

    // 输入：优先当前工作目录，失败回退 exe 目录；都不存在则报错
    std::string path = inputPath;
    if (!fileExists(path)) {
        const std::string fallback = joinPath(exeDirectory(), inputPath);
        if (fileExists(fallback)) {
            path = fallback;
        }
    }
    if (!batchMode && !fileExists(path)) {
        ui.err("[参数错误] 输入音频文件不存在: " + inputPath);
        return 1;
    }

    // 输出扩展名必须是 .zip（--batch 下 -o 是输出目录，不校验扩展名）
    if (!batchMode && !endsWithNoCase(zipOut, ".zip")) {
        ui.err("[参数错误] 输出文件扩展名必须是 .zip，收到: " + zipOut);
        return 1;
    }

    // 输出：相对路径一律按 exe 目录解析，保证默认落在 D:\BeatWeaver\output.zip
    const std::string exeDir  = exeDirectory();
    const std::string zipPath = isAbsolutePath(zipOut) ? zipOut : joinPath(exeDir, zipOut);

    // 输出目录必须存在且可写（不存在则先创建）
    const std::string zipDir = dirName(zipPath);
    const std::string outDir = zipDir.empty() ? exeDir : zipDir;
    if (!ensureDirectory(outDir) ||
        !dirWritable(outDir, joinPath(outDir, "__bw_write_probe.tmp"))) {
        ui.err("[参数错误] 输出路径所在目录不可写: " + outDir);
        return 1;
    }

      // 中间产物目录
      //
      //  【默认写到系统临时目录，而不是 exe 所在目录】
      //  原来固定写 <exe目录>\misc\stage3_build，带来两个问题：
      //    1) 安装到 C:\Program Files 时普通用户没有写权限，直接失败
      //    2) 卸载后这些中间产物残留在安装目录里，卸不干净
      //      （实测卸载后剩下 misc\stage3_build\{level.adofai,cover.png,input.ogg}）
      //  改成 %TEMP%\BeatWeaver\stage3_build：
      //    · 任何用户都能写
      //    · 系统会定期清理临时目录
      //    · 卸载时不需要额外处理
      std::string buildDir;
      if (!workDir.empty()) {
          buildDir = workDir;
          if (!isAbsolutePath(buildDir)) {
              buildDir = joinPath(exeDir, buildDir);
          }
      } else {
          const char* tmpRoot = std::getenv("TEMP");
          if (tmpRoot == nullptr || *tmpRoot == '\0') {
              tmpRoot = std::getenv("TMP");
          }
          std::string base = (tmpRoot != nullptr && *tmpRoot != '\0')
                                 ? std::string(tmpRoot)
                                 : joinPath(exeDir, "misc");
          buildDir = joinPath(joinPath(base, "BeatWeaver"), "stage3_build");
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

    // ---- --batch：批量处理目录下的音频（多首 × 多难度，单首失败不停整批）----
    if (batchMode) {
        std::string batchAbs = batchDir;
        if (!dirExists(batchAbs)) {
            const std::string fallback = joinPath(exeDir, batchDir);
            if (dirExists(fallback)) {
                batchAbs = fallback;
            }
        }
        if (!dirExists(batchAbs)) {
            ui.err("[参数错误] --batch 指定的目录不存在: " + batchDir);
            return 1;
        }

        // 难度清单：支持 P1 / 1 / P1-P5 / 逗号分隔
        std::vector<int> diffs;
        std::string      diffError;
        if (!parseDifficultyList(difficultyText, diffs, diffError)) {
            ui.err("[参数错误] -d 难度清单无效: " + diffError);
            return 1;
        }

        // 输出目录：-o 给了就当作输出目录；否则在 exe 目录建 batch_<时间戳>
        std::string batchOutDir;
        if (outOpt->count() > 0) {
            batchOutDir = isAbsolutePath(zipOut) ? zipOut : joinPath(exeDir, zipOut);
            if (endsWithNoCase(batchOutDir, ".zip")) {
                batchOutDir = dirName(batchOutDir);
                if (batchOutDir.empty()) {
                    batchOutDir = exeDir;
                }
            }
        } else {
            batchOutDir = joinPath(exeDir, std::string("batch_") + timestampText());
        }
        if (!ensureDirectory(batchOutDir) ||
            !dirWritable(batchOutDir, joinPath(batchOutDir, "__bw_write_probe.tmp"))) {
            ui.err("[参数错误] 批量输出目录不可写: " + batchOutDir);
            return 1;
        }

        // 枚举音频文件（支持中文路径，按文件名排序保证可重复）
        std::vector<std::string> audioFiles;
        {
            std::error_code ec;
            const std::filesystem::path root = std::filesystem::u8path(batchAbs);
            for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end;
                 it.increment(ec)) {
                std::error_code fec;
                if (!it->is_regular_file(fec) || fec) {
                    continue;
                }
                const std::string full = it->path().u8string();
                if (endsWithNoCase(full, ".mp3") || endsWithNoCase(full, ".wav") ||
                    endsWithNoCase(full, ".flac") || endsWithNoCase(full, ".ogg") ||
                    endsWithNoCase(full, ".m4a")) {
                    audioFiles.push_back(full);
                }
            }
            if (ec) {
                ui.err("[参数错误] 读取目录失败: " + batchAbs + "（" + ec.message() + "）");
                return 1;
            }
        }
        std::sort(audioFiles.begin(), audioFiles.end());
        if (audioFiles.empty()) {
            ui.err("[参数错误] 目录里没有可处理的音频文件: " + batchAbs);
            return 1;
        }

        const int totalTasks = static_cast<int>(audioFiles.size() * diffs.size());
        ui.stage("\n[批量] 批量处理开始：" + std::to_string(audioFiles.size()) + " 首曲 × " +
                 std::to_string(diffs.size()) + " 个难度 = " + std::to_string(totalTasks) +
                 " 个任务");
        ui.plain("        输出目录: " + batchOutDir);
        ui.plain("        随机种子: 从 " + std::to_string(seed) + " 起按曲序递增（每首 +1）");

        int successCount = 0;
        int failedCount  = 0;
        std::vector<std::string> successFiles;
        std::vector<std::string> failLines;
        int                      taskIndex = 0;

        for (std::size_t si = 0; si < audioFiles.size(); ++si) {
            const std::string& songPath = audioFiles[si];
            const std::string  stem     = sanitizeFileStem(fileName(songPath));
            const unsigned int songSeed = seed + static_cast<unsigned int>(si);
            AudioData          audio;
            BeatResult         beat;
            bool               readyAudio = false;
            std::string        prepareError;

            // 音频只解码 + 检测一次，多个难度复用
            {
                std::string loadError;
                if (!loadAudio(songPath, audio, loadError, [](std::size_t, std::size_t) {})) {
                    prepareError = "音频加载失败: " + loadError;
                } else {
                    DetectParams params;
                    beat = detectBeats(audio, params, [](int) {});
                    if (beat.bpm <= 0.0) {
                        prepareError = "BPM 检测失败（音频过短或节拍不明显）";
                    } else {
                        readyAudio = true;
                    }
                }
            }

            for (int d : diffs) {
                ++taskIndex;
                const std::string tag = stem + " P" + std::to_string(d);
                if (!readyAudio) {
                    ++failedCount;
                    ui.warn(format("[%d/%d] 失败 %s：%s", taskIndex, totalTasks, tag.c_str(),
                                   prepareError.c_str()));
                    failLines.push_back(tag + "（种子 " + std::to_string(songSeed) + "）：" +
                                        prepareError);
                    continue;
                }

                ChartConfig chartConfig;
                chartConfig.songName   = fileName(songPath);
                chartConfig.artist     = artist;
                chartConfig.bpm        = beat.bpm;
                chartConfig.offsetSec  = beat.firstBeatSec;
                chartConfig.difficulty = d;
                chartConfig.seed       = songSeed;
                chartConfig.enableSpecialTiles = special;
                chartConfig.enableTwirl        = special && twirl;
                chartConfig.enableMidSpin      = special && midspin;
                chartConfig.enableSpeed        = special && speed;
                chartConfig.enableHold         = special && hold;
                chartConfig.pathMode           = (toLowerCopy(pathModeText) == "template") ? 1 : 0;

                const ChartBuilder chartBuilder(chartConfig);
                const ChartPath    chart =
                    chartBuilder.buildPath(beat.timestamps, audio.duration, beat.bpm, d);

                const std::string zipPath =
                    joinPath(batchOutDir, stem + "_P" + std::to_string(d) + ".zip");
                const std::string taskWorkDir =
                    joinPath(buildDir, "batch\\" + stem + "_P" + std::to_string(d));
                if (!ensureDirectory(taskWorkDir)) {
                    ++failedCount;
                    ui.warn(format("[%d/%d] 失败 %s：无法创建中间目录 %s", taskIndex, totalTasks,
                                   tag.c_str(), taskWorkDir.c_str()));
                    failLines.push_back(tag + "（种子 " + std::to_string(songSeed) +
                                        "）：无法创建中间目录");
                    continue;
                }

                ChartExportOptions opt;
                opt.zipPath       = zipPath;
                opt.audioPath     = songPath;
                opt.songInLevel   = fileName(songPath);
                opt.songFilename  = fileName(songPath);
                opt.coverSource   = coverSource;
                opt.artist        = artist;
                opt.author        = author;
                opt.levelName     = desc;
                opt.workDir       = taskWorkDir;
                opt.bpm           = beat.bpm;
                opt.offsetMs      = chart.stats.offsetSec * 1000.0;
                opt.durationSec   = audio.duration;
                opt.enableEffects = effects;
                opt.extraEvents   = aiEvents;
                opt.coverWidth    = 1920;
                opt.coverHeight   = 1080;

                ZipExporter       exporter(zipPath);
                ChartExportResult res = exporter.exportChart(chart, opt);
                if (!res.ok) {
                    ++failedCount;
                    ui.warn(format("[%d/%d] 失败 %s：%s", taskIndex, totalTasks, tag.c_str(),
                                   res.error.c_str()));
                    failLines.push_back(tag + "（种子 " + std::to_string(songSeed) + "）：" +
                                        res.error);
                    continue;
                }
                ++successCount;
                successFiles.push_back(fileName(zipPath));
                ui.plain(format("[%d/%d] %s ｜ 种子 %u ｜ %d 块砖 ｜ %d 条 actions ｜ %.2f MB",
                                taskIndex, totalTasks, tag.c_str(), songSeed, res.tileCount,
                                res.eventTotal,
                                static_cast<double>(res.zipBytes) / (1024.0 * 1024.0)));
            }
        }

        ui.stage("\n[批量] 批量处理汇总");
        ui.plain(format("        成功 %d 个 ｜ 失败 %d 个 ｜ 共 %d 个任务", successCount,
                        failedCount, totalTasks));
        ui.plain("        输出目录: " + batchOutDir);
        if (!failLines.empty()) {
            ui.plain("        失败明细:");
            for (const auto& line : failLines) {
                ui.plain("        - " + line);
            }
        }
        if (!successFiles.empty()) {
            ui.plain("        成功文件:");
            for (const auto& name : successFiles) {
                ui.plain("        - " + name);
            }
        }
        if (failedCount == 0) {
            ui.ok("[批量] 全部成功");
            return 0;
        }
        ui.warn("[批量] 已完成，其中有失败项，详见上方汇总");
        return 3;
    }

    // ---- --open：打开已有 .adofai / 谱面 zip 并原样导出（跳过生成流程）----
    if (!openPath.empty()) {
        ui.setStageTotal(3);
        std::string openAbs = openPath;
        if (!fileExists(openAbs)) {
            const std::string fallback = joinPath(exeDir, openPath);
            if (fileExists(fallback)) {
                openAbs = fallback;
            }
        }
        if (!fileExists(openAbs)) {
            ui.err("[参数错误] --open 指定的谱面文件不存在: " + openPath);
            return 1;
        }

        // 没显式给 -o 时，输出名按源文件名派生，避免覆盖默认 output.zip
        std::string outZip = zipPath;
        if (outOpt->count() == 0) {
            std::string stem = fileName(openAbs);
            const std::size_t dot = stem.find_last_of('.');
            if (dot != std::string::npos) {
                stem = stem.substr(0, dot);
            }
            outZip = joinPath(exeDir, stem + "_open.zip");
        }

        const std::string extractDir = joinPath(buildDir, "import");
        if (!ensureDirectory(extractDir)) {
            ui.err("[参数错误] 无法创建导入解压目录: " + extractDir);
            return 1;
        }

        Workspace          ws;
        ws.params.artist  = artist;
        ws.params.author  = author;
        ws.params.desc    = desc;
        ws.params.workdir = buildDir;

        adofai::SourceInfo src;
        ChartPath          imported;
        std::string        importError;
        const bool okLoad = adofai::loadChart(openAbs, extractDir, src, imported, importError);
        if (!okLoad) {
            ui.err("[AdofaiLoader] 读取失败: " + importError);
            return 3;
        }
        ui.plain(format("[AdofaiLoader] 载入 %s：%llu 块砖 ｜ BPM %.3f ｜ offset %.3f ms ｜ "
                        "actions %d 条",
                        fileName(openAbs).c_str(),
                        static_cast<unsigned long long>(imported.steps.size()), src.bpm, src.offsetMs,
                        static_cast<int>(src.rawActions.size())));

        ws.chart            = imported;
        ws.hasChart         = true;
        ws.chartDifficulty  = 0;
        ws.chartSeed        = 0;
        ws.chartBpm         = src.bpm;
        ws.chartOffsetSec   = src.offsetMs / 1000.0;
        ws.chartDurationSec = imported.times.empty() ? 0.0 : imported.times.back();
        ws.chartSongName    = src.audioName.empty() ? fileName(openAbs) : src.audioName;
        ws.chartSpecial     = false;
        ws.hasImportedSource = true;
        ws.importedSource    = src;
        ws.importedSourcePath = openAbs;

        std::string useCover = coverSource;
        if (useCover.empty() && !src.coverPath.empty()) {
            useCover = src.coverPath;
        }

        ChartExportResult res;
        std::string       exportError;
        const bool okExport = ws.exportZip(outZip, useCover, ui, exportError, res);
        if (!okExport) {
            ui.err("[ZipExporter] 导出失败: " + exportError);
            return 4;
        }
        ui.ok("[SUCCESS] 已导入并导出: " + fileName(outZip));
        ui.plain("        完整路径: " + outZip);
        ui.plain(format("        level.adofai %llu 字节 ｜ 砖 %d ｜ 事件 %d",
                        static_cast<unsigned long long>(res.jsonBytes), res.tileCount,
                        res.eventTotal));
        return 0;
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
    AudioData   audio;
    std::string error;
    const bool  loaded = loadAudio(path, audio, error, [&ui](std::size_t done, std::size_t total) {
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
    DetectParams    params;
    const BeatResult beat = detectBeats(audio, params, [&ui](int percent) {
        ui.setStagePercent(percent);
    });
    if (beat.bpm <= 0.0) {
        ui.endStage(0);
        ui.err("[AudioCore] BPM 检测失败：音频过短或节拍不明显");
        return 2;
    }
    ui.endStage(100);

    char lineBuf[512];
    std::snprintf(lineBuf, sizeof(lineBuf), "[AudioCore] 检测到 BPM: %.3f（每拍 %.4f 秒）", beat.bpm,
                      beat.periodSec);
    ui.plain(lineBuf);
    std::snprintf(lineBuf, sizeof(lineBuf), "[AudioCore] 提取到 %llu 个节拍点！",
                  static_cast<unsigned long long>(beat.timestamps.size()));
    ui.plain(lineBuf);

    // 双轨检测诊断：让用户看到"低频轨/旋律轨各覆盖哪些频段、过滤掉多少点"
    std::snprintf(lineBuf, sizeof(lineBuf),
                  "[AudioCore] 双轨检测：低频轨 %d-%d Hz（bin %d-%d，抓鼓点）｜ 中高频轨 %d-%d Hz（bin %d-%d，抓旋律）｜ 密度过滤合并 %d 点",
                  static_cast<int>(beat.bassHzLo), static_cast<int>(beat.bassHzHi),
                  beat.bassBinLo, beat.bassBinHi, static_cast<int>(beat.meloHzLo),
                  static_cast<int>(beat.meloHzHi), beat.meloBinLo, beat.meloBinHi,
                  beat.filteredPoints);
    ui.plain(lineBuf);


    // 小节感知诊断
    if (beat.accentPeriod > 0) {
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "[AudioCore] 小节感知：检测到 %d 拍一小节，每小节第 1 拍为重音",
                      beat.accentPeriod);
    } else {
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "[AudioCore] 小节感知：未检测到明显小节周期（按均匀节拍处理）");
    }
    ui.plain(lineBuf);
    // ---- 只分析模式：输出 JSON 供界面喂给 AI ------------------------------
    //
    //  AI 要参与生成参数决策，必须先拿到这首曲子的客观数据。
    //  这里只跑音频分析（不排砖、不打包），把结果以 JSON 打到 stdout，
    //  界面解析后拼进提示词。
    //
    //  用单行 JSON 方便界面按行解析，字段名与 AiGenerate.h 的 AudioProfile 对应。
    if (analyzeOnly) {
        const double density =
            (audio.duration > 1.0) ? static_cast<double>(beat.timestamps.size()) / audio.duration
                                   : 0.0;

        std::printf("{\"bpm\":%.4f,\"duration\":%.3f,\"rhythmPoints\":%d,\"density\":%.4f,",
                    beat.bpm, audio.duration, static_cast<int>(beat.timestamps.size()), density);
        std::printf("\"vocalPercent\":0.0}\n");
        std::fflush(stdout);
        return 0;
    }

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

    // ---- 节奏密度分析（rhythmMode）：砖块跟随音节/音符而不是固定 BPM 网格 ----
    //
    //  BPM 网格固定"每拍一块砖"，实测本曲检测到 1044 个 onset 强峰，
    //  但只用上 434 个节拍点——大量音符/音节信息被丢弃，谱面密度被 BPM 锁死。
    //  开启本模式后，改用"人声段按音节、纯音乐段按音符"的节奏点作为砖块时间轴。
    std::vector<double> chartTimestamps = beat.timestamps;
    if (rhythmModeOn) {
        ui.beginStage("正在分析节奏密度...");
        RhythmParams rp;
        const RhythmResult rr = analyzeRhythm(audio, rp);
        ui.endStage(100);

        if (rr.points.size() >= 16) {
            chartTimestamps = rr.points;
            std::snprintf(lineBuf, sizeof(lineBuf),
                          "[Rhythm] 节奏点 %llu 个（BPM 网格 %llu 个）｜ 平均 %.2f 个/秒 ｜ "
                          "最密 %.0f 个/秒",
                          static_cast<unsigned long long>(rr.points.size()),
                          static_cast<unsigned long long>(beat.timestamps.size()), rr.avgDensity,
                          rr.peakDensity);
            ui.plain(lineBuf);
            std::snprintf(lineBuf, sizeof(lineBuf),
                          "[Rhythm] 人声段 %d 个（占 %.1f%%）｜ 乐器段 %d 个 —— "
                          "人声段按音节、乐器段按音符",
                          rr.voiceSegments, rr.voiceRatio * 100.0, rr.musicSegments);
            ui.plain(lineBuf);
            if (verbose) {
                ui.stage("\n--- 节奏分段明细 ---");
                for (std::size_t i = 0; i < rr.segments.size(); ++i) {
                    const auto& s = rr.segments[i];
                    std::snprintf(lineBuf, sizeof(lineBuf),
                                  "  %7.2f ~ %7.2f s  %-4s 置信 %.2f ｜ 节奏点 %3d（%.2f 个/秒）",
                                  s.startSec, s.endSec, s.isVoice ? "人声" : "乐器",
                                  s.voiceScore, s.pointCount,
                                  (s.endSec > s.startSec)
                                      ? s.pointCount / (s.endSec - s.startSec)
                                      : 0.0);
                    ui.plain(lineBuf);
                }
            }
        } else {
            ui.warn("[Rhythm] 节奏点过少，回退为 BPM 网格");
        }
    }

    // ---- 阶段二：节拍 -> 步进序列（角度为主动数据，坐标为派生）------------
    ChartConfig chartConfig;
    chartConfig.songName   = fileName(path);
    chartConfig.artist     = artist;
    chartConfig.bpm        = beat.bpm;
    chartConfig.offsetSec  = beat.firstBeatSec;
    chartConfig.difficulty = difficulty;
    chartConfig.seed       = seed;

    const bool specialOn           = special;
    chartConfig.enableSpecialTiles = specialOn;
    chartConfig.enableTwirl        = specialOn && twirl;
    chartConfig.enableMidSpin      = specialOn && midspin;
    chartConfig.enableSpeed        = specialOn && speed;
    chartConfig.enableHold         = specialOn && hold;

    // 走位策略：默认 greedy（保持历史产物可复现）；template 走模板落位。
    const std::string pathModeLower = toLowerCopy(pathModeText);
    if (pathModeLower == "template") {
        chartConfig.pathMode = 1;
    } else if (pathModeLower == "polygon") {
        chartConfig.pathMode = 2;
    } else if (pathModeLower != "greedy" && !pathModeLower.empty()) {
        ui.err("[参数错误] --path 只能是 greedy / template / polygon，收到: " + pathModeText);
        return 1;
    }

    // 节奏密度模式：砖块跟随音节/音符，而不是固定 BPM 网格
    chartConfig.rhythmMode = rhythmModeOn ? 1 : 0;
    // 小节感知：把音频分析得到的强弱拍信息交给走位层
    chartConfig.accentPeriod = beat.accentPeriod;
    chartConfig.accentPhase  = beat.accentPhase;

    const ChartBuilder chartBuilder(chartConfig);
    ui.beginStage("正在计算轨道...");
    ChartPath chart = chartBuilder.buildPath(
        chartTimestamps, 
        audio.duration, beat.bpm, difficulty, [&ui](int done, int total) {
            if (total > 0) {
                ui.setStagePercent((done * 100) / total);
            }
        });
    ui.endStage(100);

    // ---- 谱面整理（--tidy）-----------------------------------------------
    //
    //  之前 tidy 只是 REPL 里的一条指令，一次性命令行模式用不上，
    //  界面上"自动整理谱面"勾了也没有任何效果。
    //  现在做成 CLI 开关，界面传 --tidy 即可。
    //
    //  整理内容：打断直行段、打断过长同角串，总拍数逐位不变。
    if (tidyOn && !tidyOff && chart.steps.size() > 8) {
        ui.beginStage("正在整理谱面...");
        TidyOptions topt;
        topt.level       = 5;
        topt.fixAnomalies = true;
        TidyReport trep = ChartTidy::apply(chart, chart.stats.bpm, topt);
        ui.endStage(100);

        std::snprintf(lineBuf, sizeof(lineBuf),
                      "[Tidy] 直行砖 %d -> %d ｜ 总拍数%s",
                      static_cast<int>(trep.readBefore.straights),
                      static_cast<int>(trep.readAfter.straights),
                      trep.readTimingOk ? "保持不变(逐位一致)" : "有变化(已回滚)");
        ui.plain(lineBuf);

        // tidy 改了 steps，但 chart.stats 还是整理前的统计，
        // 后面打印"转角分布"会显示旧数据，看起来像没生效。这里重算一遍。
        chart.stats.angle0Count   = 0;
        chart.stats.angle90Count  = 0;
        chart.stats.angle180Count = 0;
        chart.stats.angle270Count = 0;
        double rotSum = 0.0;
        for (std::size_t i = 1; i < chart.steps.size(); ++i) {
            const double a = chart.steps[i].midSpin ? 0.0 : chart.steps[i].angle;
            const double m = std::fmod(std::fabs(a), 360.0);
            if (m < 1.0e-6) {
                ++chart.stats.angle0Count;
            } else if (std::fabs(m - 90.0) < 1.0e-6) {
                ++chart.stats.angle90Count;
            } else if (std::fabs(m - 180.0) < 1.0e-6) {
                ++chart.stats.angle180Count;
            } else if (std::fabs(m - 270.0) < 1.0e-6) {
                ++chart.stats.angle270Count;
            }
            rotSum += a;
        }
        chart.stats.totalRotationDeg = rotSum;
    }

    const ChartPathStats& st = chart.stats;

    std::snprintf(lineBuf, sizeof(lineBuf),
                  "[ChartBuilder] 随机种子 %u, 难度 P%d, 特殊砖: %s, 转向策略: 右转为主(70%%)",
                  st.seed, st.difficulty, specialOn ? "开启(转子/中旋/变速/长按)" : "关闭");
    ui.plain(lineBuf);

    {
        std::string       headText;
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

    // 模板走位模式：打印抽到的段落配方与段落数
    if (chartConfig.pathMode == 1 || chartConfig.pathMode == 2) {
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "[ChartBuilder] %s: 抽出 %d 个%s，实际 %d 段",
                      chartConfig.pathMode == 2 ? "多边形走位" : "模板走位", st.templateCount,
                      chartConfig.pathMode == 2 ? "多边形" : "段落配方", st.sectionCount);
        ui.plain(lineBuf);
        if (!st.templateNames.empty()) {
            ui.plain(std::string("[ChartBuilder] ") +
                     (chartConfig.pathMode == 2 ? "选用: " : "配方序列: ") + st.templateNames);
        }
    }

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
        std::snprintf(lineBuf, sizeof(lineBuf), "难度档位: P%d（1~20），内部分数 %.2f",
                      st.difficulty, st.turnProbability);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "每步转向概率: %.2f, 前视格数: %d, 格长: %.1f, 连续同向上限: %d",
                      st.turnProbability, st.lookAhead, kCellSize, kMaxStraightMoves);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "特殊砖频率: 转子间隔 %d 格 / 中旋间隔 %d 格 / 长按间隔 %d 格 / "
                      "变速段落粒度 %d 格 / 变速窗口间隔 %d 格 / 长按2拍概率 %.2f",
                      st.twirlInterval, st.midSpinInterval, st.holdInterval, st.speedParagraphTiles,
                      st.speedGapTiles, st.doubleHoldProbability);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "方向分布: 上 %d / 右 %d / 下 %d / 左 %d（合计 %llu 次移动）", st.dirCounts[0],
                      st.dirCounts[1], st.dirCounts[2], st.dirCounts[3],
                      static_cast<unsigned long long>(st.totalMoves));
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "包围盒: x 范围 [%.1f, %.1f] 宽 %.1f, y 范围 [%.1f, %.1f] 高 %.1f", st.minX,
                      st.maxX, st.maxX - st.minX, st.minY, st.maxY, st.maxY - st.minY);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "防呆A(连续%d次同向强制转弯): 命中 %d 次，其中退化为180°: %d 次",
                      kMaxStraightMoves, st.forcedTurnCount, st.forcedTurnBack180);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf), "防呆B(间隔 < %.2f s 强制折返): 命中 %d 次",
                      kBacktrackGapSec, st.backtrack180Count);
        ui.plain(lineBuf);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "180° 折返合计: %d 次 = 防呆A退化 %d + 防呆B强制 %d", st.total180Count(),
                      st.forcedTurnBack180, st.backtrack180Count);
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
            const Point& last = chart.points.back();
            std::snprintf(lineBuf, sizeof(lineBuf), "末点坐标: (%.1f, %.1f), 落点时间: %.3f s",
                          last.x, last.y, chart.times.back());
            ui.plain(lineBuf);
            bool allFinite = true;
            for (const Point& p : chart.points) {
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
        const ChartPath probe = chartBuilder.buildPath(probeBeats, 0.0, beat.bpm);
        std::snprintf(lineBuf, sizeof(lineBuf),
                      "防呆B自检(0.08s 间隔 x 24 拍): 180°折返 %d 次, 防呆转向 %d 次",
                      probe.stats.backtrack180Count, probe.stats.forcedTurnCount);
        ui.plain(lineBuf);
    }

    // ---- 阶段三：.adofai 生成 + 打包 --------------------------------------
    ChartExportOptions opt;
    opt.zipPath       = zipPath;
    // 打包前转 OGG：冰与火官方推荐 .ogg，mp3 可能播到一半断掉。
    //  转不了会自动退回原格式并警告，不阻断生成。
    const PreparedAudio prepared = prepareAudioForZip(path, buildDir, verbose, ui);
    opt.audioPath     = prepared.audioPath;
    opt.songInLevel   = prepared.levelSong;
    opt.songFilename  = prepared.levelSong;
    opt.coverSource   = coverSource;
    opt.artist        = artist;
    opt.author        = author;
    opt.levelName     = desc;
    opt.workDir       = buildDir;
    opt.bpm           = beat.bpm;
    opt.offsetMs      = st.offsetSec * 1000.0;
    opt.durationSec   = audio.duration;
    opt.enableEffects = effects;
    opt.extraEvents   = aiEvents;
    opt.coverWidth    = 1920;
    opt.coverHeight   = 1080;

    if (verbose) {
        // 预演一次 JSON 构建，用于展示事件统计（不落盘、不影响后续导出）
        ZipExporter       previewer(zipPath);
        ChartExportResult preview;
        const std::string json = previewer.buildLevelJson(chart, opt, preview);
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
                      opt.coverHeight, static_cast<unsigned long long>(chart.times.size()));
        ui.plain(lineBuf);
        ui.plain("打包清单: level.adofai + " + opt.songInLevel + " + cover.png");
    }

    ZipExporter       exporter(zipPath);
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

    const ChartExportResult res = exporter.exportChart(chart, opt, progress, byteProgress);
    if (!res.ok) {
        ui.err("[ZipExporter] 打包失败: " + res.error);
        return 4;
    }

    ui.ok("[SUCCESS] 全流程完成，请把 " + zipName + " 拖进游戏测试！");
    return 0;
}

}  // namespace bw




















