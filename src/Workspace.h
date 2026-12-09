// ============================================================================
//  Workspace.h  -  BeatWeaver 交互式工作区（REPL 状态机）
//  ---------------------------------------------------------------------------
//  职责：
//    - 维护工作区状态：已导入歌曲列表 / 当前选中曲 / 当前参数 / 最近一次谱面
//    - 提供 add / build / export 三个动作的真实实现，直接复用
//      AudioCore（解码 + 节拍检测）、ChartBuilder（步进序列）、
//      ZipExporter（.adofai + zip）与 TerminalUI（彩色 + 进度条），
//      不改动任何算法与默认值，保证 P7 默认结果与阶段三基线字节一致。
// ============================================================================
#pragma once

#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include "AudioCore.h"
#include "BwCommon.h"
#include "ChartBuilder.h"
#include "RhythmDensity.h"   // 节奏密度分析
#include "TerminalUI.h"
#include "ZipExporter.h"
#include "AdofaiLoader.h"

namespace bw {

constexpr const char* kAppVersion = "BeatWeaver 0.7.0";
constexpr const char* kAppTagline = "交互式终端谱面生成器（REPL + 一次性 CLI）";

// ---------------------------------------------------------------------------
//  已导入歌曲
// ---------------------------------------------------------------------------
struct SongEntry {
    int                id         = 0;
    std::string        path;        // 解析后的实际路径（导入时即确定）
    std::string        name;        // 文件名
    std::string        title;       // 显示名（add /name: 可覆盖，默认同 name）
    unsigned long long bytes      = 0;
    int                sampleRate = 0;
    double             duration   = 0.0;
    double             bpm        = 0.0;
    double             periodSec  = 0.0;
    double             firstBeat  = 0.0;
    std::vector<double> timestamps;  // 节拍时间戳（build 直接复用，不重复分析）
    // 节奏点（人声按音节 / 纯音乐按音符）。导入时一并算好，
    // 这样 /rhythm:on 时不必重新解码音频。
    std::vector<double> rhythmPoints;
};

// ---------------------------------------------------------------------------
//  当前参数（build 的行为由它决定，set 可读写）
// ---------------------------------------------------------------------------
struct BuildParams {
    int          difficulty = kDefaultDifficulty;
    unsigned int seed       = kDefaultRandomSeed;

    // 默认全部关闭：未显式指定时绝不写入任何特效 / 特殊砖
    bool special = false;
    bool twirl   = false;
    bool midSpin = false;
    bool speed   = false;
    bool hold    = false;
    bool effects = false;

    std::string cover;    // 自定义封面 PNG（空 = 自动生成）
    std::string workdir;  // 中间产物目录（空 = <exe>\misc\stage3_build）
    std::string artist   = "BeatWeaver";
    std::string author   = "BeatWeaver";
    std::string desc     = "BeatWeaver auto chart";
    // 走位策略：greedy（默认）/ template（段落配方）/ polygon（多边形，任意角度）
    std::string pathMode = "greedy";
    // 节奏模式：false = BPM 网格（默认）；true = 按音节/音符密度排砖
    bool rhythm = false;
};

// ---------------------------------------------------------------------------
//  工作区
// ---------------------------------------------------------------------------
class Workspace {
public:
    std::vector<SongEntry> songs;
    int                    selectedId = 0;
    int                    nextId     = 1;
    BuildParams            params;

    // 最近一次 build 的结果（export 依赖它）
    bool                hasChart         = false;
    ChartPath           chart;
    int                 chartSongId      = 0;
    int                 chartDifficulty  = 0;
    unsigned int        chartSeed        = 0;
    double              chartBpm         = 0.0;
    double              chartOffsetSec   = 0.0;
    double              chartDurationSec = 0.0;
    std::string         chartSongName;
    bool                chartSpecial     = false;

    std::string lastZipPath;

