// ============================================================================
//  CommandStack.h  -  编辑撤销 / 重做（整份快照实现）
//  ---------------------------------------------------------------------------
//  设计要点：
//    · 用"整份快照"而不是"记录反向操作"。谱面只有几百块砖，快照成本极低，
//      而且撤销时整体换回去，不会出现"统计字段忘了回滚"的对不齐问题。
//    · 快照内容 = 谱面全量（steps / points / times / decorations / events /
//      stats）+ 与谱面绑定的工作区元信息（歌曲号、难度、种子、BPM、offset、
//      时长、曲名、特殊砖开关）。派生统计就在 stats 里，一并整体恢复，绝不重算。
//    · 栈上限 32 步，超出丢弃最旧的。
//    · build / open 之后由调用方 reset()，把当前状态当作新起点
//      （撤销回到与当前音频不匹配的状态没有意义）。
//    · 一次 then 流水线只算一步：快照挂在指令分发入口按"一行指令"打点。
//  依赖：ChartBuilder.h（ChartPath）、Workspace.h（工作区字段）
// ============================================================================
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "ChartBuilder.h"
#include "Workspace.h"

namespace bw {

// ---------------------------------------------------------------------------
//  一份谱面快照
// ---------------------------------------------------------------------------
struct ChartSnapshot {
    // --- 谱面全量 ---
    bool      hasChart = false;
    ChartPath chart;

    // --- 与谱面绑定的工作区元信息 ---
    int         songId      = 0;
    int         difficulty  = 0;
    unsigned    seed        = 0;
    double      bpm         = 0.0;
    double      offsetSec   = 0.0;
    double      durationSec = 0.0;
    std::string songName;
    bool        special = false;

    // --- 诊断用 ---
    std::string label;   // 产生该状态的指令文本
    std::string timeText;  // 记录时间
};

// 抓取当前工作区状态
inline ChartSnapshot captureSnapshot(const Workspace& ws, const std::string& label) {
    ChartSnapshot s;
    s.hasChart    = ws.hasChart;
    s.chart       = ws.chart;
    s.songId      = ws.chartSongId;
    s.difficulty  = ws.chartDifficulty;
    s.seed        = ws.chartSeed;
    s.bpm         = ws.chartBpm;
    s.offsetSec   = ws.chartOffsetSec;
    s.durationSec = ws.chartDurationSec;
    s.songName    = ws.chartSongName;
    s.special     = ws.chartSpecial;
    s.label       = label;
    return s;
}

// 把快照整体换回工作区（派生统计随 chart.stats 一起恢复，不重算）
inline void applySnapshot(const ChartSnapshot& s, Workspace& ws) {
    ws.hasChart         = s.hasChart;
    ws.chart            = s.chart;
    ws.chartSongId      = s.songId;
    ws.chartDifficulty  = s.difficulty;
    ws.chartSeed        = s.seed;
    ws.chartBpm         = s.bpm;
    ws.chartOffsetSec   = s.offsetSec;
    ws.chartDurationSec = s.durationSec;
    ws.chartSongName    = s.songName;
    ws.chartSpecial     = s.special;
}

inline bool stepEqual(const Step& a, const Step& b) {
    return a.index == b.index && a.angle == b.angle && a.midSpin == b.midSpin &&
           a.twirl == b.twirl && a.speed == b.speed && a.holdBeats == b.holdBeats &&
           a.time == b.time && a.pos.x == b.pos.x && a.pos.y == b.pos.y;
}

inline bool eventEqual(const ChartEvent& a, const ChartEvent& b) {
    return a.type == b.type && a.floor == b.floor && a.seq == b.seq &&
           a.hasValue == b.hasValue && a.value == b.value && a.timeSec == b.timeSec;
}

// 判断两份快照是否代表同一状态（用于"指令空转不占一格撤销"）
inline bool snapshotEqual(const ChartSnapshot& a, const ChartSnapshot& b) {
    if (a.hasChart != b.hasChart) {
        return false;
    }
    if (!a.hasChart) {
        return true;
    }
    if (a.chart.steps.size() != b.chart.steps.size()) {
        return false;
    }
    if (a.chart.events.size() != b.chart.events.size()) {
        return false;
    }
    if (a.chart.decorations.size() != b.chart.decorations.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.chart.steps.size(); ++i) {
        if (!stepEqual(a.chart.steps[i], b.chart.steps[i])) {
            return false;
        }
    }
    for (std::size_t i = 0; i < a.chart.events.size(); ++i) {
        if (!eventEqual(a.chart.events[i], b.chart.events[i])) {
            return false;
        }
    }
    for (std::size_t i = 0; i < a.chart.decorations.size(); ++i) {
        const TextDecoration& x = a.chart.decorations[i];
        const TextDecoration& y = b.chart.decorations[i];
        if (x.floor != y.floor || x.decText != y.decText) {
            return false;
        }
    }
    return a.chart.stats.tileCount == b.chart.stats.tileCount &&
           a.chart.stats.maxDeviationMs == b.chart.stats.maxDeviationMs;
}

// ---------------------------------------------------------------------------
//  撤销栈
// ---------------------------------------------------------------------------
class CommandStack {
public:
    static constexpr std::size_t kMaxDepth = 32;

