// ============================================================================
//  TerminalUI.h —— BeatWeaver 阶段五：终端界面层（ANSI 彩色 + 真实进度条）
//
//  设计要点：
//    1. Windows 控制台显式开启 VT 处理（GetConsoleMode / SetConsoleMode +
//       ENABLE_VIRTUAL_TERMINAL_PROCESSING）；开启失败自动降级为无色，不输出乱码。
//    2. 进度条格式固定：[██████░░░░] 60% 正在计算轨道... （实心 U+2588 / 空 U+2591，
//       总宽 10 格）。百分比由调用方按真实工作量传入，本类不做任何 sleep 或线性自增。
//    3. 输出被重定向（非 TTY）或显式 --no-progress 时，进度条自动关闭，
//       退化为"每个阶段一行"的完成信息，不刷屏。
//    4. 该头文件只负责显示，不参与任何音频 / 谱面 / 打包计算。
// ============================================================================
#pragma once

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <io.h>
#  include <windows.h>
#else
#  include <unistd.h>
#endif

namespace bw {

class TerminalUI {
public:
    // 进度条格子宽度（实心 + 空块合计 10 格）
    static constexpr int kBarWidth = 10;

    TerminalUI() = default;

    // wantColor / wantProgress 对应 --no-color / --no-progress
    void init(bool wantColor, bool wantProgress) {
        stdoutTty_ = isTty(stdout);
        stderrTty_ = isTty(stderr);
        vtEnabled_ = stdoutTty_ ? enableVirtualTerminal(STD_OUTPUT_HANDLE) : false;
        vtErrEnabled_ = stderrTty_ ? enableVirtualTerminal(STD_ERROR_HANDLE) : false;
        color_     = wantColor && stdoutTty_ && vtEnabled_;
        errColor_  = wantColor && stderrTty_ && vtErrEnabled_;
        progress_  = wantProgress && stdoutTty_;
        frames_.clear();
        lastWidth_ = 0;
        stageIndex_ = 0;
        stageTotal_ = 0;
    }

    bool colorEnabled() const { return color_; }
    bool progressEnabled() const { return progress_; }
    bool stdoutIsTty() const { return stdoutTty_; }
    bool stderrIsTty() const { return stderrTty_; }
    bool vtEnabled() const { return vtEnabled_; }

    void setStageTotal(int total) {
        stageTotal_ = total;
        stageIndex_ = 0;
    }

    // ---- 语义色输出 ------------------------------------------------------
    void stage(const std::string& msg) {  // 阶段标题：青色加粗
        writeLine(style("\x1b[1;36m", msg));
    }
    void ok(const std::string& msg) {  // 成功：绿色
        writeLine(style("\x1b[32m", msg));
    }
    void warn(const std::string& msg) {  // 警告：黄色
        writeLine(style("\x1b[33m", msg));
    }
    void err(const std::string& msg) {  // 错误：红色（走 stderr）
        writeLineTo(stderr, errColor_ ? (std::string("\x1b[31m") + msg + "\x1b[0m") : msg);
    }
    // 普通行：保持原始文本（不带颜色），保证既有输出可逐字回归
    void plain(const std::string& msg) { writeLine(msg); }

    // ---- 进度条（真实工作量驱动）----------------------------------------
    void beginStage(const std::string& label) {
        ++stageIndex_;
        currentLabel_ = label;
        if (!progress_) {
            return;
        }
        renderBar(0, label);
    }

    void setStagePercent(int percent) {  // 只接受调用方算出的真实百分比
        if (!progress_) {
            return;
        }
        renderBar(percent, currentLabel_);
    }

    void endStage(int percent = 100) {
        if (progress_) {
            renderBar(percent, currentLabel_);
            std::fputc('\n', stdout);
            std::fflush(stdout);
            lastWidth_ = 0;
        } else {
            // 非进度模式：只打印一行阶段完成信息，不刷屏
            std::string line;
            if (stageTotal_ > 0) {
                line = "[" + std::to_string(stageIndex_) + "/" + std::to_string(stageTotal_) +
                       "] ";
            }
            line += currentLabel_ + " 完成";
            writeLine(style("\x1b[1;36m", line));
        }
    }

