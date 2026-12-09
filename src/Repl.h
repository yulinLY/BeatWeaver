// ============================================================================
//  Repl.h  -  BeatWeaver 交互式终端（REPL）
//  ---------------------------------------------------------------------------
//  形态：无参数启动 bw.exe 即进入 `bw>` 提示符循环，逐条指令操作工作区；
//        带命令行参数启动则走一次性 CLI（见 OneShot.h），执行完直接退出。
//  指令：add / list / select / remove / build / export / set / info / help / exit
//  参数：cmd 风格 —— /键:值（/d:P12 /seed:1234 /cover:cover.png）与 /开关（/nospecial）
//  说明：本层只做指令解析与状态编排，音频 / 谱面 / 打包算法全部来自
//        AudioCore / ChartBuilder / ZipExporter，终端呈现来自 TerminalUI。
// ============================================================================
#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <io.h>
#endif

#include "BwCommon.h"
#include "ChartTidy.h"
#include "ChartEdit.h"
#include "ChartScript.h"
#include "CmdArgs.h"
#include "Workspace.h"

namespace bw {

class Repl {
public:
    Repl() = default;

    // 返回进程退出码（正常退出恒为 0）
    int run() {
        ui_.init(wantColor_, wantProgress_);
        ui_.setStageTotal(0);  // REPL 没有固定阶段总数，避免打印 1/5 这类误导编号

        printBanner();
        undoStack_.reset(ws_);  // 以初始空状态作为撤销起点

        std::string line;
        while (running_) {
            writePrompt();
            if (!readLine(line)) {
                // Ctrl+Z / 输入流关闭：按正常退出处理
                std::fputs("\n", stdout);
                ui_.plain("输入流已结束，退出 BeatWeaver。");
                break;
            }
            const std::string trimmed = trim(line);
            if (trimmed.empty()) {
                continue;
            }
            const ChartSnapshot before = captureSnapshot(ws_, std::string());
            dispatch(trimmed);
            afterCommand(trimmed, before);
        }
        return 0;
    }

private:
    Workspace    ws_;
    TerminalUI   ui_;
    CommandStack undoStack_;
    bool        running_      = true;
    bool        wantColor_    = true;
    bool        wantProgress_ = true;

    // -----------------------------------------------------------------------
    //  终端输入输出
    // -----------------------------------------------------------------------
    static bool consoleInput() {
#ifdef _WIN32
        return _isatty(_fileno(stdin)) != 0;
#else
        return false;
#endif
    }

    static std::string trim(const std::string& s) {
        std::size_t begin = 0;
        std::size_t end   = s.size();
        while (begin < end && (s[begin] == ' ' || s[begin] == '\t')) {
            ++begin;
        }
        while (end > begin && (s[end - 1] == ' ' || s[end - 1] == '\t')) {
            --end;
        }
        return s.substr(begin, end - begin);
    }

    // 控制台输入：逐字符走 ReadConsoleW（宽字符），与代码页无关。
    // 之前用 std::getline + CP_ACP 转码，遇到 chcp 65001 或系统 ACP 非 936 时中文会乱码。
    static bool readConsoleLineUtf8(std::string& out) {
        out.clear();
        const HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
        if (h == nullptr || h == INVALID_HANDLE_VALUE) {
            return false;
        }
        std::wstring wide;
        for (;;) {
            wchar_t ch  = L'\0';
            DWORD   got = 0;
            if (ReadConsoleW(h, &ch, 1, &got, nullptr) == 0 || got == 0) {
                return false;
            }
            if (ch == L'\x1A') {  // Ctrl+Z = 输入结束
                return false;
            }
            if (ch == L'\r') {
                continue;
            }
            if (ch == L'\n') {
                break;
            }
            wide.push_back(ch);
        }
        out = wideToUtf8(wide);
        return true;
    }

    bool readLine(std::string& out) {
        out.clear();
        if (consoleInput()) {
            // 真实控制台：宽字符读取，中文 / Emoji / IME 输入均按 UTF-16 正确接收
            if (!readConsoleLineUtf8(out)) {
                return false;
            }
        } else {
            // 管道 / 重定向输入：约定为 UTF-8，不再按系统代码页二次转码
            if (!std::getline(std::cin, out)) {
                return false;
            }
            while (!out.empty() && (out.back() == '\r' || out.back() == '\n')) {
                out.pop_back();
            }
        }
        // 去掉可能残留的 UTF-8 BOM（脚本管道输入时常见），避免首条指令被识别为未知指令
        if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF &&
            static_cast<unsigned char>(out[1]) == 0xBB && static_cast<unsigned char>(out[2]) == 0xBF) {
            out.erase(0, 3);
        }
        return true;
    }

    void writePrompt() {
        if (ui_.colorEnabled()) {
            std::fputs("\x1b[1;36mbw>\x1b[0m ", stdout);
        } else {
            std::fputs("bw> ", stdout);
        }
        std::fflush(stdout);
    }

    void printBanner() {
        ui_.stage(std::string(kAppVersion) + "  |  " + kAppTagline);
        ui_.plain("工作目录: " + exeDirectory());
        ui_.plain("输入 help 查看指令，exit 退出；指令参数用 cmd 风格，例如 build /d:P12 /seed:1234 /nospecial");
        ui_.plain("");
    }

    // -----------------------------------------------------------------------
    //  参数校验
    // -----------------------------------------------------------------------
    bool checkKeys(const CmdArgs& args, std::initializer_list<const char*> allowed,
                   const std::string& cmdName) {
        std::vector<std::string> list;
        std::string              hint;
        for (const char* item : allowed) {
            list.push_back(item);
            hint += std::string(hint.empty() ? "" : " ") + "/" + item;
        }
        const std::string bad = args.firstUnknownKey(list);
        if (!bad.empty()) {
            ui_.err("[参数错误] " + cmdName + " 不支持参数 /" + bad + "，可用参数: " + hint);
            return false;
        }
        return true;
    }

    // -----------------------------------------------------------------------
    //  指令分发
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    //  指令分发（全部指令先过手写 Tokenizer + Parser，再区分"单指令"与"then 流水线"）
    // -----------------------------------------------------------------------
    void dispatch(const std::string& line) {
        const script::ParseResult pr = script::parse(line);
        if (!pr.ok) {
            ui_.err("[语法错误] " + pr.error);
            return;
        }
        if (pr.pipe.stages.empty()) {
            return;
        }
        const bool needPipeline =
            (pr.pipe.stages.size() > 1) || (pr.pipe.stages[0].kind != script::StageKind::Plain);
        if (!needPipeline) {
            dispatchPlain(pr.pipe.stages[0].cmd, pr.pipe.stages[0].plain);
            return;
        }
        runPipeline(pr.pipe);
    }

    // -----------------------------------------------------------------------
    //  单条指令（沿用既有 cmd 风格 CmdArgs 口径）
    // -----------------------------------------------------------------------
    //  撤销打点：统一在指令分发入口按"一行指令"做一次快照比对
    //  · then 流水线是一行，因此整条流水线只算一步
    //  · build / open 之后清空栈，把当前状态当新起点
    //  · undo / redo / history 自身不产生历史
    // -----------------------------------------------------------------------
    static std::string lowerFirstWord(const std::string& line) {
        std::size_t end = 0;
        while (end < line.size() && line[end] != ' ' && line[end] != '\t') {
            ++end;
        }
        return toLowerCopy(line.substr(0, end));
    }

    static bool lineHasResetCommand(const std::string& line) {
        std::string token;
        for (std::size_t i = 0; i <= line.size(); ++i) {
            const char c = (i < line.size()) ? line[i] : ' ';
            if (c == ' ' || c == '\t') {
                if (!token.empty()) {
                    const std::string low = toLowerCopy(token);
                    if (low == "build" || low == "gen" || low == "open") {
                        return true;
                    }
                    token.clear();
                }
            } else {
                token.push_back(c);
            }
        }
        return false;
    }

    void afterCommand(const std::string& line, const ChartSnapshot& before) {
        const std::string head = lowerFirstWord(line);
        if (head == "undo" || head == "redo" || head == "history") {
            return;  // 历史操作本身不产生新历史
        }
        const bool resetLike =
            lineHasResetCommand(line);  // build / open：以当前状态为新起点
        if (resetLike) {
            undoStack_.reset(ws_);
            return;
        }
        undoStack_.pushIfChanged(before, ws_, line);
    }

    void printUndoSummary() {
        const std::size_t tiles = ws_.hasChart ? ws_.chart.steps.size() : 0;
        ui_.plain(format("        当前: %llu 块砖 ｜ actions %llu 条 ｜ 可撤销 %llu 步 / 可重做 %llu 步",
                         static_cast<unsigned long long>(tiles),
                         static_cast<unsigned long long>(ws_.hasChart ? ws_.chart.events.size() : 0),
                         static_cast<unsigned long long>(undoStack_.undoCount()),
                         static_cast<unsigned long long>(undoStack_.redoCount())));
    }

    void cmdUndo(const CmdArgs& args) {
        if (!checkKeys(args, {}, "undo")) {
            return;
        }
        std::string label;
        if (!undoStack_.undo(ws_, label)) {
            ui_.warn("[undo] 已经没有可撤销的操作");
            printUndoSummary();
            return;
        }
        ui_.ok("[undo] 已撤销: " + (label.empty() ? std::string("(起点)") : label));
        printUndoSummary();
    }

    void cmdRedo(const CmdArgs& args) {
        if (!checkKeys(args, {}, "redo")) {
            return;
        }
        std::string label;
        if (!undoStack_.redo(ws_, label)) {
            ui_.warn("[redo] 已经没有可重做的操作");
            printUndoSummary();
            return;
        }
        ui_.ok("[redo] 已重做: " + (label.empty() ? std::string("(起点)") : label));
        printUndoSummary();
    }

    void cmdHistory(const CmdArgs& args) {
        if (!checkKeys(args, {"n"}, "history")) {
            return;
        }
        const std::string nText = args.get("n", std::string());
        int               limit = 0;  // 0 = 全部
        if (!nText.empty()) {
            try {
                limit = std::stoi(nText);
            } catch (const std::exception&) {
                ui_.err("[history] /n: 需要正整数，例：history /n:10");
                return;
            }
            if (limit <= 0) {
                ui_.err("[history] /n: 需要正整数，例：history /n:10");
                return;
            }
        }
        const std::vector<CommandStack::Entry>& entries = undoStack_.entries();
        if (entries.size() <= 1) {
            ui_.plain("[history] 暂无编辑历史（build / open 之后会清空历史）");
            return;
        }
        const std::size_t cur   = undoStack_.cursor();
        const std::size_t start = (limit > 0 && entries.size() > static_cast<std::size_t>(limit))
                                      ? entries.size() - static_cast<std::size_t>(limit)
                                      : 0;
        ui_.stage(format("编辑历史（共 %llu 步 ｜ 当前第 %llu 步）",
                         static_cast<unsigned long long>(entries.size() - 1),
                         static_cast<unsigned long long>(cur)));
        for (std::size_t i = start; i < entries.size(); ++i) {
            const CommandStack::Entry& e = entries[i];
            const bool                 isCur = (i == cur);
            const std::string mark = isCur ? "  >" : (i < cur ? "   " : "   x");
            const std::size_t tiles = e.snap.hasChart ? e.snap.chart.steps.size() : 0;
            ui_.plain(format("%s #%llu %s  %-40s  %llu 砖", mark.c_str(),
                             static_cast<unsigned long long>(i), e.timeText.c_str(),
                             e.label.empty() ? "(起点)" : e.label.c_str(),
                             static_cast<unsigned long long>(tiles)));
        }
        ui_.plain("  > = 当前状态    x = 已撤销（可 redo 恢复）");
    }

