// ============================================================================
//  AdofaiLoader.h  -  已有 .adofai / zip 谱面导入（v0.7.0 第 1 步）
//  ---------------------------------------------------------------------------
//  职责：
//    1) 读取单个 .adofai 文件，或 zip 谱面包（zip 内取 level.adofai + 音频 + 封面）；
//    2) 只把 angleData 与 actions 当作真实数据源；其余字段（settings 里的所有内容，
//       以及任何不认识的字段）整份原样保留，导出时逐字段回写，不报错、不丢弃；
//    3) angleData -> Step：
//         999           -> 中旋（midSpin=true，导出仍写 999）
//         >=360 或 <0   -> 转子，拆成 turn + 360 * twirl
//         其余          -> 普通转角
//       砖的拍长按 |turn| / 180 计算（与导出口径一致）；
//    4) actions 按 floor 挂回对应砖，顺序与时间轴一律不重排；
//    5) 提供 roundtrip 对比：把导出结果与原始数据逐项核对（angleData 长度与每个元素、
//       actions 条数、settings 关键字段）。
//
//  依赖：nlohmann/json（解析）、miniz（解包，随 ZipExporter.h 展开）、Utf8Path.h（路径）
//  注意：angle 与 twirl 的约定沿用工程既有口径 —— angle 已含整圈，
//        真实转角 = angle - 360 * twirl（见 ChartGeomTidy 的写回逻辑）。
// ============================================================================
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "BwCommon.h"
#include "ChartBuilder.h"
#include "ZipExporter.h"  // miniz.c + Utf8Path.h + imgio::saveBinary
#include "json.hpp"

namespace bw {
namespace adofai {

using ojson = nlohmann::ordered_json;

// ---------------------------------------------------------------------------
//  导入源：原始数据一律留一份，导出时作为模板
// ---------------------------------------------------------------------------
struct SourceInfo {
    bool        valid      = false;
    std::string sourcePath;              // 用户给的原始路径（.adofai 或 .zip）
    bool        fromZip    = false;
    std::string rawText;                 // 原始 level.adofai 文本（未改动时逐字节回写）
    ojson       rawLevel;                // 完整 level.adofai JSON（settings 与未知字段全在）
    ojson       rawActions;              // 原始 actions（原样，不重排）
    std::vector<double> rawAngles;       // 原始 angleData（按原值保留，供 roundtrip 比对）

    std::string audioPath;               // 导出可用的音频绝对路径（可能为空 = 找不到音频）
    std::string audioName;               // 音频条目名（zip 内名字 / 磁盘文件名）
    std::string coverPath;               // 封面（可能为空 = 导出时自动生成）
    std::string coverName;

