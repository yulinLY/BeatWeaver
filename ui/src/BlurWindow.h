// ============================================================================
//  BlurWindow.h  -  Windows 毛玻璃 / 亚克力背景效果
//  ---------------------------------------------------------------------------
//  按系统版本自动选最强的可用方案，全部走 DWM（系统合成层），
//  所以性能好、不会自己重绘背景：
//
//    Windows 11 22000+  ：DWMWA_SYSTEMBACKDROP_TYPE = 亚克力（Acrylic）
//                         + DWMWA_USE_IMMERSIVE_DARK_MODE 跟随主题
//    Windows 10 17763+  ：DwmSetWindowAttribute 设置沉浸式深色模式
//                         + SetWindowCompositionAttribute 的 ACCENT_BLURBEHIND
//  更老的系统          ：自动降级为纯色，不报错
//
//  重要：毛玻璃需要窗口本身"半透明"才看得见底下的东西，
//  因此配套要求样式表里的背景色带 alpha（本工程已在 ThemeManager 里处理）。
// ============================================================================
#pragma once

#include <QWidget>

namespace bw {

class BlurWindow {
public:
    // 给窗口启用毛玻璃。dark = true 时用深色亚克力
    // 返回 true 表示成功启用了某种模糊；false 表示系统不支持（调用方降级）
    static bool apply(QWidget* w, bool dark);

    // 系统是否支持
    static bool supported();

    // 当前生效的方案名（供界面上显示）
    static const char* activeMethod();
};

}  // namespace bw
