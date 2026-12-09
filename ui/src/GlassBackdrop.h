// ============================================================================
//  GlassBackdrop.h  -  全窗口毛玻璃质感背景
//  ---------------------------------------------------------------------------
//  参考效果（用户给的 WorkDesk 截图）：
//    整个窗口内部是柔和的彩色渐变雾面，控件浮在上面，像磨砂玻璃。
//    注意这不是"透出桌面壁纸"——DWM 亚克力只能透出窗口背后的东西，
//    做不出这种自带彩色的质感。
//
//  因此改为**自绘**：
//    1) 在窗口背景上画几个大半径的彩色径向渐变光斑（柔光）
//    2) 光斑颜色随主题变化：浅色偏蓝/紫/粉，深色偏靛蓝/青/紫
//    3) 光斑之间用深高斯式的多层叠加做"模糊"观感
//    4) 整体再压一层很淡的白色/黑色蒙版，让层次柔和
//
//  这样窗口在纯色桌面上也有毛玻璃质感，不依赖壁纸。
// ============================================================================
#pragma once

#include <QImage>
#include <QWidget>

namespace bw {

class GlassBackdrop {
public:
    // 把光斑画到 given 尺寸的画布上，返回图像
    //  dark = true 时输出深色版本
    static QImage render(const QSize& size, bool dark);

    // 给窗口安装该背景（窗口每次 resize 自动重绘）
    // 实现方式：设置一个内部 QWidget 作为背景层，或用 paintEvent 钩子
    // 这里返回生成的图像，由调用方在 paintEvent 里 drawImage 平铺
};

// ---------------------------------------------------------------------------
//  毛玻璃背景层控件：铺满父窗口，画彩色雾面
// ---------------------------------------------------------------------------
class GlassBackdropWidget : public QWidget {
    Q_OBJECT

public:
    explicit GlassBackdropWidget(QWidget* parent = nullptr);

    void setDark(bool dark);
    bool isDark() const { return dark_; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void rebuild();

    bool   dark_ = false;
    QImage cache_;
    QSize  cachedSize_;
};

}  // namespace bw