    double      bpm      = 0.0;          // settings.bpm
    double      offsetMs = 0.0;          // settings.offset（毫秒，原值）
    int         importedEventCount = 0;  // 导入完成时 chart.events 的条数（之后新增的才算新事件）
    std::size_t angleCount = 0;
};

// ---------------------------------------------------------------------------
//  小工具
// ---------------------------------------------------------------------------
inline bool isZipPath(const std::string& path) { return endsWithNoCase(path, ".zip"); }
inline bool isAdofaiPath(const std::string& path) { return endsWithNoCase(path, ".adofai"); }

inline bool isAudioName(const std::string& lowerName) {
    return endsWithNoCase(lowerName, ".mp3") || endsWithNoCase(lowerName, ".wav") ||
           endsWithNoCase(lowerName, ".ogg") || endsWithNoCase(lowerName, ".flac");
}

// 把整数角度规范到 [0,360)
inline int norm360(long long deg) {
    long long v = deg % 360;
    if (v < 0) {
        v += 360;
    }
    return static_cast<int>(v);
}

// 读整个文本文件（UTF-8 路径走 fopenUtf8，中文路径不会乱码）
inline bool readTextFile(const std::string& path, std::string& out, std::string& error) {
    out.clear();
    std::FILE* fp = fopenUtf8(path, L"rb");
    if (fp == nullptr) {
        error = "无法打开文件: " + path;
        return false;
    }
    char          buf[64 * 1024];
    for (;;) {
        const std::size_t n = std::fread(buf, 1, sizeof(buf), fp);
        if (n > 0) {
            out.append(buf, n);
        }
        if (n < sizeof(buf)) {
            break;
        }
    }
    std::fclose(fp);
    // 去掉 UTF-8 BOM（部分编辑器保存时会带）
    if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF &&
        static_cast<unsigned char>(out[1]) == 0xBB && static_cast<unsigned char>(out[2]) == 0xBF) {
        out.erase(0, 3);
    }
    if (out.empty()) {
        error = "文件为空: " + path;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
//  zip 解包：解出 level.adofai / 音频 / 封面
// ---------------------------------------------------------------------------
struct ZipPayload {
    std::string                levelName;
    std::string                levelText;
    std::string                audioName;
    std::vector<unsigned char> audioBytes;
    std::string                coverName;
    std::vector<unsigned char> coverBytes;
};

inline bool readZipPayload(const std::string& zipPath, ZipPayload& out, std::string& error) {
    out = ZipPayload();
    error.clear();

    std::FILE* fp = fopenUtf8(zipPath, L"rb");
    if (fp == nullptr) {
        error = "无法打开 zip 文件: " + zipPath;
        return false;
    }
    std::vector<unsigned char> archive;
    unsigned char              buf[64 * 1024];
    for (;;) {
        const std::size_t n = std::fread(buf, 1, sizeof(buf), fp);
        if (n > 0) {
            archive.insert(archive.end(), buf, buf + n);
        }
        if (n < sizeof(buf)) {
            break;
        }
    }
    std::fclose(fp);
    if (archive.empty()) {
        error = "zip 文件为空: " + zipPath;
        return false;
    }

    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_mem(&zip, archive.data(), archive.size(), 0)) {
        error = "zip 解析失败（不是合法 zip）: " + zipPath;
        return false;
    }

    const mz_uint count      = mz_zip_reader_get_num_files(&zip);
    int           levelIndex = -1;
    int           audioIndex = -1;
    int           coverIndex = -1;
    std::string   levelName;
    std::string   audioName;
    std::string   coverName;

    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st)) {
            continue;
        }
        if (st.m_is_directory || st.m_filename == nullptr) {
            continue;
        }
        const std::string name  = st.m_filename;
        const std::string lower = toLowerCopy(name);
        if (name.empty()) {
            continue;
        }
        if (isAdofaiPath(lower)) {
            // 优先 level.adofai，其余 .adofai 作为后备
            const bool preferred =
                (lower == "level.adofai") || endsWithNoCase(lower, "/level.adofai");
            if (levelIndex < 0 || preferred) {
                levelIndex = static_cast<int>(i);
                levelName  = name;
                if (preferred) {
                    continue;
                }
            }
        } else if (isAudioName(lower)) {
            if (audioIndex < 0) {
                audioIndex = static_cast<int>(i);
                audioName  = name;
            }
        } else if (endsWithNoCase(lower, ".png")) {
            if (coverIndex < 0) {
                coverIndex = static_cast<int>(i);
                coverName  = name;
            }
        }
    }

    if (levelIndex < 0) {
        mz_zip_reader_end(&zip);
        error = "zip 内没有找到 .adofai 谱面文件: " + zipPath;
        return false;
    }

    auto extract = [&zip](int index, std::vector<unsigned char>& bytes) -> bool {
        if (index < 0) {
            return true;
        }
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, static_cast<mz_uint>(index), &st)) {
            return false;
        }
        bytes.assign(static_cast<std::size_t>(st.m_uncomp_size), 0);
        if (bytes.empty()) {
            return true;
        }
        const mz_bool ok = mz_zip_reader_extract_to_mem(&zip, static_cast<mz_uint>(index),
                                                       bytes.data(), bytes.size(), 0);
        return ok != MZ_FALSE;
    };

    std::vector<unsigned char> levelBytes;
    const bool okLevel = extract(levelIndex, levelBytes);
    const bool okAudio = extract(audioIndex, out.audioBytes);
    const bool okCover = extract(coverIndex, out.coverBytes);
    mz_zip_reader_end(&zip);

    if (!okLevel || levelBytes.empty()) {
        error = "zip 内 level.adofai 解出失败: " + zipPath;
        return false;
    }
    if (!okAudio) {
        error = "zip 内音频解出失败: " + zipPath;
        return false;
    }
    if (!okCover) {
        out.coverBytes.clear();
        coverName.clear();
    }
    out.levelName = levelName;
    out.levelText.assign(levelBytes.begin(), levelBytes.end());
    out.audioName = audioName;
    out.coverName = coverName;
    return true;
}

