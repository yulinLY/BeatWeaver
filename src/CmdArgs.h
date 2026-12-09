// ============================================================================
//  CmdArgs.h  -  cmd 风格指令参数解析（REPL 专用）
//  ---------------------------------------------------------------------------
//  支持两种参数形态（可混用，位置无关）：
//    1) 开关式参数： /键:值   例如 /d:P12  /seed:1234  /cover:cover.png
//    2) 纯开关：     /开关    例如 /nospecial  /noeffects
//    3) 位置参数：   不带前缀的裸词，按指令自身语义解释
//      例如  build /d:P12 /seed:1234 /nospecial
//            export out.zip /cover:cover.png
//  另外容忍 --键:值 / --开关 写法（习惯 GNU 的用户），语义完全一致。
//  含空格的路径请用双引号包裹：add "D:\My Music\a b.mp3"
// ============================================================================
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "BwCommon.h"

namespace bw {

struct CmdArgs {
    std::vector<std::string> positional;  // 位置参数（原样保留大小写）
    std::vector<std::string> keys;        // 开关名，统一小写，不含前缀
    std::vector<std::string> values;      // 与 keys 一一对应；纯开关为空串

    bool empty() const { return positional.empty() && keys.empty(); }

    bool has(const std::string& key) const {
        const std::string k = toLowerCopy(key);
        for (const std::string& item : keys) {
            if (item == k) {
                return true;
            }
        }
        return false;
    }

    std::string get(const std::string& key, const std::string& def = std::string()) const {
        const std::string k = toLowerCopy(key);
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (keys[i] == k) {
                return values[i];
            }
        }
        return def;
    }

    // 未知开关校验：返回第一个非法开关名（空串表示全部合法）
    std::string firstUnknownKey(const std::vector<std::string>& allowed) const {
        for (const std::string& k : keys) {
            bool ok = false;
            for (const std::string& a : allowed) {
                if (k == a) {
                    ok = true;
                    break;
                }
            }
            if (!ok) {
                return k;
            }
        }
        return std::string();
    }
};

namespace detail {

// 词法切分：空白分隔，支持双引号 / 单引号包裹（引号内可含空格）
inline bool tokenize(const std::string& line, std::vector<std::string>& out, std::string& err) {
    out.clear();
    std::string cur;
    bool        inToken = false;
    char        quote   = '\0';
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote != '\0') {
            if (c == quote) {
                quote = '\0';
            } else {
                cur.push_back(c);
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            quote   = c;
            inToken = true;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (inToken) {
                out.push_back(cur);
                cur.clear();
                inToken = false;
            }
            continue;
        }
        cur.push_back(c);
        inToken = true;
    }
    if (quote != '\0') {
        err = "引号未闭合";
        return false;
    }
    if (inToken) {
        out.push_back(cur);
    }
    return true;
}

}  // namespace detail

// 解析一整行：首词为指令名，其余拆成位置参数 / 开关式参数
inline bool parseCommandLine(const std::string& line, std::string& cmd, CmdArgs& out,
                             std::string& err) {
    out.positional.clear();
    out.keys.clear();
    out.values.clear();
    cmd.clear();

    std::vector<std::string> tokens;
    if (!detail::tokenize(line, tokens, err)) {
        return false;
    }
    if (tokens.empty()) {
        return true;  // 空行
    }

    cmd = toLowerCopy(tokens[0]);

    for (std::size_t i = 1; i < tokens.size(); ++i) {
        const std::string& t = tokens[i];
        bool               isSwitch = false;
        std::size_t        start    = 0;
        if (t.size() >= 2 && t[0] == '/' && t[1] != '/') {
            isSwitch = true;
            start    = 1;
        } else if (t.size() >= 3 && t[0] == '-' && t[1] == '-') {
            isSwitch = true;
            start    = 2;
        } else if (t.size() >= 2 && t[0] == '-' && std::isalpha(static_cast<unsigned char>(t[1]))) {
            isSwitch = true;
            start    = 1;
        }

        if (!isSwitch) {
            out.positional.push_back(t);
            continue;
        }

        const std::string body = t.substr(start);
        if (body.empty()) {
            err = "空的开关参数: " + t;
            return false;
        }
        const std::size_t sep = body.find_first_of(":=");
        if (sep == std::string::npos) {
            out.keys.push_back(toLowerCopy(body));
            out.values.push_back(std::string());
        } else {
            const std::string key = toLowerCopy(body.substr(0, sep));
            if (key.empty()) {
                err = "开关参数缺少键名: " + t;
                return false;
            }
            out.keys.push_back(key);
            out.values.push_back(body.substr(sep + 1));
        }
    }
    return true;
}

}  // namespace bw
