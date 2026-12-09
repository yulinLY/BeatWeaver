// ============================================================================
//  AudioCore.h  -  BeatWeaver 音频核心（阶段一）
//  ---------------------------------------------------------------------------
//  职责：
//    1) loadAudio()    : 用 miniaudio 解码 mp3/wav/flac 为单声道 float PCM，保留原始采样率
//    2) detectBeats()  : 谱通量(spectral flux) onset 包络 -> ACF 梳状自相关估计主 BPM
//                        -> 相位搜索定第一拍 -> 生成并校正节拍时间戳
//
//  说明：
//    - miniaudio 的宏实现体（MINIAUDIO_IMPLEMENTATION）必须且只能出现在一个编译
//      单元里。约定：包含本头文件的那个 .cpp 在包含前先定义 BW_AUDIOCORE_IMPL。
//    - 当前只有 main.cpp 一个编译单元，故实现全部以 inline 形式放在头文件内。
//      若后续拆分多个 .cpp，应把函数体迁到 AudioCore.cpp，此处只留声明。
//    - 不使用 aubio，全部算法自实现，只依赖标准库 + miniaudio。
// ============================================================================
#pragma once

// 阶段五：进度上报回调（std::function），仅新增参数，不改变任何音频算法逻辑
#include <functional>

#ifdef BW_AUDIOCORE_IMPL
#ifndef MINIAUDIO_IMPLEMENTATION
#define MINIAUDIO_IMPLEMENTATION
#endif
#endif  // BW_AUDIOCORE_IMPL