// ---------------------------------------------------------------------------
//  解析 eventType -> ChartEvent::type（只做识别，未识别的一律保留原类型名）
// ---------------------------------------------------------------------------
inline double readNumber(const ojson& obj, const char* key, double fallback, bool* found) {
    const bool has = obj.contains(key) && obj[key].is_number();
    if (found != nullptr) {
        *found = has;
    }
    return has ? obj[key].get<double>() : fallback;
}

// ---------------------------------------------------------------------------
//  level.adofai 文本 -> (SourceInfo, ChartPath)
// ---------------------------------------------------------------------------
inline bool parseLevelText(const std::string& text, SourceInfo& src, ChartPath& chart,
                           std::string& error) {
    error.clear();
    ojson level = ojson::parse(text, nullptr, false);
    if (level.is_discarded() || !level.is_object()) {
        error = "level.adofai 不是合法 JSON 对象";
        return false;
    }
    if (!level.contains("angleData") || !level["angleData"].is_array()) {
        error = "level.adofai 缺少 angleData 数组";
        return false;
    }

    // ---- settings：只读关键字段用于时间轴换算，整份原样留在 rawLevel 里 ----
    double bpm      = 0.0;
    double offsetMs = 0.0;
    if (level.contains("settings") && level["settings"].is_object()) {
        const ojson& st = level["settings"];
        bpm             = readNumber(st, "bpm", 0.0, nullptr);
        offsetMs        = readNumber(st, "offset", 0.0, nullptr);
    }
    if (!(bpm > 0.0)) {
        error = "level.adofai 的 settings.bpm 无效（必须 > 0）";
        return false;
    }

    const double periodSec = 60.0 / bpm;
    const double offsetSec = offsetMs / 1000.0;

    const ojson&            angleData = level["angleData"];
    std::vector<Step>       steps;
    std::vector<double>     rawAngles;
    std::vector<double>     times;
    std::vector<Point>      points;
    steps.reserve(angleData.size());
    rawAngles.reserve(angleData.size());
    times.reserve(angleData.size());
    points.reserve(angleData.size());

    int    heading  = 0;     // 绝对朝向 0/90/180/270
    double accBeats = 0.0;   // 累计拍数
    double cx       = 0.0;
    double cy       = 0.0;

    for (std::size_t i = 0; i < angleData.size(); ++i) {
        const ojson& v = angleData[i];
        if (!v.is_number()) {
            error = format("angleData[%llu] 不是数字", static_cast<unsigned long long>(i));
            return false;
        }
        const double raw = v.get<double>();
        rawAngles.push_back(raw);

        Step s;
        s.index = static_cast<int>(i);

        double turn  = 0.0;
        int    twirl = 0;
        bool   mid   = false;

        if (std::fabs(raw - 999.0) < 1.0e-9) {
            mid = true;  // 中旋
        } else {
            turn = raw;
            if (turn >= 360.0 || turn < 0.0) {
                // 转子：拆成 turn + 360 * twirl（负角同样适用，例如 -90 -> 270 + 360*(-1)）
                const double circles = std::floor(turn / 360.0);
                twirl                = static_cast<int>(circles);
                turn -= 360.0 * circles;
            }
        }

        s.midSpin = mid;
        s.twirl   = twirl;
        // 工程既有约定：angle 已含整圈（真实转角 = angle - 360 * twirl）
        s.angle = mid ? 0.0 : (turn + 360.0 * static_cast<double>(twirl));
        s.speed = 1.0;
        s.holdBeats = 0.0;

        if (!mid) {
            heading = norm360(static_cast<long long>(heading) +
                              static_cast<long long>(std::llround(turn)));
        }
        s.absAngle = heading;

        // 拍长 = |真实转角| / 180（中旋等于 0° 直行，0 拍）
        if (!mid) {
            accBeats += std::fabs(turn) / 180.0;
        }
        s.time      = offsetSec + accBeats * periodSec;
        s.onsetTime = s.time;
        s.deviationMs = 0.0;

        s.pos = Point{cx * kCellSize, cy * kCellSize};
        points.push_back(s.pos);
        times.push_back(s.time);
        steps.push_back(s);

        double dx = 0.0;
        double dy = 0.0;
        angleVector(heading, dx, dy);
        cx += dx;
        cy += dy;
    }

    // ---- actions -> ChartEvent（按 floor 挂回对应砖，顺序不重排）----
    std::vector<ChartEvent> events;
    ojson                   rawActions = ojson::array();
    if (level.contains("actions") && level["actions"].is_array()) {
        rawActions                 = level["actions"];
        const int  lastFloor       = steps.empty() ? 0 : static_cast<int>(steps.size()) - 1;
        for (std::size_t i = 0; i < rawActions.size(); ++i) {
            const ojson& a = rawActions[i];
            if (!a.is_object()) {
                continue;
            }
            ChartEvent e;
            int        fl = 0;
            if (a.contains("floor") && a["floor"].is_number()) {
                fl = static_cast<int>(std::llround(a["floor"].get<double>()));
            }
            if (fl < 0) {
                fl = 0;
            }
            if (fl > lastFloor) {
                fl = lastFloor;
            }
            e.floor = fl;
            if (a.contains("eventType") && a["eventType"].is_string()) {
                e.type = a["eventType"].get<std::string>();
            } else {
                e.type = "Unknown";
            }
            e.timeSec = steps.empty() ? offsetSec : steps[static_cast<std::size_t>(fl)].time;
            e.seq     = static_cast<int>(i);

            // 数值字段：SetSpeed 用 bpmMultiplier，Hold 用 duration，其余看 angleOffset/rotation
            bool hasValue = false;
            double value  = 0.0;
            if (e.type == "SetSpeed") {
                bool found = false;
                value     = readNumber(a, "bpmMultiplier", 1.0, &found);
                hasValue  = found;
            } else if (e.type == "Hold") {
                bool found = false;
                value     = readNumber(a, "duration", 1.0, &found);
                hasValue  = found;
            } else if (a.contains("angleOffset") && a["angleOffset"].is_number()) {
                value    = a["angleOffset"].get<double>();
                hasValue = true;
            } else if (a.contains("rotation") && a["rotation"].is_number()) {
                value    = a["rotation"].get<double>();
                hasValue = true;
            }
            e.hasValue = hasValue;
            e.value    = value;
            events.push_back(e);
        }
    }

    // ---- 统计（导入谱面按真实数据如实回填，不做任何推算假设）----
    ChartPathStats st;
    st.tileCount  = static_cast<int>(steps.size());
    st.totalMoves = steps.empty() ? 0 : steps.size() - 1;
    st.offsetSec  = offsetSec;
    double totalRot = 0.0;
    for (const Step& s : steps) {
        if (s.midSpin) {
            ++st.midSpinCount;
        } else {
            totalRot += std::fabs(s.angle - 360.0 * static_cast<double>(s.twirl));
        }
        const int a = norm360(static_cast<long long>(s.absAngle));
        if (a == 0) {
            ++st.angle0Count;
        } else if (a == 90) {
            ++st.angle90Count;
        } else if (a == 180) {
            ++st.angle180Count;
        } else {
            ++st.angle270Count;
        }
        if (s.twirl != 0) {
            ++st.twirlCount;
        }
        if (s.holdBeats > 0.0) {
            ++st.holdCount;
        }
    }
    st.totalRotationDeg = totalRot;
    st.endTimeSec       = steps.empty() ? offsetSec : steps.back().time;
    st.maxDeviationMs   = 0.0;
    st.worstDevTile     = 0;

    chart.steps       = std::move(steps);
    chart.points      = std::move(points);
    chart.times       = std::move(times);
    chart.decorations.clear();
    chart.events = std::move(events);
    chart.stats  = st;

    src.valid        = true;
    src.rawText      = text;
    src.rawLevel     = level;
    src.rawActions   = rawActions;
    src.rawAngles    = rawAngles;
    src.bpm          = bpm;
    src.offsetMs     = offsetMs;
    src.angleCount   = rawAngles.size();
    src.importedEventCount = static_cast<int>(chart.events.size());
    return true;
}

