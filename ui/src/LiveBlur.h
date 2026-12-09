// ============================================================================
//  LiveBlur.h  -  实时毛玻璃背景（抓屏 + 高斯模糊）
//  ---------------------------------------------------------------------------
//  目标：窗口背后的真实内容（桌面壁纸、其他窗口）被**实时**模糊后作为窗口背景。
//
//  【实现原理】
//    1) 用一个隐藏的抓屏线程，定时抓取窗口所在屏幕区域
//       （BitBlt from GetDC(NULL)，拿的是合成后的桌面像素）
//    2) 对抓到的图做降采样 + 可分离高斯模糊（先横向再纵向，O(w*h*r)）
//    3) 主窗口在自己的 paintEvent 里把模糊结果画上去
//
//  【为什么不用 DWM 系统材质】
//    Qt 的 QWidget 是重定向窗口，DWMWA_SYSTEMBACKDROP_TYPE 只对
//    WS_EX_NOREDIRECTIONBITMAP 的窗口生效；SetWindowCompositionAttribute
//    配合 WA_TranslucentBackground 又会让 QSS 失效或全黑。
//    抓屏方案不依赖窗口样式，任何 Qt 窗口都能用。
//
//  【性能】
//    抓屏区域先缩到 1/4 再模糊，最后放大绘制。
//    1/4 尺寸下模糊半径 12 的代价约等于原图半径 3，非常快。
//    默认 33ms（30fps）刷新，可在 setInterval 调整。
// ============================================================================
#pragma once

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QTimer>

namespace bw {

class LiveBlur : public QObject {
    Q_OBJECT

public:
    explicit LiveBlur(QObject* parent = nullptr);

    // 开始/停止实时抓屏。rect 是窗口在屏幕上的位置（全局坐标）
    void start();
    void stop();
    bool running() const { return timer_.isActive(); }

    // 窗口位置/大小变化时调用，更新抓取区域
    void setScreenRect(const QRect& globalRect);

    // 取当前模糊后的背景图（线程安全）。无数据时返回空图
    QImage currentBackdrop() const;

    // 模糊强度（像素，基于 1/4 缩放后的尺寸）
    void setBlurRadius(int r);

    // 刷新间隔（毫秒）
    void setInterval(int ms);

    // 给背景叠一层染色（亮色加白、深色加黑），保证文字可读
    void setTint(const QColor& tint);

signals:
    // 抓到新的一帧并模糊完成
    void backdropReady();

private slots:
    void captureAndBlur();

private:
    // 抓屏：返回该区域的原始像素
    QImage grabScreen(const QRect& rect) const;

    // 可分离高斯模糊（原地）
    static void blurImage(QImage& img, int radius);

    QTimer        timer_;
    QRect         screenRect_;
    mutable QMutex mutex_;
    QImage        backdrop_;      // 保护在 mutex_ 下
    int           blurRadius_ = 14;
    QColor        tint_;
};

}  // namespace bw