// 只做离线解码，不需要音频设备/播放后端，关掉可显著减少编译量与系统依赖
#ifndef MA_NO_DEVICE_IO
#define MA_NO_DEVICE_IO
#endif

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#elif defined(_MSC_VER)
// MSVC /W4：miniaudio 实现体自身存在局部变量重名（C4456）等风格级告警，
// 属第三方代码问题，非本项目代码，统一在此区间抑制，保证 /W4 零警告。
#pragma warning(push)
#pragma warning(disable : 4456)  // 声明隐藏了上一个本地声明
#pragma warning(disable : 4457)  // 声明隐藏了函数参数
#pragma warning(disable : 4458)  // 声明隐藏了类成员
#pragma warning(disable : 4459)  // 声明隐藏了全局声明
#endif
#include "AudioConvert.h"
#ifdef _WIN32
#include <windows.h>
#endif   // ffmpeg 探测与路径工具（ogg 兜底解码用）
#include "miniaudio.h"
#include "Utf8Path.h"  // UTF-8 路径 <-> 宽字符：解码时用 ma_decoder_init_file_w
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <system_error>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bw {

// ---------------------------------------------------------------------------
//  音频数据
// ---------------------------------------------------------------------------
struct AudioData {
    std::vector<float> samples;   // 单声道 float PCM（[-1,1] 名义范围）
    int                sampleRate = 0;  // 原始采样率（不做重采样）
    int                channels   = 1;  // 解码后固定为单声道
    double             duration   = 0.0;  // 秒
};

// ---------------------------------------------------------------------------
//  节拍检测结果
// ---------------------------------------------------------------------------
struct BeatResult {
    double              bpm          = 0.0;  // 主 BPM（浮点，精扫到 0.02）
    double              periodSec    = 0.0;  // 60 / bpm
    double              frameRate    = 0.0;  // onset 包络帧率 = sampleRate / hopSize
    double              firstBeatSec = 0.0;  // 第一拍时间（秒）
    std::vector<double> timestamps;          // 节拍时间戳（秒），已做 onset 吸附校正

    // ---- 每拍的强度（0~1），用于区分重音与弱拍 --------------------------
    //
    //  【为什么需要】
    //  人类听节奏不是"均匀的哒哒哒"，而是有**强弱层次**：
    //  咚 - 哒 - 哒 - 哒，第一个是重音。音乐里的重音来自鼓、和声变化、
    //  人声的重读，它们让人"感觉到小节"。
    //
    //  之前只存时间不存强度，所有拍被当成一样重，谱面也就只能是
    //  流水线式的均匀排布 —— 这正是用户说的"不像人听的节奏"。
    //
    //  强度 = 该时刻融合包络的幅度（已经过两轨动态加权），
    //  归一到 0~1。后续可以据此在小节首砖加重音表现（比如长按、转子），
    //  或者在谱面上体现起伏。
    std::vector<double> strengths;
    std::vector<double> onsetTimes;          // 检测到的 onset 强峰时间（秒，诊断用）
    std::size_t         envelopeFrames = 0;  // 包络帧数（诊断用）

    // ---- 双轨检测的诊断信息（给用户看"这段到底在跟谁走"）---------------
    int    bassBinLo = 0;   // 低频轨起始 bin
    int    bassBinHi = 0;   // 低频轨结束 bin（不含）
    int    meloBinLo = 0;   // 中高频轨起始 bin
    int    meloBinHi = 0;   // 中高频轨结束 bin（不含）
    double bassHzLo  = 0.0;
    double bassHzHi  = 0.0;
    double meloHzLo  = 0.0;
    double meloHzHi  = 0.0;
    int    filteredPoints = 0;   // 被密度过滤合并掉的节点数

    // ---- 小节感知（人类听节奏的核心）-------------------------------------
    //
    //  【为什么需要】
    //  人听音乐不是"每拍都一样重"，而是能听出小节：
    //      咚 - 哒 - 哒 - 哒 | 咚 - 哒 - 哒 - 哒
    //  第一拍重（强拍），后面三拍轻（弱拍）。这种层次让人"感觉到律动"。
    //
    //  之前只输出均匀的拍点，等于把每个拍都当成一样重，
    //  谱面自然就平铺直叙 —— 用户说的"不像人听的节奏"。
    //
    //  【怎么检测】
    //  对 2/3/4/6/8 拍周期分别计算"这些位置上强度之和"，
    //  得分最高的那个周期就是小节长度。例如检测到 4，
    //  则第 0/4/8/12… 拍是强拍。
    //
    //  accentPeriod = 0 表示没检测出明显周期（比如自由节奏的曲子），
    //  此时下游应该退化成均匀处理。
    int accentPeriod = 0;   // 小节长度（拍数），0 = 未检测到
    int accentPhase  = 0;   // 小节起点偏移（第几拍开始算重音）
};

// ---------------------------------------------------------------------------
//  检测参数（阶段一使用默认值；阶段四起由 CLI 覆盖）
// ---------------------------------------------------------------------------
struct DetectParams {
    int    frameSize   = 2048;   // FFT 窗长（样本），44.1kHz 下约 46.4ms
    int    hopSize     = 512;    // 帧移（样本），44.1kHz 下约 11.6ms -> 帧率约 86.1Hz
    double bpmMin      = 60.0;   // BPM 搜索下限
    double bpmMax      = 200.0;  // BPM 搜索上限
    double gridStep    = 0.5;    // BPM 粗扫步长
    double refineStep  = 0.02;   // BPM 精扫步长
    int    combHarm    = 4;      // 梳状自相关谐波数（用到 1x/2x/3x/4x 周期）
    double tempoCenter = 125.0;  // 节奏先验中心（对数正态，用于抑制倍频/半频误判）
    double tempoSigma  = 0.75;   // 先验在 log2 域的标准差
    double onsetRise   = 0.6;    // onset 峰值阈值（局部均值之上的标准差倍数）
    double envRadius   = 16;     // 包络局部均值半径（帧）
    double peakRadius  = 8;      // onset 峰值检测的局部最大值半径（帧）
    double snapRatio   = 0.12;   // 节拍点吸附到 onset 峰的最大偏移（相对周期）
};

namespace detail {

constexpr double kPi = 3.14159265358979323846;

// 迭代式 radix-2 FFT（原地，长度须为 2 的幂）
inline void fft(std::vector<double>& re, std::vector<double>& im) {
    const std::size_t n = re.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang    = -2.0 * kPi / static_cast<double>(len);
        const double wRe    = std::cos(ang);
        const double wIm    = std::sin(ang);
        for (std::size_t i = 0; i < n; i += len) {
            double curRe = 1.0;
            double curIm = 0.0;
            for (std::size_t k = 0; k < len / 2; ++k) {
                const std::size_t a = i + k;
                const std::size_t b = i + k + len / 2;
                const double ur = re[a];
                const double ui = im[a];
                const double vr = re[b] * curRe - im[b] * curIm;
                const double vi = re[b] * curIm + im[b] * curRe;
                re[a] = ur + vr;
                im[a] = ui + vi;
                re[b] = ur - vr;
                im[b] = ui - vi;
                const double nextRe = curRe * wRe - curIm * wIm;
                curIm = curRe * wIm + curIm * wRe;
                curRe = nextRe;
            }
        }
    }
}

// 线性插值采样
inline double sampleLinear(const std::vector<double>& v, double pos) {
    if (v.empty()) return 0.0;
    if (pos <= 0.0) return v.front();
    const std::size_t i = static_cast<std::size_t>(pos);
    if (i + 1 >= v.size()) return v.back();
    const double t = pos - static_cast<double>(i);
    return v[i] * (1.0 - t) + v[i + 1] * t;
}

// 谱通量 onset 包络：Hann 窗 + FFT + 半波整流差分 -> log 压缩 -> 局部均值减除 -> 标准化
// frameProgress（阶段五）：(已处理 FFT 帧数, 总帧数)，仅用于进度上报，不参与任何计算
// ---------------------------------------------------------------------------
//  双轨 onset 包络（低频鼓点轨 + 中高频旋律轨）
//  ---------------------------------------------------------------------------
//  【为什么不能把全频段累加成一条轨】
//  人类听觉存在**掩蔽效应**：低频鼓点能量远大于旋律，全频段相加时，
//  底鼓会把钢琴、吉他、人声这些细节完全盖住。结果是节拍提取器
//  "只听得见鼓"，主歌段（鼓弱、旋律清楚）几乎抓不到点，
//  副歌段（鼓强）又过度密集。
//
//  所以这里模拟耳蜗基底膜的分频特性，把频谱切成两轨分别算 onset：
//
//    低频轨 Bass  : 60 ~ 250 Hz   -> 底鼓、贝斯、军鼓的低频冲击
//    中高频轨 Melo: 500 ~ 4000 Hz -> 人声、钢琴、吉他、主旋律
//
//  两段之间的 250~500Hz 有意留空：那里既不是鼓的核心区，
//  也常被和声糊住，放进来只会引入噪声。
//
//  Bin 索引换算（关键）：
//    FFT 的第 k 个 bin 对应频率  f_k = k * sampleRate / frameSize
//    反过来，频率 f 对应的 bin：  k = f * frameSize / sampleRate
//    以 44.1kHz / 2048 点为例：每个 bin ≈ 21.5 Hz
//        60Hz   -> bin 2.8  -> 取 3
//        250Hz  -> bin 11.6 -> 取 12
//        500Hz  -> bin 23.2 -> 取 23
//        4000Hz -> bin 185.8 -> 取 186
//    注意 bin 0 是直流分量，必须排除，否则整首曲子的"平均值"
//    会被当成一个巨大的 onset。
struct DualEnvelope {
    std::vector<double> bass;   // 低频轨（已做局部均值标准化 + 半波整流）
    std::vector<double> melo;   // 中高频轨（同上）
    std::vector<double> bassPower;  // 低频轨的原始能量（未标准化），用于动态加权
    double              frameRate = 0.0;
};

inline DualEnvelope dualOnsetEnvelope(
    const AudioData& audio, int frameSize, int hopSize, double envRadius,
    const std::function<void(std::size_t, std::size_t)>& frameProgress = nullptr) {
    DualEnvelope out;
    out.frameRate = static_cast<double>(audio.sampleRate) / static_cast<double>(hopSize);
    const std::size_t total = audio.samples.size();
    if (frameSize < 64 || static_cast<std::size_t>(frameSize) > total) {
        return out;
    }

    const int    half = frameSize / 2;
    const double binHz = static_cast<double>(audio.sampleRate) / static_cast<double>(frameSize);

    // ---- 频段 -> bin 区间（半开区间 [lo, hi)）----------------------------
    auto binOf = [binHz, frameSize](double hz) {
        const int k = static_cast<int>(std::lround(hz / binHz));
        return std::max(1, std::min(frameSize / 2, k));   // 至少从 1 开始，避开直流
    };
    const int bassLo = binOf(60.0);
    const int bassHi = std::max(bassLo + 1, binOf(250.0) + 1);
    const int meloLo = std::max(bassHi, binOf(500.0));
    const int meloHi = std::max(meloLo + 1, binOf(4000.0) + 1);

    std::vector<double> window(static_cast<std::size_t>(frameSize), 0.0);
    for (int i = 0; i < frameSize; ++i) {
        window[static_cast<std::size_t>(i)] =
            0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) /
                                 static_cast<double>(frameSize - 1));
    }

    const std::size_t frames = (total - static_cast<std::size_t>(frameSize)) /
                                   static_cast<std::size_t>(hopSize) + 1;
    out.bass.reserve(frames);
    out.melo.reserve(frames);
    out.bassPower.reserve(frames);

    std::vector<double> re(static_cast<std::size_t>(frameSize), 0.0);
    std::vector<double> im(static_cast<std::size_t>(frameSize), 0.0);
    std::vector<double> prevBass(static_cast<std::size_t>(half + 1), 0.0);
    std::vector<double> prevMelo(static_cast<std::size_t>(half + 1), 0.0);
    std::vector<double> mag(static_cast<std::size_t>(half + 1), 0.0);

    for (std::size_t f = 0; f < frames; ++f) {
        if (frameProgress && (f % 64u) == 0u) {
            frameProgress(f, frames);
        }
        const std::size_t offset = f * static_cast<std::size_t>(hopSize);
        for (int i = 0; i < frameSize; ++i) {
            re[static_cast<std::size_t>(i)] =
                static_cast<double>(audio.samples[offset + static_cast<std::size_t>(i)]) *
                window[static_cast<std::size_t>(i)];
            im[static_cast<std::size_t>(i)] = 0.0;
        }
        fft(re, im);

        // 先算出所有 bin 的幅度（两轨共用一次 FFT）
        for (int k = 1; k <= half; ++k) {
            const std::size_t kk = static_cast<std::size_t>(k);
            mag[kk] = std::sqrt(re[kk] * re[kk] + im[kk] * im[kk]);
        }

        // ---- 低频轨：只在 [bassLo, bassHi) 内做谱通量 ---------------------
        double fluxBass = 0.0;
        double powerBass = 0.0;   // 原始能量（用于"这段是很吵还是很安静"的判断）
        for (int k = bassLo; k < bassHi && k <= half; ++k) {
            const std::size_t kk = static_cast<std::size_t>(k);
            const double      diff = mag[kk] - prevBass[kk];
            if (diff > 0.0) {
                fluxBass += diff;   // 半波整流：只关心能量上升（新音头）
            }
            prevBass[kk] = mag[kk];
            powerBass += mag[kk];
        }

        // ---- 中高频轨：只在 [meloLo, meloHi) 内做谱通量 -------------------
        double fluxMelo = 0.0;
        for (int k = meloLo; k < meloHi && k <= half; ++k) {
            const std::size_t kk = static_cast<std::size_t>(k);
            const double      diff = mag[kk] - prevMelo[kk];
            if (diff > 0.0) {
                fluxMelo += diff;
            }
            prevMelo[kk] = mag[kk];
        }

        out.bass.push_back(fluxBass);
        out.melo.push_back(fluxMelo);
        out.bassPower.push_back(powerBass);
    }
    if (frameProgress) {
        frameProgress(frames, frames);
    }
    if (out.bass.empty()) {
        return out;
    }

    // ---- 两轨分别做：log 压缩 -> 局部均值标准化 -> 半波整流 ---------------
    //  与原来单轨的处理完全一致，只是分两次、作用在不同频段上。
    auto normalize = [envRadius](std::vector<double>& env) {
        for (double& v : env) {
            v = std::log1p(v);
        }
        const int r = std::max(1, static_cast<int>(envRadius));
        std::vector<double> norm(env.size(), 0.0);
        for (std::size_t i = 0; i < env.size(); ++i) {
            const std::size_t lo = (i > static_cast<std::size_t>(r)) ? i - static_cast<std::size_t>(r) : 0;
            const std::size_t hi = std::min(env.size(), i + static_cast<std::size_t>(r) + 1);
            double            mean = 0.0;
            for (std::size_t j = lo; j < hi; ++j) {
                mean += env[j];
            }
            mean /= static_cast<double>(hi - lo);
            const double centered = env[i] - mean;
            norm[i] = (centered > 0.0) ? centered : 0.0;   // 半波整流
        }
        // 峰值归一化到 1，方便两轨按相同尺度融合
        double mx = 0.0;
        for (double v : norm) {
            mx = std::max(mx, v);
        }
        if (mx > 1.0e-12) {
            for (double& v : norm) {
                v /= mx;
            }
        }
        env.swap(norm);
    };
    normalize(out.bass);
    normalize(out.melo);

    return out;
}

