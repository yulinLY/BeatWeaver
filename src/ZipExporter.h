// ============================================================================
//  ZipExporter.h  -  谱面导出与打包（阶段三）
//  ---------------------------------------------------------------------------
//  职责：
//    1) 把阶段二的步进序列转换为 .adofai 的 angleData（中旋写 999）；
//    2) 用 nlohmann/json 生成 level.adofai（settings + angleData + actions）；
//    3) 用 miniz 手写一张 1920x1080 渐变 + 节拍竖条壁纸 PNG（tdefl + mz_crc32，
//       不引入任何新依赖）；
//    4) 用 miniz 打包 output.zip，内含 level.adofai / 音频 / cover.png。
//
//  字段来源（严禁臆造）：
//    所有 JSON 字段名均对照真实社区 .adofai 关卡文件确认，对照样本：
//      - Yangsy56302/ADOFAI-level-compressor :: default.adofai      (version 18)
//      - Harrot114514/ADOFAI-MobileLevelLoder :: levelexample/lightItUp.adofai (version 8)
//    未在样本中出现过的字段一律不写入。
//
//  依赖：third_party/miniz.c(.h) 官方 3.1.2 合并版（zip writer + tdefl + crc32）
//        third_party/json.hpp    nlohmann/json 3.12.0
// ============================================================================
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "ChartBuilder.h"
#include "json.hpp"

// miniz 合并版：关闭 zlib 兼容层，避免未使用参数告警（本项目不使用 zlib 同名 API）
#ifndef MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#endif
#include "miniz.c"

// UTF-8 路径 <-> 宽字符文件 API（放在 miniz.c 之后包含，避免 windows.h 宏影响 miniz）
#include "Utf8Path.h"

namespace bw {

// ===========================================================================
//  手写 PNG（RGB8，非隔行）
// ===========================================================================
namespace imgio {

inline void putU32(std::vector<unsigned char>& out, std::uint32_t v) {
    out.push_back(static_cast<unsigned char>((v >> 24) & 0xFFu));
    out.push_back(static_cast<unsigned char>((v >> 16) & 0xFFu));
    out.push_back(static_cast<unsigned char>((v >> 8) & 0xFFu));
    out.push_back(static_cast<unsigned char>(v & 0xFFu));
}

inline void pushChunk(std::vector<unsigned char>& out, const char* type,
                      const std::vector<unsigned char>& data) {
    putU32(out, static_cast<std::uint32_t>(data.size()));
    const std::size_t crcStart = out.size();
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<unsigned char>(type[i]));
    }
    out.insert(out.end(), data.begin(), data.end());
    const std::uint32_t crc = static_cast<std::uint32_t>(
        mz_crc32(0, out.data() + crcStart, out.size() - crcStart));
    putU32(out, crc);
}

inline bool encodeRgbPng(int width, int height, const std::vector<unsigned char>& rgb,
                         std::vector<unsigned char>& png, std::string& error) {
    if (width <= 0 || height <= 0) {
        error = "PNG 尺寸非法";
        return false;
    }
    const std::size_t stride = static_cast<std::size_t>(width) * 3u;
    if (rgb.size() < stride * static_cast<std::size_t>(height)) {
        error = "PNG 像素数据不足";
        return false;
    }

    // 逐行加滤波字节 0（None）
    std::vector<unsigned char> raw;
    raw.reserve((stride + 1u) * static_cast<std::size_t>(height));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);
        const std::size_t off = static_cast<std::size_t>(y) * stride;
        raw.insert(raw.end(), rgb.begin() + static_cast<std::ptrdiff_t>(off),
                   rgb.begin() + static_cast<std::ptrdiff_t>(off + stride));
    }

    std::size_t zlen = 0;
    void*       z    = tdefl_compress_mem_to_heap(raw.data(), raw.size(), &zlen,
                                                  TDEFL_WRITE_ZLIB_HEADER | 9);
    if (z == nullptr || zlen == 0) {
        error = "tdefl 压缩失败";
        return false;
    }

    png.clear();
    static const unsigned char kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    png.insert(png.end(), kSig, kSig + 8);

    std::vector<unsigned char> ihdr;
    putU32(ihdr, static_cast<std::uint32_t>(width));
    putU32(ihdr, static_cast<std::uint32_t>(height));
    ihdr.push_back(8);  // 位深
    ihdr.push_back(2);  // 颜色类型：真彩色 RGB
    ihdr.push_back(0);  // 压缩方法
    ihdr.push_back(0);  // 滤波方法
    ihdr.push_back(0);  // 非隔行
    pushChunk(png, "IHDR", ihdr);

    std::vector<unsigned char> idat(static_cast<const unsigned char*>(z),
                                    static_cast<const unsigned char*>(z) + zlen);
    mz_free(z);
    pushChunk(png, "IDAT", idat);
    pushChunk(png, "IEND", std::vector<unsigned char>());
    return true;
}

inline bool saveBinary(const std::string& path, const std::vector<unsigned char>& data,
                       std::string& error) {
    std::FILE* fp = fopenUtf8(path, L"wb");
    if (fp == nullptr) {
        error = "无法写入文件: " + path;
        return false;
    }
    const std::size_t written = data.empty() ? 0 : std::fwrite(data.data(), 1, data.size(), fp);
    std::fclose(fp);
    if (written != data.size()) {
        error = "写入不完整: " + path;
        return false;
    }
    return true;
}

