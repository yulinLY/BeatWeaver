// ============================================================================
//  GlassDialog.h  -  带背景绘制的对话框基类
//  ---------------------------------------------------------------------------
//  【要解决的问题】
//  样式表里 QDialog 是 background: transparent，对话框如果自己不画背景，
//  露出的就是未初始化的表面 —— 全黑。
//  主窗口有 paintEvent 画背景所以正常，弹窗没有就整个变黑（用户截图确认）。
//
//  这里统一给所有弹窗补上背景绘制：
//    · 通过 setTheme 拿到当前明暗
//    · paintEvent 里画一层垂直渐变 + 主题遮罩
//  纯绘制，不依赖系统材质，稳定可预测。
// ============================================================================
#pragma once

#include <QDialog>

namespace bw {

class ThemeManager;

class GlassDialog : public QDialog {
    Q_OBJECT

public:
    explicit GlassDialog(QWidget* parent = nullptr);

    // 由创建方注入主题（决定背景深浅）
    void setTheme(ThemeManager* theme);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    ThemeManager* theme_ = nullptr;
};

}  // namespace bw