// ---------------------------------------------------------------------------
//  音频解析：zip 内音频落盘 / .adofai 同目录找同名音频
// ---------------------------------------------------------------------------
inline std::string findSiblingAudio(const std::string& adofaiPath, const ojson& level) {
    std::string songName;
    if (level.contains("settings") && level["settings"].is_object()) {
        const ojson& st = level["settings"];
        if (st.contains("song") && st["song"].is_string()) {
            songName = st["song"].get<std::string>();
        }
        if (songName.empty() && st.contains("songFilename") && st["songFilename"].is_string()) {
            songName = st["songFilename"].get<std::string>();
        }
    }
    const std::string dir = dirName(adofaiPath);
    if (!songName.empty()) {
        for (char& c : songName) {
            if (c == '/') {
                c = '\\';
            }
        }
        const std::string direct = isAbsolutePath(songName) ? songName : joinPath(dir, songName);
        if (fileExists(direct)) {
            return direct;
        }
        const std::string onlyName = fileName(songName);
        const std::string sameDir  = joinPath(dir, onlyName);
        if (fileExists(sameDir)) {
            return sameDir;
        }
    }
    // 兜底：同目录下第一个音频文件
    const std::vector<std::string> exts = {".mp3", ".wav", ".ogg", ".flac"};
    for (const std::string& ext : exts) {
        std::string guess = joinPath(dir, "audio" + ext);
        if (fileExists(guess)) {
            return guess;
        }
    }
    return std::string();
}

