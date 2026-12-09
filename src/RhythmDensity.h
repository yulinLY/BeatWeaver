// ============================================================================
//  RhythmDensity.h  -  节奏密度分析（人声段按音节 / 纯音乐段按音符）
//  ---------------------------------------------------------------------------
//  【要解决什么】
//  现有节拍检测只输出"每拍一个节拍点"（BPM 网格），实测：
//      检测到 onset 强峰 1044 个，但只用了 434 个节拍点
//  也就是说超过一半的音符 / 音节信息被丢弃了，谱面密度被 BPM 网格锁死，
//  不管这首歌是人声慢歌还是密集的纯音乐，砖块密度都一样。
//
//  用户要求：
//      有歌词的音乐，每个音节算一个（中文一个字就是一个音节）
//      纯音乐，每个音符算一次
//
//  【怎么实现（能量峰版本）】
//  真正的音节切分需要人声分离 + 音素识别，本版本用能量特征近似：
//
//    1) 分段：把整首歌切成短窗口（默认 2 秒），逐段判断"人声主导"还是"乐器主导"
//    2) 人声判据（经验特征）：
//         - 能量集中在 300~3400 Hz（人声基频与共振峰区间）
//         - 低频（<150 Hz）与高频（>6 kHz）占比低（鼓与小镲少）
//         - 频谱包络起伏平缓（人声是连续发声，不像打击乐那样突刺）
//    3) 人声段：用较小的峰间距阈值 + 中等能量阈值，捕捉每个音节的起音
//       纯音乐段：用较大的峰间距阈值 + 高能量阈值，捕捉每个音符的起音
//    4) 输出"节奏点"序列：比 BPM 网格更密，且密度随段落类型变化
//
//  【与现有流程的关系】
//  本模块独立，默认不启用。通过 ChartConfig 的节奏模式开关使用：
//    rhythmMode = 1 时，ChartBuilder 用节奏点替代节拍点，
//    砖块密度跟随音频内容而不是固定 BPM 网格。
// ============================================================================
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include "AudioCore.h"

namespace bw {

// ---------------------------------------------------------------------------
//  节奏分析参数
// ---------------------------------------------------------------------------
struct RhythmParams {
    // ---- 分段 ----
    double segmentSec     = 2.0;   // 每个分析窗口的时长（秒）
    double hopSec         = 1.0;   // 窗口滑动步长（秒）

    // ---- 人声/乐器判定（频带能量占比）----
    //
    //  【阈值怎么定的】实测本曲全曲频带占比：低频 20.9% / 中频 44.5% / 高频 17.3%。
    //  早期把"中频 >= 45%"当作人声门槛，结果全曲几乎都判成乐器
    //  （44.5% 正好卡在门槛之下），人声/乐器两类的节奏密度几乎没差别
    //  （3.25 vs 2.88 个/秒）。
    //  改为"相对基准"的判据：中频占比高于全曲均值即倾向人声，低于则倾向乐器。
    //  这样对整体音色不同的曲目也能自适应。
    double voiceLowHz     = 300.0;   // 人声区间下界
    double voiceHighHz    = 3400.0;  // 人声区间上界
    double bassHz         = 150.0;   // 低频（鼓）上界
    double trebleHz       = 6000.0;  // 高频（小镲）下界
    double voiceBassMax   = 0.30;    // 人声段：低频占比上限
    double voiceTrebleMax = 0.22;    // 人声段：高频占比上限
    double voiceMidMin    = 0.42;    // 人声段：中频占比下限（相对全局自适应修正）

