// ============================================================================
//  ThemeManager.h  -  主题管理（深色 / 亮色 / 跟随系统 / 跟随时间）
//  ---------------------------------------------------------------------------
//  四种模式：
//    Light       浅色
//    Dark        深色
//    System      跟随 Windows 系统设置（读取注册表 AppsUseLightTheme）
//    TimeBased   跟随时间：06:00 前亮色，06:00 之后深色
//
//  跟随系统/时间的模式下会定时轮询（默认 30 秒），
//  用户在系统中切换主题、或时间跨过 6 点时自动生效，无需重启。
// ============================================================================
#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

class QApplication;

namespace bw {

// 主题模式
enum class ThemeMode {
    Light      = 0,
    Dark       = 1,
    System     = 2,
    TimeBased  = 3,
};

// 实际生效的明暗
enum class ThemeStyle {
    Light = 0,
    Dark  = 1,
};

class ThemeManager : public QObject {
    Q_OBJECT

public:
    explicit ThemeManager(QApplication* app, QObject* parent = nullptr);

    ThemeMode  mode() const { return mode_; }
    ThemeStyle style() const { return style_; }

    // 设置模式并立即应用
    void setMode(ThemeMode m);

    // 重新计算结果并应用（跟随系统/时间时会自动调用）
    void refresh();

    // 把结果翻译成给人看的中文
    static QString modeDisplayName(ThemeMode m);
    static QString styleDisplayName(ThemeStyle s);

    // 毛玻璃开关（默认开）。关闭后窗口改为不透明纯色
    void setBlurEnabled(bool on);
    bool blurEnabled() const { return blurEnabled_; }

signals:
    // 生效的明暗发生变化（供主窗口更新自身样式）
    void styleChanged(ThemeStyle style);
    // 毛玻璃开关变化（主窗口需要重新应用/移除效果）
    void blurSettingChanged(bool enabled);

private:
    // 读取 Windows 系统主题（1 = 浅色，0 = 深色）
    static bool systemPrefersDark();

    // 按当前时间判断（06:00 前亮色，之后深色）
    static bool timePrefersDark();

    // 根据 mode 计算应有的 style
    ThemeStyle computeStyle() const;

    // 把样式表应用到整个应用
    void applyStyleSheet(ThemeStyle s);

    QApplication* app_    = nullptr;
    ThemeMode     mode_   = ThemeMode::System;
    ThemeStyle    style_  = ThemeStyle::Light;
    bool          blurEnabled_ = true;
    QTimer        poller_;   // 跟随系统/时间时的轮询
};

}  // namespace bw
