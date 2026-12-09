// ============================================================================
//  LiveBlur.cpp  -  实时模糊实现
// ============================================================================
#include "LiveBlur.h"

#include <QPainter>
#include <QPixmap>

#include <cmath>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace bw {

namespace {

// 降采样倍数：抓到的原图缩小到 1/4 再做模糊，代价降到 1/16
constexpr int kDownscale = 4;

// 一维卷积核（高斯），返回归一化后的整数权重
std::vector<int> gaussKernel(int radius) {
    if (radius < 1) {
        radius = 1;
    }
    const int        size = radius * 2 + 1;
    std::vector<int> k(size, 0);
    // sigma 取半径的 1/2，覆盖约 95% 能量
    const double sigma = static_cast<double>(radius) * 0.5;
    const double s2    = 2.0 * sigma * sigma;
    double       sum   = 0.0;
    for (int i = -radius; i <= radius; ++i) {
        const double w = std::exp(-static_cast<double>(i * i) / s2);
        k[static_cast<std::size_t>(i + radius)] = static_cast<int>(w * 1024.0);
        sum += static_cast<double>(k[static_cast<std::size_t>(i + radius)]);
    }
    if (sum <= 0.0) {
        k[static_cast<std::size_t>(radius)] = 1;
        return k;
    }
    // 归一化到 1024 总量，保证不改变亮度
    for (int& v : k) {
        v = static_cast<int>(static_cast<double>(v) / sum * 1024.0);
    }
    return k;
}

}  // namespace

LiveBlur::LiveBlur(QObject* parent) : QObject(parent) {
    timer_.setInterval(33);   // 约 30fps
    connect(&timer_, &QTimer::timeout, this, &LiveBlur::captureAndBlur);
}

void LiveBlur::start() {
    if (!timer_.isActive()) {
        timer_.start();
    }
}

void LiveBlur::stop() {
    timer_.stop();
}

void LiveBlur::setScreenRect(const QRect& globalRect) {
    if (screenRect_ == globalRect) {
        return;
    }
    screenRect_ = globalRect;
    // 立即抓一帧，避免拖动窗口时出现空白
    if (running()) {
        captureAndBlur();
    }
}

void LiveBlur::setBlurRadius(int r) {
    blurRadius_ = std::max(1, std::min(48, r));
}

void LiveBlur::setInterval(int ms) {
    timer_.setInterval(std::max(16, ms));
}

void LiveBlur::setTint(const QColor& tint) {
    tint_ = tint;
}

QImage LiveBlur::currentBackdrop() const {
    QMutexLocker lock(&mutex_);
    return backdrop_;
}

// ---------------------------------------------------------------------------
//  抓屏
// ---------------------------------------------------------------------------
QImage LiveBlur::grabScreen(const QRect& rect) const {
#ifdef Q_OS_WIN
    if (rect.isEmpty()) {
        return QImage();
    }

    // 抓整个虚拟桌面的 DC（能拿到多显示器合成后的画面）
    HDC srcDc = GetDC(nullptr);
    if (!srcDc) {
        return QImage();
    }

    const int w = rect.width();
    const int h = rect.height();

    HDC     memDc = CreateCompatibleDC(srcDc);
    HBITMAP bmp   = CreateCompatibleBitmap(srcDc, w, h);
    HBITMAP old   = static_cast<HBITMAP>(SelectObject(memDc, bmp));

    // SRCCOPY|CAPTUREBLT 能抓到带透明/分层效果的窗口
    const BOOL ok = BitBlt(memDc, 0, 0, w, h, srcDc, rect.x(), rect.y(),
                           SRCCOPY | CAPTUREBLT);

    QImage img;
    if (ok) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth       = w;
        bi.bmiHeader.biHeight      = -h;   // 负高度 = 自上而下
        bi.bmiHeader.biPlanes      = 1;
        bi.bmiHeader.biBitCount    = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        img = QImage(w, h, QImage::Format_ARGB32);
        if (img.isNull()) {
            img = QImage(w, h, QImage::Format_RGB32);
        }
        GetDIBits(memDc, bmp, 0, static_cast<UINT>(h), img.bits(), &bi, DIB_RGB_COLORS);
    }

    SelectObject(memDc, old);
    DeleteObject(bmp);
    DeleteDC(memDc);
    ReleaseDC(nullptr, srcDc);

    return img;