    // ---- 峰值检测 ----
    //  实测：阈值 0.8/1.2 时节奏点只有 623 个，且出现 9.9 秒的空档（漏检严重）。
    //  降低阈值后能捕捉更多音节/音符起音。
    double voiceMinGapSec = 0.09;    // 人声段：相邻音节最小间隔（约 11 Hz 音节率）
    double musicMinGapSec = 0.11;    // 纯音乐段：相邻音符最小间隔
    double voiceThreshold = 0.45;    // 人声段峰值阈值（相对段内均值，标准差倍数）
    double musicThreshold = 0.70;    // 纯音乐段峰值阈值
};

// ---------------------------------------------------------------------------
//  分析结果
// ---------------------------------------------------------------------------
struct RhythmSegment {
    double startSec = 0.0;
    double endSec   = 0.0;
    bool   isVoice  = false;   // true = 人声段（按音节），false = 乐器段（按音符）
    double voiceScore = 0.0;   // 人声置信度（0~1，仅诊断用）
    int    pointCount = 0;     // 该段内的节奏点数
};

struct RhythmResult {
    std::vector<double>       points;      // 节奏点时间戳（秒），已排序去重
    std::vector<RhythmSegment> segments;   // 分段信息（诊断 / 报告用）
    double voiceRatio  = 0.0;              // 人声段时长占比
    double avgDensity  = 0.0;              // 平均每秒节奏点数
    double peakDensity = 0.0;              // 最密处的每秒节奏点数
    int    voiceSegments = 0;
    int    musicSegments = 0;
};

namespace rhythm_detail {

// 对一帧做频带能量统计（复用 AudioCore 的 FFT）
struct BandEnergy {
    double total  = 0.0;
    double bass   = 0.0;   // < bassHz
    double mid    = 0.0;   // voiceLowHz ~ voiceHighHz
    double treble = 0.0;   // > trebleHz
};

inline BandEnergy analyzeBand(const std::vector<double>& re,
                              const std::vector<double>& im,
                              int frameSize, int sampleRate,
                              const RhythmParams& p) {
    BandEnergy be;
    const int half = frameSize / 2;
    const double binHz = static_cast<double>(sampleRate) / static_cast<double>(frameSize);
    for (int k = 1; k <= half; ++k) {
        const double mag = std::sqrt(re[static_cast<std::size_t>(k)] *
                                     re[static_cast<std::size_t>(k)] +
                                     im[static_cast<std::size_t>(k)] *
                                     im[static_cast<std::size_t>(k)]);
        const double hz = static_cast<double>(k) * binHz;
        be.total += mag;
        if (hz < p.bassHz) {
            be.bass += mag;
        } else if (hz >= p.voiceLowHz && hz <= p.voiceHighHz) {
            be.mid += mag;
        } else if (hz > p.trebleHz) {
            be.treble += mag;
        }
    }
    return be;
}

}  // namespace rhythm_detail

// ---------------------------------------------------------------------------
//  主入口：分析节奏点
// ---------------------------------------------------------------------------
//  思路：
//    1) 用与 onsetEnvelope 相同的方式算逐帧频谱通量（能量起伏）
//    2) 每 segmentSec 的窗口统计频带占比，判定人声/乐器
//    3) 在每个窗口内按对应阈值挑峰值，合并后去重
inline RhythmResult analyzeRhythm(const AudioData& audio, const RhythmParams& params) {
    RhythmResult res;
    const std::size_t total = audio.samples.size();
    if (total < 4096 || audio.sampleRate <= 0) {
        return res;
    }

    const int          frameSize = 2048;
    const int          hopSize   = 512;
    const double       frameRate = static_cast<double>(audio.sampleRate) / hopSize;
    const std::size_t  frames    = (total - frameSize) / hopSize + 1;
    if (frames < 4) {
        return res;
    }

    // 汉宁窗
    std::vector<double> window(static_cast<std::size_t>(frameSize), 0.0);
    for (int i = 0; i < frameSize; ++i) {
        window[static_cast<std::size_t>(i)] =
            0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * static_cast<double>(i) /
                                 static_cast<double>(frameSize - 1));
    }

    // 逐帧：频谱通量 + 频带能量
    std::vector<double>               flux(frames, 0.0);
    std::vector<rhythm_detail::BandEnergy> bands(frames);