    // 进度条是否已被真实渲染（供验收脚本 / 自检）
    const std::vector<std::string>& frames() const { return frames_; }

    static std::string stripAnsi(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
                i += 2;
                while (i < s.size() && !((s[i] >= 'A' && s[i] <= 'Z') ||
                                         (s[i] >= 'a' && s[i] <= 'z'))) {
                    ++i;
                }
                continue;
            }
            out.push_back(s[i]);
        }
        return out;
    }

private:
    static bool isTty(std::FILE* f) {
#ifdef _WIN32
        return _isatty(_fileno(f)) != 0;
#else
        return isatty(fileno(f)) != 0;
#endif
    }

    // 显式开启 Windows VT 处理；失败返回 false（调用方据此禁用颜色）
    static bool enableVirtualTerminal(unsigned long stdHandleId) {
#ifdef _WIN32
        HANDLE h = GetStdHandle(stdHandleId);
        if (h == nullptr || h == INVALID_HANDLE_VALUE) {
            return false;
        }
        DWORD mode = 0;
        if (!GetConsoleMode(h, &mode)) {
            return false;
        }
        if ((mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0) {
            return true;
        }
        if (!SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
            return false;
        }
        DWORD check = 0;
        return GetConsoleMode(h, &check) && ((check & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0);
#else
        (void)stdHandleId;
        const char* term = std::getenv("TERM");
        return term != nullptr && term[0] != '\0';
#endif
    }

    std::string style(const char* code, const std::string& msg) const {
        if (!color_) {
            return msg;
        }
        return std::string(code) + msg + "\x1b[0m";
    }

    // 打印一行：若进度条正在占用当前行，先擦掉再输出，避免文字被覆盖
    void writeLine(const std::string& msg) {
        if (progress_ && lastWidth_ > 0) {
            clearBarLine();
        }
        writeLineTo(stdout, msg);
    }

    static void writeLineTo(std::FILE* f, const std::string& msg) {
        std::fwrite(msg.data(), 1, msg.size(), f);
        std::fputc('\n', f);
        std::fflush(f);
    }

    void clearBarLine() {
        std::fputc('\r', stdout);
        std::string blanks(lastWidth_, ' ');
        std::fwrite(blanks.data(), 1, blanks.size(), stdout);
        std::fputc('\r', stdout);
        std::fflush(stdout);
        lastWidth_ = 0;
    }

    void renderBar(int percent, const std::string& label) {
        const int p = std::max(0, std::min(100, percent));
        const int filled = (p * kBarWidth) / 100;

        std::string line = "[";
        for (int i = 0; i < kBarWidth; ++i) {
            line += (i < filled) ? "\xE2\x96\x88"   // U+2588 █ 实心块
                                 : "\xE2\x96\x91";  // U+2591 ░ 空块
        }
        line += "] ";
        line += std::to_string(p);
        line += "% ";
        line += label;

        if (line.size() < lastWidth_) {
            line.append(lastWidth_ - line.size(), ' ');
        }
        lastWidth_ = line.size();

        // 进度条整行用青色加粗（阶段标题色）；颜色不改变可见文本长度
        const std::string shown = color_ ? ("\x1b[1;36m" + line + "\x1b[0m") : line;

        std::fputc('\r', stdout);
        std::fwrite(shown.data(), 1, shown.size(), stdout);
        std::fflush(stdout);
        frames_.push_back(stripAnsi(line));
    }

    bool stdoutTty_ = false;
    bool stderrTty_ = false;
    bool vtEnabled_ = false;
    bool vtErrEnabled_ = false;
    bool color_     = false;
    bool errColor_  = false;
    bool progress_  = false;

    int           stageIndex_ = 0;
    int           stageTotal_ = 0;
    std::size_t   lastWidth_  = 0;
    std::string   currentLabel_ = "准备中...";
    std::vector<std::string> frames_;
};

}  // namespace bw