// 生成封面：竖向渐变 + 对角暖光 + 节拍竖条 + 暗角
inline void paintCover(int width, int height, const std::vector<double>& beats,
                       double durationSec, std::vector<unsigned char>& rgb) {
    const std::size_t px = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    rgb.assign(px * 3u, 0);

    const double cxGlow = 0.32;
    const double cyGlow = 0.34;

    for (int y = 0; y < height; ++y) {
        const double tv = static_cast<double>(y) / static_cast<double>(height - 1);
        const double g  = std::pow(tv, 1.25);
        const double baseR = 14.0 + 112.0 * g;
        const double baseG = 18.0 + 12.0 * g;
        const double baseB = 52.0 + 32.0 * g;

        for (int x = 0; x < width; ++x) {
            const double tx = static_cast<double>(x) / static_cast<double>(width - 1);
            const double dx = tx - cxGlow;
            const double dy = tv - cyGlow;
            const double dist = std::sqrt(dx * dx + dy * dy);
            const double glow = std::max(0.0, 1.0 - dist * 1.9);

            double r = baseR + 78.0 * glow * glow;
            double gg = baseG + 46.0 * glow * glow;
            double b = baseB + 18.0 * glow * glow;

            // 暗角
            const double vx = (tx - 0.5) * 1.8;
            const double vy = (tv - 0.5) * 1.8;
            const double vig = 1.0 - 0.42 * std::min(1.0, std::sqrt(vx * vx + vy * vy));
            r *= vig;
            gg *= vig;
            b *= vig;

            const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                     static_cast<std::size_t>(x)) * 3u;
            rgb[idx + 0] = static_cast<unsigned char>(std::min(255.0, std::max(0.0, r)));
            rgb[idx + 1] = static_cast<unsigned char>(std::min(255.0, std::max(0.0, gg)));
            rgb[idx + 2] = static_cast<unsigned char>(std::min(255.0, std::max(0.0, b)));
        }
    }

    if (beats.empty() || durationSec <= 0.0) {
        return;
    }

    const int barTop    = height / 5;
    const int barBottom = height - height / 10;

    for (std::size_t k = 0; k < beats.size(); ++k) {
        const double ratio = beats[k] / durationSec;
        if (ratio < 0.0 || ratio > 1.0) {
            continue;
        }
        const int x0 = static_cast<int>(ratio * static_cast<double>(width - 1));
        const bool strong = ((k % 4u) == 0u);
        const int  halfW  = strong ? 4 : 2;
        const int  top    = strong ? barTop : barTop + height / 18;
        const double amp  = strong ? 1.0 : 0.55;

        for (int x = x0 - halfW; x <= x0 + halfW; ++x) {
            if (x < 0 || x >= width) {
                continue;
            }
            const double edge = 1.0 - (std::abs(x - x0) / static_cast<double>(halfW + 1));
            for (int y = top; y < barBottom; ++y) {
                const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                         static_cast<std::size_t>(x)) * 3u;
                const double a = 0.55 * amp * edge;
                const double r = static_cast<double>(rgb[idx + 0]) * (1.0 - a) + 255.0 * a;
                const double g = static_cast<double>(rgb[idx + 1]) * (1.0 - a) + 208.0 * a;
                const double b = static_cast<double>(rgb[idx + 2]) * (1.0 - a) + 122.0 * a;
                rgb[idx + 0] = static_cast<unsigned char>(std::min(255.0, r));
                rgb[idx + 1] = static_cast<unsigned char>(std::min(255.0, g));
                rgb[idx + 2] = static_cast<unsigned char>(std::min(255.0, b));
            }
        }
    }
}

}  // namespace imgio

// ===========================================================================
//  导出选项 / 结果
// ===========================================================================
struct ChartExportOptions {
    std::string zipPath       = "output.zip";     // 输出 zip 路径
    std::string audioPath     = "input.mp3";      // 待打包音频路径
    std::string songInLevel   = "input.mp3";      // settings.song（须与实际文件名一致）
    std::string songFilename  = "input.mp3";      // settings.songFilename
    std::string coverSource;                      // 用户指定封面（空则自动生成）
    std::string coverName     = "cover.png";      // zip 内封面文件名
    std::string artist        = "BeatWeaver";
    std::string author        = "BeatWeaver";
    std::string workDir       = ".";              // 中间产物目录（level.adofai / cover.png）
    std::string levelName     = "BeatWeaver auto chart";
    double      bpm           = 0.0;
    double      offsetMs      = 0.0;
    int         volume        = 100;
    int         pitch         = 100;
    int         coverWidth    = 1920;
    int         coverHeight   = 1080;
    double      durationSec   = 0.0;
    bool        enableEffects = false;  // 默认关闭：未显式 /effects:on 时零事件

    // 外部注入的事件（AI 生成）。每项是一条 ADOFAI 事件的 JSON 文本，
    // 由界面侧把 AI 指令翻译成原生事件对象后传进来。
    std::vector<std::string> extraEvents;
};

struct ChartExportResult {
    int injectedEvents = 0;   // 成功注入的外部事件数（AI 特效）
    int droppedEvents  = 0;   // 因越界/非法被丢弃的外部事件数

    bool        ok        = false;
    std::string error;
    std::string levelPath;     // 落盘的 level.adofai（供校验 / 排查）
    std::string coverPath;     // 实际使用的封面文件
    bool        coverGenerated = false;
    std::size_t jsonBytes  = 0;
    std::size_t coverBytes = 0;
    std::size_t zipBytes   = 0;
    int         tileCount  = 0;
    int         eventTotal = 0;
    std::vector<std::pair<std::string, int>> eventCounts;
    std::string anglePreview;  // 前 20 个角度值原文
    int         midSpinInAngles = 0;
};