    std::vector<double> re(static_cast<std::size_t>(frameSize), 0.0);
    std::vector<double> im(static_cast<std::size_t>(frameSize), 0.0);
    std::vector<double> prevMag(static_cast<std::size_t>(frameSize / 2 + 1), 0.0);
    std::vector<double> mag(static_cast<std::size_t>(frameSize / 2 + 1), 0.0);

    for (std::size_t f = 0; f < frames; ++f) {
        const std::size_t offset = f * static_cast<std::size_t>(hopSize);
        for (int i = 0; i < frameSize; ++i) {
            re[static_cast<std::size_t>(i)] =
                static_cast<double>(audio.samples[offset + static_cast<std::size_t>(i)]) *
                window[static_cast<std::size_t>(i)];
            im[static_cast<std::size_t>(i)] = 0.0;
        }
        detail::fft(re, im);

        double fl = 0.0;
        for (int k = 1; k <= frameSize / 2; ++k) {
            const std::size_t kk = static_cast<std::size_t>(k);
            mag[kk] = std::sqrt(re[kk] * re[kk] + im[kk] * im[kk]);
            const double d = mag[kk] - prevMag[kk];
            if (d > 0.0) {
                fl += d;
            }
            prevMag[kk] = mag[kk];
        }
        flux[f]  = fl;
        bands[f] = rhythm_detail::analyzeBand(re, im, frameSize, audio.sampleRate, params);
    }

    // log 压缩
    for (double& v : flux) {
        v = std::log1p(v);
    }

    // ---- 分段判定 ----
    const std::size_t segFrames = std::max<std::size_t>(8, static_cast<std::size_t>(
                                                       params.segmentSec * frameRate));
    const std::size_t hopFrames = std::max<std::size_t>(1, static_cast<std::size_t>(
                                                       params.hopSec * frameRate));

    std::vector<int>    voiceFlag(frames, 0);
    std::vector<double> voiceScore(frames, 0.0);

    // ---- 全局频带基线：让判据对"整体音色不同的曲目"自适应 ----
    //   先用全曲平均中频占比作为基准，段内中频占比高于基准 -> 倾向人声。
    //   这样慢板抒情歌（中频高）与重鼓点纯音乐（低频高）都能正确区分。
    double globalMid = 0.0;
    {
        double st = 0.0, sm = 0.0;
        for (std::size_t f = 0; f < frames; ++f) {
            st += bands[f].total;
            sm += bands[f].mid;
        }
        globalMid = (st > 1.0e-9) ? (sm / st) : 0.45;
    }
    // 相对基准：中频占比需高出全局 5% 才算"人声倾向"
    const double midThreshold = std::max(params.voiceMidMin, globalMid * 1.05);

    for (std::size_t start = 0; start + segFrames <= frames; start += hopFrames) {
        double sumTotal = 0.0, sumBass = 0.0, sumMid = 0.0, sumTreble = 0.0;
        for (std::size_t f = start; f < start + segFrames; ++f) {
            sumTotal  += bands[f].total;
            sumBass   += bands[f].bass;
            sumMid    += bands[f].mid;
            sumTreble += bands[f].treble;
        }
        if (sumTotal <= 1.0e-9) {
            continue;
        }
        const double bassR   = sumBass / sumTotal;
        const double midR    = sumMid / sumTotal;
        const double trebleR = sumTreble / sumTotal;

        // 人声判据：中频占比高于全局基准、低频与高频占比低
        const bool voice = (midR >= midThreshold) && (bassR <= params.voiceBassMax) &&
                           (trebleR <= params.voiceTrebleMax);
        // 置信度：中频相对基准的超出量
        const double score = std::max(0.0, std::min(1.0, (midR - globalMid) / 0.15));

        for (std::size_t f = start; f < start + segFrames; ++f) {
            voiceFlag[f]  = voice ? 1 : 0;
            voiceScore[f] = score;
        }
    }

