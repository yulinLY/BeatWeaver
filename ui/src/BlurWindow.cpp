// ============================================================================
//  BlurWindow.cpp  -  实时毛玻璃（系统亚克力，含标题栏）
//  ---------------------------------------------------------------------------
//  做法参考 D:\libs\workdesk-qt\src\glass.cpp（同机验证过可用的实现）。
//
//  【三个关键点，缺一个就不行】
//
//  1) DwmExtendFrameIntoClientArea({-1,-1,-1,-1})
//     把整个客户区声明成 DWM 的"扩展框架"，系统材质（亚克力）才能
//     一路铺到标题栏。少了这一步：只有客户区有模糊，标题栏是一块实心板
//     —— 这正是上一版"标题栏没有亚克力效果"的原因。
//
//  2) DWMWA_SYSTEMBACKDROP_TYPE = 3（亚克力）
//     真正的实时模糊，由 DWM 在合成层完成，性能好、自动跟随背后内容。
//     注意：它需要配合第 1 步的扩展框架才生效，单独设置只会得到均匀灰色。
//
//  3) 材质挂上之后，必须把标题栏色/边框色交还给系统：
//          DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &DWMWA_COLOR_NONE, ...)
//          DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &DWMWA_COLOR_NONE, ...)
//     一旦指定了实色，DWM 会用那块纯色把标题栏的亚克力盖死。
//
//  Qt 侧配合（见 MainWindow.cpp）：
//     setAttribute(Qt::WA_TranslucentBackground, true);
//     setAttribute(Qt::WA_NoSystemBackground, true);      // 窗口底全交给 paintEvent
//     并且必须在第一次 show() 之前设置，show 之后再改会让 Qt 重建窗口。
// ============================================================================
#include "BlurWindow.h"

#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>

#pragma comment(lib, "dwmapi.lib")

namespace {

// 旧 SDK 可能没有这些定义，自己补，避免依赖 SDK 版本
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

// 告诉 DWM「这块颜色别画」，材质才能铺满
constexpr COLORREF kColorNone = 0xFFFFFFFE;

// 系统背景材质类型
constexpr int kBackdropNone    = 1;
constexpr int kBackdropMica    = 2;
constexpr int kBackdropAcrylic = 3;   // 亚克力：模糊背后的一切内容
constexpr int kBackdropTabbed  = 4;

// SetWindowCompositionAttribute 兜底路径（Win10 用）
struct AccentPolicy {
    DWORD state;
    DWORD flags;
    DWORD gradientColor;
    DWORD animationId;
};

struct CompositionAttribData {
    DWORD attrib;
    PVOID data;
    SIZE_T size;
};

enum { kAccentEnableAcrylicBlurBehind = 4 };
enum { kWcaAccentPolicy = 19 };

using PfnSetWindowCompositionAttribute = BOOL(WINAPI*)(HWND, CompositionAttribData*);

const char* g_method = "none";
bool        g_enabled = false;

DWORD winBuild() {
    static DWORD build = 0;
    if (build == 0) {
        using PFN_RtlGetVersion = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll) {
            auto fn = reinterpret_cast<PFN_RtlGetVersion>(
                reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
            if (fn) {
                RTL_OSVERSIONINFOW vi{};
                vi.dwOSVersionInfoSize = sizeof(vi);
                if (fn(&vi) == 0) {
                    build = vi.dwBuildNumber;
                }
            }
        }
        if (build == 0) {
            build = 17763;
        }
    }
    return build;
}

// ABGR：AccentPolicy 的 GradientColor 是高字节起 A、B、G、R
DWORD tintArgb(int a, int r, int g, int b) {
    return (DWORD(a) << 24) | (DWORD(b) << 16) | (DWORD(g) << 8) | DWORD(r);
}

// 主力方案：系统背景材质 + 扩展框架
bool applySystemBackdrop(HWND hwnd) {
    // 关键：让 DWM 把整个客户区当作扩展框架，材质铺满整窗（含标题栏）
    MARGINS m = {-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(hwnd, &m);

    int           type = kBackdropAcrylic;
    const HRESULT hr =
        DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &type, sizeof(type));
    return SUCCEEDED(hr);
}

// 兜底：SetWindowCompositionAttribute 的亚克力（Win10 1803+）
bool applyAccentAcrylic(HWND hwnd, bool light) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        return false;
    }
    auto fn = reinterpret_cast<PfnSetWindowCompositionAttribute>(
        GetProcAddress(user32, "SetWindowCompositionAttribute"));
    if (!fn) {
        return false;
    }

    AccentPolicy ap{};
    ap.state         = kAccentEnableAcrylicBlurBehind;
    ap.flags         = 2;   // 边框都画
    ap.gradientColor = light ? tintArgb(0xA6, 0xF6, 0xF8, 0xFC)
                             : tintArgb(0x99, 0x18, 0x1B, 0x1F);

    CompositionAttribData data{};
    data.attrib = kWcaAccentPolicy;
    data.data   = &ap;
    data.size   = sizeof(ap);
    return fn(hwnd, &data) != 0;
}

}  // namespace

#endif  // Q_OS_WIN

namespace bw {

bool BlurWindow::supported() {
#ifdef Q_OS_WIN
    return winBuild() >= 17763;
#else
    return false;
#endif
}

const char* BlurWindow::activeMethod() {
#ifdef Q_OS_WIN
    return g_method;
#else
    return "none";
#endif
}

bool BlurWindow::apply(QWidget* w, bool dark) {
    if (!w) {
        return false;
    }
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(w->winId());
    if (!hwnd) {
        return false;
    }

    const bool light = !dark;

    // 标题栏跟随明暗（Win10 1809+ 是 20，更早是 19）
    BOOL darkFlag = dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkFlag,
                                     sizeof(darkFlag)))) {
        DwmSetWindowAttribute(hwnd, 19, &darkFlag, sizeof(darkFlag));
    }

    // Win11 圆角
    if (winBuild() >= 22000) {
        enum : DWORD { kDwmwaCorner = 33 };
        DWORD corner = 2;   // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd, kDwmwaCorner, &corner, sizeof(corner));
    }

    // 先试系统材质，失败再退回 accent
    bool ok = applySystemBackdrop(hwnd);
    g_method = ok ? "系统亚克力" : "none";
    if (!ok) {
        ok = applyAccentAcrylic(hwnd, light);
        g_method = ok ? "accent 亚克力" : "none";
    }

    // 关键：材质挂上后把标题栏色/边框色交还系统，
    // 否则先前指定的实色会把标题栏的亚克力盖死，只剩客户区透出材质。
    if (ok) {
        COLORREF none = kColorNone;
        DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &none, sizeof(none));
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &none, sizeof(none));
    }

    g_enabled = ok;
    return ok;
#else
    (void)dark;
    return false;
#endif
}

}  // namespace bw