// ===========================================================================
//  打包字节进度（阶段五）
//  miniz 的 mz_zip_writer_add_file 内部等价于 add_read_buf_callback + stdio 读取，
//  这里用同样的读取回调包一层，按"已读取/已写入字节"上报真实打包进度。
//  条目名、压缩级别、DOS 修改时间（取自 stat 的 st_mtime）全部与原路径保持一致。
// ===========================================================================
namespace packio {

struct PackReader {
    std::FILE*   fp     = nullptr;
    std::size_t  consumed = 0;  // 本条目的已读取字节
    std::size_t  base     = 0;  // 之前条目累计字节
    std::size_t  total    = 0;  // 全部条目原始字节总量（估算上限）
    const std::function<void(std::size_t, std::size_t)>* cb = nullptr;
};

inline std::size_t packReadCallback(void* opaque, mz_uint64 fileOfs, void* pBuf, std::size_t n) {
    PackReader* r = static_cast<PackReader*>(opaque);
    if (r == nullptr || r->fp == nullptr || n == 0) {
        return 0;
    }
    if (std::fseek(r->fp, static_cast<long>(fileOfs), SEEK_SET) != 0) {
        return 0;
    }
    const std::size_t got = std::fread(pBuf, 1, n, r->fp);
    r->consumed += got;
    if (r->cb != nullptr && *r->cb) {
        std::size_t done = r->base + r->consumed;
        if (r->total != 0 && done > r->total) {
            done = r->total;
        }
        (*r->cb)(done, r->total);
    }
    return got;
}

// 文件体积（失败返回 0）
inline std::size_t fileSizeOf(const std::string& path) {
    std::FILE* fp = fopenUtf8(path, L"rb");
    if (fp == nullptr) {
        return 0;
    }
    std::fseek(fp, 0, SEEK_END);
    const long sz = std::ftell(fp);
    std::fclose(fp);
    return (sz > 0) ? static_cast<std::size_t>(sz) : 0;
}

// 文件修改时间（失败返回 false，此时按"无时间戳"写入）
inline bool fileModifiedTime(const std::string& path, MZ_TIME_T& out) {
#if !defined(MINIZ_NO_TIME)
    // 宽字符 stat：UTF-8 中文路径在窄字符 stat 下会被当成 ANSI 字节而失败
    long long seconds = 0;
    if (!fileTimeUtf8(path, seconds)) {
        return false;
    }
    out = static_cast<MZ_TIME_T>(seconds);
    return true;
#else
    (void)path;
    (void)out;
    return false;
#endif
}

}  // namespace packio

// ===========================================================================
//  导出器
// ===========================================================================
class ZipExporter {
public:
    explicit ZipExporter(std::string outputPath) : outputPath_(std::move(outputPath)) {}
    ~ZipExporter() = default;

    const std::string& outputPath() const { return outputPath_; }
    void setOutputPath(const std::string& p) { outputPath_ = p; }

    // 生成 level.adofai + 封面 + zip；progress 用于终端阶段提示（json / pack / done）
    // byteProgress（阶段五）：(已写入字节, 总字节)，按真实打包写入量上报
    ChartExportResult exportChart(
        const ChartPath& chart, const ChartExportOptions& options,
        const std::function<void(const char*)>& progress = nullptr,
        const std::function<void(std::size_t, std::size_t)>& byteProgress = nullptr);

    // 仅生成 level.adofai 文本（便于单测）
    std::string buildLevelJson(const ChartPath& chart, const ChartExportOptions& options,
                               ChartExportResult& result) const;

    // 导入谱面（v0.7.0 第 1 步）：用原始 level.adofai 作为模板，导出时原样回写
    // settings 与未知字段全部保留，只替换 angleData / actions
    void setLevelJsonOverride(std::string json, int tileCount, int eventTotal,
                              int midSpinInAngles) {
        levelJsonOverride_     = std::move(json);
        overrideTileCount_     = tileCount;
        overrideEventTotal_    = eventTotal;
        overrideMidSpinCount_  = midSpinInAngles;
    }

    bool hasLevelJsonOverride() const { return !levelJsonOverride_.empty(); }

private:
    std::string outputPath_;
    std::string levelJsonOverride_;
    int         overrideTileCount_    = 0;
    int         overrideEventTotal_   = 0;
    int         overrideMidSpinCount_ = 0;
};

// ---------------------------------------------------------------------------
//  实现：level.adofai JSON
// ---------------------------------------------------------------------------
// 导出前自检的错误槽位（单线程导出足够；多线程需改成按实例存）
inline std::string& lastValidationError() {
    static std::string s;
    return s;
}