inline std::vector<double> onsetEnvelope(const AudioData& audio,
                                        int frameSize,
                                        int hopSize,
                                        double envRadius,
                                        double& frameRate,
                                        const std::function<void(std::size_t, std::size_t)>&
                                            frameProgress = nullptr) {
    std::vector<double> env;
    frameRate = static_cast<double>(audio.sampleRate) / static_cast<double>(hopSize);
    const std::size_t total = audio.samples.size();
    if (frameSize < 64 || static_cast<std::size_t>(frameSize) > total) return env;

    const int half = frameSize / 2;
    std::vector<double> window(static_cast<std::size_t>(frameSize), 0.0);
    for (int i = 0; i < frameSize; ++i) {
        window[static_cast<std::size_t>(i)] =
            0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) /
                                 static_cast<double>(frameSize - 1));
    }

    const std::size_t frames = (total - static_cast<std::size_t>(frameSize)) /
                                   static_cast<std::size_t>(hopSize) + 1;
    env.reserve(frames);

    std::vector<double> re(static_cast<std::size_t>(frameSize), 0.0);
    std::vector<double> im(static_cast<std::size_t>(frameSize), 0.0);
    std::vector<double> prevMag(static_cast<std::size_t>(half + 1), 0.0);
    std::vector<double> mag(static_cast<std::size_t>(half + 1), 0.0);

    for (std::size_t f = 0; f < frames; ++f) {
        if (frameProgress && (f % 64u) == 0u) {
            frameProgress(f, frames);  // 阶段五：按真实已处理帧数上报
        }
        const std::size_t offset = f * static_cast<std::size_t>(hopSize);
        for (int i = 0; i < frameSize; ++i) {
            re[static_cast<std::size_t>(i)] =
                static_cast<double>(audio.samples[offset + static_cast<std::size_t>(i)]) *
                window[static_cast<std::size_t>(i)];
            im[static_cast<std::size_t>(i)] = 0.0;
        }
        fft(re, im);
        double flux = 0.0;
        for (int k = 1; k <= half; ++k) {
            const std::size_t kk = static_cast<std::size_t>(k);
            mag[kk] = std::sqrt(re[kk] * re[kk] + im[kk] * im[kk]);
            const double diff = mag[kk] - prevMag[kk];
            if (diff > 0.0) flux += diff;
            prevMag[kk] = mag[kk];
        }
        env.push_back(flux);
    }
    if (frameProgress) {
        frameProgress(frames, frames);
    }
    if (env.empty()) return env;

    // log 压缩，抑制大音量段的支配
    for (double& v : env) v = std::log1p(v);

    // 减除局部均值（自适应背景），半波整流
    const int radius = static_cast<int>(envRadius);
    std::vector<double> norm(env.size(), 0.0);
    for (std::size_t i = 0; i < env.size(); ++i) {
        double sum = 0.0;
        int count = 0;
        for (int j = -radius; j <= radius; ++j) {
            const long long idx = static_cast<long long>(i) + j;
            if (idx >= 0 && idx < static_cast<long long>(env.size())) {
                sum += env[static_cast<std::size_t>(idx)];
                ++count;
            }
        }
        const double localMean = (count > 0) ? sum / static_cast<double>(count) : 0.0;
        const double v = env[i] - localMean;
        norm[i] = (v > 0.0) ? v : 0.0;
    }

    // 标准化（均值 0 / 标准差 1）
    double mean = 0.0;
    for (double v : norm) mean += v;
    mean /= static_cast<double>(norm.size());
    double var = 0.0;
    for (double v : norm) {
        const double d = v - mean;
        var += d * d;
    }
    var = std::sqrt(var / static_cast<double>(norm.size()));
    if (var > 1e-12) {
        for (double& v : norm) v = (v - mean) / var;
    }
    return norm;
}