    // 导入谱面（v0.7.0 第 1 步）：open / roundtrip 用；导出时把原始 level.adofai 当模板回写
    bool               hasImportedSource = false;
    adofai::SourceInfo importedSource;
    std::string        importedSourcePath;

public:
    // 工程文件（.bwproj）序列化 / 反序列化：实现在 ProjectFile.h，
    // 只读写已有字段，不新增运行时结构体。
    bool saveProject(const std::string& filePath, TerminalUI& ui, std::string& error);
    bool loadProject(const std::string& filePath, TerminalUI& ui, std::string& error,
                     std::vector<std::string>& filled);

    SongEntry* find(int id) {
        for (SongEntry& s : songs) {
            if (s.id == id) {
                return &s;
            }
        }
        return nullptr;
    }

    const SongEntry* find(int id) const {
        for (const SongEntry& s : songs) {
            if (s.id == id) {
                return &s;
            }
        }
        return nullptr;
    }

    SongEntry* selected() { return find(selectedId); }
    const SongEntry* selected() const { return find(selectedId); }

    // 默认中间产物目录（与一次性 CLI 完全一致，保证 level.adofai 落同一位置）
    std::string defaultWorkDir() const { return joinPath(exeDirectory(), "misc\\stage3_build"); }

    std::string resolveWorkDir() const {
        std::string dir = params.workdir.empty() ? defaultWorkDir() : params.workdir;
        if (!isAbsolutePath(dir)) {
            dir = joinPath(exeDirectory(), dir);
        }
        return dir;
    }

    std::string resolveZipPath(const std::string& zipOut) const {
        const std::string raw = zipOut.empty() ? std::string("output.zip") : zipOut;
        return isAbsolutePath(raw) ? raw : joinPath(exeDirectory(), raw);
    }

    // -----------------------------------------------------------------------
    //  add：解码 + 节拍检测，登记到歌曲列表
    // -----------------------------------------------------------------------
    int addSong(const std::string& rawPath, const std::string& title, TerminalUI& ui,
                std::string& error) {
        error.clear();

        // 路径解析：先按当前目录，失败回退 exe 目录（与一次性 CLI 一致）
        std::string path = rawPath;
        if (!fileExists(path)) {
            const std::string fallback = joinPath(exeDirectory(), rawPath);
            if (fileExists(fallback)) {
                path = fallback;
            }
        }
        if (!fileExists(path)) {
            error = "音频文件不存在: " + rawPath;
            return 0;
        }

        // 同一路径去重：复用已有条目，避免重复解码浪费内存
        for (const SongEntry& s : songs) {
            if (toLowerCopy(s.path) == toLowerCopy(path)) {
                error = "文件已存在于工作区，复用 #" + std::to_string(s.id) + "（" + s.title + "）";
                return s.id;
            }
        }

        ui.beginStage("正在解码音频...");
        AudioData   audio;
        std::string loadError;
        const bool  loaded = loadAudio(path, audio, loadError, [&ui](std::size_t done,
                                                                    std::size_t total) {
            if (total > 0) {
                ui.setStagePercent(static_cast<int>((done * 100) / total));
            }
        });
        if (!loaded) {
            ui.endStage(0);
            error = "解码失败: " + loadError;
            return 0;
        }
        ui.endStage(100);

        ui.beginStage("正在分析节拍...");
        DetectParams paramsDetect;
        const BeatResult beat = detectBeats(audio, paramsDetect, [&ui](int percent) {
            ui.setStagePercent(percent);
        });
        if (beat.bpm <= 0.0) {
            ui.endStage(0);
            error = "BPM 检测失败：音频过短或节拍不明显";
            return 0;
        }
        ui.endStage(100);

        SongEntry entry;
        entry.id         = nextId++;
        entry.path       = path;
        entry.name       = fileName(path);
        entry.title      = title.empty() ? entry.name : title;
        entry.bytes      = fileBytes(path);
        entry.sampleRate = audio.sampleRate;
        entry.duration   = audio.duration;
        entry.bpm        = beat.bpm;
        entry.periodSec  = beat.periodSec;
        entry.firstBeat  = beat.firstBeatSec;
        entry.timestamps = beat.timestamps;

        // 节奏点（人声按音节 / 纯音乐按音符）：导入时一并算好，
        // 供 /rhythm:on 使用，避免 build 时重新解码音频。
        {
            RhythmParams rp;
            const RhythmResult rr = analyzeRhythm(audio, rp);
            if (rr.points.size() >= 16) {
                entry.rhythmPoints = rr.points;
            }
        }

        // 采样已在节拍检测中用完，释放几十 MB 的 PCM，避免多曲叠加占内存
        {
            std::vector<float> empty;
            audio.samples.swap(empty);
        }

        const int id = entry.id;
        songs.push_back(entry);
        if (selectedId == 0) {
            selectedId = id;
        }

        ui.ok(format("[add] #%d 已导入 %s ｜ BPM %.1f ｜ 节拍 %llu ｜ 时长 %.2f s ｜ %d Hz", id,
                     entry.title.c_str(), entry.bpm,
                     static_cast<unsigned long long>(entry.timestamps.size()), entry.duration,
                     entry.sampleRate));
        return id;
    }

