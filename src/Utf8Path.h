// ============================================================================
//  Utf8Path.h  -  UTF-8 路径 <-> Windows 宽字符 API 桥接层
//  ---------------------------------------------------------------------------
//  背景：
//    程序内部所有路径/文本统一使用 UTF-8 的 std::string。Windows 的 ANSI
//    窄字符 API（GetFileAttributesA / CreateDirectoryA / fopen / _wremove ...）
//    按“系统 ANSI 代码页(CP_ACP)”解释字节，UTF-8 的中文路径在这些 API 里
//    会被当成非法字节序列，从而出现“文件确实存在却判定不存在”。
//
//  做法：
//    所有文件系统操作统一经 UTF-8 -> UTF-16(宽字符) 转换后调用 Wide API，
//    与系统代码页无关，因此中文 / 空格 / Emoji / 其它非 ASCII 路径均可用。
//
//  说明：
//    本头文件只提供基础设施，不含任何音频或谱面算法逻辑。
// ============================================================================
#pragma once

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <wchar.h>

namespace bw {

// UTF-8 -> UTF-16（失败返回空串）
inline std::wstring utf8ToWide(const std::string& src) {
    if (src.empty()) {
        return std::wstring();
    }
    const int len = MultiByteToWideChar(CP_UTF8, 0, src.c_str(), static_cast<int>(src.size()),
                                        nullptr, 0);
    if (len <= 0) {
        return std::wstring();
    }
    std::wstring wide(static_cast<std::size_t>(len), L'\0');
    if (MultiByteToWideChar(CP_UTF8, 0, src.c_str(), static_cast<int>(src.size()), &wide[0], len) <=
        0) {
        return std::wstring();
    }
    return wide;
}

// UTF-16 -> UTF-8（失败返回空串）
inline std::string wideToUtf8(const std::wstring& src) {
    if (src.empty()) {
        return std::string();
    }
    const int len = WideCharToMultiByte(CP_UTF8, 0, src.c_str(), static_cast<int>(src.size()),
                                        nullptr, 0, nullptr, nullptr);
    if (len <= 0) {
        return std::string();
    }
    std::string out(static_cast<std::size_t>(len), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, src.c_str(), static_cast<int>(src.size()), &out[0], len,
                            nullptr, nullptr) <= 0) {
        return std::string();
    }
    return out;
}

// 以 UTF-8 路径打开文件（内部走 _wfopen，不受系统代码页影响）
inline std::FILE* fopenUtf8(const std::string& path, const wchar_t* mode) {
    if (path.empty() || mode == nullptr) {
        return nullptr;
    }
    const std::wstring wide = utf8ToWide(path);
    if (wide.empty()) {
        return nullptr;
    }
    return _wfopen(wide.c_str(), mode);
}

// 以 UTF-8 路径删除文件
inline int removeUtf8(const std::string& path) {
    const std::wstring wide = utf8ToWide(path);
    if (wide.empty()) {
        return -1;
    }
    return _wremove(wide.c_str());
}

// 以 UTF-8 路径取文件修改时间（秒级，语义等价于 stat 的 st_mtime）
inline bool fileTimeUtf8(const std::string& path, long long& outSeconds) {
    const std::wstring wide = utf8ToWide(path);
    if (wide.empty()) {
        return false;
    }
    struct _stat64 sb;
    std::memset(&sb, 0, sizeof(sb));
    if (_wstat64(wide.c_str(), &sb) != 0) {
        return false;
    }
    outSeconds = static_cast<long long>(sb.st_mtime);
    return true;
}

// 文件体积（UTF-8 路径，失败返回 0）
inline unsigned long long fileBytesUtf8(const std::string& path) {
    const std::wstring wide = utf8ToWide(path);
    if (wide.empty()) {
        return 0ULL;
    }
    WIN32_FILE_ATTRIBUTE_DATA info;
    std::memset(&info, 0, sizeof(info));
    if (GetFileAttributesExW(wide.c_str(), GetFileExInfoStandard, &info) == 0) {
        return 0ULL;
    }
    return (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) |
           static_cast<unsigned long long>(info.nFileSizeLow);
}

}  // namespace bw