    // ---- 逐段挑峰 ----
    // 段内标准化，再按阈值挑局部极大值，配合最小间隔约束
    std::vector<double> picked(frames, 0.0);

    auto pickInRange = [&](std::size_t lo, std::size_t hi, bool voice) {
        if (lo >= hi) {
            return;
        }
        // 段内均值 / 标准差
        double sum = 0.0;
        for (std::size_t f = lo; f < hi; ++f) {
            sum += flux[f];
        }
        const double mean = sum / static_cast<double>(hi - lo);
        double       var  = 0.0;
        for (std::size_t f = lo; f < hi; ++f) {
            const double d = flux[f] - mean;
            var += d * d;
        }
        var = std::sqrt(var / static_cast<double>(hi - lo));
        if (var < 1.0e-12) {
            return;
        }

        const double thresh  = voice ? params.voiceThreshold : params.musicThreshold;
        const double minGapF = (voice ? params.voiceMinGapSec : params.musicMinGapSec) *
                               frameRate;

        // 段内最大通量：用于"间隔过大时降低门槛补漏"
        double maxFlux = 0.0;
        for (std::size_t f = lo; f < hi; ++f) {
            maxFlux = std::max(maxFlux, flux[f]);
        }
        const double weakThresh = thresh * 0.35;   // 补漏用的松弛门槛

        std::size_t lastPick = 0;
        bool        hasLast  = false;
        for (std::size_t f = lo + 1; f + 1 < hi; ++f) {
            const double z = (flux[f] - mean) / var;
            // 局部极大
            if (flux[f] < flux[f - 1] || flux[f] < flux[f + 1]) {
                continue;
            }
            // 距上次取点已超过 minGap 的 3 倍时，放宽门槛补一个点，
            // 避免人声拖长段出现数秒空档（实测最长 9.7 秒无节奏点）。
            bool accept = false;
            if (z >= thresh) {
                accept = true;
            } else if (z >= weakThresh) {
                if (!hasLast) {
                    accept = true;
                } else if (static_cast<double>(f - lastPick) > minGapF * 3.0) {
                    accept = true;
                }
            }
            if (!accept) {
                continue;
            }
            if (hasLast && static_cast<double>(f - lastPick) < minGapF) {
                // 太近：保留更强的那个
                if (flux[f] > flux[lastPick]) {
                    picked[lastPick] = 0.0;
                    picked[f]        = z;
                    lastPick         = f;
                }
                continue;
            }
            picked[f] = z;
            lastPick  = f;
            hasLast   = true;
        }
        (void)maxFlux;
    };

    // 按 voiceFlag 变化切分连续区间，逐区间挑峰
    std::size_t segStart = 0;
    for (std::size_t f = 1; f <= frames; ++f) {
        const bool boundary = (f == frames) || (voiceFlag[f] != voiceFlag[segStart]);
        if (!boundary) {
            continue;
        }
        pickInRange(segStart, f, voiceFlag[segStart] != 0);
        segStart = f;
    }

    // ---- 汇总 ----
    for (std::size_t f = 0; f < frames; ++f) {
        if (picked[f] > 0.0) {
            res.points.push_back(static_cast<double>(f) / frameRate);
        }
    }
    std::sort(res.points.begin(), res.points.end());

