// ============================================================================
//  ThemeManager.cpp  -  主题实现
// ============================================================================
#include "ThemeManager.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace bw {

namespace {

// 亮色配色（柔和中性灰，长时间看不刺眼）
const char* kLightSheet = R"(
QWidget {
    background: transparent;
    color: #1f2328;
    font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif;
    font-size: 13px;
}
/* QMainWindow 透明（由 paintEvent 自绘亚克力背景） */
QMainWindow { background: transparent; }
/* QDialog 不能透明：QMessageBox / QFileDialog 都是它的子类，没有自绘背景，*/
/* 设透明会露出未初始化表面 -> 全黑（用户截图确认）。给实色兜底，*/
/* 自定义弹窗（GlassDialog）会在 paintEvent 里覆盖掉它。 */
QDialog { background: #eef4fd; }
QMessageBox { background: #eef4fd; }
QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }

/* ---------------------------------------------------------------- 蓝色控件
   控件统一走蓝调：浅蓝底 + 蓝色描边 + 深蓝字，选中/聚焦用饱和蓝。
   半透明让底下的亚克力还能透出来一点，但 alpha 足够高保证可读。 */
QGroupBox {
    border: 1px solid rgba(147, 178, 226, 0.75);
    border-radius: 10px;
    margin-top: 14px;
    padding: 12px 10px 10px 10px;
    background: rgba(224, 236, 252, 0.88);
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 12px;
    padding: 0 6px;
    color: #1e4b8f;
    font-weight: 600;
}

QPushButton {
    background: rgba(214, 230, 250, 0.92);
    border: 1px solid rgba(126, 164, 219, 0.85);
    border-radius: 7px;
    padding: 7px 16px;
    color: #14395f;
    font-weight: 500;
}
QPushButton:hover   { background: rgba(196, 219, 249, 0.96); border-color: #4a7fc4; }
QPushButton:pressed { background: rgba(172, 202, 242, 1.0); }
QPushButton:disabled{ color: #8fa3bb; background: rgba(226, 234, 245, 0.7);
                      border-color: rgba(180, 196, 216, 0.7); }
QPushButton#primary {
    background: #2563eb; border: 1px solid #1d4ed8; color: #ffffff; font-weight: 600;
}
QPushButton#primary:hover   { background: #1d4ed8; }
QPushButton#primary:pressed { background: #1e40af; }
QPushButton#primary:disabled{ background: rgba(147, 180, 235, 0.6); border-color: transparent;
                              color: rgba(255, 255, 255, 0.75); }

QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit {
    background: rgba(233, 242, 254, 0.95);
    border: 1px solid rgba(147, 178, 226, 0.9);
    border-radius: 7px;
    padding: 6px 8px;
    color: #14395f;
    selection-background-color: #2563eb;
    selection-color: #ffffff;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus {
    border-color: #2563eb;
    background: rgba(240, 247, 255, 0.99);
}
QComboBox::drop-down { border: none; width: 22px; }
QComboBox QAbstractItemView {
    background: #f2f8ff;
    border: 1px solid #93b2e2;
    color: #14395f;
    selection-background-color: #2563eb;
    selection-color: #ffffff;
}

QCheckBox, QRadioButton { spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 16px; height: 16px; }
QCheckBox::indicator:unchecked {
    border: 1px solid #93b2e2; border-radius: 4px; background: #f2f8ff;
}
QCheckBox::indicator:checked {
    border: 1px solid #2563eb; border-radius: 4px; background: #2563eb;
}
QRadioButton::indicator:unchecked {
    border: 1px solid #93b2e2; border-radius: 8px; background: #f2f8ff;
}
QRadioButton::indicator:checked {
    border: 4px solid #2563eb; border-radius: 8px; background: #f2f8ff;
}

QListWidget, QTableWidget, QTreeWidget {
    background: rgba(235, 244, 255, 0.86);
    border: 1px solid rgba(147, 178, 226, 0.8);
    border-radius: 10px;
    color: #14395f;
    selection-background-color: rgba(37, 99, 235, 0.22);
    selection-color: #0d2a4a;
}
QHeaderView::section {
    background: rgba(206, 225, 250, 0.95);
    border: none;
    border-bottom: 1px solid rgba(147, 178, 226, 0.8);
    padding: 8px;
    color: #1e4b8f;
    font-weight: 600;
}
QTableWidget::item, QListWidget::item { padding: 6px; background: transparent; }
QTableWidget QWidget, QListWidget QWidget { background: transparent; }

QLabel { background: transparent; color: #1b3a5c; }
QLabel#hint { color: #4a6b91; }
QLabel#emptyState { color: #7a93b0; font-size: 14px; }
QLabel#stepIndicator { padding: 6px 2px; font-size: 13px; }
QLabel#title { font-size: 18px; font-weight: 700; color: #0f3355; }
QLabel#subtitle { color: #4a6b91; }

QScrollArea { border: none; background: transparent; }
QScrollBar:vertical {
    background: transparent; width: 10px; margin: 2px;
}
QScrollBar::handle:vertical {
    background: rgba(140, 175, 220, 0.75); border-radius: 5px; min-height: 30px;
}
QScrollBar::handle:vertical:hover { background: rgba(96, 140, 200, 0.9); }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; }

QMenuBar { background: rgba(224, 236, 252, 0.9); border-bottom: 1px solid rgba(147, 178, 226, 0.7); }
QMenuBar::item { padding: 6px 12px; background: transparent; color: #14395f; }
QMenuBar::item:selected { background: rgba(196, 219, 249, 0.95); border-radius: 4px; }
QMenu { background: #f2f8ff; border: 1px solid #93b2e2; border-radius: 8px; padding: 6px;
        color: #14395f; }
QMenu::item { padding: 6px 24px 6px 12px; border-radius: 4px; }
QMenu::item:selected { background: #2563eb; color: #ffffff; }

QStatusBar { background: rgba(214, 230, 250, 0.9);
             border-top: 1px solid rgba(147, 178, 226, 0.7); color: #1e4b8f; }
QToolTip {
    background: #14395f; color: #ffffff; border: none;
    border-radius: 4px; padding: 5px 8px;
}
)";

// 深色配色（降低对比度，夜间不刺眼）
const char* kDarkSheet = R"(
QWidget {
    background: transparent;
    color: #dce9fb;
    font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif;
    font-size: 13px;
}
QMainWindow { background: transparent; }
QDialog { background: #12233c; }
QMessageBox { background: #12233c; }
QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }

QGroupBox {
    border: 1px solid rgba(74, 122, 196, 0.55);
    border-radius: 10px;
    margin-top: 14px;
    padding: 12px 10px 10px 10px;
    background: rgba(32, 62, 110, 0.92);
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 12px;
    padding: 0 6px;
    color: #8ab4f8;
    font-weight: 600;
}

QPushButton {
    background: #2e5ca0;
    border: 1px solid rgba(96, 152, 228, 0.65);
    border-radius: 7px;
    padding: 7px 16px;
    color: #e8f0fe;
    font-weight: 500;
}
QPushButton:hover   { background: #3a70be; border-color: #7fb0f0; }
QPushButton:pressed { background: #265089; }
QPushButton:disabled{ color: #6f88a8; background: rgba(30, 44, 66, 0.7);
                      border-color: rgba(70, 95, 130, 0.5); }
QPushButton#primary {
    background: #2f81f7; border: 1px solid #4a92fa; color: #ffffff; font-weight: 600;
}
QPushButton#primary:hover   { background: #4a92fa; }
QPushButton#primary:pressed { background: #1f6feb; }
QPushButton#primary:disabled{ background: rgba(47, 129, 247, 0.45);
                              border-color: transparent; color: rgba(255,255,255,0.7); }

QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: rgba(16, 32, 56, 0.88);
    border: 1px solid rgba(74, 122, 196, 0.6);
    border-radius: 7px;
    padding: 6px 8px;
    color: #e8f0fe;
    selection-background-color: #2f81f7;
    selection-color: #ffffff;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus {
    border-color: #4a92fa;
    background: rgba(22, 44, 74, 0.95);
}
QComboBox::drop-down { border: none; width: 22px; }
QComboBox QAbstractItemView {
    background: #16263e; border: 1px solid #35608f;
    color: #e8f0fe;
    selection-background-color: #2f81f7;
    selection-color: #ffffff;
}

QCheckBox, QRadioButton { spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 16px; height: 16px; }
QCheckBox::indicator:unchecked {
    border: 1px solid rgba(74, 122, 196, 0.6); border-radius: 4px;
    background: rgba(16, 32, 56, 0.9);
}
QCheckBox::indicator:checked {
    border: 1px solid #4a92fa; border-radius: 4px; background: #2f81f7;
}
QRadioButton::indicator:unchecked {
    border: 1px solid rgba(74, 122, 196, 0.6); border-radius: 8px;
    background: rgba(16, 32, 56, 0.9);
}
QRadioButton::indicator:checked {
    border: 4px solid #4a92fa; border-radius: 8px; background: rgba(16, 32, 56, 0.9);
}

QListWidget, QTableWidget, QTreeWidget {
    background: rgba(22, 44, 76, 0.88);
    border: 1px solid rgba(74, 122, 196, 0.5);
    border-radius: 10px;
    color: #e8f0fe;
    selection-background-color: rgba(47, 129, 247, 0.35);
    selection-color: #ffffff;
}
QHeaderView::section {
    background: rgba(38, 72, 126, 0.85);
    border: none;
    border-bottom: 1px solid rgba(74, 122, 196, 0.5);
    padding: 8px;
    color: #9cc2f5;
    font-weight: 600;
}
QTableWidget::item, QListWidget::item { padding: 6px; background: transparent; }
QTableWidget QWidget, QListWidget QWidget { background: transparent; }

QLabel { background: transparent; color: #dce9fb; }
QLabel#hint { color: #8ab4f8; }
QLabel#emptyState {
    color: #6b87b5;
    font-size: 14px;
    line-height: 150%;
}
QLabel#title { font-size: 18px; font-weight: 700; color: #eaf2fe; }
QLabel#subtitle { color: #8ab4f8; }

QScrollArea { border: none; background: transparent; }
QScrollBar:vertical {
    background: transparent; width: 10px; margin: 2px;
}
QScrollBar::handle:vertical {
    background: rgba(74, 122, 196, 0.6); border-radius: 5px; min-height: 30px;
}
QScrollBar::handle:vertical:hover { background: rgba(106, 160, 235, 0.85); }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; }

QMenuBar { background: rgba(26, 48, 84, 0.9);
           border-bottom: 1px solid rgba(74, 122, 196, 0.4); }
QMenuBar::item { padding: 6px 12px; background: transparent; color: #dce9fb; }
QMenuBar::item:selected { background: rgba(47, 129, 247, 0.4); border-radius: 4px; }
QMenu { background: #16263e; border: 1px solid #35608f; border-radius: 8px; padding: 6px;
        color: #e8f0fe; }
QMenu::item { padding: 6px 24px 6px 12px; border-radius: 4px; }
QMenu::item:selected { background: #2f81f7; color: #ffffff; }

QStatusBar { background: rgba(20, 40, 72, 0.92);
             border-top: 1px solid rgba(74, 122, 196, 0.4); color: #8ab4f8; }
QToolTip {
    background: #dce9fb; color: #0e1b2e; border: none;
    border-radius: 4px; padding: 5px 8px;
}
)";

}  // namespace

namespace {

// ---------------------------------------------------------------------------
//  主题设置的存储位置
//  ---------------------------------------------------------------------------
//  不用 QSettings 的默认后端：它在 Windows 上走注册表，
//  实测程序既不读也不写 HKCU\Software\BeatWeaver\...（用户反馈"设置不保存"），
//  追踪起来还麻烦。改为显式写一个 ini 文件，和 tasks.json / ai_keys.json
//  放在同一个目录（%APPDATA%/BeatWeaver/BeatWeaver Studio/theme.ini），
//  用户想备份或排查时一眼就能找到。
QString themeIniPath() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(base);
    return base + "/theme.ini";
}

int loadThemeMode() {
    QSettings s(themeIniPath(), QSettings::IniFormat);
    const int saved = s.value("ui/themeMode", 3).toInt();   // 默认 3 = 跟随时间
    return (saved >= 0 && saved <= 3) ? saved : 3;
}

void saveThemeMode(int mode) {
    QSettings s(themeIniPath(), QSettings::IniFormat);
    s.setValue("ui/themeMode", mode);
    s.sync();
}

}  // namespace

ThemeManager::ThemeManager(QApplication* app, QObject* parent) : QObject(parent), app_(app) {
    // 跟随系统/时间时定时轮询：系统主题切换、或时钟跨过 6 点时自动生效
    poller_.setInterval(30 * 1000);
    connect(&poller_, &QTimer::timeout, this, &ThemeManager::refresh);
    poller_.start();

    // 读取上次选的主题模式。之前漏了这一步，导致用户选了深色、
    // 重启后又回到"跟随系统"，看起来就像"深色没生效"。
    mode_ = static_cast<ThemeMode>(loadThemeMode());

    style_ = computeStyle();
    applyStyleSheet(style_);
}

void ThemeManager::setMode(ThemeMode m) {
    mode_ = m;
    // 立刻存盘：下次启动沿用
    saveThemeMode(static_cast<int>(m));
    refresh();
}

void ThemeManager::refresh() {
    const ThemeStyle s = computeStyle();
    if (s != style_) {
        style_ = s;
        applyStyleSheet(s);
        emit styleChanged(s);
    }
}

ThemeStyle ThemeManager::computeStyle() const {
    switch (mode_) {
        case ThemeMode::Light:
            return ThemeStyle::Light;
        case ThemeMode::Dark:
            return ThemeStyle::Dark;
        case ThemeMode::System:
            return systemPrefersDark() ? ThemeStyle::Dark : ThemeStyle::Light;
        case ThemeMode::TimeBased:
            return timePrefersDark() ? ThemeStyle::Dark : ThemeStyle::Light;
    }
    return ThemeStyle::Light;
}

bool ThemeManager::systemPrefersDark() {
#ifdef Q_OS_WIN
    // Windows 10/11：注册表 Personalize\AppsUseLightTheme，1=浅色 0=深色
    QSettings reg("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                  QSettings::NativeFormat);
    const QVariant v = reg.value("AppsUseLightTheme");
    if (v.isValid()) {
        return v.toInt() == 0;
    }
    return false;
#else
    return false;
#endif
}

bool ThemeManager::timePrefersDark() {
    // 需求：6:00 前是亮色，6:00 之后是深色
    const int hour = QDateTime::currentDateTime().time().hour();
    return hour >= 6;
}

void ThemeManager::setBlurEnabled(bool on) {
    if (blurEnabled_ == on) {
        return;
    }
    blurEnabled_ = on;
    // 重刷样式表：开启毛玻璃时背景半透明，关闭时改回不透明
    applyStyleSheet(style_);
    emit blurSettingChanged(on);
}

void ThemeManager::applyStyleSheet(ThemeStyle s) {
    if (!app_) {
        return;
    }
    // 用 Fusion 风格打底，避免 Windows 原生风格与自定义样式表打架
    app_->setStyle(QStyleFactory::create("Fusion"));

    QString sheet = (s == ThemeStyle::Dark) ? QString::fromUtf8(kDarkSheet)
                                            : QString::fromUtf8(kLightSheet);

    // 毛玻璃关闭时：把半透明背景替换成不透明色，否则窗口会透出桌面 / 变成黑底
    if (!blurEnabled_) {
        sheet.replace(QStringLiteral("rgba(246, 247, 249, 0.82)"), QStringLiteral("#f6f7f9"));
        sheet.replace(QStringLiteral("rgba(20, 23, 26, 0.78)"), QStringLiteral("#14171a"));
        sheet.replace(QStringLiteral("rgba(20, 23, 26, 0.72)"), QStringLiteral("#14171a"));
    }
    app_->setStyleSheet(sheet);

    // 同步调色板：让 QMessageBox 等系统组件也跟随
    QPalette pal;
    if (s == ThemeStyle::Dark) {
        pal.setColor(QPalette::Window, QColor("#12233c"));
        pal.setColor(QPalette::WindowText, QColor("#dce9fb"));
        pal.setColor(QPalette::Base, QColor("#0e1b2e"));
        pal.setColor(QPalette::AlternateBase, QColor("#18304f"));
        pal.setColor(QPalette::Text, QColor("#dce9fb"));
        pal.setColor(QPalette::Button, QColor("#2e5ca0"));
        pal.setColor(QPalette::ButtonText, QColor("#dce9fb"));
        pal.setColor(QPalette::Highlight, QColor("#2f81f7"));
        pal.setColor(QPalette::HighlightedText, QColor("#ffffff"));
        pal.setColor(QPalette::ToolTipBase, QColor("#dce9fb"));
        pal.setColor(QPalette::ToolTipText, QColor("#0e1622"));
    } else {
        // 亮色也走蓝调，保证 QMessageBox 这类系统控件和主界面一致
        pal.setColor(QPalette::Window, QColor("#e8f1fd"));
        pal.setColor(QPalette::WindowText, QColor("#1b3a5c"));
        pal.setColor(QPalette::Base, QColor("#f2f8ff"));
        pal.setColor(QPalette::AlternateBase, QColor("#e6f0fd"));
        pal.setColor(QPalette::Text, QColor("#14395f"));
        pal.setColor(QPalette::Button, QColor("#d6e6fa"));
        pal.setColor(QPalette::ButtonText, QColor("#14395f"));
        pal.setColor(QPalette::Highlight, QColor("#2563eb"));
        pal.setColor(QPalette::HighlightedText, QColor("#ffffff"));
        pal.setColor(QPalette::ToolTipBase, QColor("#14395f"));
        pal.setColor(QPalette::ToolTipText, QColor("#ffffff"));
    }
    app_->setPalette(pal);
}

QString ThemeManager::modeDisplayName(ThemeMode m) {
    switch (m) {
        case ThemeMode::Light:     return QStringLiteral("浅色");
        case ThemeMode::Dark:      return QStringLiteral("深色");
        case ThemeMode::System:    return QStringLiteral("跟随系统");
        case ThemeMode::TimeBased: return QStringLiteral("跟随时间");
    }
    return QString();
}

QString ThemeManager::styleDisplayName(ThemeStyle s) {
    return s == ThemeStyle::Dark ? QStringLiteral("深色") : QStringLiteral("浅色");
}

}  // namespace bw





