    // -----------------------------------------------------------------------
    void dispatchPlain(const std::string& cmd, const CmdArgs& args) {
        if (cmd.empty()) {
            return;
        }
        if (cmd == "add" || cmd == "import") {
            cmdAdd(args);
        } else if (cmd == "list" || cmd == "ls") {
            cmdList(args);
        } else if (cmd == "select" || cmd == "use") {
            cmdSelect(args);
        } else if (cmd == "remove" || cmd == "rm" || cmd == "del") {
            cmdRemove(args);
        } else if (cmd == "build" || cmd == "gen") {
            cmdBuild(args);
        } else if (cmd == "export") {
            cmdExport(args);
        } else if (cmd == "undo") {
            cmdUndo(args);
        } else if (cmd == "redo") {
            cmdRedo(args);
        } else if (cmd == "history") {
            cmdHistory(args);
        } else if (cmd == "save") {
            cmdSaveProject(args);
        } else if (cmd == "load") {
            cmdLoadProject(args);
        } else if (cmd == "open") {
            cmdOpen(args);
        } else if (cmd == "batch") {
            cmdBatch(args);
        } else if (cmd == "roundtrip") {
            cmdRoundtrip(args);
        } else if (cmd == "tidy" || cmd == "arrange") {
            cmdTidy(args);
        } else if (cmd == "set") {
            cmdSet(args);
        } else if (cmd == "info" || cmd == "status") {
            cmdInfo(args);
        } else if (cmd == "help" || cmd == "?") {
            cmdHelp(args);
        } else if (cmd == "exit" || cmd == "quit" || cmd == "q") {
            ui_.plain("再见。");
            running_ = false;
        } else if (cmd == "version") {
            ui_.plain(std::string(kAppVersion) + "  |  " + kAppTagline);
        } else if (cmd == "cls" || cmd == "clear") {
            if (ui_.vtEnabled()) {
                std::fputs("\x1b[2J\x1b[H", stdout);
            } else if (ui_.stdoutIsTty()) {
                std::system("cls");
            }
            std::fflush(stdout);
        } else {
            ui_.err("[未知指令] " + cmd + "，输入 help 查看可用指令");
        }
    }

    // -----------------------------------------------------------------------
    //  then 流水线：通用状态机串联
    //  ---------------------------------------------------------------------
    //  · 严格从左到右执行，前一段执行完毕后的"最新谱面状态"(ws_.chart) 就是
    //    后一段的输入，因此两段之间的数据依赖天然满足。
    //  · 刻意不做任何限制性判断：不校验前后是否相同、是否相关、是否真的产生
    //    效果，也不去重、不跳过。tidy then tidy、连续两条相同 effect 都照常执行。
    //  · 某一段失败时只记录失败段号并继续后面的段（流水线是"串联执行器"，
    //    不是事务），最终汇总成功/失败段数。
    // -----------------------------------------------------------------------
    void runPipeline(const script::Pipeline& pipe) {
        const std::size_t total = pipe.stages.size();
        ui_.stage(format("流水线：共 %llu 段，严格从左到右执行",
                         static_cast<unsigned long long>(total)));
        std::size_t idx    = 0;
        int         failed = 0;
        for (const script::Stage& st : pipe.stages) {
            ++idx;
            ui_.plain(format("  [%llu/%llu] %s", static_cast<unsigned long long>(idx),
                             static_cast<unsigned long long>(total), st.rawText.c_str()));
            if (st.kind == script::StageKind::Plain) {
                dispatchPlain(st.cmd, st.plain);
            } else if (st.kind == script::StageKind::Insert) {
                if (!runInsert(st)) {
                    ++failed;
                }
            } else if (st.kind == script::StageKind::Remove) {
                if (!runRemoveRange(st)) {
                    ++failed;
                }
            } else {
                if (!runEffect(st)) {
                    ++failed;
                }
            }
        }
        if (failed == 0) {
            ui_.plain(format("流水线执行完毕：%llu 段全部完成",
                             static_cast<unsigned long long>(total)));
        } else {
            ui_.warn(format("流水线执行完毕：%llu 段中 %d 段失败（其余段已执行）",
                            static_cast<unsigned long long>(total), failed));
        }
    }

    // -----------------------------------------------------------------------
    //  insert / remove / effect 的公共辅助
    // -----------------------------------------------------------------------
    bool requireChart(const char* who) {
        if (!ws_.hasChart) {
            ui_.err(std::string("[") + who + "] 当前没有谱面，请先 build 生成谱面");
            return false;
        }
        return true;
    }

    // 位置参数统一折算成砖序号：
    //   floor/idx  → 直接当砖序号
    //   sec        → 取"最后一个落点时间 <= 该秒数"的砖
    //   beat       → 先按名义 BPM 折成秒（beat * 60/BPM），再同上
    // 说明：谱面若自带变速，beat 口径按名义 BPM 折算，只为定位，不改变任何时间戳。
    int resolvePos(double raw, script::PosUnit unit, bool* ok) {
        *ok = true;
        const int n = static_cast<int>(ws_.chart.steps.size());
        if (unit == script::PosUnit::Floor) {
            // 砖序号是离散量：带小数的 floor 口径直接判错，避免"静默取整"造成误删/误插
            if (std::fabs(raw - std::floor(raw + 0.5)) > 1.0e-9) {
                ui_.err(format("[参数错误] /unit:floor 的砖序号必须是整数，收到 %.6g", raw));
                *ok = false;
                return 0;
            }
            const long long idx = static_cast<long long>(std::llround(raw));
            if (idx < 0 || idx >= n) {
                ui_.err(format("[参数错误] 砖序号需在 0~%d 之间，收到 %lld", n - 1, idx));
                *ok = false;
                return 0;
            }
            return static_cast<int>(idx);
        }
        const double period = (ws_.chartBpm > 0.0) ? 60.0 / ws_.chartBpm : 0.5;
        // 秒：原样当作时间；拍：先按名义 BPM 折成秒（beat * 60/BPM），两者都允许小数
        const double target = (unit == script::PosUnit::Beat) ? raw * period : raw;
        return resolveTime(target);
    }

    int resolveTime(double sec) {
        const std::vector<double>& ts = ws_.chart.times;
        if (ts.empty()) {
            return 0;
        }
        int idx = 0;
        for (std::size_t i = 0; i < ts.size(); ++i) {
            if (ts[static_cast<std::size_t>(i)] <= sec + 1.0e-9) {
                idx = static_cast<int>(i);
            } else {
                break;
            }
        }
        return idx;
    }

    static std::string unitName(script::PosUnit u) {
        switch (u) {
            case script::PosUnit::Sec:  return "秒";
            case script::PosUnit::Beat: return "拍";
            default:                    return "砖序号";
        }
    }

    bool runInsert(const script::Stage& st) {
        if (!requireChart("insert")) {
            return false;
        }
        const script::InsertSpec& spec = st.insert;
        bool                      ok   = true;
        const int from = resolvePos(spec.from, spec.unit, &ok);
        if (!ok) {
            return false;
        }
        const int to = resolvePos(spec.to, spec.unit, &ok);
        if (!ok) {
            return false;
        }
        if (spec.hasQty && spec.qty < 0) {
            ui_.err("[参数错误] /qty 不能为负数，收到 " + std::to_string(spec.qty));
            return false;
        }
        EditReport rep = ChartEditor::insertRange(ws_.chart, ws_.chartBpm, from, to, spec.angleDeg,
                                                  spec.qty, spec.hasQty);
        printEditReport(rep);
        return rep.ok;
    }

    bool runRemoveRange(const script::Stage& st) {
        if (!requireChart("remove")) {
            return false;
        }
        const script::RemoveSpec& spec = st.remove;
        bool                      ok   = true;
        const int from = resolvePos(spec.from, spec.unit, &ok);
        if (!ok) {
            return false;
        }
        const int to = resolvePos(spec.to, spec.unit, &ok);
        if (!ok) {
            return false;
        }
        EditReport rep = ChartEditor::removeRange(ws_.chart, ws_.chartBpm, from, to);
        printEditReport(rep);
        return rep.ok;
    }

    bool runEffect(const script::Stage& st) {
        if (!requireChart("effect")) {
            return false;
        }
        const script::EffectSpec& spec = st.effect;
        double                    at   = spec.at;
        if (spec.unit == script::PosUnit::Beat) {
            const double period = (ws_.chartBpm > 0.0) ? 60.0 / ws_.chartBpm : 0.5;
            at                  = spec.at * period;  // 拍 -> 秒（名义 BPM）
        } else if (spec.unit == script::PosUnit::Floor) {
            bool      ok = true;
            const int f  = resolvePos(spec.at, spec.unit, &ok);
            if (!ok) {
                return false;
            }
            at = ws_.chart.times.empty() ? 0.0 : ws_.chart.times[static_cast<std::size_t>(f)];
        }
        // 事件名不做白名单拦截：ADOFAI 官方事件名远多于四种快捷写法，
        // 严格白名单会把合法事件（hold / setSpeed / positionTrack ...）挡在门外。
        // 这里只对四种"有专门语义"的名字做提示，其余按原样写入 events。
        const std::string lname = script::lowerCopy(spec.name);
        if (lname != "speed" && lname != "rotate" && lname != "twirl" && lname != "checkpoint") {
            ui_.plain("  提示：" + spec.name +
                      " 不在 speed / rotate / twirl / checkpoint 四种内置语义内，将按原样写入 "
                      "events（游戏侧是否识别取决于事件名本身）");
        }
        EditReport rep = ChartEditor::addEffect(ws_.chart, ws_.chartBpm, spec.name, at, spec.hasValue,
                                                spec.value);
        printEditReport(rep);
        return rep.ok;
    }

    void printEditReport(const EditReport& rep) {
        if (!rep.ok) {
            ui_.err("[" + rep.op + "] " + (rep.error.empty() ? std::string("执行失败") : rep.error));
            return;
        }
        ui_.plain("  " + (rep.detail.empty() ? std::string("完成") : rep.detail));
        ui_.plain(format("  砖数 %d → %d ｜ 新增 %d ｜ 删除 %d ｜ 整段替换 %d ｜ 追加 %d",
                         rep.tilesBefore, rep.tilesAfter, rep.inserted, rep.removed, rep.replaced,
                         rep.appended));
        ui_.plain(format("  末砖 %.3f s → %.3f s ｜ 最大步长 %.3f 格（要求 1）｜ 断轨 %d 处（要求 0）",
                         rep.endTimeBefore, rep.endTimeAfter, rep.maxStepCells,
                         rep.seamBreaks));
        if (rep.firstBreakFloor >= 0) {
            ui_.plain(format("  首个越格砖：#%d", rep.firstBreakFloor));
        }
        if (rep.eventsAfter != rep.eventsBefore) {
            ui_.plain(format("  events %d → %d ｜ 挂载砖序号 %d", rep.eventsBefore, rep.eventsAfter,
                             rep.effectFloor));
        }
    }

    // -----------------------------------------------------------------------
    //  add
    // -----------------------------------------------------------------------
    void cmdAdd(const CmdArgs& args) {
        if (!checkKeys(args, {"name"}, "add")) {
            return;
        }
        if (args.positional.empty()) {
            ui_.err("[用法] add <音频文件> [/name:显示名]");
            return;
        }
        std::string error;
        const int   id = ws_.addSong(args.positional[0], args.get("name"), ui_, error);
        if (id == 0) {
            ui_.err("[add] " + error);
            return;
        }
        if (!error.empty()) {
            ui_.warn("[add] " + error);
        }
        if (ws_.selectedId == id) {
            ui_.plain(format("        当前选中已切换为 #%d", id));
        }
    }