    struct Entry {
        ChartSnapshot snap;
        std::string   label;
        std::string   timeText;
    };

    // 清空栈，把当前状态作为唯一的历史起点（build / open 之后调用）
    void reset(const Workspace& ws) {
        entries_.clear();
        cursor_ = 0;
        Entry e;
        e.snap     = captureSnapshot(ws, std::string());
        e.label    = std::string("(起点)");
        e.timeText = nowText();
        entries_.push_back(e);
    }

    // 指令执行后打点：状态确实变化才入栈；返回是否入栈
    bool pushIfChanged(const ChartSnapshot& before, const Workspace& ws,
                       const std::string& label) {
        if (entries_.empty()) {
            // 首次打点：把"改动前"的状态作为起点，保证第一次 undo 能回到编辑之前
            Entry e;
            e.snap     = before;
            e.label    = std::string("(起点)");
            e.timeText = nowText();
            entries_.push_back(e);
            cursor_ = 0;
        }
        ChartSnapshot after = captureSnapshot(ws, label);
        if (snapshotEqual(before, after)) {
            return false;
        }
        // 撤销后又做了新操作：把"重做分支"截断
        if (cursor_ + 1 < entries_.size()) {
            entries_.resize(cursor_ + 1);
        }
        Entry e;
        e.snap      = after;
        e.label     = label;
        e.timeText  = nowText();
        entries_.push_back(e);
        // 超限丢最旧的
        while (entries_.size() > kMaxDepth) {
            entries_.erase(entries_.begin());
        }
        cursor_ = entries_.size() - 1;
        return true;
    }

    bool canUndo() const { return cursor_ > 0 && !entries_.empty(); }
    bool canRedo() const { return !entries_.empty() && cursor_ + 1 < entries_.size(); }

    std::size_t undoCount() const { return entries_.empty() ? 0 : cursor_; }
    std::size_t redoCount() const {
        return entries_.empty() ? 0 : entries_.size() - 1 - cursor_;
    }

    // 退一步：返回被撤销掉的那条指令文本（供打印）
    bool undo(Workspace& ws, std::string& undoneLabel) {
        if (!canUndo()) {
            return false;
        }
        undoneLabel = entries_[cursor_].label;
        --cursor_;
        applySnapshot(entries_[cursor_].snap, ws);
        return true;
    }

    // 进一步：返回被恢复的那条指令文本
    bool redo(Workspace& ws, std::string& redoneLabel) {
        if (!canRedo()) {
            return false;
        }
        ++cursor_;
        applySnapshot(entries_[cursor_].snap, ws);
        redoneLabel = entries_[cursor_].label;
        return true;
    }

    const std::vector<Entry>& entries() const { return entries_; }
    std::size_t               cursor() const { return cursor_; }

private:
    static std::string nowText() {
        std::time_t t = std::time(nullptr);
        std::tm     tmv;
        if (localtime_s(&tmv, &t) != 0) {
            return std::string();
        }
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
        return buf;
    }

    std::vector<Entry> entries_;
    std::size_t        cursor_ = 0;
};

}  // namespace bw