    // -----------------------------------------------------------------------
    //  build：用当前参数对选中曲生成谱面（复用 ChartBuilder，算法不变）
    // -----------------------------------------------------------------------
    bool build(TerminalUI& ui, std::string& error) {
        error.clear();
        const SongEntry* song = selected();
        if (song == nullptr) {
            error = songs.empty() ? "工作区没有歌曲，请先 add <音频文件>"
                                  : "尚未选择歌曲，请先 select <id>";
            return false;
        }

        ChartConfig config;
        config.songName   = song->name;
        config.artist     = params.artist;
        config.bpm        = song->bpm;
        config.offsetSec  = song->firstBeat;
        config.difficulty = params.difficulty;
        config.seed       = params.seed;

        // 任一单项开关被显式打开即视为开启特殊砖总开关（默认全关）
        const bool specialOn      = params.special || params.twirl || params.midSpin || params.speed || params.hold;
        config.enableSpecialTiles = specialOn;
        config.enableTwirl        = specialOn && params.twirl;
        config.enableMidSpin      = specialOn && params.midSpin;
        config.enableSpeed        = specialOn && params.speed;
        config.enableHold         = specialOn && params.hold;

        // 走位策略：greedy / template / polygon
        const std::string pm = toLowerCopy(params.pathMode);
        if (pm == "template") {
            config.pathMode = 1;
        } else if (pm == "polygon") {
            config.pathMode = 2;
        } else {
            config.pathMode = 0;
        }

        config.rhythmMode = params.rhythm ? 1 : 0;

        const ChartBuilder builder(config);

        ui.beginStage("正在计算轨道...");
        // 节奏密度模式：用"音节/音符节奏点"代替 BPM 网格（不可用时回退）
        const std::vector<double>& timings =
            (params.rhythm && song->rhythmPoints.size() >= 16) ? song->rhythmPoints
                                                               : song->timestamps;
        if (params.rhythm) {
            ui.plain(format("        节奏模式: %s ｜ %llu 个节奏点%s",
                            song->rhythmPoints.size() >= 16 ? "按音节/音符排砖" : "回退 BPM 网格",
                            static_cast<unsigned long long>(timings.size()),
                            song->rhythmPoints.size() >= 16 ? "" : "（该曲未算出节奏点）"));
        }
        chart = builder.buildPath(timings, song->duration, song->bpm, params.difficulty,
                                  [&ui](int done, int total) {
                                      if (total > 0) {
                                          ui.setStagePercent((done * 100) / total);
                                      }
                                  });
        ui.endStage(100);

        hasChart         = true;
        chartSongId      = song->id;
        chartDifficulty  = params.difficulty;
        chartSeed        = params.seed;
        chartBpm         = song->bpm;
        chartOffsetSec   = chart.stats.offsetSec;
        chartDurationSec = song->duration;
        chartSongName    = song->name;
        chartSpecial     = params.special;

        // build 等于"新建谱面"：导入源使命结束，导出回落到标准生成流程
        hasImportedSource  = false;
        importedSource     = adofai::SourceInfo();
        importedSourcePath.clear();

        const ChartPathStats& st = chart.stats;
        ui.ok(format("[build] 谱面已生成：P%d ｜ 种子 %u ｜ %llu 块砖 / %llu 次移动", chartDifficulty,
                     chartSeed, static_cast<unsigned long long>(st.tileCount),
                     static_cast<unsigned long long>(st.totalMoves)));
        ui.plain(format("        转角 0° %d / 90° %d / 180° %d / 270° %d ｜ 防呆转向 %d ｜ 180° 折返 %d",
                        st.angle0Count, st.angle90Count, st.angle180Count, st.angle270Count,
                        st.forcedTurnCount, st.total180Count()));
        if (specialOn) {
            ui.plain(format("        特殊砖 转子 %d / 中旋 %d / 变速 %d 段 / 长按 %d",
                            st.twirlCount, st.midSpinCount, st.speedAppliedCount, st.holdCount));
        } else {
            ui.plain("        特殊砖 已关闭（/nospecial）");
        }
        ui.plain(format("        时间校验 offset %d ms ｜ 最大偏差 %.1f ms（容差 %.1f ms）｜ 最差砖 #%d",
                        static_cast<int>(std::lround(st.offsetSec * 1000.0)), st.maxDeviationMs,
                        st.speedToleranceMs, st.worstDevTile));
        return true;
    }