    // -----------------------------------------------------------------------
    //  list
    // -----------------------------------------------------------------------
    void cmdList(const CmdArgs& args) {
        if (!checkKeys(args, {}, "list")) {
            return;
        }
        if (ws_.songs.empty()) {
            ui_.plain("工作区暂无歌曲，使用 add <音频文件> 导入。");
            return;
        }
        ui_.stage(format("工作区歌曲：共 %llu 首",
                         static_cast<unsigned long long>(ws_.songs.size())));
        for (const SongEntry& s : ws_.songs) {
            const bool isSel = (s.id == ws_.selectedId);
            ui_.plain(format("  %s#%-3d %s", isSel ? "* " : "  ", s.id, s.title.c_str()));
            ui_.plain(format("        BPM %.1f ｜ 节拍 %llu ｜ 时长 %s ｜ %d Hz ｜ %.2f MB",
                             s.bpm, static_cast<unsigned long long>(s.timestamps.size()),
                             timeText(s.duration).c_str(), s.sampleRate,
                             static_cast<double>(s.bytes) / (1024.0 * 1024.0)));
            ui_.plain("        " + s.path);
        }
        ui_.plain("(* = 当前选中，用 select <id> 切换)");
    }

    static std::string timeText(double seconds) {
        if (seconds < 0.0) {
            return "0:00.00";
        }
        const int    minutes = static_cast<int>(seconds / 60.0);
        const double rest    = seconds - static_cast<double>(minutes) * 60.0;
        return format("%d:%05.2f", minutes, rest);
    }

    // -----------------------------------------------------------------------
    //  select
    // -----------------------------------------------------------------------
    void cmdSelect(const CmdArgs& args) {
        if (!checkKeys(args, {}, "select")) {
            return;
        }
        if (args.positional.empty()) {
            ui_.err("[用法] select <id>");
            return;
        }
        const int id = parseIndex(args.positional[0]);
        if (id <= 0) {
            ui_.err("[参数错误] 歌曲 id 必须是正整数，收到: " + args.positional[0]);
            return;
        }
        const SongEntry* song = ws_.find(id);
        if (song == nullptr) {
            ui_.err("[select] 找不到歌曲 #" + std::to_string(id));
            return;
        }
        ws_.selectedId = id;
        ui_.ok(format("[select] 当前选中 #%d %s ｜ BPM %.1f ｜ 节拍 %llu", song->id,
                      song->title.c_str(), song->bpm,
                      static_cast<unsigned long long>(song->timestamps.size())));
    }

    static int parseIndex(const std::string& text) {
        if (text.empty()) {
            return 0;
        }
        for (const char c : text) {
            if (!std::isdigit(static_cast<unsigned char>(c))) {
                return 0;
            }
        }
        return static_cast<int>(std::strtol(text.c_str(), nullptr, 10));
    }

    // -----------------------------------------------------------------------
    //  remove
    // -----------------------------------------------------------------------
    void cmdRemove(const CmdArgs& args) {
        if (!checkKeys(args, {"all"}, "remove")) {
            return;
        }
        if (args.has("all")) {
            if (ws_.songs.empty()) {
                ui_.plain("工作区已经是空的。");
                return;
            }
            const std::size_t count = ws_.songs.size();
            ws_.songs.clear();
            ws_.selectedId = 0;
            ws_.hasChart   = false;
            ui_.ok(format("[remove] 已移除全部 %llu 首歌曲（磁盘文件未删除）",
                          static_cast<unsigned long long>(count)));
            return;
        }

        if (args.positional.empty()) {
            ui_.err("[用法] remove <id> 或 remove /all");
            return;
        }
        const int id = parseIndex(args.positional[0]);
        if (id <= 0) {
            ui_.err("[参数错误] 歌曲 id 必须是正整数，收到: " + args.positional[0]);
            return;
        }
        for (std::size_t i = 0; i < ws_.songs.size(); ++i) {
            if (ws_.songs[i].id != id) {
                continue;
            }
            const std::string title = ws_.songs[i].title;
            ws_.songs.erase(ws_.songs.begin() + static_cast<std::ptrdiff_t>(i));
            if (ws_.selectedId == id) {
                ws_.selectedId = ws_.songs.empty() ? 0 : ws_.songs.front().id;
            }
            if (ws_.hasChart && ws_.chartSongId == id) {
                ws_.hasChart = false;
            }
            ui_.ok("[remove] 已移除 #" + std::to_string(id) + " " + title +
                   "（磁盘上的音频文件未删除）");
            if (ws_.selectedId != 0 && ws_.selected() != nullptr) {
                ui_.plain(format("        当前选中已切换为 #%d %s", ws_.selectedId,
                                 ws_.selected()->title.c_str()));
            }
            return;
        }
        ui_.err("[remove] 找不到歌曲 #" + std::to_string(id));
    }

    // -----------------------------------------------------------------------
    //  build
    // -----------------------------------------------------------------------
    void cmdBuild(const CmdArgs& args) {
        if (!checkKeys(args,
                       {"d", "difficulty", "seed", "special", "twirl", "midspin", "speed", "hold",
                        "effects", "nospecial", "notwirl", "nomidspin", "nospeed", "nohold",
                        "noeffects", "name", "path", "rhythm", "norhythm"},
                       "build")) {
            return;
        }
        if (!args.positional.empty()) {
            ui_.err("[参数错误] build 不接受位置参数，收到: " + args.positional[0] +
                    "（请用 /d:P12 形式）");
            return;
        }

        // 先把本次开关应用到“当前参数”，再建谱——保证 set / info 看到的就是实际生效值
        if (!applyArgsToParams(args, "build")) {
            return;
        }

        std::string error;
        if (!ws_.build(ui_, error)) {
            ui_.err("[build] " + error);
        }
    }

    // -----------------------------------------------------------------------
    //  export
    // -----------------------------------------------------------------------
    void cmdExport(const CmdArgs& args) {
        if (!checkKeys(args, {"cover", "workdir", "artist", "author", "desc"}, "export")) {
            return;
        }
        std::string zipOut;
        if (!args.positional.empty()) {
            zipOut = args.positional[0];
        } else if (!ws_.lastZipPath.empty()) {
            zipOut = ws_.lastZipPath;
            std::string shownLast = ws_.lastZipPath;
            for (char& c : shownLast) {
                if (c == '/') {
                    c = '\\';
                }
            }
            ui_.plain("[export] 未指定输出文件，复用上次路径: " + shownLast);
        }

        // 一次性覆盖参数（不写回当前参数，避免隐式改变 set 的语义）
        const std::string artistOld = ws_.params.artist;
        const std::string authorOld = ws_.params.author;
        const std::string descOld   = ws_.params.desc;
        const std::string wdOld     = ws_.params.workdir;
        if (args.has("artist")) {
            ws_.params.artist = args.get("artist");
        }
        if (args.has("author")) {
            ws_.params.author = args.get("author");
        }
        if (args.has("desc")) {
            ws_.params.desc = args.get("desc");
        }
        if (args.has("workdir")) {
            ws_.params.workdir = args.get("workdir");
        }

        std::string        error;
        ChartExportResult  result;
        const bool         ok = ws_.exportZip(zipOut, args.get("cover"), ui_, error, result);

        ws_.params.artist  = artistOld;
        ws_.params.author  = authorOld;
        ws_.params.desc    = descOld;
        ws_.params.workdir = wdOld;

        if (!ok) {
            ui_.err("[export] " + error);
        }
    }

    // -----------------------------------------------------------------------
    //  open / roundtrip —— 导入已有 .adofai / zip 谱面（v0.7.0 第 1 步）
    //  ---------------------------------------------------------------------
    //  · 解析只信 angleData 与 actions；settings 与未知字段整体留存，导出时原样回写
    //  · open 不带 /merge 时替换当前谱面；/info 只看不载入
    //  · roundtrip 先导出到中间目录，再读回来逐项比对，验证"读进来还能原样倒出去"
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    //  save / load：工程文件（.bwproj）
    // -----------------------------------------------------------------------
    void cmdSaveProject(const CmdArgs& args) {
        if (!checkKeys(args, {"path", "out", "file"}, "save")) {
            return;
        }
        std::string path;
        if (!args.positional.empty()) {
            path = args.positional[0];
        } else {
            path = args.get("path", args.get("out", args.get("file", std::string())));
        }
        if (path.empty()) {
            path = "default.bwproj";  // 不带路径：存到当前目录
        }
        std::string error;
        if (!ws_.saveProject(path, ui_, error)) {
            ui_.err("[save] " + error);
            return;
        }
        ui_.plain("        提示：load 同名工程即可接着干；歌曲路径按工程文件所在目录存相对路径。");
    }

    void cmdLoadProject(const CmdArgs& args) {
        if (!checkKeys(args, {"path", "in", "file"}, "load")) {
            return;
        }
        std::string path;
        if (!args.positional.empty()) {
            path = args.positional[0];
        } else {
            path = args.get("path", args.get("in", args.get("file", std::string())));
        }
        if (path.empty()) {
            path = "default.bwproj";
        }
        std::vector<std::string> filled;
        std::string              error;
        if (!ws_.loadProject(path, ui_, error, filled)) {
            ui_.err("[load] " + error);
            return;
        }
        if (ws_.hasChart) {
            ui_.plain(format("        当前谱面: %s ｜ %llu 块砖 ｜ actions %llu 条",
                             ws_.chartSongName.empty() ? "(未命名)" : ws_.chartSongName.c_str(),
                             static_cast<unsigned long long>(ws_.chart.steps.size()),
                             static_cast<unsigned long long>(ws_.chart.events.size())));
        }
        if (ws_.hasImportedSource) {
            ui_.plain("        导入源已恢复: " + ws_.importedSourcePath);
        }
    }

    // -----------------------------------------------------------------------
    //  batch：批量生成 + 导出（多首曲子 × 多个难度）
    // -----------------------------------------------------------------------
    // 难度记号 / 清单解析与时间戳统一走 BwCommon.h 的公共实现（与 --batch 共用）
    static bool parseDifficultyToken(const std::string& token, int& out) {
        return bw::parseDifficultyToken(token, out);
    }

    // /d: 支持 "P1,P7,P12"、"1,7"、"P1-P5"、"P1-P3,P9"，逗号或空格分隔
    static bool parseDifficultyList(const std::string& text, std::vector<int>& out,
                                    std::string& error) {
        if (!bw::parseDifficultyList(text, out, error)) {
            if (error.find("难度清单为空") != std::string::npos) {
                error = "/d: 至少要给一个难度，例：batch /d:P1,P7,P12";
            } else if (!error.empty()) {
                error += "（支持 P7 / 7 / P1-P5）";
            }
            return false;
        }
        return true;
    }

    static std::string batchStamp() {
        return bw::timestampText();
    }

