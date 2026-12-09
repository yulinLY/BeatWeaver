// ============================================================================
//  ChartScript.h  -  谱面指令脚本的手写 Tokenizer + Parser
//  ---------------------------------------------------------------------------
//  设计要点（为什么不用 CmdArgs 的空白切分）：
//    · 新指令的语法是"结构化"的：insert /<角度> at <起始> to <结束> [/qty:N]
//      其中 /90 是"斜杠 + 裸数字"（角度），与 /key:value 的键值开关完全不同，
//      不能靠单一正则或 split 处理；
//    · 因此拆成两层：Tokenizer 只做字符级切分（不解释语义），Parser 负责语义与
//      关键字顺序校验，两层各自能给出带字符位置的友好报错。
//
//  Tokenizer 的分隔规则：
//    · 空白（空格 / 制表符）：仅分隔，可任意多；
//    · 引号 " … " 或 ' … '：整体作为一个 Bare token（内容中的空格 / 斜杠不切分，
//      用于带空格的路径）；引号未闭合 → 立即报错，绝不崩溃；
//    · '/' 出现在 token 起始 → Slash token；出现在 token 中间（如 C:/a/b.zip）
//      则属于路径正文，不切分；
//    · ':' 仅在「左侧是纯标识符」且「右侧是值起始字符（字母 / 数字 / . / + / -
//      / 引号）」时才作为键值分隔；否则（如 D:\music、C:/x）属于路径正文。
//      这条规则让 /qty:5 与 D:\a\b.mp3 能共存于同一语法中。
//    · 数字：可选正负号 + 数字与小数点 + 可选科学计数法指数。
// ============================================================================
#pragma once

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "CmdArgs.h"