    // -----------------------------------------------------------------------
    //  export：把最近一次谱面打包成 .adofai + 音频 + 封面 的 zip
    // -----------------------------------------------------------------------
    bool exportZip(const std::string& zipOutArg, const std::string& coverOverride, TerminalUI& ui,
                   std::string& error, ChartExportResult& out) {
        error.clear();
        if (!hasChart) {
            error = "还没有谱面，请先 build（例如 build /d:P7）";
            return false;
        }
        const SongEntry* song = find(chartSongId);
        if (song == nullptr && !hasImportedSource) {
            error = "建谱所用歌曲已被移除，请重新 build";
            return false;
        }

        const std::string zipOut = resolveZipPath(zipOutArg);
        if (!endsWithNoCase(zipOut, ".zip")) {
            error = "输出文件扩展名必须是 .zip，收到: " +
                    (zipOutArg.empty() ? zipOut : zipOutArg);
            return false;
        }

        const std::string outDir = dirName(zipOut);
        const std::string realOutDir = outDir.empty() ? exeDirectory() : outDir;
        if (!ensureDirectory(realOutDir) ||
            !dirWritable(realOutDir, joinPath(realOutDir, "__bw_write_probe.tmp"))) {
            error = "输出路径所在目录不可写: " + realOutDir;
            return false;
        }

        const std::string workDir = resolveWorkDir();
        if (!ensureDirectory(workDir)) {
            error = "无法创建中间产物目录: " + workDir;
            return false;
        }

        // 封面：只支持 PNG（无图像转码库），非 PNG 黄色警告并回退自动生成
        const std::string cover = coverOverride.empty() ? params.cover : coverOverride;
        std::string       coverSource;
        if (!cover.empty()) {
            if (!endsWithNoCase(cover, ".png")) {
                ui.warn("[警告] /cover 只支持 PNG（当前无图像转码库），已回退自动生成封面: " + cover);
            } else if (!fileExists(cover)) {
                ui.warn("[警告] /cover 指定的封面不存在，已回退自动生成封面: " + cover);
            } else {
                coverSource = cover;
            }
        }

        // 导入谱面自带封面时优先沿用（原样导出的一部分）
        if (coverSource.empty() && cover.empty() && hasImportedSource &&
            !importedSource.coverPath.empty() && fileExists(importedSource.coverPath)) {
            coverSource = importedSource.coverPath;
        }

        ChartExportOptions opt;
        opt.zipPath       = zipOut;

        // 音频：导入谱面用自己的音频（zip 内解出的 / .adofai 同目录同名文件），否则用建谱歌曲
        std::string audioPath;
        std::string audioName;
        if (hasImportedSource && !importedSource.audioPath.empty()) {
            audioPath = importedSource.audioPath;
            audioName = importedSource.audioName.empty() ? fileName(audioPath)
                                                         : importedSource.audioName;
        } else if (song != nullptr) {
            audioPath = song->path;
            audioName = fileName(song->path);
        } else {
            error = "导入谱面缺少可用音频：zip 内没有音频，且 .adofai 同目录未找到同名音频";
            return false;
        }
        // 导入谱面沿用原始 settings 的 bpm / offset，保证时间轴不被改写
        const double levelBpm    = hasImportedSource ? importedSource.bpm : chartBpm;
        const double levelOffset = hasImportedSource ? importedSource.offsetMs
                                                     : chartOffsetSec * 1000.0;

        opt.audioPath     = audioPath;
        opt.songInLevel   = audioName;
        opt.songFilename  = audioName;
        opt.coverSource   = coverSource;
        opt.artist        = params.artist;
        opt.author        = params.author;
        opt.levelName     = params.desc;
        opt.workDir       = workDir;
        opt.bpm           = levelBpm;
        opt.offsetMs      = levelOffset;
        opt.durationSec   = chartDurationSec;
        opt.enableEffects = params.effects;
        opt.coverWidth    = 1920;
        opt.coverHeight   = 1080;

        ZipExporter exporter(zipOut);
        if (hasImportedSource) {
            // 以原始 level.adofai 为模板回写 angleData / actions，settings 与未知字段全保留
            int               tiles  = 0;
            int               events = 0;
            int               mids   = 0;
            const std::string levelText =
                adofai::buildExportJson(importedSource, chart, levelBpm, &tiles, &events, &mids);
            if (!levelText.empty()) {
                exporter.setLevelJsonOverride(levelText, tiles, events, mids);
            }
        }
        auto        progress = [&ui](const char* stage) {
            if (std::strcmp(stage, "json") == 0) {
                ui.endStage(100);
                ui.plain("[export] 谱面 JSON 生成完毕。");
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

        ui.beginStage("正在生成谱面...");
        out = exporter.exportChart(chart, opt, progress, byteProgress);
        if (!out.ok) {
            error = out.error;
            return false;
        }
        lastZipPath = zipOut;

        // 旧实现只打印文件名，用户看不到落到哪个目录（相对路径是按 exe 所在目录解析的），
        // 导出完还要去猜文件在哪；这里把完整绝对路径一并打出来。
        std::string shownZip = zipOut;
        for (char& c : shownZip) {
            if (c == '/') {
                c = '\\';
            }
        }
        ui.ok(format("[export] 已导出 %s（%.2f MB）", fileName(zipOut).c_str(),
                     static_cast<double>(out.zipBytes) / (1024.0 * 1024.0)));
        ui.plain("        完整路径: " + shownZip);
        ui.plain(format("        level.adofai %llu 字节 ｜ 砖 %d ｜ 事件 %d ｜ 封面 %s",
                        static_cast<unsigned long long>(out.jsonBytes), out.tileCount,
                        out.eventTotal, out.coverGenerated ? "自动生成" : "用户指定"));
        std::string shownLevel = out.levelPath;
        for (char& c : shownLevel) {
            if (c == '/') {
                c = '\\';
            }
        }
        ui.plain("        落盘谱面: " + shownLevel);
        return true;
    }
};

}  // namespace bw

// 工程文件读写实现在 ProjectFile.h 中（需要 Workspace 定义完整）
#include "ProjectFile.h"