    // 曲名去扩展名 + 替换文件名非法字符，用于 "曲名_P难度.zip"
    static std::string batchSongStem(const SongEntry& song) {
        std::string base = song.title.empty() ? song.name : song.title;
        const std::string low = toLowerCopy(base);
        if (low.size() > 4 && (endsWithNoCase(low, ".mp3") || endsWithNoCase(low, ".wav") ||
                               endsWithNoCase(low, ".flac") || endsWithNoCase(low, ".ogg") ||
                               endsWithNoCase(low, ".m4a"))) {
            base = base.substr(0, base.size() - 4);
        }
        std::string out;
        for (char c : base) {
            if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' ||
                c == '<' || c == '>' || c == '|') {
                out.push_back('_');
            } else if (c == '\t' || c == '\n' || c == '\r') {
                out.push_back(' ');
            } else {
                out.push_back(c);
            }
        }
        std::size_t b = 0;
        std::size_t e = out.size();
        while (b < e && (out[b] == ' ' || out[b] == '.')) {
            ++b;
        }
        while (e > b && (out[e - 1] == ' ' || out[e - 1] == '.')) {
            --e;
        }
        out = out.substr(b, e - b);
        return out.empty() ? std::string("song") : out;
    }

    // /name: 模板：{song} 曲名、{diff} 难度（P7）、{index} 曲序（从 1 开始）
    static std::string batchApplyNameTemplate(const std::string& tpl, const std::string& songStem,
                                              int diff, int index) {
        std::string out;
        for (std::size_t i = 0; i < tpl.size(); ++i) {
            if (tpl[i] == '{') {
                const std::size_t end = tpl.find('}', i);
                if (end != std::string::npos) {
                    const std::string key = toLowerCopy(tpl.substr(i + 1, end - i - 1));
                    if (key == "song" || key == "songname" || key == "name") {
                        out += songStem;
                        i = end;
                        continue;
                    }
                    if (key == "diff" || key == "difficulty" || key == "p") {
                        out += format("P%d", diff);
                        i = end;
                        continue;
                    }
                    if (key == "index" || key == "i") {
                        out += format("%d", index);
                        i = end;
                        continue;
                    }
                }
            }
            out.push_back(tpl[i]);
        }
        return out;
    }

    // 单首歌单个难度：生成 + 导出（不动工作区状态，也不进撤销栈）
    bool batchOne(const SongEntry& song, int difficulty, unsigned seed, const std::string& zipPath,
                  ChartExportResult& res, std::string& error) {
        error.clear();
        ChartConfig config;
        config.songName   = song.name;
        config.artist     = ws_.params.artist;
        config.bpm        = song.bpm;
        config.offsetSec  = song.firstBeat;
        config.difficulty = difficulty;
        config.seed       = seed;

        const bool specialOn = ws_.params.special || ws_.params.twirl || ws_.params.midSpin ||
                               ws_.params.speed || ws_.params.hold;
        config.enableSpecialTiles = specialOn;
        config.enableTwirl        = specialOn && ws_.params.twirl;
        config.enableMidSpin      = specialOn && ws_.params.midSpin;
        config.enableSpeed        = specialOn && ws_.params.speed;
        config.enableHold         = specialOn && ws_.params.hold;

        const ChartBuilder builder(config);
        const ChartPath    chart =
            builder.buildPath(song.timestamps, song.duration, song.bpm, difficulty, nullptr);
        if (chart.steps.empty()) {
            error = "生成的谱面为空（节拍数据不足）";
            return false;
        }

        // 封面只支持 PNG：批量时不因封面问题中断，非 PNG 直接忽略
        std::string coverSource;
        if (!ws_.params.cover.empty() && endsWithNoCase(ws_.params.cover, ".png") &&
            fileExists(ws_.params.cover)) {
            coverSource = ws_.params.cover;
        }

        const std::string outDir  = dirName(zipPath);
        const std::string workDir = joinPath(outDir.empty() ? exeDirectory() : outDir, "_work");
        if (!ensureDirectory(workDir)) {
            error = "无法创建中间产物目录: " + workDir;
            return false;
        }

        ChartExportOptions opt;
        opt.zipPath       = zipPath;
        opt.audioPath     = song.path;
        opt.songInLevel   = song.name;
        opt.songFilename  = song.name;
        opt.coverSource   = coverSource;
        opt.artist        = ws_.params.artist;
        opt.author        = ws_.params.author;
        opt.levelName     = ws_.params.desc;
        opt.workDir       = workDir;
        opt.bpm           = song.bpm;
        opt.offsetMs      = chart.stats.offsetSec * 1000.0;
        opt.durationSec   = song.duration;
        opt.enableEffects = ws_.params.effects;
        opt.coverWidth    = 1920;
        opt.coverHeight   = 1080;

        ZipExporter exporter(zipPath);
        res = exporter.exportChart(chart, opt);
        if (!res.ok) {
            error = res.error.empty() ? std::string("导出失败") : res.error;
            return false;
        }
        return true;
    }

    // 取值：兼容 "/name:P7" 与词法把值并进键名的 "/name:{song}_{diff}" 两种形态
    static std::string batchValue(const CmdArgs& args, const std::string& key) {
        std::string v = args.get(key, std::string());
        if (!v.empty()) {
            return v;
        }
        const std::string prefix = key + ":";
        for (const std::string& k : args.keys) {
            if (k.size() > prefix.size() && k.compare(0, prefix.size(), prefix) == 0) {
                return k.substr(prefix.size());
            }
        }
        return std::string();
    }

    // 未知参数校验：允许 "键:值" 被词法并成一体的写法
    bool checkBatchKeys(const CmdArgs& args, std::initializer_list<const char*> allowed) {
        for (const std::string& k : args.keys) {
            bool ok = false;
            for (const char* a : allowed) {
                const std::string key(a);
                if (k == key || k.compare(0, key.size() + 1, key + ":") == 0) {
                    ok = true;
                    break;
                }
            }
            if (!ok) {
                ui_.err("[参数错误] batch 不支持参数 /" + k +
                        "，可用参数: /d /difficulty /out /seed /name");
                return false;
            }
        }
        return true;
    }

    void cmdBatch(const CmdArgs& args) {
        if (!checkBatchKeys(args, {"d", "difficulty", "out", "seed", "name"})) {
            return;
        }
        if (ws_.songs.empty()) {
            ui_.err("[batch] 工作区没有歌曲，请先 add <音频文件>");
            return;
        }
        std::string diffText = batchValue(args, "d");
        if (diffText.empty()) {
            diffText = batchValue(args, "difficulty");
        }
        // 词法层会把 "1,7" 拆成裸值 "1" + 位置参数 ",7"，这里重新拼回去
        for (const std::string& pos : args.positional) {
            diffText += pos;
        }
        if (diffText.empty()) {
            ui_.err("[batch] 缺少 /d: 难度列表，例：batch /d:P1,P7,P12");
            return;
        }
        std::vector<int> diffs;
        std::string      parseError;
        if (!parseDifficultyList(diffText, diffs, parseError)) {
            ui_.err("[batch] " + parseError);
            return;
        }

        const std::string outArg = batchValue(args, "out");
        std::string       outDir;
        if (outArg.empty()) {
            outDir = joinPath(exeDirectory(), std::string("batch_") + batchStamp());
        } else {
            outDir = isAbsolutePath(outArg) ? outArg : joinPath(exeDirectory(), outArg);
        }
        if (!ensureDirectory(outDir) ||
            !dirWritable(outDir, joinPath(outDir, "__bw_write_probe.tmp"))) {
            ui_.err("[batch] 输出目录不可写: " + outDir);
            return;
        }

        bool              seedFixed = false;
        unsigned          seedValue = ws_.params.seed;
        const std::string seedText  = batchValue(args, "seed");
        if (!seedText.empty()) {
            char*      endPtr = nullptr;
            const long v      = std::strtol(seedText.c_str(), &endPtr, 10);
            if (endPtr == nullptr || *endPtr != '\0' || v < 0) {
                ui_.err("[batch] /seed: 需要非负整数，收到: " + seedText);
                return;
            }
            seedValue = static_cast<unsigned>(v);
            seedFixed = true;
        }

        const std::string nameTpl   = batchValue(args, "name");
        const std::size_t totalJobs = ws_.songs.size() * diffs.size();

        ui_.stage(format("批量处理开始：%llu 首曲 × %llu 个难度 = %llu 个任务",
                         static_cast<unsigned long long>(ws_.songs.size()),
                         static_cast<unsigned long long>(diffs.size()),
                         static_cast<unsigned long long>(totalJobs)));
        ui_.plain("        输出目录: " + outDir);
        if (seedFixed) {
            ui_.plain(format("        随机种子: 全部使用 %u", seedValue));
        } else {
            ui_.plain(format("        随机种子: 从 %u 起按曲序递增（每首 +1）", seedValue));
        }
        ui_.plain("        批量只做 生成 + 导出，不自动 tidy / insert");

        std::vector<std::string> failures;
        std::vector<std::string> okList;
        std::size_t              done    = 0;
        std::size_t              okCount = 0;

        for (std::size_t si = 0; si < ws_.songs.size(); ++si) {
            const SongEntry& song = ws_.songs[si];
            if (song.timestamps.empty()) {
                for (int d : diffs) {
                    ++done;
                    failures.push_back(
                        format("%s P%d：歌曲没有节拍数据（需重新 add 分析）", song.name.c_str(), d));
                    ui_.warn(format("[%llu/%llu] 跳过 %s P%d：无节拍数据",
                                    static_cast<unsigned long long>(done),
                                    static_cast<unsigned long long>(totalJobs), song.name.c_str(),
                                    d));
                }
                continue;
            }
            const unsigned seedUsed =
                seedFixed ? seedValue : (seedValue + static_cast<unsigned>(si));
            const std::string stem = batchSongStem(song);

            for (int d : diffs) {
                ++done;
                std::string fname;
                if (nameTpl.empty()) {
                    fname = format("%s_P%d", stem.c_str(), d);
                } else {
                    fname = batchApplyNameTemplate(nameTpl, stem, d, static_cast<int>(si) + 1);
                }
                if (fname.empty()) {
                    fname = format("%s_P%d", stem.c_str(), d);
                }
                const std::string zipPath = joinPath(outDir, fname + ".zip");

                ChartExportResult res;
                std::string       err;
                if (!batchOne(song, d, seedUsed, zipPath, res, err)) {
                    failures.push_back(
                        format("%s P%d（种子 %u）：%s", song.name.c_str(), d, seedUsed, err.c_str()));
                    ui_.warn(format("[%llu/%llu] 失败 %s P%d：%s",
                                    static_cast<unsigned long long>(done),
                                    static_cast<unsigned long long>(totalJobs), song.name.c_str(), d,
                                    err.c_str()));
                    continue;
                }
                ++okCount;
                okList.push_back(fname + ".zip");
                ui_.ok(format("[%llu/%llu] %s P%d ｜ 种子 %u ｜ %d 块砖 ｜ %d 条 actions ｜ %.2f MB",
                              static_cast<unsigned long long>(done),
                              static_cast<unsigned long long>(totalJobs), song.name.c_str(), d,
                              seedUsed, res.tileCount, res.eventTotal,
                              static_cast<double>(res.zipBytes) / (1024.0 * 1024.0)));
            }
        }

        ui_.stage("批量处理汇总");
        ui_.plain(format("  成功 %llu 个 ｜ 失败 %llu 个 ｜ 共 %llu 个任务",
                         static_cast<unsigned long long>(okCount),
                         static_cast<unsigned long long>(failures.size()),
                         static_cast<unsigned long long>(totalJobs)));
        ui_.plain("  输出目录: " + outDir);
        if (!failures.empty()) {
            ui_.plain("  失败明细:");
            for (const std::string& f : failures) {
                ui_.plain("    - " + f);
            }
        }
        if (!okList.empty()) {
            ui_.plain("  成功文件:");
            for (const std::string& f : okList) {
                ui_.plain("    - " + f);
            }
        }
        if (failures.empty()) {
            ui_.ok("[batch] 全部成功");
        } else {
            ui_.warn("[batch] 已完成，其中有失败项，详见上方汇总");
        }
    }

    void cmdOpen(const CmdArgs& args) {
        if (!checkKeys(args, {"merge", "info"}, "open")) {
            return;
        }
        if (args.positional.empty()) {
            ui_.err("[open] 用法：open <文件.adofai|文件.zip> [/merge] [/info]");
            return;
        }
        std::string path = args.positional[0];
        if (!fileExists(path)) {
            const std::string alt = joinPath(exeDirectory(), path);
            if (fileExists(alt)) {
                path = alt;
            }
        }
        if (!fileExists(path)) {
            ui_.err("[open] 文件不存在: " + args.positional[0]);
            return;
        }
        const std::string extractDir = joinPath(ws_.resolveWorkDir(), "import");
        if (!ensureDirectory(extractDir)) {
            ui_.err("[open] 无法创建导入临时目录: " + extractDir);
            return;
        }

        adofai::SourceInfo src;
        ChartPath          loaded;
        std::string        error;
        if (!adofai::loadChart(path, extractDir, src, loaded, error)) {
            ui_.err("[open] 读取失败: " + error);
            return;
        }

        // /info：只打印信息，不改变工作区
        if (args.has("info")) {
            ui_.stage("谱面信息（未载入）：" + fileName(path));
            ui_.plain(format("  砖数 %llu ｜ BPM %.3f ｜ offset %.3f ms ｜ actions %llu 条 ｜ 中旋 %d 块",
                             static_cast<unsigned long long>(loaded.steps.size()), src.bpm,
                             src.offsetMs,
                             static_cast<unsigned long long>(src.rawActions.size()),
                             loaded.stats.midSpinCount));
            ui_.plain(format("  末砖时间 %.3f s ｜ 转子 %d 块 ｜ 来源 %s ｜ 音频 %s",
                             loaded.stats.endTimeSec, loaded.stats.twirlCount,
                             src.fromZip ? "zip 谱面包" : "单个 .adofai",
                             src.audioPath.empty() ? "未找到（导出会报错）"
                                                   : fileName(src.audioPath).c_str()));
            return;
        }

        const bool mergeInto = args.has("merge") && ws_.hasChart;
        if (args.has("merge") && !ws_.hasChart) {
            ui_.warn("[open] 当前没有谱面，/merge 退化为普通导入");
        }

        if (mergeInto) {
            const std::size_t baseCount = ws_.chart.steps.size();
            const double period     = 60.0 / (src.bpm > 0.0 ? src.bpm : 120.0);
            double       t = ws_.chart.times.empty() ? 0.0 : ws_.chart.times.back();
            int          heading = ws_.chart.steps.empty() ? 0 : ws_.chart.steps.back().absAngle;
            double       cx = 0.0;
            double       cy = 0.0;
            if (!ws_.chart.points.empty()) {
                cx = ws_.chart.points.back().x / kCellSize;
                cy = ws_.chart.points.back().y / kCellSize;
            }
            // 从上一块砖的朝向再走一格，接到新谱面的第一块砖
            double dx = 0.0;
            double dy = 0.0;
            angleVector(heading, dx, dy);
            cx += dx;
            cy += dy;

            for (std::size_t i = 0; i < loaded.steps.size(); ++i) {
                Step s = loaded.steps[i];
                const double turn = s.midSpin ? 0.0 : (s.angle - 360.0 * s.twirl);
                if (!s.midSpin) {
                    heading = adofai::norm360(static_cast<long long>(heading) + std::llround(turn));
                }
                t += std::fabs(turn) / 180.0 * period;
                s.index       = static_cast<int>(baseCount + i);
                s.absAngle    = heading;
                s.time        = t;
                s.onsetTime   = t;
                s.deviationMs = 0.0;
                s.pos.x       = cx * kCellSize;
                s.pos.y       = cy * kCellSize;
                angleVector(heading, dx, dy);
                cx += dx;
                cy += dy;

                ws_.chart.steps.push_back(s);
                ws_.chart.points.push_back(s.pos);
                ws_.chart.times.push_back(t);
            }
            // actions 挂到砖序号上，跟着整体后移，不重排时间轴
            for (const ChartEvent& e : loaded.events) {
                ChartEvent ne   = e;
                ne.floor        = e.floor + static_cast<int>(baseCount);
                ne.seq          = static_cast<int>(ws_.chart.events.size());
                ws_.chart.events.push_back(ne);
            }
            ws_.chart.stats.tileCount  = static_cast<int>(ws_.chart.steps.size());
            ws_.chart.stats.totalMoves = ws_.chart.steps.empty()
                                             ? 0
                                             : static_cast<int>(ws_.chart.steps.size()) - 1;
            ws_.chart.stats.endTimeSec = ws_.chart.times.empty() ? 0.0 : ws_.chart.times.back();
        } else {
            ws_.chart            = std::move(loaded);
            ws_.hasChart         = true;
            ws_.chartDifficulty  = 0;
            ws_.chartSeed        = 0;
            ws_.chartSpecial     = false;
            ws_.chartBpm         = src.bpm;
            ws_.chartOffsetSec   = src.offsetMs / 1000.0;
            ws_.chartDurationSec = ws_.chart.stats.endTimeSec;
            ws_.chartSongName    = src.audioName.empty() ? fileName(path) : src.audioName;
            ws_.chartSongId      = 0;
            for (const SongEntry& s : ws_.songs) {
                if (!src.audioPath.empty() && s.path == src.audioPath) {
                    ws_.chartSongId = s.id;
                    break;
                }
            }
        }

        ws_.hasImportedSource  = true;
        ws_.importedSource     = src;
        ws_.importedSourcePath = path;

        ui_.ok(format("[open] %s 已%s：%llu 块砖 ｜ BPM %.3f ｜ offset %.3f ms ｜ actions %llu 条",
                      fileName(path).c_str(), mergeInto ? "接在当前谱面后" : "载入",
                      static_cast<unsigned long long>(ws_.chart.steps.size()), src.bpm, src.offsetMs,
                      static_cast<unsigned long long>(ws_.chart.events.size())));
        ui_.plain("        导出（export）时以原始 level.adofai 为模板回写，settings 与未知字段原样保留");
        if (!src.audioPath.empty()) {
            ui_.plain("        音频：" + src.audioPath);
        } else {
            ui_.warn("[open] 未找到音频，export 会失败；可把音频放在 .adofai 同目录并保持同名");
        }
    }

    void cmdRoundtrip(const CmdArgs& args) {
        if (!checkKeys(args, {}, "roundtrip")) {
            return;
        }
        if (!ws_.hasImportedSource || !ws_.hasChart) {
            ui_.err("[roundtrip] 当前谱面不是导入的，没有可对照的原始数据（请先 open 一个谱面）");
            return;
        }
        const std::string dir = joinPath(ws_.resolveWorkDir(), "roundtrip");
        if (!ensureDirectory(dir)) {
            ui_.err("[roundtrip] 无法创建比对目录: " + dir);
            return;
        }
        const std::string zipOut = joinPath(dir, "roundtrip.zip");
        std::string       error;
        ChartExportResult result;
        if (!ws_.exportZip(zipOut, std::string(), ui_, error, result)) {
            ui_.err("[roundtrip] 导出失败: " + error);
            return;
        }

        // 读回刚导出的 level.adofai，与当初导入的原始数据逐项比对
        std::string text;
        std::string perr;
        if (!adofai::readTextFile(result.levelPath, text, perr)) {
            ui_.err("[roundtrip] 读回导出结果失败: " + perr);
            return;
        }
        adofai::SourceInfo exported;
        ChartPath          exportedChart;
        if (!adofai::parseLevelText(text, exported, exportedChart, perr)) {
            ui_.err("[roundtrip] 导出的 level.adofai 无法解析: " + perr);
            return;
        }

        const adofai::RoundtripReport rep = adofai::compareRoundtrip(ws_.importedSource, exported);
        ui_.stage("roundtrip 对比结果");
        ui_.plain(format("  angleData 原始 %llu / 导出 %llu ｜ 逐元素不一致 %d 处",
                         static_cast<unsigned long long>(rep.angleCountOrig),
                         static_cast<unsigned long long>(rep.angleCountNew), rep.angleMismatch));
        ui_.plain(format("  actions   原始 %d / 导出 %d", rep.actionCountOrig, rep.actionCountNew));
        ui_.plain(format("  settings  bpm %.6f / %.6f（%s）｜ offset %.6f / %.6f ms（%s）", rep.bpmOrig,
                         rep.bpmNew, rep.bpmSame ? "一致" : "不一致", rep.offsetOrig, rep.offsetNew,
                         rep.offsetSame ? "一致" : "不一致"));
        std::size_t shown = 0;
        for (const std::string& d : rep.details) {
            if (shown >= 20) {
                ui_.plain(format("  ... 其余 %llu 条差异省略",
                                 static_cast<unsigned long long>(rep.details.size() - shown)));
                break;
            }
            ui_.plain("  · " + d);
            ++shown;
        }
        ui_.plain("  比对文件: " + result.levelPath);
        if (!ws_.importedSource.rawText.empty() &&
            text.size() == ws_.importedSource.rawText.size() &&
            text == ws_.importedSource.rawText) {
            ui_.plain("  文本逐字节一致（谱面未改动，原样回写原始 level.adofai）");
        } else {
            ui_.plain("  文本由模板重建（字段与数值一致，缩进格式按 json 重新排版）");
        }
        if (rep.ok) {
            ui_.ok("[roundtrip] 一致：导入 → 导出内容完全相同");
        } else {
            ui_.warn("[roundtrip] 存在差异，详见上面的差异列表");
        }
    }

    // -----------------------------------------------------------------------
    //  tidy / arrange —— 谱面整理
    //  ---------------------------------------------------------------------
    //  两条硬约束（与 ChartTidy.h 的设计准则一致）：
    //    1) 砖块时间戳一字不动：不调倍率、不加 SetSpeed、不重排时长；
    //       几何整理只允许在"同拍长走法"之间换方向（见 ChartGeomTidy.h）。
    //    2) 绝不自行添加任何特效：不写 events、不加 AddText；
    //       数字提示只在显式 /hint 时生成。
    // -----------------------------------------------------------------------
    void cmdTidy(const CmdArgs& args) {
        if (!checkKeys(args,
                       {"level", "lvl", "min", "gap", "hint", "nohint", "fix", "nofix", "preview",
                        "scale"},
                       "tidy")) {
            return;
        }
        if (!args.positional.empty()) {
            ui_.err("[参数错误] tidy 不接受位置参数，收到: " + args.positional[0] +
                    "（请用 /level:7 这类形式）");
            return;
        }
        if (!ws_.hasChart) {
            ui_.err("[tidy] 当前没有谱面，请先 build 生成谱面");
            return;
        }

        TidyOptions opt;
        opt.minGapSec    = 0.0;  // 仅作"过密砖对"度量；0 = 按半拍网格自适应
        opt.addHints     = args.has("hint");  // 默认不加任何装饰
        opt.fixAnomalies = !args.has("nofix");
        opt.previewOnly  = args.has("preview");

        const std::string lvlRaw = args.has("level") ? args.get("level") : args.get("lvl");
        if (!lvlRaw.empty()) {
            char*      end = nullptr;
            const long v   = std::strtol(lvlRaw.c_str(), &end, 10);
            if (end == lvlRaw.c_str() || v < 1 || v > 10) {
                ui_.err("[参数错误] /level 需为 1~10 的整数（整理强度，默认 5），收到: " + lvlRaw);
                return;
            }
            opt.level = static_cast<int>(v);
        }

        const std::string minRaw = args.has("min") ? args.get("min") : args.get("gap");
        if (!minRaw.empty()) {
            char*        end = nullptr;
            const double v   = std::strtod(minRaw.c_str(), &end);
            if (end == minRaw.c_str() || v <= 0.0 || v > 3.0) {
                ui_.err("[参数错误] /min 需为 0~3 之间的秒数（过密砖对的度量阈值），收到: " + minRaw);
                return;
            }
            opt.minGapSec = v;
        }
        const std::string scaleRaw = args.get("scale");
        if (!scaleRaw.empty()) {
            char*        end = nullptr;
            const double v   = std::strtod(scaleRaw.c_str(), &end);
            if (end == scaleRaw.c_str() || v < 10.0 || v > 300.0) {
                ui_.err("[参数错误] /scale 需为 10~300 的百分比，收到: " + scaleRaw);
                return;
            }
            opt.hintScale = v;
        }

        // 预览模式：在副本上整理，报告后丢弃，工作区谱面与磁盘均不变
        ChartPath  draft = ws_.chart;
        TidyReport rep   = ChartTidy::apply(draft, ws_.chartBpm, opt);
        if (!rep.ok) {
            ui_.err("[tidy] 整理失败: " + (rep.log.empty() ? std::string("谱面结构异常") : rep.log));
            return;
        }
        if (!opt.previewOnly) {
            ws_.chart = std::move(draft);
        }
        printTidyReport(rep, opt);
    }

    void printTidyReport(const TidyReport& rep, const TidyOptions& opt) {
        ui_.stage(rep.preview ? "谱面整理预览（未落盘）" : "谱面整理完成");
        ui_.plain(format("  整理等级 /level:%d（越高越彻底、耗时越长）｜ 轮数 %d ｜ 评估 %lld 次 ｜ 结果%s",
                         rep.level, rep.passes, rep.evaluations,
                         rep.accepted ? "采纳" : "原样保留（未找到更优布局）"));
        ui_.plain(format(
            "  分级计划       : 单砖 %d 轮 ＋ 双砖 %d 轮 ＋ 交叉 %d 轮 ＋ 重启 %d 轮",
            rep.planSingle, rep.planPair, rep.planCross, rep.planRestart));
        ui_.plain(format("  处理耗时       : 几何引擎 %.3f ms ｜ tidy 总计 %.3f ms ｜ 交叉项评估 %lld 次",
                         rep.geomElapsedMs, rep.totalElapsedMs, rep.crossEvaluations));
        const double grid = 0.5 * 60.0 / ((ws_.chartBpm > 0.0) ? ws_.chartBpm : 120.0);
        ui_.plain(format("  开关           : 异常砖复位 %s ｜ 过密阈值 %.3f s%s ｜ 数字提示 %s",
                         opt.fixAnomalies ? "开" : "关",
                         (opt.minGapSec > 0.0) ? opt.minGapSec : grid,
                         (opt.minGapSec > 0.0) ? "" : "(自适应半拍)",
                         opt.addHints ? "开" : "关"));
        ui_.plain("  ---- 整理前 ----");
        ui_.plain(format("  节奏基线       : 末砖 %.3f s ｜ 最小间距 %.3f s ｜ 过密砖对 %d ｜ 变速窗口 %d 个",
                         rep.endTimeBefore, rep.minGapSecBefore, rep.tightPairsBefore,
                         rep.speedEventCount));
        ui_.plain(format("  重叠砖         : 重复占格 %d 块 ｜ 不同格子 %d 个", rep.overlapTilesBefore,
                         rep.distinctCellsBefore));
        ui_.plain(format("  杂乱布局       : 方向抖动 %d 处 ｜ 路径自交 %d 处 ｜ 版面包围盒 %d 格",
                         rep.jitterBefore, rep.crossingsBefore, rep.spanCellsBefore));
        ui_.plain(format("  飞砖           : 步长越格 %d 处 ｜ 最大步长 %d 格", rep.flyBefore,
                         rep.maxStepCellsBefore));
        ui_.plain(format(
            "  异常砖         : 非法转角 %d（守恒修复 %d / 保留 %d）｜ 错误中旋 %d ｜ 错误转子 %d",
            rep.illegalAngleCount, rep.illegalAngleFixed, rep.illegalAngleKept,
            rep.wrongMidSpinCount, rep.wrongTwirlCount));
        ui_.plain("  ---- 整理动作 ----");
        ui_.plain(format("  90° 转向翻转 %d ｜ 掉头→中旋 %d ｜ 中旋→掉头 %d", rep.signFlips,
                         rep.midSpinPromoted, rep.midSpinDemoted));
        ui_.plain(format("  转角/中旋/转子复位 %d / %d / %d ｜ 重建坐标 %d 块", rep.angleFixed,
                         rep.midSpinFixed, rep.twirlFixed, rep.pointsRebuilt));
        if (rep.hintCount > 0) {
            ui_.plain(format("  重叠数字提示   : %d 个（/hint 显式开启）", rep.hintCount));
        } else {
            ui_.plain("  重叠数字提示   : 未添加（tidy 默认不写任何特效/装饰）");
        }
        ui_.plain("  ---- 整理后 ----");
        // 可读性整理（去空间挤压 / 断长串 / 抑制小角度）
        if (rep.readImproved) {
            ui_.plain(format(
                "  可读性         : 空间挤压 %d → %d 对（减少 %d）｜ 最长连续同角 %d → %d ｜ "
                "180°掉头 %d → %d",
                rep.readBefore.squeeze, rep.readAfter.squeeze, rep.readSqueeze,
                rep.readBefore.maxSameRun, rep.readAfter.maxSameRun, rep.readBefore.n180,
                rep.readAfter.n180));
            ui_.plain(format("                   直行砖 %d → %d ｜ 小角度砖 %d → %d ｜ 角度种类 %d → %d ｜ "
                             "打断长串 %d 处 ｜ 打断直行 %d 处",
                             rep.readBefore.straights, rep.readAfter.straights,
                             rep.readBefore.smallAngle, rep.readAfter.smallAngle,
                             rep.readBefore.angleKinds, rep.readAfter.angleKinds,
                             rep.readBroken, rep.readStraights));
            ui_.plain(std::string("                   总拍数保持不变: ") +
                      (rep.readTimingOk ? "是（逐位一致）" : "否（已回滚）"));
        } else {
            ui_.plain(format("  可读性         : 已是最优（挤压 %d 对 / 最长同角 %d / 小角度 %d，"
                             "无需改动）",
                             rep.readBefore.squeeze, rep.readBefore.maxSameRun,
                             rep.readBefore.smallAngle));
        }
        ui_.plain(format("  重叠砖         : 重复占格 %d 块（前 %d）｜ 不同格子 %d 个", rep.overlapTilesAfter,
                         rep.overlapTilesBefore, rep.distinctCellsAfter));
        ui_.plain(format("  杂乱布局       : 方向抖动 %d 处（前 %d）｜ 路径自交 %d 处（前 %d）｜ 包围盒 %d 格（前 %d）",
                         rep.jitterAfter, rep.jitterBefore, rep.crossingsAfter, rep.crossingsBefore,
                         rep.spanCellsAfter, rep.spanCellsBefore));
        ui_.plain(format("  飞砖           : 步长越格 %d 处（前 %d，已消除 %d）｜ 最大步长 %d 格（前 %d）",
                         rep.flyAfter, rep.flyBefore, rep.flyFixed, rep.maxStepCellsAfter,
                         rep.maxStepCellsBefore));
        ui_.plain(format("  节奏           : 末砖 %.3f s ｜ 最小间距 %.3f s ｜ 过密砖对 %d", rep.endTimeAfter,
                         rep.minGapSecAfter, rep.tightPairsAfter));
        ui_.plain("  ---- 时间戳守恒验收 ----");
        ui_.plain(format("  末砖时间漂移   : %.9f ms（要求 0）", rep.totalDriftMs));
        ui_.plain(format("  单砖最大漂移   : %.9f ms（要求 0）", rep.timeDriftMaxMs));
        ui_.plain(format("  时间戳逐位比对 : %s", rep.timestampsBitIdentical
                                                       ? "完全一致（bit-for-bit 相等）"
                                                       : "存在末位差异（见漂移值）"));
        ui_.plain(format("  全谱时长       : %.9f s → %.9f s ｜ BPM %.4f（未改）", rep.endTimeBefore,
                         rep.endTimeAfter, ws_.chartBpm));
        if (rep.timingPreserved && rep.timestampsBitIdentical) {
            ui_.plain("  结论：全部砖块时间戳逐位未变，节奏与 BPM 未改变；tidy 未写入任何特效事件。");
        } else if (rep.timingPreserved) {
            ui_.plain("  结论：时间漂移低于 1e-6 ms，节奏口径不变；存在末位浮点差异，见上表。");
        } else {
            ui_.warn("  结论：存在时间漂移（多因非法转角被吸附），详见上方异常砖统计。");
        }
        if (!rep.log.empty()) {
            std::string acc;
            for (char c : rep.log) {
                if (c == '\n') {
                    if (!acc.empty()) {
                        ui_.plain("  " + acc);
                    }
                    acc.clear();
                } else {
                    acc.push_back(c);
                }
            }
            if (!acc.empty()) {
                ui_.plain("  " + acc);
            }
        }
        if (rep.preview) {
            ui_.plain("  预览模式：仅报告，未修改工作区谱面、未写任何文件。");
        }
    }

    // -----------------------------------------------------------------------
    //  set
    // -----------------------------------------------------------------------
    void cmdSet(const CmdArgs& args) {
        if (args.empty()) {
            printParams();
            return;
        }
        if (!args.positional.empty()) {
            // set difficulty 这类单键查询，也允许 set difficulty:P12 的裸写法
            for (const std::string& token : args.positional) {
                const std::size_t sep = token.find_first_of(":=");
                std::string       key;
                std::string       value;
                if (sep == std::string::npos) {
                    key = token;
                } else {
                    key   = token.substr(0, sep);
                    value = token.substr(sep + 1);
                }
                if (!setOne(key, value)) {
                    return;
                }
            }
        }
        for (std::size_t i = 0; i < args.keys.size(); ++i) {
            if (!setOne(args.keys[i], args.values[i])) {
                return;
            }
        }
    }

    bool setOne(const std::string& rawKey, const std::string& rawValue) {
        const std::string key = toLowerCopy(rawKey);
        std::string       msg;

        if (rawValue.empty()) {
            const std::string cur = paramText(key);
            if (cur.empty()) {
                ui_.err("[参数错误] set 不支持键 " + rawKey +
                        "，可用: d|difficulty, seed, special, twirl, midspin, speed, hold, "
                        "effects, cover, workdir, artist, author, desc");
                return false;
            }
            ui_.plain(key + " = " + cur);
            return true;
        }

        if (applyParam(key, rawValue, msg)) {
            ui_.ok(msg);
            return true;
        }
        ui_.err(msg);
        return false;
    }

    // -----------------------------------------------------------------------
    //  参数表：唯一的键 -> 字段映射入口（build 开关与 set 共用）
    // -----------------------------------------------------------------------
    bool applyParam(const std::string& key, const std::string& value, std::string& msg) {
        if (key == "rhythm") {
            bool flag = false;
            if (!parseBoolText(value, flag)) {
                msg = "[参数错误] rhythm 只接受 on/off（收到: " + value + "）";
                return false;
            }
            ws_.params.rhythm = flag;
            msg = flag ? "节奏模式 = 按音节/音符密度排砖" : "节奏模式 = BPM 网格（每拍一块）";
            return true;
        }
        if (key == "path") {
            const std::string v = toLowerCopy(value);
            if (v == "greedy") {
                ws_.params.pathMode = "greedy";
                msg = "走位策略 = greedy（逐步打分，默认）";
                return true;
            }
            if (v == "template") {
                ws_.params.pathMode = "template";
                msg = "走位策略 = template（段落配方）";
                return true;
            }
            if (v == "polygon") {
                ws_.params.pathMode = "polygon";
                msg = "走位策略 = polygon（多边形循环，支持任意角度）";
                return true;
            }
            msg = "[参数错误] path 只接受 greedy / template / polygon，收到: " + value;
            return false;
        }
        if (key == "d" || key == "difficulty") {
            const int d = parseDifficultyText(value);
            if (d == 0) {
                msg = "[参数错误] 难度必须是 P1~P20 或 1~20，收到: " + value;
                return false;
            }
            ws_.params.difficulty = d;
            msg = format("难度 = P%d", d);
            return true;
        }
        if (key == "seed") {
            if (value.empty()) {
                msg = "[参数错误] seed 不能为空";
                return false;
            }
            char* end = nullptr;
            const unsigned long v = std::strtoul(value.c_str(), &end, 10);
            if (end == nullptr || *end != '\0' || v > 0xFFFFFFFFUL) {
                msg = "[参数错误] seed 必须是 32 位无符号整数，收到: " + value;
                return false;
            }
            ws_.params.seed = static_cast<unsigned int>(v);
            msg             = format("种子 = %u", ws_.params.seed);
            return true;
        }
        if (key == "special" || key == "twirl" || key == "midspin" || key == "speed" ||
            key == "hold" || key == "effects") {
            bool flag = false;
            if (!parseBoolText(value, flag)) {
                msg = "[参数错误] " + key + " 只接受 on/off（收到: " + value + "）";
                return false;
            }
            if (key == "special") {
                ws_.params.special = flag;
                // 母开关即「全部特殊砖」总闸：开则恢复四类特殊砖，关则仅置总闸
                if (flag) {
                    ws_.params.twirl   = true;
                    ws_.params.midSpin = true;
                    ws_.params.speed   = true;
                    ws_.params.hold    = true;
                }
                msg = std::string("special = ") + (flag ? "on（转子/中旋/变速/长按 全部开启）" : "off（全部特殊砖关闭）");
                return true;
            }
            if (key == "twirl") {
                ws_.params.twirl = flag;
            } else if (key == "midspin") {
                ws_.params.midSpin = flag;
            } else if (key == "speed") {
                ws_.params.speed = flag;
            } else if (key == "hold") {
                ws_.params.hold = flag;
            } else {
                ws_.params.effects = flag;
            }
            msg = key + " = " + (flag ? "on" : "off");
            return true;
        }
        if (key == "cover") {
            if (!value.empty() && !endsWithNoCase(value, ".png")) {
                msg = "[参数错误] cover 只支持 PNG（当前无图像转码库），收到: " + value;
                return false;
            }
            if (!value.empty() && !fileExists(value)) {
                msg = "[参数错误] cover 文件不存在: " + value;
                return false;
            }
            ws_.params.cover = value;
            msg              = "封面 = " + (value.empty() ? std::string("自动生成") : value);
            return true;
        }
        if (key == "workdir") {
            ws_.params.workdir = value;
            msg                = "中间产物目录 = " + ws_.resolveWorkDir();
            return true;
        }
        if (key == "artist") {
            ws_.params.artist = value;
            msg               = "artist = " + value;
            return true;
        }
        if (key == "author") {
            ws_.params.author = value;
            msg               = "author = " + value;
            return true;
        }
        if (key == "desc") {
            ws_.params.desc = value;
            msg             = "desc = " + value;
            return true;
        }
        msg = "[参数错误] set 不支持键 " + key +
              "，可用: d|difficulty, seed, special, twirl, midspin, speed, hold, effects, "
              "cover, workdir, artist, author, desc";
        return false;
    }

    // build 的开关：/nospecial 等取反开关等价于 special:off
    bool applyArgsToParams(const CmdArgs& args, const std::string& cmdName) {
        static const struct {
            const char* noKey;
            const char* key;
        } kNega[] = {{"nospecial", "special"},  {"notwirl", "twirl"},
                     {"nomidspin", "midspin"},  {"nospeed", "speed"},
                     {"nohold", "hold"},        {"noeffects", "effects"}};

        for (const auto& item : kNega) {
            if (!args.has(item.noKey)) {
                continue;
            }
            if (!args.get(item.noKey).empty()) {
                ui_.err(std::string("[参数错误] /") + item.noKey + " 是开关，不带值");
                return false;
            }
            std::string msg;
            if (!applyParam(item.key, "off", msg)) {
                ui_.err(msg);
                return false;
            }
            ui_.plain("        " + msg);
        }

        for (std::size_t i = 0; i < args.keys.size(); ++i) {
            const std::string& k = args.keys[i];
            if (k == "nospecial" || k == "notwirl" || k == "nomidspin" || k == "nospeed" ||
                k == "nohold" || k == "noeffects" || k == "name") {
                continue;
            }
            if (args.values[i].empty()) {
                ui_.err("[参数错误] /" + k + " 需要一个值，例如 /" + k + ":P7");
                return false;
            }
            std::string msg;
            if (!applyParam(k, args.values[i], msg)) {
                ui_.err(msg);
                return false;
            }
            ui_.plain("        " + msg);
        }
        (void)cmdName;
        return true;
    }

    std::string paramText(const std::string& key) const {
        if (key == "d" || key == "difficulty") {
            return format("P%d", ws_.params.difficulty);
        }
        if (key == "seed") {
            return std::to_string(ws_.params.seed);
        }
        if (key == "special") {
            return ws_.params.special ? "on" : "off";
        }
        if (key == "twirl") {
            return ws_.params.twirl ? "on" : "off";
        }
        if (key == "midspin") {
            return ws_.params.midSpin ? "on" : "off";
        }
        if (key == "speed") {
            return ws_.params.speed ? "on" : "off";
        }
        if (key == "hold") {
            return ws_.params.hold ? "on" : "off";
        }
        if (key == "effects") {
            return ws_.params.effects ? "on" : "off";
        }
        if (key == "cover") {
            return ws_.params.cover.empty() ? std::string("自动生成") : ws_.params.cover;
        }
        if (key == "workdir") {
            return ws_.resolveWorkDir();
        }
        if (key == "artist") {
            return ws_.params.artist;
        }
        if (key == "author") {
            return ws_.params.author;
        }
        if (key == "desc") {
            return ws_.params.desc;
        }
        return std::string();
    }

    void printParams() {
        ui_.stage("当前参数（set <键>:<值> 修改）");
        ui_.plain(format("  难度       P%d        (/d 或 difficulty)", ws_.params.difficulty));
        ui_.plain(format("  种子       %u      (/seed)", ws_.params.seed));
        ui_.plain(std::string("  特殊砖总开关 ") + (ws_.params.special ? "on" : "off") +
                  "   (/special:on|off)");
        ui_.plain(std::string("  转子/中旋/变速/长按 ") +
                  (ws_.params.twirl ? "on" : "off") + "/" + (ws_.params.midSpin ? "on" : "off") +
                  "/" + (ws_.params.speed ? "on" : "off") + "/" + (ws_.params.hold ? "on" : "off") +
                  (ws_.params.special ? "" : "  （母开关 off，实际全部关闭）"));
        ui_.plain(std::string("  视角/轨道/滤镜事件 ") + (ws_.params.effects ? "on" : "off") +
                  "   (/effects:on|off)");
        ui_.plain("  封面       " + paramText("cover"));
        ui_.plain("  中间产物   " + ws_.resolveWorkDir());
        ui_.plain("  artist     " + ws_.params.artist);
        ui_.plain("  author     " + ws_.params.author);
        ui_.plain("  desc       " + ws_.params.desc);
    }

    // -----------------------------------------------------------------------
    //  info
    // -----------------------------------------------------------------------
    void cmdInfo(const CmdArgs& args) {
        if (!checkKeys(args, {}, "info")) {
            return;
        }
        ui_.stage(std::string(kAppVersion) + " 工作区状态");

        const SongEntry* sel = ws_.selected();
        std::string      selText = "（无）";
        if (sel != nullptr) {
            selText = format("#%d %s", ws_.selectedId, sel->title.c_str());
        }
        ui_.plain(format("歌曲数量: %llu 首，当前选中: %s",
                         static_cast<unsigned long long>(ws_.songs.size()), selText.c_str()));
        if (sel != nullptr) {
            ui_.plain(format("  BPM %.1f（拍长 %.6f s, 第一拍 %.3f s）｜ 节拍 %llu ｜ 时长 %s ｜ %d Hz",
                             sel->bpm, sel->periodSec, sel->firstBeat,
                             static_cast<unsigned long long>(sel->timestamps.size()),
                             timeText(sel->duration).c_str(), sel->sampleRate));
            ui_.plain("  路径: " + sel->path);
        }

        printParams();

        if (!ws_.hasChart) {
            ui_.plain("");
            ui_.plain("谱面: 尚未 build");
        } else {
            const ChartPathStats& st = ws_.chart.stats;
            ui_.plain("");
            ui_.stage("最近一次谱面");
            ui_.plain(format("  难度 P%d ｜ 种子 %u ｜ 曲目 #%d %s", ws_.chartDifficulty,
                             ws_.chartSeed, ws_.chartSongId, ws_.chartSongName.c_str()));
            ui_.plain(format("  %llu 块砖 / %llu 次移动 ｜ 防呆转向 %d ｜ 180° 折返 %d",
                             static_cast<unsigned long long>(st.tileCount),
                             static_cast<unsigned long long>(st.totalMoves), st.forcedTurnCount,
                             st.total180Count()));
            ui_.plain(format("  转子 %d / 中旋 %d / 变速 %d 段 / 长按 %d ｜ 特殊砖总开关 %s",
                             st.twirlCount, st.midSpinCount, st.speedAppliedCount, st.holdCount,
                             ws_.chartSpecial ? "on" : "off"));
            ui_.plain(format("  时间校验 offset %d ms ｜ 最大偏差 %.1f ms（容差 %.1f ms）",
                             static_cast<int>(std::lround(st.offsetSec * 1000.0)), st.maxDeviationMs,
                             st.speedToleranceMs));
        }

        if (!ws_.lastZipPath.empty()) {
            ui_.plain("最近导出: " + ws_.lastZipPath);
        } else {
            ui_.plain("最近导出: （无）");
        }
    }

    // -----------------------------------------------------------------------
    //  help
    // -----------------------------------------------------------------------
    void cmdHelp(const CmdArgs& args) {
        const std::string topic = args.positional.empty() ? std::string() : args.positional[0];

        if (!topic.empty() && topic == "build") {
            helpBuild();
            return;
        }
        if (!topic.empty() && topic == "export") {
            helpExport();
            return;
        }
        if (!topic.empty() && topic == "set") {
            helpSet();
            return;
        }
        if (!topic.empty() && (topic == "tidy" || topic == "arrange")) {
            helpTidy();
            return;
        }
        if (!topic.empty() && (topic == "insert" || topic == "effect" || topic == "then" ||
                               topic == "remove")) {
            helpEdit();
            return;
        }
        if (!topic.empty() && (topic == "undo" || topic == "redo" || topic == "history")) {
            helpUndo();
            return;
        }
        if (!topic.empty() && (topic == "save" || topic == "load" || topic == "project")) {
            helpProject();
            return;
        }
        if (!topic.empty() && (topic == "open" || topic == "roundtrip")) {
            helpOpen();
            return;
        }
        if (!topic.empty() && topic == "batch") {
            helpBatch();
            return;
        }

        ui_.stage(std::string(kAppVersion) + " 指令一览");
        ui_.plain("  add <音频文件> [/name:显示名]      导入音频并分析 BPM / 节拍（入歌曲列表）");
        ui_.plain("  list                               列出工作区歌曲（* = 当前选中）");
        ui_.plain("  select <id>                        切换当前选中歌曲");
        ui_.plain("  remove <id> | remove /all          从工作区移除（不删磁盘文件）");
        ui_.plain("  build [/d:P7] [/seed:1234] [/nospecial] ...   用当前参数生成谱面");
        ui_.plain("  export [out.zip] [/cover:cover.png]           打包 .adofai + 音频 + 封面");
        ui_.plain("  open <谱面.adofai|谱面.zip> [/merge] [/info]    导入已有谱面（可原样导出）");
        ui_.plain("  roundtrip                          导出当前谱面并与导入源逐项比对");
        ui_.plain("  undo / redo                        撤销 / 重做一步编辑（then 流水线算一步）");
        ui_.plain("  history [/n:10]                    列出最近几步编辑历史");
        ui_.plain("  save [路径.bwproj]                 保存工程（不带路径存当前目录 default.bwproj）");
        ui_.plain("  load [路径.bwproj]                 载入工程（缺失字段自动补默认值并提示）");
        ui_.plain("  batch /d:P1,P7 [/out:目录] [/seed:N] [/name:模板]  批量生成多首曲子 × 多个难度");
        ui_.plain("  tidy [/level:5] [/hint] [/nofix] [/preview]     谱面整理（时间戳不变、不加特效）");
        ui_.plain("  insert /<角度> at <起始> to <结束> [/qty:N]      区间内插入 / 整段替换砖块");
        ui_.plain("  remove at <起始> to <结束>                     删除区间砖块并重算后续坐标/时间");
        ui_.plain("  effect /<特效名> at <时间点> [/value:参数值]    写入 .adofai 的 events 事件");
        ui_.plain("  <指令> then <指令> ...                          流水线串联，从左到右顺序执行");
        ui_.plain("  set [<键>:<值>]                    查看 / 修改当前参数");
        ui_.plain("  info                               工作区与谱面概况");
        ui_.plain("  help [build|export|tidy|set|insert|effect]  帮助");
        ui_.plain("  version / cls / exit               版本 / 清屏 / 退出");
        ui_.plain("");
        ui_.plain("参数写法：cmd 风格 —— /键:值（/d:P12 /seed:1234）与 /开关（/nospecial）；");
        ui_.plain("          含空格的路径用双引号：add \"D:\\My Music\\a b.mp3\"");
        ui_.plain("输入 help build / help export / help tidy / help insert / help undo / help project / help batch 查看细节。");
    }

    void helpBatch() {
        ui_.stage("batch 用法（批量生成 + 导出）");
        ui_.plain("  batch /d:P1,P7,P12 [/out:目录] [/seed:N] [/name:模板]");
        ui_.plain("");
        ui_.plain("  /d:      难度清单，P7 与 7 等价，逗号分隔，支持区间 P1-P5");
        ui_.plain("  /out:    输出目录；不带则在程序目录建 batch_<YYYYMMDD_HHMMSS>");
        ui_.plain("  /seed:   固定随机种子；不给则按曲序递增（每首 +1），避免十首走法一样");
        ui_.plain("  /name:   文件名模板，可用 {song} {diff} {index}，含冒号请用引号包起来");
        ui_.plain("");
        ui_.plain("  默认文件名：曲名_P难度.zip（曲名去掉扩展名并替换非法字符）");
        ui_.plain("  批量只做 生成 + 导出，不自动 tidy / insert；单首失败记原因继续，最后统一汇总。");
        ui_.plain("  一次性命令行等价入口：bw.exe --batch <音频目录> -d P1,P7 -o <输出目录>");
    }

    void helpUndo() {
        ui_.stage("undo / redo / history 用法");
        ui_.plain("  undo              撤销一步");
        ui_.plain("  redo              重做一步");
        ui_.plain("  history [/n:10]   列出最近几步编辑历史（> 当前状态 ｜ x 已撤销）");
        ui_.plain("");
        ui_.plain("  实现方式：整份快照（角度序列 / 砖数 / 坐标 / 时间 / 特效 actions / 装饰 /");
        ui_.plain("            派生统计全部含在内），撤销时整体换回，不重算统计。");
        ui_.plain("  粒度：一条输入行算一步，insert then effect 这类 then 流水线整体算一步。");
        ui_.plain("  栈深：最多 32 步，超出丢弃最旧的。");
        ui_.plain("  清栈：build 与 open 之后历史清空，把当前状态当作新起点；");
        ui_.plain("        撤销后再做新编辑，会截断原来的重做分支。");
        ui_.plain("  一次性 CLI（带参数运行）不含撤销，只有交互模式有。");
    }

    void helpProject() {
        ui_.stage("save / load 用法（工程文件 .bwproj）");
        ui_.plain("  save [路径.bwproj]");
        ui_.plain("  load [路径.bwproj]");
        ui_.plain("");
        ui_.plain("  工程内容：工程版本号 / 歌曲列表（路径、BPM、节拍数、完整节拍时间戳）/ 当前选中 /");
        ui_.plain("            生成参数 / 最近一次谱面（砖、坐标、时间、特效 events、装饰、派生统计）。");
        ui_.plain("  路径规则：歌曲、封面、工作目录、导入源都按 .bwproj 所在目录存相对路径，");
        ui_.plain("            载入时还原绝对路径，整个文件夹搬走仍可用；跨盘无法相对化时保留绝对路径。");
        ui_.plain("  安全保存：先写 <文件>.tmp，写完关闭，再改名覆盖正式文件，中途失败原文件不受损坏。");
        ui_.plain("  缺省路径：save / load 不带路径时使用当前目录的 default.bwproj。");
        ui_.plain("  容错读取：缺失字段一律补默认值，并把补了哪些字段提示出来，不直接失败；");
        ui_.plain("            当前谱面不重新生成，直接沿用存档里的砖与坐标，载入后即可继续编辑 / 导出。");
    }

    void helpOpen() {
        ui_.stage("open / roundtrip 用法");
        ui_.plain("  open <文件路径> [/merge] [/info]");
        ui_.plain("  roundtrip");
        ui_.plain("");
        ui_.plain("  文件支持：单个 .adofai；以及谱面 zip（自动解出 internal 的 level.adofai 与音频/封面）");
        ui_.plain("  解析口径：只信 angleData 与 actions，settings 等其余字段原样保留，导出时原封写回；");
        ui_.plain("            未知字段作为透明数据保存，不报错。");
        ui_.plain("  角度规则：999 = 中旋；>360 或 <0 = 转子，拆成 turn + 360*twirl；拍长 = |角度|/180。");
        ui_.plain("");
        ui_.plain("  默认行为   打开并替换当前谱面（导入后 export 会以原始 level.adofai 为模板回写）");
        ui_.plain("  /merge     接到当前谱面尾部，不覆盖已有砖");
        ui_.plain("  /info      只看信息（砖数 / BPM / actions 条数 / 转子 / 中旋），不载入工作区");
        ui_.plain("");
        ui_.plain("  roundtrip  导出到工作目录 roundtrip/roundtrip.zip，再与导入源逐项比对：");
        ui_.plain("             angleData 长度与每个元素、actions 条数、settings 的 bpm / offset。");
        ui_.plain("  例：open \"D:\\Songs\\MyLevel\\level.adofai\" /info");
        ui_.plain("      open out.zip   然后   roundtrip");
    }

    void helpTidy() {
        ui_.stage("tidy 用法（别名 arrange）");
        ui_.plain("  tidy [/level:5] [/min:<秒>] [/hint] [/nofix] [/scale:80] [/preview]");
        ui_.plain("");
        ui_.plain("  /level:<1~10>  整理强度，默认 5。等级越高：轮数越多、可改的砖越多、耗时越长；");
        ui_.plain("                 1~2 只做最低限度的重叠/飞砖修复，9~10 会反复爬山直到收敛");
        ui_.plain("  /min:<秒>      「过密砖对」的度量阈值，默认 0 = 按半拍网格自适应（只统计不改节奏）");
        ui_.plain("  /hint          给重复经过的格子加数字提示（**默认不加**，tidy 默认不写任何装饰/事件）");
        ui_.plain("  /nofix         不复位异常砖（非法转角 / 错误中旋 / 空转子）");
        ui_.plain("  /scale:<百分比> 数字提示字号，默认 80（仅 /hint 生效）");
        ui_.plain("  /preview       预览：只在副本上整理并报告，不改工作区谱面、不写文件");
        ui_.plain("");
        ui_.plain("  修复范围内含四类问题：");
        ui_.plain("    ① 中旋：中旋砖必须 0° 直行（999 占 1 拍不转向），错误中旋就地修正");
        ui_.plain("    ② 重叠砖：同一格子被重复占用 → 在「同拍长走法」内换方向绕开");
        ui_.plain("    ③ 杂乱布局：方向抖动 / 路径自交 / 看不出下一步 → 爬山搜索降低抖动与自交");
        ui_.plain("    ④ 飞砖：相邻砖步长必须恒为 1 格 → 重建坐标，消灭坐标跳跃");
        ui_.plain("");
        ui_.plain("  硬约束：砖块时间戳一字不动（不调倍率、不加 SetSpeed），tidy 自身绝不添加任何特效。");
        ui_.plain("  例：tidy /level:8 /preview    确认后  tidy /level:8");
    }

    void helpEdit() {
        ui_.stage("insert / remove / effect / then 用法");
        ui_.plain("  insert /<角度> at <起始> to <结束> [/qty:<数量>]");
        ui_.plain("  remove at <起始> to <结束>");
        ui_.plain("  effect /<特效名> at <时间点> [/value:<参数值>]");
        ui_.plain("  <指令> then <指令> then <指令> ...");
        ui_.plain("");
        ui_.plain("  位置口径：默认【秒】(可带小数，例如 at 101 或 at 12.5)；");
        ui_.plain("            /unit:beat 或 /beat 按拍（一拍 = 60/BPM 秒）；");
        ui_.plain("            /unit:floor 或 /floor 按砖序号（整数，从 0 开始）");
        ui_.plain("");
        ui_.plain("  insert：/qty 小于区间容量 → 区间内均匀插入；等于 → 整段替换；");
        ui_.plain("          大于 → 先整段替换，再把多余砖按给定角度连续追加到 to 之后。");
        ui_.plain("          角度必须是 90 的整数倍（90 / 180 / 270 / -90 皆可）。");
        ui_.plain("  remove：删除区间内砖块后，按剩余砖的绝对朝向重算坐标与时间，路径无缝、不断轨。");
        ui_.plain("  effect：写入官方 .adofai 的 events（speed / rotate / twirl / checkpoint / hold ...），");
        ui_.plain("          /value 为参数值（speed 为倍率）。事件按砖序号挂载，不去重。");
        ui_.plain("  then  ：通用状态机流水线，严格从左到右，前一段的最新谱面就是后一段的输入；");
        ui_.plain("          不做任何「是否相同/是否相关/是否真的生效」的校验，tidy then tidy 也会照常执行。");
        ui_.plain("");
        ui_.plain("  例：insert /90 at 100 to 101 /qty:5 then effect /speed at 101 /value:1.5 then remove at 105 to 110");
    }

    void helpBuild() {
        ui_.stage("build 用法");
        ui_.plain("  build [/d:难度] [/seed:种子] [/nospecial] [/notwirl] [/nomidspin]");
        ui_.plain("        [/nospeed] [/nohold] [/noeffects]");
        ui_.plain("");
        ui_.plain("  /d:P12 | /difficulty:12   难度 P1~P20（也接受 1~20），默认 P7");
        ui_.plain("  /seed:1234                走位随机种子，默认 20261201");
        ui_.plain("  /nospecial                关闭全部特殊砖（转子/中旋/变速/长按）");
        ui_.plain("  /notwirl /nomidspin /nospeed /nohold   单项关闭特殊砖");
        ui_.plain("  /noeffects                关闭视角/轨道/滤镜事件（壁纸事件保留）");
        ui_.plain("  /special:on /twirl:off ... 也可用「键:值」正向写法");
        ui_.plain("");
        ui_.plain("  build 的参数会写回当前参数，可用 set 查看；export 直接使用该谱面。");
        ui_.plain("  例：build /d:P12 /seed:1234 /nospecial");
    }

    void helpExport() {
        ui_.stage("export 用法");
        ui_.plain("  export [out.zip] [/cover:cover.png] [/workdir:目录] [/artist:名] [/author:名] [/desc:文本]");
        ui_.plain("");
        ui_.plain("  out.zip          输出 zip（相对路径按 exe 所在目录解析，默认 output.zip）");
        ui_.plain("  /cover:封面.png   自定义封面，仅支持 PNG，非法或缺失会黄色警告并回退自动生成");
        ui_.plain("  /workdir:目录     中间产物（level.adofai / cover.png）落盘位置");
        ui_.plain("  /artist /author /desc   仅本次导出生效，不写回当前参数");
        ui_.plain("");
        ui_.plain("  例：export out.zip /cover:cover.png");
    }

    void helpSet() {
        ui_.stage("set 用法");
        ui_.plain("  set                          列出全部当前参数");
        ui_.plain("  set <键>:<值>                修改（如 set d:P12 或 set /seed:1234）");
        ui_.plain("  set <键>                     查看单个键");
        ui_.plain("");
        ui_.plain("  键：d|difficulty, seed, special, twirl, midspin, speed, hold, effects,");
        ui_.plain("      cover, workdir, artist, author, desc");
        ui_.plain("  布尔键取 on/off（也可 true/false/1/0/yes/no）。");
    }
};

}  // namespace bw