inline std::string ZipExporter::buildLevelJson(const ChartPath& chart,
                                               const ChartExportOptions& options,
                                               ChartExportResult& result) const {
    using ojson = nlohmann::ordered_json;

    const std::vector<Step>& steps = chart.steps;
    const int tileCount = static_cast<int>(steps.size());
    const int lastFloor = (tileCount > 0) ? (tileCount - 1) : 0;
    result.tileCount    = tileCount;

    // ---- angleData：中旋 999，其余为 [0,360) 的相对转角 --------------------
    //
    // 【angleData 必须是整数】
    //   曾经这里写着"ADOFAI 接受任意浮点角度"，那是错的：
    //   官方谱面里的 45 / 135 / 225 全是整数，从来没有 22.5 这种值。
    //   多边形循环用的 60/45/90/120 都是整数外角，不受影响；
    //   只有"半八角"会产生 22.5，取整后变 23（几何有微小偏差，但谱面能打开）。
    //
    //   【这个判断是错的，已改回强制整数】
    //   ADOFAI 的 angleData 只接受整数：写入 22.5 会让游戏直接判整份损坏。
    //   实测用户的一份谱面里 16 个 22.5（来自多边形外推 outer*0.5，八角 45/2）
    //   就导致"文件.adofai已损坏"。现在一律四舍五入为整数。
    //   几何闭合的微小偏差，远不如"谱面能打开"重要。
    ojson angleData = ojson::array();
    for (const Step& s : steps) {
        if (s.midSpin) {
            angleData.push_back(999);
            ++result.midSpinInAngles;
        } else {
            // 转子的整圈数由 Twirl 事件表达，不能再叠进 angleData，
            // 否则会导出 630 这类越界值。
            //
            // 【负角只可能来自历史四方向走位】多边形引擎（ChartPolygon）被约束
            //   只产出 [0,180] 的正转角，因此这里遇到的负角必定是四方向模式的
            //   左转（内部用 -90 表示），必须继续写成 270 以保持历史产物不变。
            //   注意：ADOFAI 单砖耗时 = |angleData|/180 拍，
            //   四方向模式的历史语义是 270（=1.5 拍）表示左转，
            //   若写成 -90 会变成 0.5 拍，整条谱面节奏全变。
            // 【angleData 必须是整数】
            //
            //  之前这里允许写小数（注释写着"ADOFAI 接受任意浮点角度"），
            //  结果是 tidy 打断直行时引入了 22.5° 这类非整数角度，
            //  生成 16 个 22.5 后，游戏直接报"文件.adofai已损坏"。
            //
            //  核实：官方谱面里的 45 / 135 / 225 都是**整数**，
            //  从来没有出现过 22.5 这种值。游戏解析 angleData 时按整数处理，
            //  遇到小数就整体拒绝。
            //
            //  所以这里一律四舍五入到整数。多边形模板本身用的都是
            //  60/45/90/120 这类整数外角，只有"半多边形"会产生 22.5，
            //  取整后变成 23 —— 几何上会有极小的偏差，但**谱面能打开**。
            //  如果将来要支持真正的半角，需要改用 SetSpeed 或
            //  其他方式，不能依赖 angleData 写小数。
            double a = std::fmod(s.angle, 360.0);
            if (a < 0.0) {
                a += 360.0;
            }
            const int v = static_cast<int>(std::llround(a)) % 360;
            angleData.push_back(v < 0 ? v + 360 : v);
        }
    }

    // ---- actions ----------------------------------------------------------
    ojson       actions = ojson::array();
    std::vector<std::pair<std::string, int>> counts;

    auto bump = [&counts](const std::string& type) {
        for (auto& kv : counts) {
            if (kv.first == type) {
                ++kv.second;
                return;
            }
        }
        counts.push_back({type, 1});
    };

    // ---- 外部注入的事件（AI 生成的特效）----------------------------------
    //
    //  UI 侧的 AI 会分析谱面并给出结构化指令（effect / twirl / hold…），
    //  由调用方序列化成 ADOFAI 原生事件对象传进来，这里直接并入 actions。
    //  设计要点：
    //    · 只接受 floor 落在 [0, 砖数] 范围内的事件，越界丢弃（防 AI 瞎编）
    //    · 事件字段原样保留，不认识的字段也不丢，交给游戏自己判断
    //    · 先注入，再走后面的按 floor 稳定排序，保证顺序正确
    if (!options.extraEvents.empty()) {
        for (const std::string& evText : options.extraEvents) {
            ojson ev = ojson::parse(evText, nullptr, false);
            if (ev.is_discarded() || !ev.is_object()) {
                ++result.droppedEvents;
                continue;
            }
            const int floor = ev.value("floor", -1);
            if (floor < 0 || floor > tileCount) {
                ++result.droppedEvents;
                continue;
            }
            ev["floor"] = floor;
            const std::string et = ev.value("eventType", std::string{});
            if (!et.empty()) {
                bump(et);
            }
            actions.push_back(std::move(ev));
            ++result.injectedEvents;
        }
    }

    auto addEvent = [&actions, &bump](ojson ev) {
        bump(ev["eventType"].get<std::string>());
        actions.push_back(std::move(ev));
    };

    // 转子
    for (const Step& s : steps) {
        if (s.twirl > 0) {
            ojson ev = ojson::object();
            ev["floor"]     = s.index;
            ev["eventType"] = "Twirl";
            addEvent(std::move(ev));
        }
    }

    // 变速（仅在倍率变化处发事件：进入窗口 + 窗口结束回归 1.0）
    double prevSpeed = 1.0;
    for (int m = 0; m < tileCount; ++m) {
        const double sp = steps[static_cast<std::size_t>(m)].speed;
        if (std::fabs(sp - prevSpeed) > 1.0e-9) {
            ojson ev = ojson::object();
            ev["floor"]           = m;
            ev["eventType"]       = "SetSpeed";
            ev["speedType"]       = "Bpm";
            ev["beatsPerMinute"]  = static_cast<int>(std::lround(options.bpm * sp));
            // bpmMultiplier 用两位小数倍数（0.75 / 1.25 / 1.5 / 1）
            ev["bpmMultiplier"]   = static_cast<double>(std::lround(sp * 100.0)) / 100.0;
            ev["angleOffset"]     = 0;
            addEvent(std::move(ev));
            prevSpeed = sp;
        }
    }

    // 长按
    //
    //  【不再写入 Hold 事件】
    //  用户的谱面反复报"文件.adofai已损坏"。逐项二分后锁定两个来源：
    //  --effects 与 --hold。--effects 已按真实谱面字段重写；
    //  而 Hold 在所有真实样本里**一个都没有**，找不到可对照的正确格式。
    //  Hold 属于 Neo Cosmos DLC 事件，字段要求与普通事件不同，
    //  猜错就会让整份谱面打不开。
    //
    //  现在长按只体现在砖块数据本身（angleData + 时间轴），不写 Hold 事件：
    //    · 谱面保证能载入
    //    · 节奏与时间轴不受影响（长按本来就不改变砖的落点）
    //    · 代价是没有"按住不放"的玩法，但可玩性远高于打不开
    //
    //  等拿到一份**确认可用的 Hold 样本**后再启用。
    (void)steps;

    // 砖旁数字提示（谱面整理生成）：字段与真实社区关卡 AddText 逐字段对齐
    // 真实样例 sample2.adofai floor=412：
    //   {"floor":412,"eventType":"AddText","decText":"Save Me.","font":"Georgia",
    //    "position":[-4,0],"relativeTo":"Tile","pivotOffset":[0,0],"rotation":0,
    //    "scale":[80,80],"color":"ffffff","opacity":0,"depth":-1,"parallax":[-1,-1],"tag":"saveme"}
    for (const TextDecoration& d : chart.decorations) {
        ojson ev = ojson::object();
        ev["floor"]        = d.floor;
        ev["eventType"]    = "AddText";
        ev["decText"]      = d.decText;
        ev["font"]         = d.font;
        ev["position"]     = ojson::array({d.positionX, d.positionY});
        ev["relativeTo"]   = "Tile";
        ev["pivotOffset"]  = ojson::array({0, 0});
        ev["rotation"]     = 0;
        ev["scale"]        = ojson::array({d.scale, d.scale});
        ev["color"]        = d.color;
        ev["opacity"]      = d.opacity;
        ev["depth"]        = -1;
        ev["parallax"]     = ojson::array({-1, -1});
        ev["tag"]          = d.tag;
        addEvent(std::move(ev));
    }

    // ---- effect 指令写入的自定义事件 -------------------------------------
    //  顺序原样保留（不去重、不合并）：连续两条相同的 effect 会产出两条事件，
    //  这正是"流水线不做限制性校验"的落盘证据。
    for (const ChartEvent& e : chart.events) {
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
            ev["beatsPerMinute"] = static_cast<int>(std::lround(options.bpm * mult));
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
              // 同上：不写 Hold 事件（无可靠样本，写错会让整份谱面打不开）
              ev["eventType"] = "Twirl";
          } else if (e.type == "movecamera") {
              // 真实字段：position, rotation, zoom, duration, angleOffset
              ev["eventType"]   = "MoveCamera";
              ev["duration"]    = 0;
              ev["position"]    = ojson::array({e.hasValue ? e.value : 0.0, 0});
              ev["rotation"]    = 0;
              ev["zoom"]        = 100;
              ev["angleOffset"] = 0;
          } else if (e.type == "flash") {
              // 真实字段：color, opacity, duration, angleOffset
              ev["eventType"]   = "Flash";
              ev["color"]       = "ffffff";
              ev["opacity"]     = 50;
              ev["duration"]    = 0;
              ev["angleOffset"] = 0;
          } else {
              // 【SetFilter 与未知类型统一降级为 Twirl】
              //  真实谱面里没有 SetFilter；未知名称更不能原样透传，
              //  游戏不认识就会把整份谱面判为损坏。
              //  Twirl 只有 floor + eventType 两个字段，任何版本都认识。
              ev["eventType"] = "Twirl";
        }
        addEvent(std::move(ev));
    }

    // ---- 特效 / 视角 / 壁纸 ----------------------------------------------
    // ---- 特效 / 视角 -------------------------------------------------------
    //  【只用真实谱面里确认存在的事件类型与字段】
    //
    //  之前这里生成了 CustomBackground / PositionTrack / MoveTrack / SetFilter，
    //  以及 MoveCamera 的 ease/relativeTo/eventTag、Bloom 的 enabled/eventTag、
    //  ShakeScreen 的 strength/speed —— 全部是猜的。
    //  从真实谱面（D:/yingyue/III_ADOFAI/*.adofai）提取字段后对比，这些类型和
    //  字段在真实谱面里**根本不存在**，写入后整份谱面被判损坏。
    //
    //  现在只产出 4 种确认存在的事件，字段逐一对齐真实样本：
    //    MoveCamera   floor,eventType,position,rotation,zoom,duration,angleOffset
    //    Bloom        floor,eventType,threshold,intensity,duration,angleOffset
    //    Flash        floor,eventType,color,opacity,duration,angleOffset
    //    ShakeScreen  floor,eventType,intensity,intensityTo,intensityToDuration,duration,angleOffset
    if (options.enableEffects && tileCount > 8) {
        // 视角推近 / 归位：每 96 格一组
        int camIndex = 0;
        for (int f = 24; f + 6 <= lastFloor; f += 96) {
            const int zoom = 100 + 12 + (camIndex % 3) * 10;
            const int rot  = ((camIndex % 2) == 0) ? 12 : -12;

            ojson in = ojson::object();
            in["floor"]       = f;
            in["eventType"]   = "MoveCamera";
            in["duration"]    = 6;
            in["position"]    = ojson::array({0, 0});
            in["rotation"]    = rot;
            in["zoom"]        = zoom;
            in["angleOffset"] = 0;
            addEvent(std::move(in));

            ojson out = ojson::object();
            out["floor"]       = f + 6;
            out["eventType"]   = "MoveCamera";
            out["duration"]    = 6;
            out["position"]    = ojson::array({0, 0});
            out["rotation"]    = 0;
            out["zoom"]        = 100;
            out["angleOffset"] = 0;
            addEvent(std::move(out));
            ++camIndex;
        }

        // 泛光：在段落感强的地方点一下
        for (int f = 48; f + 4 <= lastFloor; f += 144) {
            ojson bl = ojson::object();
            bl["floor"]       = f;
            bl["eventType"]   = "Bloom";
            bl["threshold"]   = 0.5;
            bl["intensity"]   = 1.0;
            bl["duration"]    = 3;
            bl["angleOffset"] = 0;
            addEvent(std::move(bl));
        }

        // 闪屏：少量，用在重拍
        for (int f = 96; f + 2 <= lastFloor; f += 192) {
            ojson fl = ojson::object();
            fl["floor"]       = f;
            fl["eventType"]   = "Flash";
            fl["color"]       = "ffffff";
            fl["opacity"]     = 25;
            fl["duration"]    = 1;
            fl["angleOffset"] = 0;
            addEvent(std::move(fl));
        }

        // 震屏：只在最后三分之一，制造高潮
        for (int f = lastFloor * 2 / 3; f + 2 <= lastFloor; f += 64) {
            ojson sh = ojson::object();
            sh["floor"]               = f;
            sh["eventType"]           = "ShakeScreen";
            sh["intensity"]           = 15;
            sh["intensityTo"]         = 0;
            sh["intensityToDuration"] = 0.5;
            sh["duration"]            = 1;
            sh["angleOffset"]         = 0;
            addEvent(std::move(sh));
        }
    }

    // ---- actions 按 floor 稳定排序（同 floor 保持生成顺序）-----------------
    std::stable_sort(actions.begin(), actions.end(),
                     [](const ojson& a, const ojson& b) {
                         return a["floor"].get<int>() < b["floor"].get<int>();
                     });

    // ==== 导出前自检：任何一项不通过都拒绝写文件 ==========================
    //
    //  用户的谱面反复报"文件.adofai已损坏"。这里在序列化之前做一遍硬校验，
    //  宁可生成失败并给出明确原因，也不要产出一份打不开的 zip。
    //
    //  校验项全部来自真实踩过的坑：
    //    1) angleData 必须全是整数 —— 22.5 这类小数会让游戏直接判损坏
    //    2) angleData 必须在 [0,360) 或 999（中旋）
    //    3) action 的 floor 必须在 [0, 砖数)，且必须有 eventType
    {
        std::string fatal;

        for (std::size_t i = 0; i < angleData.size(); ++i) {
            const auto& v = angleData[i];
            if (!v.is_number()) {
                fatal = "angleData[" + std::to_string(i) + "] 不是数字";
                break;
            }
            const double d = v.get<double>();
            if (std::fabs(d - std::round(d)) > 1.0e-9) {
                fatal = "angleData[" + std::to_string(i) + "] 是小数 " + std::to_string(d) +
                        "（ADOFAI 只接受整数角度）";
                break;
            }
            const long long n = static_cast<long long>(std::llround(d));
            if (!((n >= 0 && n < 360) || n == 999)) {
                fatal = "angleData[" + std::to_string(i) + "] 越界: " + std::to_string(n);
                break;
            }
        }

        if (fatal.empty()) {
            const int tiles = static_cast<int>(angleData.size());
            for (std::size_t i = 0; i < actions.size(); ++i) {
                const ojson& a = actions[i];
                if (!a.contains("floor") || !a["floor"].is_number()) {
                    fatal = "actions[" + std::to_string(i) + "] 缺少 floor";
                    break;
                }
                const int fl = a["floor"].get<int>();
                if (fl < 0 || fl >= tiles) {
                    fatal = "actions[" + std::to_string(i) + "] floor " + std::to_string(fl) +
                            " 越界（砖数 " + std::to_string(tiles) + "）";
                    break;
                }
                if (!a.contains("eventType") || !a["eventType"].is_string()) {
                    fatal = "actions[" + std::to_string(i) + "] 缺少 eventType";
                    break;
                }
            }
        }

        if (!fatal.empty()) {
            lastValidationError() = fatal;
            return "{}";
        }
    }
    // ---- settings（仅使用真实样例中出现过的字段）-------------------------
    ojson settings = ojson::object();
    settings["version"]                = 18;
    settings["song"]                   = options.songInLevel;
    settings["songFilename"]           = options.songFilename;
    settings["artist"]                 = options.artist;
    settings["author"]                 = options.author;
    settings["separateCountdownTime"]  = true;
    settings["previewImage"]           = options.coverName;
    settings["previewIcon"]            = "Tile.png";
    settings["previewIconColor"]       = "ffffff";
    settings["previewSongStart"]       = 0;
    settings["previewSongDuration"]    = 10;
    settings["seizureWarning"]         = false;
    settings["levelDesc"]              = options.levelName;
    settings["levelTags"]              = "";
    settings["artistLinks"]            = "";
    settings["artistPermission"]       = "";
    settings["specialArtistType"]      = "None";
    settings["bpm"]                   = std::round(options.bpm * 1000.0) / 1000.0;
    settings["volume"]                 = options.volume;
    settings["offset"]                 = static_cast<int>(std::llround(options.offsetMs));
    settings["pitch"]                  = options.pitch;
    settings["hitsound"]               = "Kick";
    settings["hitsoundVolume"]         = 100;
    settings["countdownTicks"]         = 4;
    settings["trackColorType"]         = "Single";
    settings["trackColor"]             = "debb7b";
    settings["secondaryTrackColor"]    = "ffffff";
    settings["trackColorAnimDuration"] = 2;
    settings["trackColorPulse"]        = "None";
    settings["trackPulseLength"]       = 10;
    settings["trackStyle"]             = "Standard";
    settings["trackTexture"]           = "";
    settings["trackTextureScale"]       = 1;
    settings["trackGlowIntensity"]     = 100;
    settings["trackAnimation"]         = "None";
    settings["beatsAhead"]             = 3;
    settings["trackDisappearAnimation"] = "None";
    settings["beatsBehind"]            = 4;
    settings["backgroundColor"]        = "0a0a14";
    settings["showDefaultBGIfNoImage"] = true;
    settings["showDefaultBGTile"]      = false;
    settings["defaultBGTileColor"]     = "101018";
    settings["defaultBGShapeType"]     = "Default";
    settings["defaultBGShapeColor"]    = "ffffff";
    settings["bgImage"]                = "";
    settings["bgImageColor"]           = "ffffff";
    settings["parallax"]               = ojson::array({100, 100});
    settings["bgDisplayMode"]          = "FitToScreen";
    settings["imageSmoothing"]         = true;
    settings["lockRot"]                = false;
    settings["loopBG"]                 = false;
    settings["scalingRatio"]           = 100;
    settings["relativeTo"]             = "Player";
    settings["position"]               = ojson::array({0, 0});
    settings["rotation"]               = 0;
    settings["zoom"]                   = 100;
    settings["pulseOnFloor"]           = true;
    settings["bgVideo"]                = "";
    settings["loopVideo"]              = false;
    settings["vidOffset"]              = 0;
    settings["floorIconOutlines"]      = false;
    settings["stickToFloors"]          = true;
    settings["planetEase"]             = "Linear";
    settings["planetEaseParts"]        = 1;
    settings["planetEasePartBehavior"] = "Mirror";
    settings["defaultTextColor"]       = "ffffff";
    settings["defaultTextShadowColor"] = "000000";
    settings["congratsText"]           = "";
    settings["perfectText"]            = "";
    settings["legacyFlash"]            = false;
    settings["legacyCamRelativeTo"]    = false;
    settings["legacySpriteTiles"]      = false;
    settings["legacyTween"]            = false;
    settings["disableV15Features"]     = false;
    settings["legacyPause"]            = false;

    ojson level = ojson::object();
    level["settings"]  = std::move(settings);
    level["angleData"] = std::move(angleData);
    level["actions"]   = std::move(actions);

    result.eventTotal  = static_cast<int>(level["actions"].size());
    result.eventCounts = counts;

    // 前 20 个角度值原文
    std::string preview;
    const std::size_t limit = std::min<std::size_t>(20, level["angleData"].size());
    for (std::size_t i = 0; i < limit; ++i) {
        if (i > 0) {
            preview += ", ";
        }
        preview += std::to_string(level["angleData"][i].get<int>());
    }
    result.anglePreview = preview;

    return level.dump(2);
}