#else
    Q_UNUSED(rect);
    return QImage();
#endif
}

// ---------------------------------------------------------------------------
//  可分离高斯模糊（先横向、再纵向）
// ---------------------------------------------------------------------------
void LiveBlur::blurImage(QImage& img, int radius) {
    if (img.isNull() || radius < 1) {
        return;
    }
    if (img.format() != QImage::Format_ARGB32 && img.format() != QImage::Format_RGB32) {
        img = img.convertToFormat(QImage::Format_ARGB32);
    }

    const int        w  = img.width();
    const int        h  = img.height();
    const std::vector<int> k = gaussKernel(radius);

    QImage tmp(w, h, img.format());

    // ---- 横向 ----
    for (int y = 0; y < h; ++y) {
        const QRgb* srcLine = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        QRgb*       dstLine = reinterpret_cast<QRgb*>(tmp.scanLine(y));
        for (int x = 0; x < w; ++x) {
            int a = 0, r = 0, g = 0, b = 0;
            for (int i = -radius; i <= radius; ++i) {
                const int sx = std::max(0, std::min(w - 1, x + i));
                const QRgb c = srcLine[sx];
                const int  wt = k[static_cast<std::size_t>(i + radius)];
                a += qAlpha(c) * wt;
                r += qRed(c) * wt;
                g += qGreen(c) * wt;
                b += qBlue(c) * wt;
            }
            dstLine[x] = qRgba(a >> 10, r >> 10, g >> 10, b >> 10);
        }
    }

    // ---- 纵向 ----
    for (int y = 0; y < h; ++y) {
        QRgb* dstLine = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            int a = 0, r = 0, g = 0, b = 0;
            for (int i = -radius; i <= radius; ++i) {
                const int sy   = std::max(0, std::min(h - 1, y + i));
                const QRgb c   = reinterpret_cast<const QRgb*>(tmp.constScanLine(sy))[x];
                const int  wt  = k[static_cast<std::size_t>(i + radius)];
                a += qAlpha(c) * wt;
                r += qRed(c) * wt;
                g += qGreen(c) * wt;
                b += qBlue(c) * wt;
            }
            dstLine[x] = qRgba(a >> 10, r >> 10, g >> 10, b >> 10);
        }
    }
}

// ---------------------------------------------------------------------------
//  抓一帧 + 模糊
// ---------------------------------------------------------------------------
void LiveBlur::captureAndBlur() {
    if (screenRect_.isEmpty()) {
        return;
    }

    // 1) 抓原图
    QImage raw = grabScreen(screenRect_);
    if (raw.isNull()) {
        return;
    }

    // 2) 降采样：缩小到 1/4，模糊代价降到 1/16
    QImage small = raw.scaled(raw.width() / kDownscale, raw.height() / kDownscale,
                              Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    // 3) 模糊
    blurImage(small, blurRadius_);

    // 4) 染色：让面板上的文字更容易看清
    if (tint_.isValid() && tint_.alpha() > 0) {
        QPainter p(&small);
        p.fillRect(small.rect(), tint_);
        p.end();
    }

    // 5) 放大回窗口尺寸（双线性插值本身又带来一层柔化）
    QImage finalImg = small.scaled(screenRect_.size(), Qt::IgnoreAspectRatio,
                                   Qt::SmoothTransformation);

    {
        QMutexLocker lock(&mutex_);
        backdrop_ = finalImg;
    }
    emit backdropReady();
}

}  // namespace bw