// ---------------------------------------------------------------------------
//  统一入口：读取 .adofai 或 zip
//  extractDir：zip 内音频 / 封面的落盘目录（需已存在或可创建）
// ---------------------------------------------------------------------------
inline bool loadChart(const std::string& path, const std::string& extractDir, SourceInfo& src,
                      ChartPath& chart, std::string& error) {
    src = SourceInfo();
    chart = ChartPath();
    error.clear();

    if (!fileExists(path)) {
        error = "文件不存在: " + path;
        return false;
    }
    if (!isZipPath(path) && !isAdofaiPath(path)) {
        error = "只支持 .adofai 或 .zip 谱面文件，收到: " + path;
        return false;
    }

    std::string text;
    if (isZipPath(path)) {
        ZipPayload payload;
        if (!readZipPayload(path, payload, error)) {
            return false;
        }
        text = payload.levelText;

        if (!ensureDirectory(extractDir)) {
            error = "无法创建导入临时目录: " + extractDir;
            return false;
        }
        if (!payload.audioBytes.empty() && !payload.audioName.empty()) {
            const std::string audioOut = joinPath(extractDir, fileName(payload.audioName));
            std::string       werr;
            if (!imgio::saveBinary(audioOut, payload.audioBytes, werr)) {
                error = "音频落盘失败: " + werr;
                return false;
            }
            src.audioPath = audioOut;
            src.audioName = fileName(payload.audioName);
        }
        if (!payload.coverBytes.empty() && !payload.coverName.empty()) {
            const std::string coverOut = joinPath(extractDir, fileName(payload.coverName));
            std::string       werr;
            if (imgio::saveBinary(coverOut, payload.coverBytes, werr)) {
                src.coverPath = coverOut;
                src.coverName = fileName(payload.coverName);
            }
        }
    } else {
        if (!readTextFile(path, text, error)) {
            return false;
        }
    }

    if (!parseLevelText(text, src, chart, error)) {
        return false;
    }
    src.sourcePath = path;
    src.fromZip    = isZipPath(path);

    if (src.audioPath.empty()) {
        const std::string sibling = findSiblingAudio(isZipPath(path) ? path : path, src.rawLevel);
        if (!sibling.empty()) {
            src.audioPath = sibling;
            src.audioName = fileName(sibling);
        }
    }

    // settings.song / songFilename 用于导出时保留原名
    if (src.audioName.empty() && src.rawLevel.contains("settings") &&
        src.rawLevel["settings"].is_object()) {
        const ojson& st = src.rawLevel["settings"];
        if (st.contains("song") && st["song"].is_string()) {
            src.audioName = fileName(st["song"].get<std::string>());
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
//  导出：以原始 level.adofai 为模板回写
//    - settings 与所有未知字段逐字段原样保留；
//    - angleData 由当前 Step 序列重新生成（中旋 999，其余 angle 已含整圈，原值回写）；
//    - actions 保留原始条目，再追加导入之后通过 effect 新增的事件；
//    - 若谱面自导入后未被改动，直接回写原始文本（逐字节一致）。
// ---------------------------------------------------------------------------
inline ojson eventToAction(const ChartEvent& e, int lastFloor, double bpm) {
    ojson ev = ojson::object();
    int   fl = e.floor;
    if (fl < 0) {
        fl = 0;
    }
    if (fl > lastFloor) {
        fl = lastFloor;
    }
    ev["floor"] = fl;
    if (e.type == "speed") {
        const double mult = e.hasValue ? e.value : 1.0;
        ev["eventType"]      = "SetSpeed";
        ev["speedType"]      = "Bpm";
        ev["beatsPerMinute"] = static_cast<int>(std::lround(bpm * mult));
        ev["bpmMultiplier"]  = static_cast<double>(std::lround(mult * 100.0)) / 100.0;
        ev["angleOffset"]    = 0;
    } else if (e.type == "rotate") {
        ev["eventType"]  = "RotateCamera";
        ev["duration"]   = 0;
        ev["relativeTo"] = "Player";
        ev["ease"]       = "Linear";
        ev["rotation"]   = e.hasValue ? e.value : 0.0;
    } else if (e.type == "twirl") {
        ev["eventType"] = "Twirl";
    } else if (e.type == "checkpoint") {
        ev["eventType"] = "Checkpoint";
    } else if (e.type == "hold") {
        ev["eventType"]          = "Hold";
        ev["duration"]           = e.hasValue ? e.value : 1.0;
        ev["distanceMultiplier"] = 100;
        ev["landingAnimation"]   = false;
    } else if (e.type == "movecamera") {
        ev["eventType"]  = "MoveCamera";
        ev["duration"]   = 0;
        ev["relativeTo"] = "Player";
        ev["ease"]       = "Linear";
        if (e.hasValue) {
            ev["position"] = ojson::array({e.value, 0.0});
        }
    } else if (e.type == "flash") {
        ev["eventType"]    = "Flash";
        ev["duration"]     = 0;
        ev["plane"]        = "Foreground";
        ev["startColor"]   = "ffffff";
        ev["startOpacity"] = 100;
        ev["endOpacity"]   = 0;
    } else {
        ev["eventType"] = e.type;
        if (e.hasValue) {
            ev["value"] = e.value;
        }
    }
    return ev;
}

inline std::string buildExportJson(const SourceInfo& src, const ChartPath& chart,
                                   double bpm, int* tileCountOut, int* eventCountOut,
                                   int* midSpinOut) {
    if (!src.valid) {
        return std::string();
    }
    if (tileCountOut != nullptr) {
        *tileCountOut = static_cast<int>(chart.steps.size());
    }
    if (midSpinOut != nullptr) {
        *midSpinOut = 0;
    }

    // 原值用 vector<double> 直接引用：走 json 中转会把 180.5 这类小数比出误差
    const std::vector<double>& anglesIn = src.rawAngles;

    ojson       angleData = ojson::array();
    bool        sameAngles = (anglesIn.size() == chart.steps.size());
    int         midCount   = 0;
    int         lastFloor  = chart.steps.empty() ? 0 : static_cast<int>(chart.steps.size()) - 1;

    for (std::size_t i = 0; i < chart.steps.size(); ++i) {
        const Step& s = chart.steps[i];
        if (s.midSpin) {
            angleData.push_back(999);
            ++midCount;
            if (sameAngles && std::fabs(anglesIn[i] - 999.0) > 1.0e-9) {
                sameAngles = false;
            }
            continue;
        }
        // angle 已含整圈，这里按原值回写（-90 就写 -90，450 就写 450）
        // 原谱面允许小数角度（如 180.5 / 45.25），整数才写整数，小数按 double 原样保留，
        // 否则 roundtrip 会把 180.5 压成 181
        const double v  = s.angle;
        const double rv = std::round(v);
        if (sameAngles && std::fabs(anglesIn[i] - v) > 1.0e-9) {
            sameAngles = false;
        }
        if (std::fabs(v - rv) < 1.0e-9) {
            angleData.push_back(static_cast<long long>(rv));
        } else {
            angleData.push_back(v);
        }
    }
    if (midSpinOut != nullptr) {
        *midSpinOut = midCount;
    }

    // 新增事件（导入之后通过 effect 追加的）
    const std::size_t base = static_cast<std::size_t>(
        std::max(0, std::min(src.importedEventCount, static_cast<int>(chart.events.size()))));
    const std::size_t newEventCount = chart.events.size() - base;
    if (eventCountOut != nullptr) {
        *eventCountOut = static_cast<int>(src.rawActions.size() + newEventCount);
    }

    // 未改动过 -> 逐字节回写原文
    if (sameAngles && newEventCount == 0) {
        return src.rawText;
    }

    ojson level = src.rawLevel;  // 深拷贝：settings 与未知字段全部保留
    level["angleData"] = angleData;

    ojson actions = src.rawActions.is_array() ? src.rawActions : ojson::array();
    for (std::size_t i = base; i < chart.events.size(); ++i) {
        actions.push_back(eventToAction(chart.events[i], lastFloor, bpm > 0.0 ? bpm : src.bpm));
    }
    if (!actions.empty()) {
        level["actions"] = actions;
    } else if (src.rawLevel.contains("actions")) {
        level["actions"] = actions;
    }
    return level.dump(2);
}

// ---------------------------------------------------------------------------
//  roundtrip 对比：导出结果 vs 原始数据
// ---------------------------------------------------------------------------
struct RoundtripReport {
    bool        ok = false;
    std::size_t angleCountOrig = 0;
    std::size_t angleCountNew  = 0;
    int         angleMismatch  = 0;
    int         actionCountOrig = 0;
    int         actionCountNew  = 0;
    bool        bpmSame   = true;
    bool        offsetSame = true;
    double      bpmOrig = 0.0;
    double      bpmNew  = 0.0;
    double      offsetOrig = 0.0;
    double      offsetNew  = 0.0;
    std::vector<std::string> details;  // 逐项差异（最多 20 条）
};

inline RoundtripReport compareRoundtrip(const SourceInfo& orig, const SourceInfo& exported) {
    RoundtripReport r;
    r.angleCountOrig  = orig.rawAngles.size();
    r.angleCountNew   = exported.rawAngles.size();
    r.actionCountOrig = static_cast<int>(orig.rawActions.size());
    r.actionCountNew  = static_cast<int>(exported.rawActions.size());
    r.bpmOrig         = orig.bpm;
    r.bpmNew          = exported.bpm;
    r.offsetOrig      = orig.offsetMs;
    r.offsetNew       = exported.offsetMs;
    r.bpmSame         = std::fabs(orig.bpm - exported.bpm) <= 1.0e-9;
    r.offsetSame      = std::fabs(orig.offsetMs - exported.offsetMs) <= 1.0e-9;

    const std::size_t common = std::min(orig.rawAngles.size(), exported.rawAngles.size());
    for (std::size_t i = 0; i < common; ++i) {
        if (std::fabs(orig.rawAngles[i] - exported.rawAngles[i]) > 1.0e-9) {
            ++r.angleMismatch;
            if (r.details.size() < 20) {
                r.details.push_back(format("angleData[%llu] 原始 %s / 导出 %s",
                                           static_cast<unsigned long long>(i),
                                           format("%.0f", orig.rawAngles[i]).c_str(),
                                           format("%.0f", exported.rawAngles[i]).c_str()));
            }
        }
    }
    if (r.angleCountOrig != r.angleCountNew && r.details.size() < 20) {
        r.details.push_back(format("angleData 长度不一致：原始 %llu / 导出 %llu",
                                   static_cast<unsigned long long>(r.angleCountOrig),
                                   static_cast<unsigned long long>(r.angleCountNew)));
    }
    if (r.actionCountOrig != r.actionCountNew && r.details.size() < 20) {
        r.details.push_back(format("actions 条数不一致：原始 %d / 导出 %d", r.actionCountOrig,
                                   r.actionCountNew));
    }
    if (!r.bpmSame && r.details.size() < 20) {
        r.details.push_back(format("settings.bpm 不一致：原始 %.6f / 导出 %.6f", r.bpmOrig, r.bpmNew));
    }
    if (!r.offsetSame && r.details.size() < 20) {
        r.details.push_back(format("settings.offset 不一致：原始 %.3f / 导出 %.3f", r.offsetOrig,
                                   r.offsetNew));
    }
    r.ok = (r.angleCountOrig == r.angleCountNew) && (r.angleMismatch == 0) &&
           (r.actionCountOrig == r.actionCountNew) && r.bpmSame && r.offsetSame;
    return r;
}

}  // namespace adofai
}  // namespace bw
