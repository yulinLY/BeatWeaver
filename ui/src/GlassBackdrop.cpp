// ============================================================================
//  GlassBackdrop.cpp  -  毛玻璃雾面背景实现
// ============================================================================
#include "GlassBackdrop.h"

#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>
#include <QResizeEvent>

namespace bw {

namespace {

struct Blob {
    double cx;     // 圆心（相对坐标 0~1）
    double cy;
    double r;      // 半径（相对窗口短边）
    QColor color;  // 已含 alpha
};

// 浅色：淡蓝 / 淡紫 / 淡粉 / 淡青，整体亮、低饱和
QList<Blob> lightBlobs() {
    return {
        {0.10, 0.05, 0.85, QColor(150, 190, 245, 150)},   // 左上淡蓝
        {0.85, 0.10, 0.75, QColor(200, 175, 240, 130)},   // 右上淡紫
        {0.95, 0.75, 0.85, QColor(250, 190, 200, 120)},   // 右下淡粉
        {0.15, 0.90, 0.80, QColor(170, 220, 235, 130)},   // 左下淡青
        {0.50, 0.45, 0.95, QColor(235, 240, 250, 160)},   // 中心提亮
    };
}

// 深色：靛蓝 / 深青 / 暗紫，整体暗、微亮
QList<Blob> darkBlobs() {
    return {
        {0.10, 0.05, 0.85, QColor(40, 70, 130, 170)},     // 左上靛蓝
        {0.85, 0.10, 0.75, QColor(75, 50, 120, 150)},     // 右上暗紫
        {0.95, 0.75, 0.85, QColor(30, 90, 110, 140)},     // 右下深青
        {0.15, 0.90, 0.80, QColor(25, 55, 100, 150)},     // 左下深蓝
        {0.55, 0.40, 0.90, QColor(50, 60, 90, 130)},      // 中心
    };
}

}  // namespace

// ---------------------------------------------------------------------------
//  渲染一张雾面背景
// ---------------------------------------------------------------------------
QImage GlassBackdrop::render(const QSize& size, bool dark) {
    if (size.isEmpty()) {
        return QImage();
    }

    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    // ---- 底色 ----
    if (dark) {
        p.fillRect(img.rect(), QColor(18, 21, 26));
    } else {
        p.fillRect(img.rect(), QColor(238, 242, 248));
    }

    // ---- 彩色光斑 ----
    //  每个光斑用"中心实 -> 边缘全透明"的径向渐变，
    //  多个叠加后就是柔和的雾面彩色（相当于大半径高斯模糊的观感）
    const QList<Blob> blobs = dark ? darkBlobs() : lightBlobs();
    const double shortSide = static_cast<double>(qMin(size.width(), size.height()));

    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    for (const Blob& b : blobs) {
        const QPointF c(size.width() * b.cx, size.height() * b.cy);
        const double  r = shortSide * b.r;

        QRadialGradient g(c, r);
        QColor           center = b.color;
        QColor           mid    = b.color;
        QColor           edge   = b.color;
        mid.setAlpha(static_cast<int>(center.alpha() * 0.55));
        edge.setAlpha(0);

        g.setColorAt(0.0, center);
        g.setColorAt(0.45, mid);
        g.setColorAt(1.0, edge);

        p.setBrush(g);
        p.setPen(Qt::NoPen);
        p.drawEllipse(c, r, r);
    }

    // ---- 顶部微弱高光，增强玻璃感 ----
    {
        QLinearGradient g(0, 0, 0, size.height() * 0.5);
        if (dark) {
            g.setColorAt(0.0, QColor(255, 255, 255, 14));
            g.setColorAt(1.0, QColor(255, 255, 255, 0));
        } else {
            g.setColorAt(0.0, QColor(255, 255, 255, 90));
            g.setColorAt(1.0, QColor(255, 255, 255, 0));
        }
        p.fillRect(QRect(0, 0, size.width(), static_cast<int>(size.height() * 0.5)), g);
    }

    p.end();
    return img;
}

// ---------------------------------------------------------------------------
//  GlassBackdropWidget
// ---------------------------------------------------------------------------
GlassBackdropWidget::GlassBackdropWidget(QWidget* parent) : QWidget(parent) {
    // 不接收鼠标事件，纯粹做背景
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAutoFillBackground(false);
}

void GlassBackdropWidget::setDark(bool dark) {
    if (dark_ == dark) {
        return;
    }
    dark_ = dark;
    rebuild();
    update();
}

void GlassBackdropWidget::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    rebuild();
}

void GlassBackdropWidget::rebuild() {
    cachedSize_ = size();
    cache_      = GlassBackdrop::render(cachedSize_, dark_);
}

void GlassBackdropWidget::paintEvent(QPaintEvent*) {
    if (cache_.size() != size()) {
        rebuild();
    }
    QPainter p(this);
    p.drawImage(0, 0, cache_);
}

}  // namespace bw