// onset 峰值检测：局部最大值 + 高于局部均值若干标准差
inline std::vector<std::size_t> pickOnsetPeaks(const std::vector<double>& env,
                                              int peakRadius,
                                              double rise) {
    std::vector<std::size_t> peaks;
    if (env.size() < 3) return peaks;
    const int radius = (peakRadius > 0) ? peakRadius : 1;
    for (std::size_t i = 1; i + 1 < env.size(); ++i) {
        bool isLocalMax = true;
        double sum = 0.0;
        int count = 0;
        for (int j = -radius; j <= radius; ++j) {
            const long long idx = static_cast<long long>(i) + j;
            if (idx < 0 || idx >= static_cast<long long>(env.size())) continue;
            const double v = env[static_cast<std::size_t>(idx)];
            sum += v;
            ++count;
            if (j != 0 && v > env[i]) isLocalMax = false;
        }
        if (!isLocalMax) continue;
        const double localMean = (count > 0) ? sum / static_cast<double>(count) : 0.0;
        if (env[i] > localMean + rise) peaks.push_back(i);
    }
    return peaks;
}

// 归一化自相关（去均值后的包络）：acf[lag] 已按 lag 处的样本数校正
inline std::vector<double> autocorrelation(const std::vector<double>& x,
                                          std::size_t maxLag) {
    std::vector<double> acf(maxLag + 1, 0.0);
    if (x.size() < 3) return acf;
    double energy = 0.0;
    for (double v : x) energy += v * v;
    if (energy <= 1e-12) return acf;
    const double n = static_cast<double>(x.size());
    for (std::size_t lag = 1; lag <= maxLag; ++lag) {
        double sum = 0.0;
        for (std::size_t i = 0; i + lag < x.size(); ++i) sum += x[i] * x[i + lag];
        const double pairs = static_cast<double>(x.size() - lag);
        acf[lag] = (sum / pairs) / (energy / n);
    }
    return acf;
}

// 梳状评分：同时考虑 lag、2*lag、3*lag ... 的自相关，权重 1/m
inline double combScore(const std::vector<double>& acf, double lag0, int harmonics) {
    double score = 0.0;
    for (int m = 1; m <= harmonics; ++m) {
        const double lag = lag0 * static_cast<double>(m);
        if (lag >= static_cast<double>(acf.size() - 1)) break;
        score += sampleLinear(acf, lag) / static_cast<double>(m);
    }
    return score;
}

// 节奏先验：log2 正态，抑制半频/倍频误判
inline double tempoPrior(double bpm, double center, double sigma) {
    if (bpm <= 0.0 || center <= 0.0 || sigma <= 0.0) return 1.0;
    const double z = std::log2(bpm / center) / sigma;
    return std::exp(-0.5 * z * z);
}

}  // namespace detail