// ---------------------------------------------------------------------------
//  实现：导出 + 打包
// ---------------------------------------------------------------------------
inline ChartExportResult ZipExporter::exportChart(
    const ChartPath& chart, const ChartExportOptions& options,
    const std::function<void(const char*)>& progress,
    const std::function<void(std::size_t, std::size_t)>& byteProgress) {
    ChartExportResult result;

    // ---- 1. level.adofai -------------------------------------------------
    std::string json;
    if (levelJsonOverride_.empty()) {
        lastValidationError().clear();
        json = buildLevelJson(chart, options, result);

        // 【自检失败 -> 拒绝写文件】
        if (!lastValidationError().empty()) {
            result.ok    = false;
            result.error = "导出前自检失败，已拒绝写出文件：" + lastValidationError();
            return result;
        }
    } else {
        // 导入谱面：沿用原始 level.adofai 作为模板（settings / 未知字段原样保留）
        json                  = levelJsonOverride_;
        result.tileCount      = overrideTileCount_;
        result.eventTotal     = overrideEventTotal_;
        result.midSpinInAngles = overrideMidSpinCount_;
    }
    result.jsonBytes       = json.size();

    const std::string levelPath = options.workDir + "/level.adofai";
    {
        std::string err;
        std::vector<unsigned char> bytes(json.begin(), json.end());
        if (!imgio::saveBinary(levelPath, bytes, err)) {
            result.error = "写入 level.adofai 失败: " + err;
            return result;
        }
        result.levelPath = levelPath;
    }
    if (progress) {
        progress("json");
    }

    // ---- 2. cover.png ---------------------------------------------------
    std::string coverPath = options.workDir + "/" + options.coverName;
    if (!options.coverSource.empty()) {
        std::FILE* src = fopenUtf8(options.coverSource, L"rb");
        if (src == nullptr) {
            result.error = "无法打开指定封面: " + options.coverSource;
            return result;
        }
        std::fclose(src);
        coverPath            = options.coverSource;
        result.coverGenerated = false;
    } else {
        std::vector<unsigned char> rgb;
        imgio::paintCover(options.coverWidth, options.coverHeight, chart.times, options.durationSec, rgb);

        std::vector<unsigned char> png;
        std::string               err;
        if (!imgio::encodeRgbPng(options.coverWidth, options.coverHeight, rgb, png, err)) {
            result.error = "生成封面 PNG 失败: " + err;
            return result;
        }
        if (!imgio::saveBinary(coverPath, png, err)) {
            result.error = "写入封面 PNG 失败: " + err;
            return result;
        }
        result.coverBytes     = png.size();
        result.coverGenerated = true;
    }
    result.coverPath = coverPath;

    // ---- 3. output.zip --------------------------------------------------
    if (progress) {
        progress("pack");
    }

    // 阶段五：打包进度分母 = 各条目原始字节之和（level.adofai 为压缩条目，按其原始大小计）
    const std::size_t audioBytes    = packio::fileSizeOf(options.audioPath);
    const std::size_t coverBytesRaw = packio::fileSizeOf(coverPath);
    const std::size_t packTotal     = json.size() + audioBytes + coverBytesRaw;

    removeUtf8(outputPath_);
    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof(zip));
    // 先以宽字符路径打开 zip 文件，再交给 miniz 的 cfile 接口写：
    // miniz 的 mz_zip_writer_init_file 内部走窄字符 fopen，中文输出路径会失败。
    std::FILE* zipFp = fopenUtf8(outputPath_, L"wb+");
    if (zipFp == nullptr || !mz_zip_writer_init_cfile(&zip, zipFp, 0)) {
        if (zipFp != nullptr) {
            std::fclose(zipFp);
        }
        result.error = "miniz 初始化 zip 写出失败: " + outputPath_;
        return result;
    }

    // 以读取回调方式写入磁盘文件：条目名 / 压缩级别 / DOS 修改时间与原 add_file 一致，
    // 区别只在于每读一段就上报一次真实字节进度。
    auto addFileEntry = [&](const char* archiveName, const std::string& srcPath,
                            std::size_t baseBytes, std::size_t entryBytes,
                            mz_uint level) -> bool {
        std::FILE* fp = fopenUtf8(srcPath, L"rb");
        if (fp == nullptr) {
            return false;
        }
        MZ_TIME_T        mtime{};
        const MZ_TIME_T* pTime = packio::fileModifiedTime(srcPath, mtime) ? &mtime : nullptr;

        packio::PackReader reader;
        reader.fp    = fp;
        reader.base  = baseBytes;
        reader.total = packTotal;
        reader.cb    = &byteProgress;

        const mz_bool okAdd = mz_zip_writer_add_read_buf_callback(
            &zip, archiveName, packio::packReadCallback, &reader,
            static_cast<mz_uint64>(entryBytes), pTime, nullptr, 0, level, nullptr, 0, nullptr, 0);
        std::fclose(fp);
        return okAdd != MZ_FALSE;
    };

    bool ok = mz_zip_writer_add_mem(&zip, "level.adofai", json.data(), json.size(),
                                    static_cast<mz_uint>(6))
                  ? true
                  : false;
    if (!ok) {
        mz_zip_writer_end(&zip);
        std::fclose(zipFp);
        result.error = "miniz 写入 level.adofai 失败";
        return result;
    }
    if (byteProgress) {
        byteProgress(json.size(), packTotal);
    }

    ok = addFileEntry(options.songInLevel.c_str(), options.audioPath, json.size(), audioBytes,
                      static_cast<mz_uint>(MZ_NO_COMPRESSION));
    if (!ok) {
        mz_zip_writer_end(&zip);
        std::fclose(zipFp);
        result.error = "miniz 写入音频失败（检查音频路径是否存在）: " + options.audioPath;
        return result;
    }

    ok = addFileEntry(options.coverName.c_str(), coverPath, json.size() + audioBytes,
                      coverBytesRaw, static_cast<mz_uint>(MZ_NO_COMPRESSION));
    if (!ok) {
        mz_zip_writer_end(&zip);
        std::fclose(zipFp);
        result.error = "miniz 写入封面失败: " + coverPath;
        return result;
    }

    if (!mz_zip_writer_finalize_archive(&zip)) {
        mz_zip_writer_end(&zip);
        std::fclose(zipFp);
        result.error = "miniz 收尾 zip 失败";
        return result;
    }
    mz_zip_writer_end(&zip);
    if (byteProgress) {
        byteProgress(packTotal, packTotal);
    }
    if (progress) {
        progress("done");
    }
    // zipFp 由 mz_zip_writer_init_cfile 接管写入但不负责关闭，这里统一 flush 取体积后关闭
    if (std::fflush(zipFp) == 0 && std::fseek(zipFp, 0, SEEK_END) == 0) {
        const long sz = std::ftell(zipFp);
        result.zipBytes = (sz > 0) ? static_cast<std::size_t>(sz) : 0;
    }
    std::fclose(zipFp);

    result.ok = true;
    return result;
}

}  // namespace bw




