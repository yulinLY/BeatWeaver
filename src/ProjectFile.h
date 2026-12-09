// ============================================================================
//  ProjectFile.h  -  BeatWeaver 工程文件（.bwproj）读写
//  ---------------------------------------------------------------------------
//  职责：
//    - 把工作区状态（歌曲列表 / 当前选中 / 参数 / 最近谱面）序列化成 JSON 文本
//    - 安全写盘：先写 <file>.tmp，写完关闭，再改名覆盖正式文件
//    - 读取时缺失字段一律用默认值补齐，并把"补了哪些"回传给调用方
//    - 歌曲 / 封面 / 导入源路径按 .bwproj 所在目录存相对路径，整目录搬走仍可用
//
//  依赖：nlohmann/json（json.hpp）、Utf8Path.h（UTF-8 文件与改名）、BwCommon.h
//  说明：本文件不含任何音频 / 谱面算法逻辑，也不新增运行时结构体，
//        序列化直接读写 Workspace 已有字段（成员函数声明在 Workspace.h）。
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include "BwCommon.h"
#include "ChartBuilder.h"
#include "Utf8Path.h"
#include "json.hpp"

namespace bw {
namespace project {

constexpr const char* kProjectFormat   = "BeatWeaverProject";
constexpr const char* kProjectExt      = ".bwproj";
constexpr int         kProjectVersion  = 1;

using ojson = nlohmann::ordered_json;

// ---------------------------------------------------------------------------
//  路径：绝对路径 <-> 相对 .bwproj 目录的路径
// ---------------------------------------------------------------------------
inline std::vector<std::string> splitPathParts(const std::string& path) {
    std::string                p = path;
    std::vector<std::string>   parts;
    std::string                cur;
    for (std::size_t i = 0; i < p.size(); ++i) {
        char c = p[i];
        if (c == '/' || c == '\\') {
            if (!cur.empty()) {
                parts.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) {
        parts.push_back(cur);
    }
    return parts;
}

// 绝对路径 -> 相对 baseDir 的路径；跨盘或无法相对化时原样返回绝对路径
inline std::string toRelativePath(const std::string& baseDir, const std::string& path) {
    if (path.empty()) {
        return std::string();
    }
    const std::string base = isAbsolutePath(baseDir) ? baseDir : joinPath(exeDirectory(), baseDir);
    // 相对路径按程序既有约定以 exe 所在目录为基准（add 存的就是这种相对路径）
    const std::string target = isAbsolutePath(path) ? path : joinPath(exeDirectory(), path);
    if (!isAbsolutePath(base) || !isAbsolutePath(target)) {
        return target;
    }
    const std::vector<std::string> a = splitPathParts(base);
    const std::vector<std::string> b = splitPathParts(target);
    if (a.empty() || b.empty() || toLowerCopy(a[0]) != toLowerCopy(b[0])) {
        return target;  // 跨盘（D: 与 C:）：无法相对化，保留绝对路径
    }
    std::size_t common = 1;  // 0 号元素是盘符
    while (common < a.size() && common < b.size() &&
           toLowerCopy(a[common]) == toLowerCopy(b[common])) {
        ++common;
    }
    std::string rel;
    for (std::size_t i = common; i < a.size(); ++i) {
        rel += "..\\";
    }
    for (std::size_t i = common; i < b.size(); ++i) {
        rel += b[i];
        if (i + 1 < b.size()) {
            rel += "\\";
        }
    }
    return rel.empty() ? std::string(".") : rel;
}

// 相对路径 -> 绝对路径（本来就是绝对路径时原样返回）
inline std::string fromRelativePath(const std::string& baseDir, const std::string& rel) {
    if (rel.empty()) {
        return std::string();
    }
    if (isAbsolutePath(rel)) {
        return rel;
    }
    const std::string base = isAbsolutePath(baseDir) ? baseDir : joinPath(exeDirectory(), baseDir);
    return joinPath(base, rel);
}

// ---------------------------------------------------------------------------
//  UTF-8 文本文件读写与安全改名
// ---------------------------------------------------------------------------
inline bool readTextFileUtf8(const std::string& path, std::string& out, std::string& error) {
    out.clear();
    std::FILE* fp = fopenUtf8(path, L"rb");
    if (fp == nullptr) {
        error = "无法打开文件: " + path;
        return false;
    }
    char   buf[8192];
    std::size_t got = 0;
    while ((got = std::fread(buf, 1, sizeof(buf), fp)) > 0) {
        out.append(buf, got);
    }
    std::fclose(fp);
    if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF &&
        static_cast<unsigned char>(out[1]) == 0xBB && static_cast<unsigned char>(out[2]) == 0xBF) {
        out.erase(0, 3);  // 去掉 UTF-8 BOM
    }
    return true;
}

inline bool writeTextFileUtf8(const std::string& path, const std::string& text,
                              std::string& error) {
    std::FILE* fp = fopenUtf8(path, L"wb");
    if (fp == nullptr) {
        error = "无法写入文件: " + path;
        return false;
    }
    const std::size_t written = std::fwrite(text.data(), 1, text.size(), fp);
    const bool        flushOk = (std::fflush(fp) == 0);
    const bool        closeOk = (std::fclose(fp) == 0);
    if (written != text.size() || !flushOk || !closeOk) {
        error = "写入不完整: " + path;
        return false;
    }
    return true;
}

// 覆盖式改名（UTF-8 路径，走 Wide API）
inline bool replaceFileUtf8(const std::string& from, const std::string& to) {
    const std::wstring wf = utf8ToWide(from);
    const std::wstring wt = utf8ToWide(to);
    if (wf.empty() || wt.empty()) {
        return false;
    }
    return MoveFileExW(wf.c_str(), wt.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

inline std::string nowText() {
    std::time_t      t = std::time(nullptr);
    std::tm          tmv;
    if (localtime_s(&tmv, &t) != 0) {
        return std::string();
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d", tmv.tm_year + 1900,
                  tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    return buf;
}

// ---------------------------------------------------------------------------
//  ChartPath <-> JSON
// ---------------------------------------------------------------------------
inline ojson pointToJson(const Point& p) {
    ojson j = ojson::object();
    j["x"]   = p.x;
    j["y"]   = p.y;
    return j;
}

inline Point pointFromJson(const ojson& j) {
    Point p;
    if (j.is_object()) {
        p.x = j.value("x", 0.0);
        p.y = j.value("y", 0.0);
    }
    return p;
}

inline ojson stepToJson(const Step& s) {
    ojson j = ojson::object();
    j["index"]       = s.index;
    j["angle"]       = s.angle;
    j["midSpin"]     = s.midSpin;
    j["twirl"]       = s.twirl;
    j["speed"]       = s.speed;
    j["holdBeats"]   = s.holdBeats;
    j["time"]        = s.time;
    j["onsetTime"]   = s.onsetTime;
    j["deviationMs"] = s.deviationMs;
    j["pos"]         = pointToJson(s.pos);
    return j;
}

inline Step stepFromJson(const ojson& j) {
    Step s;
    if (j.is_object()) {
        s.index       = j.value("index", 0);
        s.angle       = j.value("angle", 0.0);
        s.midSpin     = j.value("midSpin", false);
        s.twirl       = j.value("twirl", 0);
        s.speed       = j.value("speed", 1.0);
        s.holdBeats   = j.value("holdBeats", 0.0);
        s.time        = j.value("time", 0.0);
        s.onsetTime   = j.value("onsetTime", 0.0);
        s.deviationMs = j.value("deviationMs", 0.0);
        if (j.contains("pos")) {
            s.pos = pointFromJson(j.at("pos"));
        }
    }
    return s;
}

inline ojson decorationToJson(const TextDecoration& d) {
    ojson j = ojson::object();
    j["floor"]     = d.floor;
    j["decText"]   = d.decText;
    j["positionX"] = d.positionX;
    j["positionY"] = d.positionY;
    j["font"]      = d.font;
    j["color"]     = d.color;
    j["scale"]     = d.scale;
    j["opacity"]   = d.opacity;
    j["tag"]       = d.tag;
    return j;
}

inline TextDecoration decorationFromJson(const ojson& j) {
    TextDecoration d;
    if (j.is_object()) {
        d.floor     = j.value("floor", 0);
        d.decText   = j.value("decText", std::string());
        d.positionX = j.value("positionX", 0.0);
        d.positionY = j.value("positionY", 0.0);
        d.font      = j.value("font", std::string("Default"));
        d.color     = j.value("color", std::string("ffffff"));
        d.scale     = j.value("scale", 100.0);
        d.opacity   = j.value("opacity", 100.0);
        d.tag       = j.value("tag", std::string());
    }
    return d;
}

inline ojson eventToJson(const ChartEvent& e) {
    ojson j = ojson::object();
    j["type"]     = e.type;
    j["floor"]    = e.floor;
    j["timeSec"]  = e.timeSec;
    j["value"]    = e.value;
    j["hasValue"] = e.hasValue;
    j["seq"]      = e.seq;
    return j;
}

inline ChartEvent eventFromJson(const ojson& j) {
    ChartEvent e;
    if (j.is_object()) {
        e.type     = j.value("type", std::string());
        e.floor    = j.value("floor", 0);
        e.timeSec  = j.value("timeSec", 0.0);
        e.value    = j.value("value", 0.0);
        e.hasValue = j.value("hasValue", false);
        e.seq      = j.value("seq", 0);
    }
    return e;
}

inline ojson statsToJson(const ChartPathStats& s) {
    ojson j = ojson::object();
    j["totalMoves"]        = static_cast<unsigned long long>(s.totalMoves);
    j["dirCounts"]         = ojson::array({s.dirCounts[0], s.dirCounts[1], s.dirCounts[2],
                                           s.dirCounts[3]});
    j["forcedTurnCount"]   = s.forcedTurnCount;
    j["forcedTurnBack180"] = s.forcedTurnBack180;
    j["backtrack180Count"] = s.backtrack180Count;
    j["avoidClashCount"]   = s.avoidClashCount;
    j["droppedBeats"]      = static_cast<unsigned long long>(s.droppedBeats);
    j["minX"]              = s.minX;
    j["maxX"]              = s.maxX;
    j["minY"]              = s.minY;
    j["maxY"]              = s.maxY;
    j["minGapSec"]         = s.minGapSec;
    j["maxGapSec"]         = s.maxGapSec;
    j["seed"]              = s.seed;
    j["difficulty"]        = s.difficulty;
    j["turnProbability"]   = s.turnProbability;
    j["bpm"]               = s.bpm;
    j["lookAhead"]         = s.lookAhead;
    j["twirlInterval"]     = s.twirlInterval;
    j["midSpinInterval"]   = s.midSpinInterval;
    j["holdInterval"]      = s.holdInterval;
    j["speedParagraphTiles"]   = s.speedParagraphTiles;
    j["speedGapTiles"]         = s.speedGapTiles;
    j["doubleHoldProbability"] = s.doubleHoldProbability;
    j["tileCount"]             = static_cast<unsigned long long>(s.tileCount);
    j["angle0Count"]       = s.angle0Count;
    j["angle90Count"]      = s.angle90Count;
    j["angle180Count"]     = s.angle180Count;
    j["angle270Count"]     = s.angle270Count;
    j["totalRotationDeg"]  = s.totalRotationDeg;
    j["twirlCount"]        = s.twirlCount;
    j["midSpinCount"]      = s.midSpinCount;
    j["holdCount"]         = s.holdCount;
    j["speedAttemptCount"] = s.speedAttemptCount;
    j["speedAppliedCount"] = s.speedAppliedCount;
    j["speedDiscardCount"] = s.speedDiscardCount;
    j["offsetSec"]            = s.offsetSec;
    j["baseMaxDeviationMs"]   = s.baseMaxDeviationMs;
    j["speedToleranceMs"]     = s.speedToleranceMs;
    j["maxDeviationMs"]       = s.maxDeviationMs;
    j["speedDesignOffsetMs"]  = s.speedDesignOffsetMs;
    j["worstDevTile"]         = s.worstDevTile;
    j["speedLog"]             = s.speedLog;
    j["holdBeatsTotal"]       = s.holdBeatsTotal;
    j["endTimeSec"]           = s.endTimeSec;
    j["audioDurationSec"]     = s.audioDurationSec;
    j["coverageRatio"]        = s.coverageRatio;
    return j;
}

inline ChartPathStats statsFromJson(const ojson& j) {
    ChartPathStats s;
    if (!j.is_object()) {
        return s;
    }
    s.totalMoves        = static_cast<std::size_t>(j.value("totalMoves", 0ULL));
    if (j.contains("dirCounts") && j.at("dirCounts").is_array()) {
        const ojson& arr = j.at("dirCounts");
        for (int i = 0; i < 4 && i < static_cast<int>(arr.size()); ++i) {
            s.dirCounts[i] = arr[static_cast<std::size_t>(i)].get<int>();
        }
    }
    s.forcedTurnCount   = j.value("forcedTurnCount", 0);
    s.forcedTurnBack180 = j.value("forcedTurnBack180", 0);
    s.backtrack180Count = j.value("backtrack180Count", 0);
    s.avoidClashCount   = j.value("avoidClashCount", 0);
    s.droppedBeats      = static_cast<std::size_t>(j.value("droppedBeats", 0ULL));
    s.minX              = j.value("minX", 0.0);
    s.maxX              = j.value("maxX", 0.0);
    s.minY              = j.value("minY", 0.0);
    s.maxY              = j.value("maxY", 0.0);
    s.minGapSec         = j.value("minGapSec", 0.0);
    s.maxGapSec         = j.value("maxGapSec", 0.0);
    s.seed              = j.value("seed", s.seed);
    s.difficulty        = j.value("difficulty", s.difficulty);
    s.turnProbability   = j.value("turnProbability", 0.0);
    s.bpm               = j.value("bpm", 0.0);
    s.lookAhead         = j.value("lookAhead", s.lookAhead);
    s.twirlInterval     = j.value("twirlInterval", 0);
    s.midSpinInterval   = j.value("midSpinInterval", 0);
    s.holdInterval      = j.value("holdInterval", 0);
    s.speedParagraphTiles   = j.value("speedParagraphTiles", s.speedParagraphTiles);
    s.speedGapTiles         = j.value("speedGapTiles", s.speedGapTiles);
    s.doubleHoldProbability = j.value("doubleHoldProbability", 0.0);
    s.tileCount         = static_cast<std::size_t>(j.value("tileCount", 0ULL));
    s.angle0Count       = j.value("angle0Count", 0);
    s.angle90Count      = j.value("angle90Count", 0);
    s.angle180Count     = j.value("angle180Count", 0);
    s.angle270Count     = j.value("angle270Count", 0);
    s.totalRotationDeg  = j.value("totalRotationDeg", 0.0);
    s.twirlCount        = j.value("twirlCount", 0);
    s.midSpinCount      = j.value("midSpinCount", 0);
    s.holdCount         = j.value("holdCount", 0);
    s.speedAttemptCount = j.value("speedAttemptCount", 0);
    s.speedAppliedCount = j.value("speedAppliedCount", 0);
    s.speedDiscardCount = j.value("speedDiscardCount", 0);
    s.offsetSec           = j.value("offsetSec", 0.0);
    s.baseMaxDeviationMs  = j.value("baseMaxDeviationMs", 0.0);
    s.speedToleranceMs    = j.value("speedToleranceMs", 0.0);
    s.maxDeviationMs      = j.value("maxDeviationMs", 0.0);
    s.speedDesignOffsetMs = j.value("speedDesignOffsetMs", 0.0);
    s.worstDevTile        = j.value("worstDevTile", -1);
    s.speedLog            = j.value("speedLog", std::string());
    s.holdBeatsTotal      = j.value("holdBeatsTotal", 0.0);
    s.endTimeSec          = j.value("endTimeSec", 0.0);
    s.audioDurationSec    = j.value("audioDurationSec", 0.0);
    s.coverageRatio       = j.value("coverageRatio", 0.0);
    return s;
}

inline ojson chartToJson(const ChartPath& chart) {
    ojson j = ojson::object();
    ojson steps = ojson::array();
    for (const Step& s : chart.steps) {
        steps.push_back(stepToJson(s));
    }
    j["steps"] = steps;
    ojson decs = ojson::array();
    for (const TextDecoration& d : chart.decorations) {
        decs.push_back(decorationToJson(d));
    }
    j["decorations"] = decs;
    ojson evs = ojson::array();
    for (const ChartEvent& e : chart.events) {
        evs.push_back(eventToJson(e));
    }
    j["events"] = evs;
    j["stats"]  = statsToJson(chart.stats);
    return j;
}

inline ChartPath chartFromJson(const ojson& j) {
    ChartPath chart;
    if (!j.is_object()) {
        return chart;
    }
    if (j.contains("steps") && j.at("steps").is_array()) {
        for (const ojson& sj : j.at("steps")) {
            chart.steps.push_back(stepFromJson(sj));
        }
    }
    if (j.contains("decorations") && j.at("decorations").is_array()) {
        for (const ojson& dj : j.at("decorations")) {
            chart.decorations.push_back(decorationFromJson(dj));
        }
    }
    if (j.contains("events") && j.at("events").is_array()) {
        for (const ojson& ej : j.at("events")) {
            chart.events.push_back(eventFromJson(ej));
        }
    }
    if (j.contains("stats")) {
        chart.stats = statsFromJson(j.at("stats"));
    }
    // points / times 与 steps 一一对应，由 steps 直接派生，避免重复存储
    chart.points.reserve(chart.steps.size());
    chart.times.reserve(chart.steps.size());
    for (const Step& s : chart.steps) {
        chart.points.push_back(s.pos);
        chart.times.push_back(s.time);
    }
    return chart;
}

}  // namespace project

// ===========================================================================
//  Workspace 成员实现（声明见 Workspace.h）
// ===========================================================================
inline bool Workspace::saveProject(const std::string& filePath, TerminalUI& ui,
                                   std::string& error) {
    using namespace project;
    error.clear();
    if (filePath.empty()) {
        error = "工程文件路径为空";
        return false;
    }

    std::string path = filePath;
    if (!endsWithNoCase(path, kProjectExt)) {
        path += kProjectExt;
    }
    if (!isAbsolutePath(path)) {
        path = joinPath(exeDirectory(), path);
    }
    const std::string baseDir = dirName(path);
    if (!baseDir.empty() && !ensureDirectory(baseDir)) {
        error = "无法创建工程文件所在目录: " + baseDir;
        return false;
    }

    ojson root              = ojson::object();
    root["format"]          = kProjectFormat;
    root["projectVersion"]  = kProjectVersion;
    root["appVersion"]      = kAppVersion;
    root["savedAt"]         = nowText();

    ojson songsJson = ojson::array();
    for (const SongEntry& s : songs) {
        ojson sj = ojson::object();
        sj["id"]         = s.id;
        sj["path"]       = toRelativePath(baseDir, s.path);
        sj["name"]       = s.name;
        sj["title"]      = s.title;
        sj["bytes"]      = static_cast<unsigned long long>(s.bytes);
        sj["sampleRate"] = s.sampleRate;
        sj["duration"]   = s.duration;
        sj["bpm"]        = s.bpm;
        sj["periodSec"]  = s.periodSec;
        sj["firstBeat"]  = s.firstBeat;
        ojson beats      = ojson::array();
        for (double t : s.timestamps) {
            beats.push_back(t);
        }
        sj["timestamps"] = beats;  // 节拍时间戳全部保留，load 后不必重新分析
        songsJson.push_back(sj);
    }
    root["songs"] = songsJson;
    root["selectedId"] = selectedId;
    root["nextId"]     = nextId;

    ojson pj                        = ojson::object();
    pj["difficulty"]                = params.difficulty;
    pj["seed"]                      = params.seed;
    pj["special"]                   = params.special;
    pj["twirl"]                     = params.twirl;
    pj["midSpin"]                   = params.midSpin;
    pj["speed"]                     = params.speed;
    pj["hold"]                      = params.hold;
    pj["effects"]                   = params.effects;
    pj["cover"]                     = toRelativePath(baseDir, params.cover);
    pj["workdir"]                   = toRelativePath(baseDir, params.workdir);
    pj["artist"]                    = params.artist;
    pj["author"]                    = params.author;
    pj["desc"]                      = params.desc;
    root["params"]                  = pj;

    ojson cj               = ojson::object();
    cj["hasChart"]         = hasChart;
    cj["songId"]           = chartSongId;
    cj["difficulty"]       = chartDifficulty;
    cj["seed"]             = chartSeed;
    cj["bpm"]              = chartBpm;
    cj["offsetSec"]        = chartOffsetSec;
    cj["durationSec"]      = chartDurationSec;
    cj["songName"]         = chartSongName;
    cj["special"]          = chartSpecial;
    cj["lastZipPath"]      = toRelativePath(baseDir, lastZipPath);
    cj["chart"]            = hasChart ? chartToJson(chart) : ojson::object();
    root["chart"]          = cj;

    ojson ij                  = ojson::object();
    ij["hasImportedSource"]   = hasImportedSource;
    ij["sourcePath"]          = toRelativePath(baseDir, importedSourcePath);
    root["imported"]          = ij;

    const std::string text = root.dump(2);
    const std::string tmp  = path + ".tmp";
    if (!writeTextFileUtf8(tmp, text, error)) {
        removeUtf8(tmp);
        return false;
    }
    if (!replaceFileUtf8(tmp, path)) {  // 先写临时文件，再改名覆盖，中途失败原件不坏
        removeUtf8(tmp);
        error = "无法用临时文件覆盖工程文件: " + path;
        return false;
    }
    ui.ok(format("[save] 工程已保存: %s（%llu 字节 ｜ 歌曲 %llu 首 ｜ 谱面 %llu 块砖）",
                 path.c_str(), static_cast<unsigned long long>(text.size()),
                 static_cast<unsigned long long>(songs.size()),
                 static_cast<unsigned long long>(hasChart ? chart.steps.size() : 0)));
    return true;
}

inline bool Workspace::loadProject(const std::string& filePath, TerminalUI& ui,
                                   std::string& error, std::vector<std::string>& filled) {
    using namespace project;
    error.clear();
    filled.clear();
    if (filePath.empty()) {
        error = "工程文件路径为空";
        return false;
    }

    std::string path = filePath;
    if (!fileExists(path)) {
        const std::string baked = endsWithNoCase(path, kProjectExt) ? path : path + kProjectExt;
        if (fileExists(baked)) {
            path = baked;
        } else {
            const std::string alt = joinPath(exeDirectory(), baked);
            if (fileExists(alt)) {
                path = alt;
            }
        }
    }
    if (!fileExists(path)) {
        error = "工程文件不存在: " + filePath;
        return false;
    }

    std::string text;
    if (!readTextFileUtf8(path, text, error)) {
        return false;
    }
    ojson root;
    try {
        root = ojson::parse(text);
    } catch (const std::exception& e) {
        error = std::string("工程文件 JSON 解析失败: ") + e.what();
        return false;
    }
    if (!root.is_object()) {
        error = "工程文件内容不是 JSON 对象";
        return false;
    }

    const std::string baseDir = dirName(path);

    // ---- 版本 ----
    if (!root.contains("projectVersion")) {
        filled.push_back("projectVersion（按当前版本 " + std::to_string(kProjectVersion) + " 处理）");
    } else if (root.value("projectVersion", 0) > kProjectVersion) {
        ui.warn(format("[load] 工程版本 %d 高于本程序支持的 %d，按当前版本尽力读取",
                       root.value("projectVersion", 0), kProjectVersion));
    }
    if (root.contains("savedAt") && root.at("savedAt").is_string()) {
        ui.plain("        保存时间: " + root.value("savedAt", std::string()));
    }

    // ---- 歌曲列表 ----
    songs.clear();
    if (root.contains("songs") && root.at("songs").is_array()) {
        for (const ojson& sj : root.at("songs")) {
            if (!sj.is_object()) {
                continue;
            }
            SongEntry s;
            s.id         = sj.value("id", static_cast<int>(songs.size()) + 1);
            const std::string rawPath = sj.value("path", std::string());
            s.path                    = fromRelativePath(baseDir, rawPath);
            if (!rawPath.empty() && !isAbsolutePath(rawPath) && !fileExists(s.path)) {
                // 旧工程 / 手写工程可能存的是 exe 相对路径，回退再试一次
                const std::string alt = joinPath(exeDirectory(), rawPath);
                if (fileExists(alt)) {
                    s.path = alt;
                }
            }
            s.name       = sj.value("name", fileName(s.path));
            s.title      = sj.value("title", s.name);
            s.bytes      = sj.value("bytes", 0ULL);
            s.sampleRate = sj.value("sampleRate", 0);
            s.duration   = sj.value("duration", 0.0);
            s.bpm        = sj.value("bpm", 0.0);
            s.periodSec  = sj.value("periodSec", 0.0);
            s.firstBeat  = sj.value("firstBeat", 0.0);
            if (sj.contains("timestamps") && sj.at("timestamps").is_array()) {
                for (const ojson& tj : sj.at("timestamps")) {
                    if (tj.is_number()) {
                        s.timestamps.push_back(tj.get<double>());
                    }
                }
            } else {
                filled.push_back("songs[" + std::to_string(s.id) + "].timestamps（空，需重新 add 才会重新分析）");
            }
            if (s.timestamps.empty() && s.id > 0) {
                // 节拍缺失时给出提示：这类歌不能直接 build
                if (s.path.empty() || !fileExists(s.path)) {
                    filled.push_back("songs[" + std::to_string(s.id) + "].path（文件不存在: " + s.path + "）");
                }
            }
            songs.push_back(s);
        }
    } else {
        filled.push_back("songs（空列表）");
    }

    selectedId = root.value("selectedId", 0);
    nextId     = root.value("nextId", 1);
    if (nextId <= 0) {
        nextId = 1;
        filled.push_back("nextId（重置为 1）");
    }
    for (const SongEntry& s : songs) {
        if (s.id >= nextId) {
            nextId = s.id + 1;
        }
    }
    if (find(selectedId) == nullptr && !songs.empty()) {
        selectedId = songs.front().id;
        filled.push_back("selectedId（原值无效，改为首首歌）");
    }

    // ---- 参数 ----
    params = BuildParams();
    if (root.contains("params") && root.at("params").is_object()) {
        const ojson& pj = root.at("params");
        params.difficulty = pj.value("difficulty", params.difficulty);
        params.seed       = pj.value("seed", params.seed);
        params.special    = pj.value("special", params.special);
        params.twirl      = pj.value("twirl", params.twirl);
        params.midSpin    = pj.value("midSpin", params.midSpin);
        params.speed      = pj.value("speed", params.speed);
        params.hold       = pj.value("hold", params.hold);
        params.effects    = pj.value("effects", params.effects);
        params.cover      = fromRelativePath(baseDir, pj.value("cover", std::string()));
        params.workdir    = fromRelativePath(baseDir, pj.value("workdir", std::string()));
        params.artist     = pj.value("artist", params.artist);
        params.author     = pj.value("author", params.author);
        params.desc       = pj.value("desc", params.desc);
        static const char* kParamKeys[] = {"difficulty", "seed",         "special", "twirl",
                                           "midSpin",    "speed",        "hold",    "effects",
                                           "cover",       "workdir",      "artist",  "author",
                                           "desc"};
        for (const char* k : kParamKeys) {
            if (!pj.contains(k)) {
                filled.push_back(std::string("params.") + k);
            }
        }
    } else {
        filled.push_back("params（全部按默认值）");
    }

    // ---- 最近谱面 ----
    hasChart         = false;
    chart            = ChartPath();
    chartSongId      = 0;
    chartDifficulty  = 0;
    chartSeed        = 0;
    chartBpm         = 0.0;
    chartOffsetSec   = 0.0;
    chartDurationSec = 0.0;
    chartSongName.clear();
    chartSpecial     = false;
    lastZipPath.clear();

    if (root.contains("chart") && root.at("chart").is_object()) {
        const ojson& cj = root.at("chart");
        hasChart         = cj.value("hasChart", false);
        chartSongId      = cj.value("songId", 0);
        chartDifficulty  = cj.value("difficulty", 0);
        chartSeed        = cj.value("seed", 0U);
        chartBpm         = cj.value("bpm", 0.0);
        chartOffsetSec   = cj.value("offsetSec", 0.0);
        chartDurationSec = cj.value("durationSec", 0.0);
        chartSongName    = cj.value("songName", std::string());
        chartSpecial     = cj.value("special", false);
        lastZipPath      = fromRelativePath(baseDir, cj.value("lastZipPath", std::string()));
        if (hasChart && cj.contains("chart")) {
            chart = chartFromJson(cj.at("chart"));
        }
        static const char* kChartKeys[] = {"hasChart", "songId",       "difficulty", "seed",
                                           "bpm",      "offsetSec",    "durationSec", "songName",
                                           "special",  "lastZipPath", "chart"};
        for (const char* k : kChartKeys) {
            if (!cj.contains(k)) {
                filled.push_back(std::string("chart.") + k);
            }
        }
    } else {
        filled.push_back("chart（无最近谱面）");
    }
    if (hasChart && chart.steps.empty()) {
        hasChart = false;
        filled.push_back("chart.chart（谱面数据为空，已按无谱面处理）");
    }

    // ---- 导入源（v0.7.0 open 的来源谱面）----
    hasImportedSource = false;
    importedSource     = adofai::SourceInfo();
    importedSourcePath.clear();
    if (root.contains("imported") && root.at("imported").is_object()) {
        const ojson& ij = root.at("imported");
        if (ij.value("hasImportedSource", false)) {
            const std::string srcPath =
                fromRelativePath(baseDir, ij.value("sourcePath", std::string()));
            if (!srcPath.empty() && fileExists(srcPath)) {
                adofai::SourceInfo src;
                ChartPath          loaded;
                std::string        importError;
                const std::string  extractDir = joinPath(resolveWorkDir(), "import");
                ensureDirectory(extractDir);
                if (adofai::loadChart(srcPath, extractDir, src, loaded, importError)) {
                    hasImportedSource = true;
                    importedSource    = src;
                    importedSourcePath = srcPath;
                } else {
                    filled.push_back("imported（重新读取失败: " + importError + "）");
                }
            } else {
                filled.push_back("imported（源文件不存在: " + srcPath + "，导出回落标准生成）");
            }
        }
    }

    ui.ok(format("[load] 工程已载入: %s（歌曲 %llu 首 ｜ 谱面 %llu 块砖 ｜ 参数 P%d / 种子 %u）",
                 path.c_str(), static_cast<unsigned long long>(songs.size()),
                 static_cast<unsigned long long>(hasChart ? chart.steps.size() : 0),
                 params.difficulty, params.seed));
    if (!filled.empty()) {
        std::string list;
        for (std::size_t i = 0; i < filled.size(); ++i) {
            list += (i == 0 ? "" : "、") + filled[i];
        }
        ui.warn("[load] 以下字段缺失或异常，已按默认值补齐: " + list);
    } else {
        ui.plain("        工程字段完整，未发现缺失项。");
    }
    return true;
}

}  // namespace bw