    // ---- 大空档兜底：用人声/乐器的典型间隔插点 ----
    //
    //  实测：人声拖长的尾奏段里 flux 信号很弱，会出现 8~10 秒完全没有节奏点的
    //  空档（本曲 227~236.8 s 空档 9.7 秒）。谱面在这段会变成一条什么都没有的
    //  长直线，观感上像音乐断了。
    //  处理：任何超过 gapFillSec 的空档，按【该处所属段】的典型间隔等距补点。
    //  这样补出来的是"节奏感的延续"，而不是凭空插入。
    if (!res.points.empty()) {
        std::vector<double> filled;
        filled.reserve(res.points.size() * 2);
        const double        gapFillSec = 1.2;

        auto isVoiceAt = [&](double t) -> bool {
            const std::size_t f = std::min<std::size_t>(
                frames - 1, static_cast<std::size_t>(t * frameRate));
            return voiceFlag[f] != 0;
        };

        filled.push_back(res.points[0]);
        for (std::size_t i = 1; i < res.points.size(); ++i) {
            const double gap = res.points[i] - res.points[i - 1];
            if (gap > gapFillSec) {
                // 按该处的段类型选间隔
                const bool   voice = isVoiceAt(res.points[i - 1]);
                const double step  = voice ? params.voiceMinGapSec * 2.0
                                           : params.musicMinGapSec * 2.0;
                const int    n     = static_cast<int>(gap / step);
                for (int k = 1; k < n; ++k) {
                    filled.push_back(res.points[i - 1] + step * static_cast<double>(k));
                }
            }
            filled.push_back(res.points[i]);
        }
        res.points.swap(filled);
    }

    // 分段报告
    int    voiceFrames = 0;
    std::size_t i = 0;
    while (i < frames) {
        std::size_t j = i;
        while (j < frames && voiceFlag[j] == voiceFlag[i]) {
            ++j;
        }
        RhythmSegment s;
        s.startSec = static_cast<double>(i) / frameRate;
        s.endSec   = static_cast<double>(j) / frameRate;
        s.isVoice  = voiceFlag[i] != 0;
        s.voiceScore = voiceScore[i];
        int cnt = 0;
        for (double t : res.points) {
            if (t >= s.startSec && t < s.endSec) {
                ++cnt;
            }
        }
        s.pointCount = cnt;
        if (s.endSec - s.startSec >= 0.5) {   // 太短的段不记录
            res.segments.push_back(s);
            if (s.isVoice) {
                ++res.voiceSegments;
                voiceFrames += static_cast<int>(j - i);
            } else {
                ++res.musicSegments;
            }
        }
        i = j;
    }

    res.voiceRatio = frames > 0 ? static_cast<double>(voiceFrames) / static_cast<double>(frames)
                                : 0.0;

    const double dur = audio.duration > 0.0 ? audio.duration : 1.0;
    // ---- 尾部对齐：补足结尾到音频终点之间的空隙 ----
    //
    //  实测《雨爱》：末个节奏点在 256.4 s，音频 259.7 s——
    //  最后 3.3 秒没有任何节奏点，谱面会在音乐结束前就走完（游戏内时长偏差 +2.6 s）。
    //  处理：若末尾空档超过 gapFillSec，按该处段类型的典型间隔继续补点，
    //  一直补到音频结尾前 0.2 秒内。这样谱面能完整覆盖整首歌。
    if (!res.points.empty() && audio.duration > 0.0) {
        const double tailGap = audio.duration - res.points.back();
        if (tailGap > 1.2) {
            const std::size_t f = std::min<std::size_t>(
                frames - 1, static_cast<std::size_t>(res.points.back() * frameRate));
            const bool   voice = voiceFlag[f] != 0;
            const double step  = voice ? params.voiceMinGapSec * 2.0
                                       : params.musicMinGapSec * 2.0;
            const double limit = audio.duration - 0.2;
            for (double t = res.points.back() + step; t < limit; t += step) {
                res.points.push_back(t);
            }
        }
    }

    res.avgDensity = static_cast<double>(res.points.size()) / dur;

    // 最密处：1 秒滑窗最大点数
    int best = 0;
    for (std::size_t k = 0; k < res.points.size(); ++k) {
        std::size_t m = k;
        while (m < res.points.size() && res.points[m] - res.points[k] <= 1.0) {
            ++m;
        }
        best = std::max(best, static_cast<int>(m - k));
    }
    res.peakDensity = static_cast<double>(best);

    return res;
}

}  // namespace bw
