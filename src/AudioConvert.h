// ============================================================================
//  AudioConvert.h  -  音频转 OGG
//  ---------------------------------------------------------------------------
//  【为什么要转 OGG】
//  ADOFAI 官方编辑器指南明确写着音频格式：
//    "Accepts .ogg .mp3 .wav .aiff .aif extensions (Ideal: .ogg)"
//  游戏用 GameMaker 引擎，对 mp3 的解码支持不稳定 —— 实测症状是
//  音乐唱到一半直接断掉（用户反馈"听雨的声……啪一下没了"），
//  而谱面、时长、文件完整性全部正常。这是 mp3 容器/编码差异导致的。
//  OGG(Vorbis) 是官方推荐格式，兼容性最好。
//
//  【实现方式】
//  调用系统 ffmpeg 转码：
//    ffmpeg -i input.mp3 -c:a libvorbis -q:a 5 output.ogg
//  ffmpeg 可能在 PATH 里，也可能在常见安装位置，这里逐个探测。
//  找不到 ffmpeg 时**不阻断生成**，退回原格式并给出明确提示。
// ============================================================================
#pragma once

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace bw {

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
//  转码结果
// ---------------------------------------------------------------------------
struct OggConvertResult {
    bool        ok = false;
    std::string oggPath;    // 成功时的 ogg 路径
    std::string error;      // 失败原因（中文）
    bool        skipped = false;   // 输入本来就是 ogg，无需转码
};

// ---------------------------------------------------------------------------
//  UTF-8 <-> 宽字符（Windows 下用宽字符 API 才能处理中文路径）
// ---------------------------------------------------------------------------
inline std::wstring audioToWide(const std::string& utf8) {
#ifdef _WIN32
    if (utf8.empty()) {
        return std::wstring();
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (n <= 0) {
        return std::wstring();
    }
    std::wstring w(static_cast<std::size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &w[0], n);
    return w;
#else
    return std::wstring(utf8.begin(), utf8.end());
#endif
}

inline std::string audioFromWide(const std::wstring& w) {
#ifdef _WIN32
    if (w.empty()) {
        return std::string();
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) {
        return std::string();
    }
    std::string s(static_cast<std::size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
#else
    return std::string(w.begin(), w.end());
#endif
}

// ---------------------------------------------------------------------------
//  是否为 ogg 扩展名
// ---------------------------------------------------------------------------
inline bool isOggFile(const std::string& path) {
    if (path.size() < 4) {
        return false;
    }
    std::string tail = path.substr(path.size() - 4);
    std::transform(tail.begin(), tail.end(), tail.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return tail == ".ogg";
}

// ---------------------------------------------------------------------------
//  查找 ffmpeg（返回空串表示没找到）
// ---------------------------------------------------------------------------
inline std::string findFfmpeg() {
#ifdef _WIN32
    // 1) 先看 PATH
    {
        wchar_t      buf[MAX_PATH * 4];
        const DWORD  n = SearchPathW(nullptr, L"ffmpeg.exe", nullptr,
                                     static_cast<DWORD>(std::size(buf)), buf, nullptr);
        if (n > 0 && n < std::size(buf)) {
            return audioFromWide(std::wstring(buf, n));
        }
    }

    // 2) 常见安装位置
    static const char* kCandidates[] = {
        "C:/ffmpeg/bin/ffmpeg.exe",
        "D:/ffmpeg/bin/ffmpeg.exe",
        "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
        "D:/msys2/ucrt64/bin/ffmpeg.exe",   // 本机实测路径
        "C:/msys2/ucrt64/bin/ffmpeg.exe",
        "D:/msys2/mingw64/bin/ffmpeg.exe",
        "C:/msys2/mingw64/bin/ffmpeg.exe",
    };
    for (const char* c : kCandidates) {
        std::error_code ec;
        if (fs::exists(fs::u8path(c), ec)) {
            return c;
        }
    }
#endif
    return std::string();
}

// ---------------------------------------------------------------------------
//  把任意音频转成 OGG Vorbis
// ---------------------------------------------------------------------------
inline OggConvertResult convertToOgg(const std::string& inputPath, const std::string& outPath,
                                     int quality = 5) {
    OggConvertResult r;

    if (inputPath.empty()) {
        r.error = "没有指定输入音频";
        return r;
    }

    // 已经是 ogg：直接用
    if (isOggFile(inputPath)) {
        r.ok      = true;
        r.skipped = true;
        r.oggPath = inputPath;
        return r;
    }

    // 输出已存在且非空：认为转过
    {
        std::error_code ec;
        if (fs::exists(fs::u8path(outPath), ec) &&
            fs::file_size(fs::u8path(outPath), ec) > 1024) {
            r.ok      = true;
            r.oggPath = outPath;
            return r;
        }
    }

    const std::string ff = findFfmpeg();
    if (ff.empty()) {
        r.error =
            "找不到 ffmpeg，无法把音频转成 OGG。\n"
            "冰与火对 mp3 的兼容性较差（官方推荐 ogg），建议：\n"
            "  1) 安装 ffmpeg 并加入 PATH；\n"
            "  2) 或者先用其他工具把音频转成 .ogg 再导入。";
        return r;
    }

    // 命令说明：
    //   -y              覆盖输出
    //   -loglevel error 只输出错误
    //   -vn             丢弃视频流：mp3 常内嵌封面图，ffmpeg 会当成视频流，
    //                   导致退出码非 0（实测返回 1，但音频其实转好了）
    //   -map 0:a        只取音频流，彻底避开封面/字幕等附带流
    //   -c:a libvorbis  用 Vorbis 编码（ADOFAI 官方推荐）
    const std::string cmd = "\"" + ff + "\" -y -loglevel error -i \"" + inputPath +
                            "\" -vn -map 0:a -c:a libvorbis -q:a " + std::to_string(quality) +
                            " \"" + outPath + "\"";

#ifdef _WIN32
    // 用 CreateProcessW 直接启动，不经过 cmd.exe。
    //  _wsystem 会走 cmd.exe，中文路径 + 引号容易出问题（实测手动跑返回 0，
    //  通过 _wsystem 调用却返回 1 且不生成文件）。
    const std::wstring wcmd  = audioToWide(cmd);
    const std::wstring wff   = audioToWide(ff);

    std::wstring cmdLine = wcmd;
    STARTUPINFOW        si{};
    si.cb                = sizeof(si);
    si.dwFlags           = STARTF_USESHOWWINDOW;
    si.wShowWindow       = SW_HIDE;
    PROCESS_INFORMATION pi{};

    // CreateProcessW 要求可写的命令行缓冲
    std::vector<wchar_t> buf(cmdLine.begin(), cmdLine.end());
    buf.push_back(L'\0');

    const BOOL started = CreateProcessW(wff.c_str(), buf.data(), nullptr, nullptr, FALSE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    int rc = -1;
    if (started) {
        WaitForSingleObject(pi.hProcess, 120000);   // 最多等 2 分钟
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        rc = static_cast<int>(code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
#else
    const int rc = std::system(cmd.c_str());
#endif

    // 注意：ffmpeg 对带封面的 mp3 可能返回非 0，只要产物有效就算成功。
    //  所以退出码只作为参考，最终以"输出文件是否存在且足够大"为准。
    std::error_code ec;
    const bool produced =
        fs::exists(fs::u8path(outPath), ec) && fs::file_size(fs::u8path(outPath), ec) > 1024;

    if (!produced) {
        r.error = "ffmpeg 转码失败（返回码 " + std::to_string(rc) + "）：\n" + cmd;
        return r;
    }
    if (rc != 0) {
        // 有产物但退出码非 0：通常是可忽略的警告，记录但不失败
        r.error = "ffmpeg 有警告（返回码 " + std::to_string(rc) + "），但已产出有效文件";
    }

    r.ok      = true;
    r.oggPath = outPath;
    return r;
}

}  // namespace bw

