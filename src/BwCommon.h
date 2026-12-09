// ============================================================================
//  BwCommon.h  -  BeatWeaver 公共工具（路径 / 编码 / 文本格式化）
//  ---------------------------------------------------------------------------
//  职责：REPL 与一次性 CLI 共用的纯工具函数，不涉及音频 / 谱面 / 打包算法。
//  注意：NOMINMAX / WIN32_LEAN_AND_MEAN 必须在任何 windows.h 之前定义，
//        本文件放在所有 include 之前，保证 <windows.h> 的 min/max 宏不污染
//        std::min / std::max（MSVC 下否则报 C2589）。
// ============================================================================
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "ChartBuilder.h"  // bw::kMinDifficulty / kMaxDifficulty / kDefault*
#include "Utf8Path.h"      // UTF-8 路径 <-> 宽字符文件 API 桥接

#include <algorithm>
#include <ctime>

namespace bw {

// ---------------------------------------------------------------------------
//  文本格式化（替代重复的 snprintf 样板）
// ---------------------------------------------------------------------------
template <typename... Args>
inline std::string format(const char* fmt, Args... args) {
    char buf[1024];
    const int n = std::snprintf(buf, sizeof(buf), fmt, args...);
    if (n <= 0) {
        return std::string();
    }
    if (static_cast<std::size_t>(n) < sizeof(buf)) {
        return std::string(buf, static_cast<std::size_t>(n));
    }
    std::string big(static_cast<std::size_t>(n) + 1, '\0');
    std::snprintf(&big[0], big.size(), fmt, args...);
    big.resize(static_cast<std::size_t>(n));
    return big;
}

// ---------------------------------------------------------------------------
//  路径工具
// ---------------------------------------------------------------------------
inline std::string exeDirectory() {
    // 用宽字符 API 取自身路径：程序可能被安装在含中文/空格的目录下
    wchar_t     wbuffer[MAX_PATH * 2] = {0};
    const DWORD wlen = GetModuleFileNameW(nullptr, wbuffer, MAX_PATH * 2);
    if (wlen == 0) {
        return std::string();
    }
    std::string       path = wideToUtf8(std::wstring(wbuffer, wlen));
    const std::size_t pos  = path.find_last_of("\\/");
    return (pos == std::string::npos) ? std::string() : path.substr(0, pos);
}

inline bool fileExists(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    // 宽字符 API：UTF-8 中文路径不受系统 ANSI 代码页影响
    const std::wstring wide = utf8ToWide(path);
    if (wide.empty()) {
        return false;
    }
    const DWORD attr = GetFileAttributesW(wide.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

inline bool dirExists(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    const std::wstring wide = utf8ToWide(path);
    if (wide.empty()) {
        return false;
    }
    const DWORD attr = GetFileAttributesW(wide.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

inline std::string fileName(const std::string& path) {
    const std::size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

inline std::string dirName(const std::string& path) {
    const std::size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? std::string() : path.substr(0, pos);
}

inline bool isAbsolutePath(const std::string& p) {
    if (p.size() >= 2 && p[1] == ':') {
        return true;
    }
    return !p.empty() && (p[0] == '\\' || p[0] == '/');
}

inline std::string toLowerCopy(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

inline bool endsWithNoCase(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) {
        return false;
    }
    return toLowerCopy(s.substr(s.size() - suffix.size())) == toLowerCopy(suffix);
}

inline std::string joinPath(const std::string& base, const std::string& leaf) {
    if (base.empty()) {
        return leaf;
    }
    const char last = base.back();
    if (last == '\\' || last == '/') {
        return base + leaf;
    }
    return base + "\\" + leaf;
}

// 逐级创建目录（已存在则跳过）
inline bool ensureDirectory(const std::string& path) {
    if (path.empty() || dirExists(path)) {
        return true;
    }
    std::string acc;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const char c = path[i];
        acc.push_back(c);
        const bool boundary = (c == '\\' || c == '/');
        if (!boundary && i + 1 != path.size()) {
            continue;
        }
        std::string cur = acc;
        while (!cur.empty() && (cur.back() == '\\' || cur.back() == '/')) {
            cur.pop_back();
        }
        if (cur.size() == 2 && cur[1] == ':') {
            continue;
        }
        if (cur.empty() || dirExists(cur)) {
            continue;
        }
        const std::wstring wideCur = utf8ToWide(cur);
        if (!wideCur.empty()) {
            CreateDirectoryW(wideCur.c_str(), nullptr);
        }
    }
    return dirExists(path);
}

// 目录可写性探测：写入并删除一个探针文件
inline bool dirWritable(const std::string& dir, const std::string& probePath) {
    if (dir.empty() || !dirExists(dir) || probePath.empty()) {
        return false;
    }
    std::FILE* fp = fopenUtf8(probePath, L"wb");
    if (fp == nullptr) {
        return false;
    }
    std::fputc('x', fp);
    std::fclose(fp);
    removeUtf8(probePath);
    return true;
}

inline unsigned long long fileBytes(const std::string& path) {
    return fileBytesUtf8(path);
}

// ---------------------------------------------------------------------------
//  难度解析：P1~P20 与 1~20 等价；非法返回 0
// ---------------------------------------------------------------------------
inline int parseDifficultyText(const std::string& text) {
    std::string raw = text;
    if (!raw.empty() && (raw[0] == 'P' || raw[0] == 'p')) {
        raw = raw.substr(1);
    }
    if (raw.empty()) {
        return 0;
    }
    for (const char c : raw) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return 0;
        }
    }
    const long v = std::strtol(raw.c_str(), nullptr, 10);
    if (v < static_cast<long>(bw::kMinDifficulty) || v > static_cast<long>(bw::kMaxDifficulty)) {
        return 0;
    }
    return static_cast<int>(v);
}

// 布尔开关文本：on/off/true/false/1/0/yes/no
inline bool parseBoolText(const std::string& text, bool& out) {
    const std::string v = toLowerCopy(text);
    if (v == "on" || v == "true" || v == "1" || v == "yes" || v == "开" || v == "开启") {
        out = true;
        return true;
    }
    if (v == "off" || v == "false" || v == "0" || v == "no" || v == "关" || v == "关闭") {
        out = false;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
//  控制台编码：系统 ANSI 代码页(GBK) <-> UTF-8
// ---------------------------------------------------------------------------
inline std::string codepageToUtf8(const std::string& src, UINT codePage) {
    if (src.empty()) {
        return std::string();
    }
    const int wideLen = MultiByteToWideChar(codePage, 0, src.c_str(), -1, nullptr, 0);
    if (wideLen <= 0) {
        return src;
    }
    std::wstring wide(static_cast<std::size_t>(wideLen - 1), L'\0');
    if (MultiByteToWideChar(codePage, 0, src.c_str(), -1, &wide[0], wideLen) <= 0) {
        return src;
    }
    const int u8Len =
        WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (u8Len <= 0) {
        return src;
    }
    std::string tmp(static_cast<std::size_t>(u8Len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, &tmp[0], u8Len, nullptr, nullptr);
    return tmp;
}

inline std::string acpToUtf8(const std::string& src) {
    return codepageToUtf8(src, CP_ACP);
}

// Windows 的 char** argv 使用系统 ANSI 代码页，统一转成 UTF-8，
// 保证中文路径与中文错误信息不乱码。
inline void makeUtf8Argv(int argc, char** argv, std::vector<std::string>& store,
                         std::vector<char*>& ptrs) {
    store.clear();
    ptrs.clear();
    store.reserve(static_cast<std::size_t>(argc > 0 ? argc : 1));
    for (int i = 0; i < argc; ++i) {
        const std::string src  = (argv != nullptr && argv[i] != nullptr) ? argv[i] : "";
        store.push_back(acpToUtf8(src));
    }
    ptrs.reserve(store.size());
    for (std::string& s : store) {
        ptrs.push_back(&s[0]);
    }
}

// ---------------------------------------------------------------------------
//  批量处理公共小工具（REPL batch 指令与 OneShot --batch 共用）
// ---------------------------------------------------------------------------

// 单个难度记号："P7" / "p7" / "7"，取值范围 1..99
inline bool parseDifficultyToken(const std::string& token, int& out) {
    std::string t;
    for (char c : token) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            t.push_back(c);
        }
    }
    if (t.empty()) {
        return false;
    }
    std::size_t i = 0;
    if (t.size() >= 1 && (t[0] == 'p' || t[0] == 'P')) {
        i = 1;
    }
    if (i >= t.size()) {
        return false;
    }
    int value = 0;
    for (; i < t.size(); ++i) {
        const char c = t[i];
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + (c - '0');
        if (value > 999) {
            return false;
        }
    }
    if (value < 1 || value > 99) {
        return false;
    }
    out = value;
    return true;
}

// 难度清单："P1,P7,P12" / "1,7" / "P1-P5" / 空白或分号分隔，自动去重并升序
inline bool parseDifficultyList(const std::string& text, std::vector<int>& out,
                               std::string& error) {
    out.clear();
    std::string token;
    bool        pendingRange = false;
    auto        flush        = [&](const std::string& piece) -> bool {
        if (piece.empty()) {
            return true;
        }
        if (!pendingRange) {
            int v = 0;
            if (!parseDifficultyToken(piece, v)) {
                error = "无法识别的难度记号: " + piece;
                return false;
            }
            bool dup = false;
            for (int e : out) {
                if (e == v) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                out.push_back(v);
            }
            return true;
        }
        // 区间：形如 P1-P5
        const std::size_t dash = piece.find('-');
        if (dash == std::string::npos) {
            error = "区间写法必须是 P1-P5 这种形式: " + piece;
            return false;
        }
        int lo = 0;
        int hi = 0;
        if (!parseDifficultyToken(piece.substr(0, dash), lo) ||
            !parseDifficultyToken(piece.substr(dash + 1), hi)) {
            error = "区间端点必须是合法难度: " + piece;
            return false;
        }
        if (lo > hi) {
            const int tmp = lo;
            lo            = hi;
            hi            = tmp;
        }
        for (int v = lo; v <= hi; ++v) {
            bool dup = false;
            for (int e : out) {
                if (e == v) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                out.push_back(v);
            }
        }
        return true;
    };
    for (std::size_t i = 0; i <= text.size(); ++i) {
        const char c = (i < text.size()) ? text[i] : ',';
        if (c == ',' || c == ';' || c == ' ' || c == '\t') {
            if (!flush(token)) {
                out.clear();
                return false;
            }
            token.clear();
            pendingRange = false;
        } else if (c == '-') {
            // "P1-P5"：区间前缀已经攒好，减号后面继续并入同一个 token
            token.push_back(c);
            pendingRange = true;
        } else {
            token.push_back(c);
        }
    }
    if (out.empty()) {
        error = "难度清单为空";
        return false;
    }
    std::sort(out.begin(), out.end());
    return true;
}

// 曲名 -> 可用作文件名的词干（去掉扩展名、替换 Windows 非法字符、去首尾空格）
inline std::string sanitizeFileStem(const std::string& text) {
    std::string base = text;
    const std::size_t dot = base.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        base = base.substr(0, dot);
    }
    std::string out;
    out.reserve(base.size());
    for (char c : base) {
        const bool bad = (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' ||
                          c == '<' || c == '>' || c == '|' || static_cast<unsigned char>(c) < 0x20);
        out.push_back(bad ? '_' : c);
    }
    const std::size_t first = out.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return std::string("untitled");
    }
    const std::size_t last = out.find_last_not_of(" \t");
    out                    = out.substr(first, last - first + 1);
    if (out.empty()) {
        return std::string("untitled");
    }
    return out;
}

// YYYYMMDD_HHMMSS，用于 batch_<时间戳> 目录名
inline std::string timestampText() {
    std::time_t     t  = std::time(nullptr);
    std::tm         tm = {};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return std::string(buf);
}

}  // namespace bw