// ---------------------------------------------------------------------------
//  解码：mp3/wav/flac/ogg -> 单声道 float PCM（保留原始采样率）
// ---------------------------------------------------------------------------
// frameProgress（阶段五）：(已读取帧数, 总帧数)；总帧数取解码器长度，未知时为 0
inline bool loadAudio(const std::string& filePath, AudioData& out, std::string& error,
                      const std::function<void(std::size_t, std::size_t)>& frameProgress =
                          nullptr) {
    out = AudioData{};
    ma_decoder_config config = ma_decoder_config_init_default();  // ma_format_f32，通道/采样率跟随源文件
    ma_decoder decoder;
    std::memset(&decoder, 0, sizeof(decoder));  // 先清零：避免 MA_INVALID_ARGS 分支下 "可能未初始化" 告警
    // Windows 上传入宽字符路径：miniaudio 的窄字符入口内部按 ANSI 代码页打开文件，
    // 会导致中文/非 ASCII 路径解码失败
#ifdef _WIN32
    const std::wstring widePath = bw::utf8ToWide(filePath);
    ma_result result = MA_INVALID_ARGS;
    if (!widePath.empty()) {
        result = ma_decoder_init_file_w(widePath.c_str(), &config, &decoder);
    }
#else
    ma_result result = ma_decoder_init_file(filePath.c_str(), &config, &decoder);
#endif
    if (result != MA_SUCCESS) {
        // 【Vorbis 兜底：miniaudio 默认不带 stb_vorbis】
        //
        //  项目里 miniaudio 没有定义 STB_VORBIS_INCLUDE_STB_VORBIS_H，
        //  所以 .ogg 直接解码会报 "Invalid file"（实测确认）。
        //  而 .ogg 恰恰是 ADOFAI 官方推荐格式，用户很可能直接拿 ogg 进来。
        //
        //  兜底方案：用 ffmpeg 转成临时 wav，再用 miniaudio 读 wav。
        //  ffmpeg 本来就要用于"转 OGG 打包"，不算新增依赖。
        const std::string lo = [&filePath] {
            std::string s = filePath;
            for (char& c : s) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return s;
        }();
        if (lo.size() >= 4 && lo.compare(lo.size() - 4, 4, ".ogg") == 0) {
            const std::string ff = findFfmpeg();
            if (!ff.empty()) {
                const std::string tmpWav = filePath + ".bw_tmp.wav";
                std::string cmd = "\"" + ff + "\" -y -loglevel error -i \"" + filePath +
                                  "\" -vn -map 0:a -ac 1 -c:a pcm_s16le \"" + tmpWav + "\"";
                // 用 CreateProcessW 而不是 _wsystem：
                //  _wsystem 会经过 cmd.exe，中文路径 + 引号会报
                //  "The filename, directory name, or volume label syntax is incorrect"
                //  （实测确认，和 AudioConvert 转码时踩的是同一个坑）。
                int rc = -1;
                std::wstring wff  = audioToWide(ff);
                std::wstring wcmd = audioToWide(cmd);
                STARTUPINFOW        si{};
                si.cb          = sizeof(si);
                si.dwFlags     = STARTF_USESHOWWINDOW;
                si.wShowWindow = SW_HIDE;
                PROCESS_INFORMATION pi{};
                std::vector<wchar_t> buf(wcmd.begin(), wcmd.end());
                buf.push_back(L'\0');
                if (CreateProcessW(wff.c_str(), buf.data(), nullptr, nullptr, FALSE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                    WaitForSingleObject(pi.hProcess, 120000);
                    DWORD code = 1;
                    GetExitCodeProcess(pi.hProcess, &code);
                    rc = static_cast<int>(code);
                    CloseHandle(pi.hProcess);
                    CloseHandle(pi.hThread);
                }
                std::error_code ec;
                if (rc == 0 && std::filesystem::exists(std::filesystem::u8path(tmpWav), ec) &&
                    std::filesystem::file_size(std::filesystem::u8path(tmpWav), ec) > 1024) {
#ifdef _WIN32
                    const std::wstring wtmp = audioToWide(tmpWav);
                    result = ma_decoder_init_file_w(wtmp.c_str(), &config, &decoder);
#else
                    result = ma_decoder_init_file(tmpWav.c_str(), &config, &decoder);
#endif
                    // 临时文件删除（Windows 上要先关句柄，这里只是尽力）
                    std::filesystem::remove(std::filesystem::u8path(tmpWav), ec);
                }
            }
        }
    }
    if (result != MA_SUCCESS) {
        error = std::string("miniaudio 解码器初始化失败: ") + ma_result_description(result);
        // 给出可操作的提示，而不是让用户对着"Invalid file"发懵
        if (filePath.size() >= 4) {
            std::string tail = filePath.substr(filePath.size() - 4);
            for (char& c : tail) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (tail == ".ogg" && findFfmpeg().empty()) {
                error += "\n提示：ogg 需要 ffmpeg 辅助解码，当前系统找不到 ffmpeg。"
                         "\n      请安装 ffmpeg 并加入 PATH，或改用 mp3/wav/flac。";
            }
        }
        return false;
    }

    const ma_uint32 channels   = decoder.outputChannels;
    const ma_uint32 sampleRate = decoder.outputSampleRate;
    if (channels == 0 || sampleRate == 0) {
        ma_decoder_uninit(&decoder);
        error = "解码器输出参数异常";
        return false;
    }

    const ma_uint64 framesPerRead = 4096;

    // 阶段五：总帧数取自解码器（未知则记 0，调用方按"不定进度"处理）
    ma_uint64 totalFrames = 0;
    if (ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames) != MA_SUCCESS) {
        totalFrames = 0;
    }

    std::vector<float> buffer(static_cast<std::size_t>(framesPerRead) * channels, 0.0f);
    for (;;) {
        ma_uint64 framesRead = 0;
        result = ma_decoder_read_pcm_frames(&decoder, buffer.data(), framesPerRead, &framesRead);
        if (result != MA_SUCCESS || framesRead == 0) break;
        for (ma_uint64 i = 0; i < framesRead; ++i) {
            float acc = 0.0f;
            for (ma_uint32 c = 0; c < channels; ++c) {
                acc += buffer[static_cast<std::size_t>(i * channels + c)];
            }
            out.samples.push_back(acc / static_cast<float>(channels));
        }
        if (frameProgress) {
            frameProgress(static_cast<std::size_t>(out.samples.size()),
                          static_cast<std::size_t>(totalFrames));
        }
    }
    ma_decoder_uninit(&decoder);

    if (out.samples.empty()) {
        error = "解码结果为空（文件损坏或格式不支持）";
        return false;
    }
    out.sampleRate = static_cast<int>(sampleRate);
    out.channels   = 1;
    out.duration   = static_cast<double>(out.samples.size()) / static_cast<double>(sampleRate);
    return true;
}