namespace bw {
namespace script {

// ---------------------------------------------------------------------------
//  Token
// ---------------------------------------------------------------------------
enum class TokKind { Bare, Number, Slash, Colon, End };

struct Token {
    TokKind     kind   = TokKind::End;
    std::string text;              // 原文（Number 为数字字面量原文）
    double      number = 0.0;      // Number 的数值
    bool        quoted = false;    // 是否来自引号包裹
    std::size_t pos    = 0;        // 在原始行内的字符位置（0 基）
};

struct TokenizeResult {
    bool               ok = false;
    std::string        error;
    std::vector<Token> tokens;
};

inline bool isSpaceCh(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}
inline bool isDigitCh(char c) {
    return c >= '0' && c <= '9';
}
inline bool isAlphaCh(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
inline bool isIdentCh(char c) {
    return isAlphaCh(c) || isDigitCh(c) || c == '_' || c == '-' || c == '.';
}

inline std::string lowerCopy(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

// ---------------------------------------------------------------------------
//  Tokenizer：字符级切分，不做语义判断
// ---------------------------------------------------------------------------
inline TokenizeResult tokenize(const std::string& line) {
    TokenizeResult res;
    res.ok = true;
    std::size_t i = 0;
    while (i < line.size()) {
        const char c = line[i];
        if (isSpaceCh(c)) {
            ++i;
            continue;
        }
        // ---- 引号字符串：整段作为一个 Bare ----
        if (c == '"' || c == '\'') {
            const char        quote = c;
            const std::size_t start = i;
            ++i;
            std::string buf;
            while (i < line.size() && line[i] != quote) {
                buf.push_back(line[i]);
                ++i;
            }
            if (i >= line.size()) {
                res.ok    = false;
                res.error = "引号未闭合（位置 " + std::to_string(start + 1) + "）";
                return res;
            }
            ++i;
            Token t;
            t.kind   = TokKind::Bare;
            t.text   = buf;
            t.quoted = true;
            t.pos    = start;
            res.tokens.push_back(t);
            continue;
        }
        // ---- 斜杠（仅 token 起始处才算）----
        if (c == '/') {
            Token t;
            t.kind = TokKind::Slash;
            t.text = "/";
            t.pos  = i;
            res.tokens.push_back(t);
            ++i;
            continue;
        }
        // ---- 冒号（仅独立出现才算分隔符）----
        if (c == ':') {
            Token t;
            t.kind = TokKind::Colon;
            t.text = ":";
            t.pos  = i;
            res.tokens.push_back(t);
            ++i;
            continue;
        }
        // ---- 数字（含符号与科学计数法）----
        //
        //  【重要】数字后面紧跟字母时，不能把 `.` 当成小数点吃掉。
        //  修 bug 前的行为：输入 `export 1234.zip` 时，`1234.` 被识别为数字、
        //  `zip` 成为第二个裸串，位置参数变成 ["1234.", "zip"]，于是导出的
        //  文件名实际是 "1234."，被扩展名校验拒绝，并报出"收到: 1234."这种
        //  残缺信息（`1234.zip` 明明是合法文件名）。
        //  判定规则：扫描到 `.` 时，如果它后面紧跟字母，则 `.` 属于文件名，
        //  数字到此为止（`1234.zip` -> `1234` + `.zip` 同属一个裸串）。
        const bool signStart = (c == '-' || c == '+') && (i + 1 < line.size()) &&
                               (isDigitCh(line[i + 1]) || line[i + 1] == '.');
        if (isDigitCh(c) || signStart) {
            const std::size_t start = i;
            if (c == '-' || c == '+') {
                ++i;
            }
            while (i < line.size()) {
                if (isDigitCh(line[i])) {
                    ++i;
                    continue;
                }
                if (line[i] == '.') {
                    // 小数点后面必须是数字，否则视为文件名的一部分
                    if (i + 1 < line.size() && isDigitCh(line[i + 1])) {
                        ++i;
                        continue;
                    }
                    break;
                }
                break;
            }
            if (i < line.size() && (line[i] == 'e' || line[i] == 'E')) {
                const std::size_t save = i;
                ++i;
                if (i < line.size() && (line[i] == '+' || line[i] == '-')) {
                    ++i;
                }
                if (i < line.size() && isDigitCh(line[i])) {
                    while (i < line.size() && isDigitCh(line[i])) {
                        ++i;
                    }
                } else {
                    i = save;
                }
            }
            // 若数字后面还连着非分隔字符（如 1234.zip 的 ".zip"），
            // 整体视作裸串（文件名），继续向后吞并到分隔符为止。
            bool touchesWord = (i < line.size()) && !isSpaceCh(line[i]) && line[i] != '"' &&
                               line[i] != '\'' && line[i] != ':';
            if (touchesWord) {
                std::string buf = line.substr(start, i - start);
                while (i < line.size()) {
                    const char d = line[i];
                    if (isSpaceCh(d) || d == '"' || d == '\'' || d == ':') {
                        break;
                    }
                    buf.push_back(d);
                    ++i;
                }
                Token t;
                t.kind   = TokKind::Bare;
                t.text   = buf;
                t.quoted = false;
                t.pos    = start;
                res.tokens.push_back(t);
                continue;
            }
            const std::string numText = line.substr(start, i - start);
            Token             t;
            t.kind   = TokKind::Number;
            t.text   = numText;
            t.number = std::strtod(numText.c_str(), nullptr);
            t.pos    = start;
            res.tokens.push_back(t);
            continue;
        }
        // ---- 裸串（标识符 / 路径 / 关键字）----
        {
            const std::size_t start = i;
            std::string       buf;
            while (i < line.size()) {
                const char d = line[i];
                if (isSpaceCh(d) || d == '"' || d == '\'' || d == '/') {
                    break;  // '/' 在裸串中间时属于路径正文，需单独判断
                }
                if (d == ':') {
                    bool identOnly = !buf.empty();
                    for (char ch : buf) {
                        if (!isIdentCh(ch)) {
                            identOnly = false;
                            break;
                        }
                    }
                    const bool valueStart =
                        (i + 1 < line.size()) &&
                        (isAlphaCh(line[i + 1]) || isDigitCh(line[i + 1]) || line[i + 1] == '.' ||
                         line[i + 1] == '+' || line[i + 1] == '-' || line[i + 1] == '"' ||
                         line[i + 1] == '\'');
                    if (identOnly && valueStart) {
                        break;  // 交给 Colon token
                    }
                    buf.push_back(d);
                    ++i;
                    continue;
                }
                if (d == '/' && !buf.empty()) {
                    // 路径中的斜杠：并入裸串（A/B、C:/x/y）
                    buf.push_back(d);
                    ++i;
                    continue;
                }
                buf.push_back(d);
                ++i;
            }
            if (buf.empty()) {
                // 只可能来自 '/' 且 buf 为空的分支，理论上已在上面处理
                ++i;
                continue;
            }
            Token t;
            t.kind = TokKind::Bare;
            t.text = buf;
            t.pos  = start;
            res.tokens.push_back(t);
        }
    }
    Token endTok;
    endTok.kind = TokKind::End;
    endTok.pos  = line.size();
    res.tokens.push_back(endTok);
    return res;
}

// ---------------------------------------------------------------------------
//  语义：位置单位（砖序号 / 秒 / 拍）
// ---------------------------------------------------------------------------
enum class PosUnit { Floor, Sec, Beat };

struct InsertSpec {
    double        angleDeg = 90.0;
    // 位置参数用 double 保存：默认秒与 /unit:beat 都允许小数输入，
    // 只有 /unit:floor 才必须在执行时是整数砖序号（由 Repl 侧校验）
    double        from     = 0.0;
    double        to       = 0.0;
    bool          hasQty   = false;
    long long     qty      = 0;
    // 时间参数默认按【秒】解析；/unit:beat 切到拍，/unit:floor 切到砖序号
    PosUnit       unit     = PosUnit::Sec;
    bool          unitSet  = false;
};

struct RemoveSpec {
    // 同上：秒/拍允许小数，floor 由执行侧校验整数性
    double from    = 0.0;
    double to      = 0.0;
    // 时间参数默认按【秒】解析；/unit:beat 切到拍，/unit:floor 切到砖序号
    PosUnit   unit    = PosUnit::Sec;
    bool      unitSet = false;
};

struct EffectSpec {
    std::string name;
    double      at       = 0.0;
    bool        hasValue = false;
    double      value    = 0.0;
    PosUnit     unit     = PosUnit::Sec;
    bool        unitSet  = false;
};

enum class StageKind { Insert, Remove, Effect, Plain };

struct Stage {
    StageKind   kind = StageKind::Plain;
    std::string cmd;       // 小写指令名
    std::string rawText;   // 该段原文（供报告）
    std::size_t begin = 0; // 在整行中的起止字符位置
    std::size_t end   = 0;

    InsertSpec insert;
    RemoveSpec remove;
    EffectSpec effect;
    CmdArgs    plain;      // Plain 段：还原成既有 CmdArgs 交给旧指令实现
};

struct Pipeline {
    std::vector<Stage> stages;
};

struct ParseResult {
    bool        ok = false;
    std::string error;
    Pipeline    pipe;
};

// ---------------------------------------------------------------------------
//  Parser 内部：带位置信息的游标
// ---------------------------------------------------------------------------
class TokenCursor {
public:
    TokenCursor(const std::vector<Token>& toks, std::size_t begin, std::size_t end)
        : toks_(toks), i_(begin), end_(end) {}

    bool atEnd() const { return i_ >= end_ || peek().kind == TokKind::End; }

    const Token& peek() const {
        static const Token kEnd;
        return (i_ < toks_.size()) ? toks_[i_] : kEnd;
    }

    const Token& take() {
        const Token& t = peek();
        if (i_ < end_) {
            ++i_;
        }
        return t;
    }

    void         skip() { if (i_ < end_) { ++i_; } }
    std::size_t  index() const { return i_; }
    std::size_t  endIndex() const { return end_; }

    std::string where() const {
        return "位置 " + std::to_string(peek().pos + 1);
    }

private:
    const std::vector<Token>& toks_;
    std::size_t               i_;
    std::size_t               end_;
};

// 数字（整数）校验
inline bool asIntegral(const Token& t, long long* out) {
    if (t.kind != TokKind::Number) {
        return false;
    }
    const double n = t.number;
    if (!(n == n) || std::fabs(n) > 1.0e9) {
        return false;
    }
    if (std::fabs(n - std::floor(n + 0.5)) > 1.0e-9) {
        return false;
    }
    if (out != nullptr) {
        *out = static_cast<long long>(std::llround(n));
    }
    return true;
}

// 数字（实数）校验：秒 / 拍这类时间参数天然允许小数
inline bool asReal(const Token& t, double* out) {
    if (t.kind != TokKind::Number) {
        return false;
    }
    const double n = t.number;
    if (!(n == n) || std::fabs(n) > 1.0e12) {
        return false;
    }
    if (out != nullptr) {
        *out = n;
    }
    return true;
}

inline bool parseUnitWord(const std::string& raw, PosUnit* unit) {
    const std::string w = lowerCopy(raw);
    if (w == "floor" || w == "floors" || w == "tile" || w == "tiles" || w == "f" || w == "idx" ||
        w == "index") {
        *unit = PosUnit::Floor;
        return true;
    }
    if (w == "sec" || w == "secs" || w == "s" || w == "second" || w == "seconds" || w == "time") {
        *unit = PosUnit::Sec;
        return true;
    }
    if (w == "beat" || w == "beats" || w == "b") {
        *unit = PosUnit::Beat;
        return true;
    }
    return false;
}

// 解析尾部开关（/qty:N、/value:N、/unit:sec|beat、/time、/floor、/beat）
// 返回 false 时 error 已填好友好报错
template <typename ApplyFn>
inline bool parseSwitches(TokenCursor& cur, const std::string& stageName, std::string* error,
                          ApplyFn apply) {
    while (!cur.atEnd()) {
        if (cur.peek().kind != TokKind::Slash) {
            *error = "第 " + stageName + " 段：多余的内容「" + cur.peek().text + "」（" + cur.where() +
                     "）；本指令只接受 /qty: /value: /unit: 这类开关";
            return false;
        }
        cur.skip();  // '/'
        if (cur.atEnd() || cur.peek().kind != TokKind::Bare) {
            *error = "第 " + stageName + " 段：斜杠后缺少开关名（" + cur.where() + "）";
            return false;
        }
        const std::string key = lowerCopy(cur.take().text);
        bool              hasVal = false;
        Token             valTok;
        if (!cur.atEnd() && cur.peek().kind == TokKind::Colon) {
            cur.skip();  // ':'
            if (cur.atEnd() ||
                (cur.peek().kind != TokKind::Number && cur.peek().kind != TokKind::Bare)) {
                *error = "第 " + stageName + " 段：/" + key + " 后缺少值（" + cur.where() + "）";
                return false;
            }
            valTok = cur.take();
            hasVal = true;
        }
        if (!apply(key, hasVal, valTok, error, stageName)) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
//  单段解析
// ---------------------------------------------------------------------------
inline bool parseInsertStage(const std::vector<Token>& toks, std::size_t begin, std::size_t end,
                             Stage* stage, std::string* error) {
    TokenCursor cur(toks, begin + 1, end);  // begin 是指令名
    stage->kind = StageKind::Insert;

    // 1) 角度：/<数字> 或 <数字>，允许 90deg 写法
    double angle = 0.0;
    bool   got   = false;
    if (!cur.atEnd() && cur.peek().kind == TokKind::Slash) {
        cur.skip();
        if (cur.atEnd() || cur.peek().kind != TokKind::Number) {
            *error = "insert 段：斜杠后需要一个角度数字，例如 insert /90 at 100 to 101（" +
                     cur.where() + "）";
            return false;
        }
        angle = cur.take().number;
        got   = true;
    } else if (!cur.atEnd() && cur.peek().kind == TokKind::Number) {
        angle = cur.take().number;
        got   = true;
    } else if (!cur.atEnd() && cur.peek().kind == TokKind::Bare &&
               !lowerCopy(cur.peek().text).empty() &&
               isDigitCh(lowerCopy(cur.peek().text)[0])) {
        // 形如 90deg
        std::string text = lowerCopy(cur.take().text);
        const std::size_t dpos = text.find("deg");
        const std::string numPart = (dpos == std::string::npos) ? text : text.substr(0, dpos);
        char*             endp    = nullptr;
        const double      v       = std::strtod(numPart.c_str(), &endp);
        if (endp == numPart.c_str()) {
            *error = "insert 段：角度无法解析「" + text + "」";
            return false;
        }
        angle = v;
        got   = true;
    }
    if (!got) {
        *error = "insert 段：缺少角度，正确写法 insert /90 at 100 to 101 /qty:5（" + cur.where() + "）";
        return false;
    }
    // 角度必须是 90 的整数倍：坐标系每步只走 1 格，非 90 倍角无法落到格点上
    const double rounded = std::floor(angle / 90.0 + (angle >= 0 ? 0.5 : -0.5)) * 90.0;
    if (std::fabs(angle - rounded) > 1.0e-6) {
        *error = "insert 段：角度必须是 90 的整数倍（0 / 90 / 180 / 270 …），收到 " +
                 std::to_string(static_cast<int>(std::lround(angle))) +
                 "；非 90 倍角会离开格点，无法生成合法路径";
        return false;
    }
    stage->insert.angleDeg = rounded;

    // 2) at <起始> to <结束>
    if (cur.atEnd() || cur.peek().kind != TokKind::Bare || lowerCopy(cur.peek().text) != "at") {
        *error = "insert 段：角度后需要关键字 at，例如 insert /90 at 100 to 101（" + cur.where() + "）";
        return false;
    }
    cur.skip();
    double from = 0.0;
    if (cur.atEnd() || !asReal(cur.peek(), &from)) {
        *error = "insert 段：at 后需要一个数值（默认按秒，可带小数；/unit:floor 时为砖序号），" +
                 std::string("例如 at 100 或 at 12.5（") + cur.where() + "）";
        return false;
    }
    stage->insert.from = from;
    cur.skip();

    if (cur.atEnd() || cur.peek().kind != TokKind::Bare || lowerCopy(cur.peek().text) != "to") {
        *error = "insert 段：起始位置后需要关键字 to，例如 at 100 to 101（" + cur.where() + "）";
        return false;
    }
    cur.skip();
    double to = 0.0;
    if (cur.atEnd() || !asReal(cur.peek(), &to)) {
        *error = "insert 段：to 后需要一个数值（默认按秒，可带小数；/unit:floor 时为砖序号），" +
                 std::string("例如 to 101 或 to 13.5（") + cur.where() + "）";
        return false;
    }
    stage->insert.to = to;
    cur.skip();

    // 3) 开关
    const std::string stageName = std::to_string(begin);
    auto apply = [&](const std::string& key, bool hasVal, const Token& val, std::string* err,
                     const std::string& sn) -> bool {
        if (key == "qty" || key == "count" || key == "n") {
            long long q = 0;
            if (!hasVal || !asIntegral(val, &q)) {
                *err = "insert 段：/" + key + " 需要正整数，例如 /qty:5（" + cur.where() + "）";
                return false;
            }
            stage->insert.hasQty = true;
            stage->insert.qty    = q;
            return true;
        }
        if (key == "unit") {
            if (!hasVal || val.kind != TokKind::Bare || !parseUnitWord(val.text, &stage->insert.unit)) {
                *err = "insert 段：/unit 需要 floor / sec / beat 之一（" + cur.where() + "）";
                return false;
            }
            stage->insert.unitSet = true;
            return true;
        }
        if (key == "time" || key == "sec" || key == "second") {
            stage->insert.unit    = PosUnit::Sec;
            stage->insert.unitSet = true;
            return true;
        }
        if (key == "beat" || key == "beats") {
            stage->insert.unit    = PosUnit::Beat;
            stage->insert.unitSet = true;
            return true;
        }
        if (key == "floor" || key == "tile" || key == "idx") {
            stage->insert.unit    = PosUnit::Floor;
            stage->insert.unitSet = true;
            return true;
        }
        (void)sn;
        *err = "insert 段：不认识的开关 /" + key +
               "（可用：/qty:N、/unit:floor|sec|beat、/time、/beat）";
        return false;
    };
    return parseSwitches(cur, "insert", error, apply);
}

inline bool parseRemoveStage(const std::vector<Token>& toks, std::size_t begin, std::size_t end,
                             Stage* stage, std::string* error) {
    TokenCursor cur(toks, begin + 1, end);
    stage->kind = StageKind::Remove;

    if (cur.atEnd() || cur.peek().kind != TokKind::Bare || lowerCopy(cur.peek().text) != "at") {
        *error = "remove 段：需要 at <起始> to <结束>，例如 remove at 105 to 110（" + cur.where() + "）";
        return false;
    }
    cur.skip();
    double from = 0.0;
    if (cur.atEnd() || !asReal(cur.peek(), &from)) {
        *error = "remove 段：at 后需要一个数值（默认按秒，可带小数；/unit:floor 时为砖序号），" +
                 std::string("例如 at 105 或 at 105.5（") + cur.where() + "）";
        return false;
    }
    stage->remove.from = from;
    cur.skip();

    if (cur.atEnd() || cur.peek().kind != TokKind::Bare || lowerCopy(cur.peek().text) != "to") {
        *error = "remove 段：起始位置后需要关键字 to，例如 at 105 to 110（" + cur.where() + "）";
        return false;
    }
    cur.skip();
    double to = 0.0;
    if (cur.atEnd() || !asReal(cur.peek(), &to)) {
        *error = "remove 段：to 后需要一个数值（默认按秒，可带小数；/unit:floor 时为砖序号），" +
                 std::string("例如 to 110 或 to 110.5（") + cur.where() + "）";
        return false;
    }
    stage->remove.to = to;
    cur.skip();

    auto apply = [&](const std::string& key, bool hasVal, const Token& val, std::string* err,
                     const std::string&) -> bool {
        if (key == "unit") {
            if (!hasVal || val.kind != TokKind::Bare || !parseUnitWord(val.text, &stage->remove.unit)) {
                *err = "remove 段：/unit 需要 floor / sec / beat 之一（" + cur.where() + "）";
                return false;
            }
            stage->remove.unitSet = true;
            return true;
        }
        if (key == "time" || key == "sec" || key == "second") {
            stage->remove.unit    = PosUnit::Sec;
            stage->remove.unitSet = true;
            return true;
        }
        if (key == "beat" || key == "beats") {
            stage->remove.unit    = PosUnit::Beat;
            stage->remove.unitSet = true;
            return true;
        }
        if (key == "floor" || key == "tile" || key == "idx") {
            stage->remove.unit    = PosUnit::Floor;
            stage->remove.unitSet = true;
            return true;
        }
        *err = "remove 段：不认识的开关 /" + key + "（可用：/unit:floor|sec|beat、/time、/beat、" +
               "/floor）";
        return false;
    };
    return parseSwitches(cur, "remove", error, apply);
}

inline bool parseEffectStage(const std::vector<Token>& toks, std::size_t begin, std::size_t end,
                             Stage* stage, std::string* error) {
    TokenCursor cur(toks, begin + 1, end);
    stage->kind = StageKind::Effect;

    std::string name;
    if (!cur.atEnd() && cur.peek().kind == TokKind::Slash) {
        cur.skip();
        if (cur.atEnd() || cur.peek().kind != TokKind::Bare) {
            *error = "effect 段：斜杠后需要特效名，例如 effect /speed at 101 /value:1.5（" +
                     cur.where() + "）";
            return false;
        }
        name = cur.take().text;
    } else if (!cur.atEnd() && cur.peek().kind == TokKind::Bare) {
        name = cur.take().text;
    } else {
        *error = "effect 段：缺少特效名，例如 effect /speed at 101 /value:1.5（" + cur.where() + "）";
        return false;
    }
    if (name.empty()) {
        *error = "effect 段：特效名为空";
        return false;
    }
    stage->effect.name = name;

    if (cur.atEnd() || cur.peek().kind != TokKind::Bare || lowerCopy(cur.peek().text) != "at") {
        *error = "effect 段：特效名后需要关键字 at，例如 effect /speed at 101（" + cur.where() + "）";
        return false;
    }
    cur.skip();
    if (cur.atEnd() || cur.peek().kind != TokKind::Number) {
        *error = "effect 段：at 后需要一个时间数值，例如 at 101 /value:1.5（" + cur.where() + "）";
        return false;
    }
    const Token atTok = cur.take();  // take 已前进，切勿再 skip（会吞掉后面的 '/' 开关）
    stage->effect.at  = atTok.number;
    if (stage->effect.at < 0.0) {
        *error = "effect 段：时间点不能为负，收到 " + atTok.text;
        return false;
    }

    auto apply = [&](const std::string& key, bool hasVal, const Token& val, std::string* err,
                     const std::string&) -> bool {
        if (key == "value" || key == "v") {
            if (!hasVal || val.kind != TokKind::Number) {
                *err = "effect 段：/value 需要数值，例如 /value:1.5（" + cur.where() + "）";
                return false;
            }
            stage->effect.hasValue = true;
            stage->effect.value    = val.number;
            return true;
        }
        if (key == "unit") {
            if (!hasVal || val.kind != TokKind::Bare || !parseUnitWord(val.text, &stage->effect.unit)) {
                *err = "effect 段：/unit 需要 sec / beat / floor 之一（" + cur.where() + "）";
                return false;
            }
            stage->effect.unitSet = true;
            return true;
        }
        if (key == "beat" || key == "beats") {
            stage->effect.unit    = PosUnit::Beat;
            stage->effect.unitSet = true;
            return true;
        }
        if (key == "sec" || key == "time" || key == "second") {
            stage->effect.unit    = PosUnit::Sec;
            stage->effect.unitSet = true;
            return true;
        }
        if (key == "floor" || key == "tile" || key == "idx") {
            stage->effect.unit    = PosUnit::Floor;
            stage->effect.unitSet = true;
            return true;
        }
        *err = "effect 段：不认识的开关 /" + key + "（可用：/value:N、/unit:sec|beat|floor、" +
               "/beat、/floor）";
        return false;
    };
    return parseSwitches(cur, "effect", error, apply);
}

// Plain 段：把 token 还原成既有 CmdArgs（保持旧指令行为完全不变）
inline void buildPlainArgs(const std::vector<Token>& toks, std::size_t begin, std::size_t end,
                           Stage* stage) {
    TokenCursor cur(toks, begin + 1, end);
    while (!cur.atEnd()) {
        if (cur.peek().kind == TokKind::Slash) {
            cur.skip();
            if (cur.atEnd()) {
                break;
            }
            const Token& keyTok = cur.take();
            std::string  key    = keyTok.text;
            std::string  value;
            if (!cur.atEnd() && cur.peek().kind == TokKind::Colon) {
                cur.skip();
                if (!cur.atEnd()) {
                    const Token& v = cur.take();
                    value = v.text;
                }
            }
            stage->plain.keys.push_back(key);
            stage->plain.values.push_back(value);
            continue;
        }
        if (cur.peek().kind == TokKind::Colon) {
            cur.skip();
            continue;
        }
        // 词法层把 ":" 单独切成 Token，旧实现直接把两侧当成两个裸词丢掉冒号，
        // 于是 set difficulty:P20 被拆成 ["difficulty", "P20"]，
        // 冒号后的值被当成键名报"不支持键 P20"。
        // 这里把 key:value 重新粘回一个裸词（值里可再含冒号，例如 workdir:D:\chart），
        // 保持旧 CmdArgs 的裸写法规格不变。
        std::string bare = cur.take().text;
        while (!cur.atEnd() && cur.peek().kind == TokKind::Colon) {
            cur.skip();
            if (cur.atEnd()) {
                break;
            }
            bare += ":";
            bare += cur.take().text;
        }
        stage->plain.positional.push_back(bare);
    }
}

// ---------------------------------------------------------------------------
//  整行解析：按 then 切段（严格顺序；then 不做任何"相关性/重复性"校验）
// ---------------------------------------------------------------------------
inline ParseResult parse(const std::string& line) {
    ParseResult res;
    const TokenizeResult tk = tokenize(line);
    if (!tk.ok) {
        res.error = tk.error;
        return res;
    }

    // 1) 切段：仅在"非引号包裹的 Bare 且内容为 then"处切分
    std::vector<std::pair<std::size_t, std::size_t>> ranges;  // [begin, end)
    std::size_t start = 0;
    for (std::size_t i = 0; i < tk.tokens.size(); ++i) {
        const Token& t = tk.tokens[i];
        if (t.kind == TokKind::End) {
            break;
        }
        if (t.kind == TokKind::Bare && !t.quoted && lowerCopy(t.text) == "then") {
            ranges.emplace_back(start, i);
            start = i + 1;
        }
    }
    ranges.emplace_back(start, tk.tokens.size() - 1);  // 末段到 End 之前

    // 2) 逐段解析
    for (std::size_t si = 0; si < ranges.size(); ++si) {
        const std::size_t b = ranges[si].first;
        const std::size_t e = ranges[si].second;
        if (b >= e || tk.tokens[b].kind == TokKind::End) {
            res.error = "第 " + std::to_string(si + 1) +
                        " 段为空：then 前后都必须是完整指令（例如 tidy then tidy）";
            return res;
        }
        Stage stage;
        stage.begin = tk.tokens[b].pos;
        stage.end   = tk.tokens[e - 1].pos + tk.tokens[e - 1].text.size();
        const Token& head = tk.tokens[b];
        if (head.kind != TokKind::Bare || head.quoted) {
            res.error = "第 " + std::to_string(si + 1) + " 段：指令名必须是字母开头，收到「" +
                        head.text + "」（位置 " + std::to_string(head.pos + 1) + "）";
            return res;
        }
        stage.cmd     = lowerCopy(head.text);
        stage.rawText = (stage.end > stage.begin)
                            ? line.substr(stage.begin, stage.end - stage.begin)
                            : head.text;

        std::string err;
        bool        okStage = true;
        if (stage.cmd == "insert") {
            okStage = parseInsertStage(tk.tokens, b, e, &stage, &err);
        } else if (stage.cmd == "effect") {
            okStage = parseEffectStage(tk.tokens, b, e, &stage, &err);
        } else if (stage.cmd == "remove") {
            // remove 有两种语义：remove at A to B = 删谱面区间；其余走工作区删除
            bool rangeForm = false;
            if (b + 1 < e && tk.tokens[b + 1].kind == TokKind::Bare && !tk.tokens[b + 1].quoted &&
                lowerCopy(tk.tokens[b + 1].text) == "at") {
                rangeForm = true;
            }
            if (rangeForm) {
                okStage = parseRemoveStage(tk.tokens, b, e, &stage, &err);
            } else {
                stage.kind = StageKind::Plain;
                buildPlainArgs(tk.tokens, b, e, &stage);
            }
        } else {
            stage.kind = StageKind::Plain;
            buildPlainArgs(tk.tokens, b, e, &stage);
        }
        if (!okStage) {
            res.error = "第 " + std::to_string(si + 1) + " 段（" + stage.cmd + "）：" + err;
            return res;
        }
        if (stage.rawText.empty()) {
            stage.rawText = stage.cmd;
        }
        res.pipe.stages.push_back(stage);
    }

    res.ok = true;
    return res;
}

}  // namespace script
}  // namespace bw