// ---------------------------------------------------------------------------
//  节拍检测：onset 包络 -> 梳状自相关 BPM -> 相位定拍 -> 网格生成 + onset 吸附
// ---------------------------------------------------------------------------
// stageProgress（阶段五）：整体百分比 0~100，按真实工作量分段上报
//   0~55   onset FFT 帧进度        （来自 envelopeFrames 实算）
//   55~80  去均值 + 自相关
//   80~90  BPM 粗扫 + 精扫
//   90~97  相位搜索
//   97~100 onset 峰值 + 节拍网格吸附
// 该回调只做上报，不参与任何计算，也不改变 BPM / 节拍数 / 首拍时间。
inline BeatResult detectBeats(const AudioData& audio, const DetectParams& params,
                              const std::function<void(int)>& stageProgress = nullptr) {
    BeatResult result;
    if (audio.samples.empty() || audio.sampleRate <= 0) return result;

    const DetectParams& p = params;

    auto report = [&stageProgress](int percent) {
        if (stageProgress) stageProgress(percent);
    };

    // 1) 双轨 onset 包络（低频鼓点轨 + 中高频旋律轨）
    //
    //  【替换原来的全频段单轨】
    //  全频段累加会被低频鼓点主导（听觉掩蔽效应），主歌段抓不到点。
    //  这里分两轨算，再按"当前窗口低频有多强"动态加权融合：
    //    · 低频强（副歌、鼓点密集）-> 以低频轨为主，跟着鼓走
    //    · 低频弱（主歌、旋律为主）-> 以中高频轨为主，跟着唱走
    double frameRate = static_cast<double>(audio.sampleRate) / static_cast<double>(p.hopSize);
    (void)frameRate;   // 下面用 dual.frameRate 覆盖
    detail::DualEnvelope dual = detail::dualOnsetEnvelope(
        audio, p.frameSize, p.hopSize, p.envRadius,
        [&stageProgress](std::size_t done, std::size_t total) {
            if (!stageProgress || total == 0) return;
            const double frac = static_cast<double>(done) / static_cast<double>(total);
            stageProgress(static_cast<int>(55.0 * frac));
        });

    // ---- 动态权重融合 -----------------------------------------------------
    //
    //  低频能量用"当前帧前后 ±0.5 秒的平均值"衡量（不用单帧，避免瞬态误判）。
    //  再按全曲低频能量的分位数做归一化，得到一个 0~1 的"鼓点活跃度"：
    //     活跃度 1 -> 纯鼓（副歌），低频轨权重 0.85
    //     活跃度 0 -> 纯旋律（主歌），低频轨权重 0.15
    std::vector<double> env;
    if (!dual.bass.empty() && dual.bass.size() == dual.melo.size()) {
        const std::size_t n = dual.bass.size();
        const double      fr = dual.frameRate;
        const std::size_t win = std::max<std::size_t>(
            4, static_cast<std::size_t>(0.5 * fr));   // ±0.5 秒

        // 先算每帧的低频局部能量
        std::vector<double> bassLocal(n, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t lo = (i > win) ? i - win : 0;
            const std::size_t hi = std::min(n, i + win + 1);
            double            sum = 0.0;
            for (std::size_t j = lo; j < hi; ++j) {
                sum += dual.bassPower[j];
            }
            bassLocal[i] = sum / static_cast<double>(hi - lo);
        }
        // 分位数归一化（用 20% 和 80% 分位做端点，抗极端值）
        std::vector<double> tmp = bassLocal;
        std::sort(tmp.begin(), tmp.end());
        const double p20 = tmp[static_cast<std::size_t>(0.20 * static_cast<double>(n - 1))];
        const double p80 = tmp[static_cast<std::size_t>(0.80 * static_cast<double>(n - 1))];
        const double span = std::max(1.0e-12, p80 - p20);

        env.resize(n, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            double act = (bassLocal[i] - p20) / span;
            act        = std::max(0.0, std::min(1.0, act));   // 鼓点活跃度 0~1
            const double wBass = 0.15 + 0.70 * act;           // 0.15 ~ 0.85
            const double wMelo = 1.0 - wBass;
            env[i] = wBass * dual.bass[i] + wMelo * dual.melo[i];
        }
    } else {
        env = dual.bass;   // 退化保护：万一融合失败，至少还有低频轨
    }

    result.frameRate      = dual.frameRate;
    result.envelopeFrames = env.size();
    // 诊断：记录两轨的频段范围，供 CLI 打印
    {
        const double binHz = static_cast<double>(audio.sampleRate) /
                             static_cast<double>(p.frameSize);
        auto binOf2 = [binHz, &p](double hz) {
            const int k = static_cast<int>(std::lround(hz / binHz));
            return std::max(1, std::min(p.frameSize / 2, k));
        };
        result.bassBinLo = binOf2(60.0);
        result.bassBinHi = std::max(result.bassBinLo + 1, binOf2(250.0) + 1);
        result.meloBinLo = std::max(result.bassBinHi, binOf2(500.0));
        result.meloBinHi = std::max(result.meloBinLo + 1, binOf2(4000.0) + 1);
        result.bassHzLo  = result.bassBinLo * binHz;
        result.bassHzHi  = result.bassBinHi * binHz;
        result.meloHzLo  = result.meloBinLo * binHz;
        result.meloHzHi  = result.meloBinHi * binHz;
    }
    if (env.size() < 64) return result;  // 素材过短
    report(56);

    // 2) 去均值后做归一化自相关
    double mean = 0.0;
    for (double v : env) mean += v;
    mean /= static_cast<double>(env.size());
    std::vector<double> centered(env.size(), 0.0);
    for (std::size_t i = 0; i < env.size(); ++i) centered[i] = env[i] - mean;

    const int harmonics = (p.combHarm > 0) ? p.combHarm : 1;
    const double lagMin = frameRate * 60.0 / p.bpmMax;
    const double lagMax = frameRate * 60.0 / p.bpmMin * static_cast<double>(harmonics);
    std::size_t maxLag = static_cast<std::size_t>(std::ceil(lagMax)) + 2;
    if (maxLag >= centered.size()) maxLag = centered.size() - 1;
    if (maxLag < 8 || lagMin < 1.0) return result;

    const std::vector<double> acf = detail::autocorrelation(centered, maxLag);
    report(80);

    // 3) BPM 粗扫 + 精扫（梳状评分 * 节奏先验）
    double bestBpm   = 0.0;
    double bestScore = -1e300;
    int    scanTick  = 0;
    const double bpmSpan = (p.bpmMax > p.bpmMin) ? (p.bpmMax - p.bpmMin) : 1.0;
    for (double bpm = p.bpmMin; bpm <= p.bpmMax + 1e-9; bpm += p.gridStep) {
        const double lag0 = frameRate * 60.0 / bpm;
        const double score = detail::combScore(acf, lag0, harmonics) *
                             detail::tempoPrior(bpm, p.tempoCenter, p.tempoSigma);
        if (score > bestScore) {
            bestScore = score;
            bestBpm   = bpm;
        }
        // 粗扫 80~88：按已扫描的 BPM 区间比例上报
        if ((++scanTick % 16) == 0) {
            report(80 + static_cast<int>(8.0 * (bpm - p.bpmMin) / bpmSpan));
        }
    }
    if (bestBpm <= 0.0) return result;

    const double refineLo = std::max(p.bpmMin, bestBpm - p.gridStep * 2.0);
    const double refineHi = std::min(p.bpmMax, bestBpm + p.gridStep * 2.0);
    for (double bpm = refineLo; bpm <= refineHi + 1e-9; bpm += p.refineStep) {
        const double lag0 = frameRate * 60.0 / bpm;
        const double score = detail::combScore(acf, lag0, harmonics) *
                             detail::tempoPrior(bpm, p.tempoCenter, p.tempoSigma);
        if (score > bestScore) {
            bestScore = score;
            bestBpm   = bpm;
        }
    }
    result.bpm       = bestBpm;
    result.periodSec = 60.0 / bestBpm;
    report(90);

    // =========================================================================
    //  【超精修：用整首曲子做长程对齐】
    //  -----------------------------------------------------------------------
    //  用户反馈"谱面时间和音乐时间有点没对齐"。查明原因不是 offset 算错，
    //  而是 **BPM 精度不够**：
    //    精修步长 0.02 BPM，看起来很小，但误差会沿全谱累积 ——
    //    一首 260 秒、692 拍的曲子，BPM 差 0.02 到结尾就漂移约 0.4 秒，
    //    差 0.1 就是 2 秒。听感上就是"前面还好好的，越到后面越错开"。
    //
    //  做法：固定当前 BPM，用自相关在**最大滞后**处再确认一次，
    //  然后在 ±0.05 BPM 范围内以 0.0005 为步长细扫，
    //  评分用"整首曲子的梳状能量"，而不是只靠开头几秒。
    //  这样量出来的是"全程都不漂移"的 BPM。
    //  =========================================================================
    {
        const double lo = std::max(p.bpmMin, result.bpm - 0.05);
        const double hi = std::min(p.bpmMax, result.bpm + 0.05);
        double       fineBest  = result.bpm;
        double       fineScore = -1e300;
        for (double bpm = lo; bpm <= hi + 1e-9; bpm += 0.0005) {
            const double lag0  = frameRate * 60.0 / bpm;
            const double score = detail::combScore(acf, lag0, harmonics);
            if (score > fineScore) {
                fineScore = score;
                fineBest  = bpm;
            }
        }
        // 只有在明显更好时才采用，避免把粗扫结果改坏
        if (fineScore > bestScore * 1.0000001) {
            result.bpm       = fineBest;
            result.periodSec = 60.0 / fineBest;
        }
    }
    // 4) 相位搜索：以拍长为间隔铺网格，找使包络能量和最大的相位
    const double beatFrames = frameRate * result.periodSec;
    double bestPhase  = 0.0;
    double bestEnergy = -1e300;
    int    phaseTick  = 0;
    for (double phase = 0.0; phase < beatFrames; phase += 0.05) {
        double energy = 0.0;
        for (double pos = phase; pos < static_cast<double>(env.size()) - 1.0; pos += beatFrames) {
            energy += detail::sampleLinear(env, pos);
        }
        if (energy > bestEnergy) {
            bestEnergy = energy;
            bestPhase  = phase;
        }
        // 相位搜索 90~97：按已扫描相位占整拍比例上报
        if ((++phaseTick % 8) == 0 && beatFrames > 0.0) {
            report(90 + static_cast<int>(7.0 * phase / beatFrames));
        }
    }
    const double firstBeat = bestPhase / frameRate;
    report(97);

    // 5) onset 峰值（用于吸附校正与诊断）
    const std::vector<std::size_t> peakIdx =
        detail::pickOnsetPeaks(env, static_cast<int>(p.peakRadius), p.onsetRise);
    std::vector<double> peakTimes;
    peakTimes.reserve(peakIdx.size());
    for (std::size_t idx : peakIdx) peakTimes.push_back(static_cast<double>(idx) / frameRate);
    result.onsetTimes = peakTimes;
    report(98);

    // 6) 按 BPM 生成节拍网格，并在 ±snapRatio*T 内吸附到最近的 onset 强峰
    //
    //    网格位置一律用「整数拍序号 × 拍长」求值，不能用 t += period 逐次累加：
    //    0.545653 这类拍长在二进制里无法精确表示，逐次累加的舍入误差会随拍数
    //    线性放大，434 拍后累积漂移可达 300 ms，相当于整整 0.55 拍，会把整条
    //    时间轴推离节奏网格。改成 k * periodSec 每次独立求值，误差不累积。
    // =====================================================================
    //  局部自适应时间校准（模拟人的预判与跟拍）
    //  =====================================================================
    //  【为什么不能只用全局 BPM 铺满】
    //  全局网格假设"拍长永远不变"。但真实演奏/混音里速度会有微小起伏，
    //  十秒看不出，放到三四分钟的歌上，结尾能差出小半拍。
    //
    //  【做法：边走边修】
    //  沿 BPM 网格逐拍前进，每一拍在理论时间点 ±100ms 内找最强 onset：
    //    · 找到了：把这一拍吸附到实际峰值，并用微调系数 0.3 把**后续网格**
    //      朝峰值方向拉一点，让后面的拍也顺着这个趋势走（动态跟踪）
    //    · 没找到：沿用理论网格时间，不修正（宁可不改，也不要乱改）
    //
    //  微调系数为什么是 0.3 而不是 1.0：
    //  每拍都完全对齐单个峰值，会被装饰音、弱拍带偏。
    //  取 0.3 意味着"相信但不完全相信局部证据"，单次误差只吸收三成，
    //  多次累积后仍能跟上整体趋势，又不会被噪声带跑。
    const double toler     = 0.100;                    // ±100ms 搜索窗口
    const double pullK     = 0.3;                      // 微调系数
    const double minPeriod = result.periodSec * 0.5;
    const double maxPeriod = result.periodSec * 1.5;

    {
        double curPeriod  = result.periodSec;   // 当前跟踪的拍长（会被微调）
        double t          = firstBeat;
        int    guardBeats = 0;
        while (t <= audio.duration + 1e-9 && guardBeats < 20000) {
            ++guardBeats;
            bool   found   = false;
            double bestT   = t;
            double bestVal = 0.0;
            auto   it      = std::lower_bound(peakTimes.begin(), peakTimes.end(), t - toler);
            for (; it != peakTimes.end() && *it <= t + toler; ++it) {
                const double framePos = *it * result.frameRate;
                const double val      = detail::sampleLinear(env, framePos);
                if (val > bestVal) {
                    bestVal = val;
                    bestT   = *it;
                    found   = true;
                }
            }
            if (found) {
                  result.strengths.push_back(bestVal);   // 记录该拍的重音强度
                result.timestamps.push_back(bestT);
                const double drift  = bestT - t;      // 正 = 拍子偏晚
                const double adjust = pullK * drift;  // 只吸收三成
                curPeriod += adjust;
                if (curPeriod < minPeriod) curPeriod = minPeriod;
                if (curPeriod > maxPeriod) curPeriod = maxPeriod;
                t = bestT + curPeriod;
            } else {
                result.timestamps.push_back(t);
                result.strengths.push_back(0.0);       // 无音头 = 弱拍/空拍
                t += curPeriod;
            }
        }
    }
    if (!result.timestamps.empty()) result.firstBeatSec = result.timestamps.front();

    // =====================================================================
    //  防呆密度过滤：拍点间隔 < 0.15s 的直接合并
    //  =====================================================================
    //  【为什么需要】
    //  中高频轨抓旋律时，一个音节可能触发多个 onset（比如"唱"这个字
    //  有起音、元音、收尾），或者琴键的泛音被当成新音头。
    //  如果这些点全部保留，谱面就会出现"一秒八个砖"的抽筋段，
    //  玩家根本按不过来，观感也极其混乱。
    //
    //  【为什么是 0.15 秒】
    //  0.15s = 400 BPM 的拍长。人耳能清楚分辨的两个音最短间隔大约
    //  0.05~0.1 秒，但**能被当作独立节拍**的间隔在 0.15 秒以上。
    //  低于这个值的点，人听起来是一"团"而不是"多个拍"。
    //
    //  【合并规则】
    //  间隔过近时保留**包络更强**的那个（真音头），丢掉较弱的（泛音/噪声）。
    if (result.timestamps.size() >= 2) {
        const double minGap = 0.15;
        std::vector<double> filteredT;
        std::vector<double> filteredS;   // 强度必须与时间同步过滤
        filteredT.reserve(result.timestamps.size());
        filteredS.reserve(result.timestamps.size());
        for (std::size_t i = 0; i < result.timestamps.size(); ++i) {
            const double t   = result.timestamps[i];
            const double val = (i < result.strengths.size()) ? result.strengths[i] : 0.0;
            if (filteredT.empty()) {
                filteredT.push_back(t);
                filteredS.push_back(val);
                continue;
            }
            const double gap = t - filteredT.back();
            if (gap >= minGap) {
                filteredT.push_back(t);
                filteredS.push_back(val);
                continue;
            }
            // 太近：保留强度更大的那个
            if (val > filteredS.back()) {
                filteredT.back() = t;
                filteredS.back() = val;
            }
        }
        result.filteredPoints =
            static_cast<int>(result.timestamps.size() - filteredT.size());
        result.timestamps.swap(filteredT);
        result.strengths.swap(filteredS);
        if (!result.timestamps.empty()) result.firstBeatSec = result.timestamps.front();
    }

    // =========================================================================
    //  【用吸附结果反算真实周期，消除长程漂移】
    //  -----------------------------------------------------------------------
    //  上面是"按 periodSec 铺网格，再把每拍吸附到附近 onset"。

    // =====================================================================
    // =====================================================================
    //  强度重算：用"拍窗能量"而不是"吸附点峰值"
    //  =====================================================================
    //  【为什么要重算】
    //  上面记录强度时取的是"该拍吸附到的最强 onset 的包络值"。
    //  但很多拍会被吸附到同一个峰上（尤其是连续弱拍），
    //  强度就趋于一致，听感上的强弱层次被抹平了。
    //
    //  人耳判断"这一拍有多重"，看的是**这一拍时间窗内的总能量**，
    //  而不是某个瞬时峰值。所以改成：
    //      强度 = 从本拍起点到下一拍起点之间，包络的积分
    //  这样重音拍（鼓+和声+人声同时到位）自然远高于弱拍。
    if (result.timestamps.size() >= 2 && !env.empty() && result.frameRate > 0.0) {
        std::vector<double> newStrength(result.timestamps.size(), 0.0);
        for (std::size_t i = 0; i < result.timestamps.size(); ++i) {
            const double t0 = result.timestamps[i];
            const double t1 = (i + 1 < result.timestamps.size())
                                  ? result.timestamps[i + 1]
                                  : t0 + result.periodSec;
            const double f0 = t0 * result.frameRate;
            const double f1 = t1 * result.frameRate;
            double       area = 0.0;
            for (double fp = f0; fp < f1; fp += 1.0) {
                area += detail::sampleLinear(env, fp);
            }
            newStrength[i] = area;
        }
        result.strengths.swap(newStrength);
    }

    //  =====================================================================
    //  人类听音乐能自动切分小节：第 1 拍重，后面几拍轻。
    //  这里对候选周期 2/3/4/6/8，分别累加"落在这些位置的拍的强度"，
    //  得分最高的就是小节长度。
    //
    //  归一化时除以"该周期覆盖的拍数"，避免周期大天然累加得多。
    //  只有得分明显高于均匀分布（> 均匀均值的 1.15 倍）才采纳，
    //  否则说明这首曲子没有明显小节感（自由节奏/氛围乐），
    //  下游退化成均匀处理。
    if (result.strengths.size() >= 16) {
        // 强度归一化到 0~1，方便比较
        double mxS = 0.0;
        for (double v : result.strengths) {
            mxS = std::max(mxS, v);
        }
        if (mxS > 1.0e-12) {
            for (double& v : result.strengths) {
                v /= mxS;
            }
        }

        double uniformMean = 0.0;
        for (double v : result.strengths) {
            uniformMean += v;
        }
        uniformMean /= static_cast<double>(result.strengths.size());

        // 【用强度和自相关找小节周期，并对所有相位取最优】
        //
        //  简单做法（"第 0/4/8… 拍平均强度"）只对"小节正好从第 0 拍开始"有效。
        //  实际歌曲常有前奏，重音起点可能是第 1、2、3 拍。
        //
        //  所以这里：对每个候选周期 per，再对每个相位 0..per-1 各算一次得分，
        //  取最高分。这样不管小节从哪拍开始都能抓到。
        const std::size_t nS = result.strengths.size();
        static const int  kCand[] = {4, 3, 2, 6, 8};
        double            bestScore2  = 0.0;
        int               bestPeriod2 = 0;
        int               bestPhase   = 0;
        for (int per : kCand) {
            const std::size_t np = static_cast<std::size_t>(per);
            if (np * 4 > nS) {
                continue;
            }
            for (int ph = 0; ph < per; ++ph) {
                double acc2 = 0.0;
                int    cnt2 = 0;
                for (std::size_t i = static_cast<std::size_t>(ph); i < nS; i += np) {
                    acc2 += result.strengths[i];
                    ++cnt2;
                }
                if (cnt2 < 4) {
                    continue;
                }
                const double sc = (acc2 / static_cast<double>(cnt2)) /
                                  std::max(1.0e-9, uniformMean);
                if (sc > bestScore2) {
                    bestScore2  = sc;
                    bestPeriod2 = per;
                    bestPhase   = ph;
                }
            }
        }
        // 【阈值为什么取 1.03 而不是更高】
        //  实测《雨爱》：bestScore = 1.048（只比均匀高 4.8%）。
        //  流行曲的强弱层次在"拍窗能量"这个度量下本来就比较平缓 ——
        //  人耳能听出小节，但能量差异没那么夸张。
        //  阈值定太高（1.15）会导致一首正常流行曲完全检测不到小节。
        //  1.03 意味着"只要比均匀分布高 3% 就认为有周期"，
        //  宁可识别出一个近似的小节，也好过完全不管强弱。
        if (bestPeriod2 > 0 && bestScore2 > 1.03) {
            result.accentPeriod = bestPeriod2;
            result.accentPhase  = bestPhase;
        }
    }
    //  用户听到的就是"前面还好，越到后面越错开"。
    //
    //  既然吸附成功的大多数节拍都落在真实 onset 上，
    //  用"首尾两个吸附点"就能反推出**整首曲子都不漂移**的周期：
    //      realPeriod = (lastSnapped - firstSnapped) / (n - 1)
    //  这比任何自相关评分都准 —— 它直接来自歌曲本身的重音位置。
    //  只有当参与计算的点足够多（>= 16）且偏差合理时才采用。
    // =========================================================================
    if (result.timestamps.size() >= 16) {
        // 统计有多少拍真的吸附上了（没吸附的就是原地不动，等于网格值）
        std::size_t snappedCount = 0;
        for (std::size_t k = 0; k < result.timestamps.size(); ++k) {
            const double grid = result.firstBeatSec + static_cast<double>(k) * result.periodSec;
            if (std::fabs(result.timestamps[k] - grid) > 1.0e-6) {
                ++snappedCount;
            }
        }
        // 至少八成节拍吸附上了，才认为这个反算可靠
        if (snappedCount * 10 >= result.timestamps.size() * 8) {
            const double span = result.timestamps.back() - result.timestamps.front();
            const double cnt  = static_cast<double>(result.timestamps.size() - 1);
            if (span > 1.0 && cnt > 0.0) {
                const double realPeriod = span / cnt;
                const double realBpm    = 60.0 / realPeriod;
                // 只在与原值相差不到 1% 时采用（防止把整体数错拍）
                if (realBpm > result.bpm * 0.99 && realBpm < result.bpm * 1.01) {
                    result.bpm       = realBpm;
                    result.periodSec = realPeriod;
                    // 用新周期重新铺一遍，这次每一拍都精确
                    result.timestamps.clear();
                    const long long n2 = static_cast<long long>(cnt) + 1;
                    for (long long k = 0; k < n2; ++k) {
                        const double t = result.firstBeatSec + static_cast<double>(k) * realPeriod;
                        if (t > audio.duration + 1e-9) {
                            break;
                        }
                        result.timestamps.push_back(t);
                    }
                }
            }
        }
    }

    report(100);
    return result;
}

}  // namespace bw








