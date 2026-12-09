// ============================================================================
//  GlassDialog.cpp  -  对话框背景绘制
// ============================================================================
#include "GlassDialog.h"

#include <QLinearGradient>
#include <QPainter>

#include "ThemeManager.h"

namespace bw {

GlassDialog::GlassDialog(QWidget* parent) : QDialog(parent) {
    // 不用 WA_NoSystemBackground：那个属性虽然能关掉 Qt 的背景擦除，
    // 但也会让样式表里 QDialog 的兜底背景失效，反而更容易出黑底。
    // 保持默认，paintEvent 里自己画的渐变会覆盖样式表底色，效果一样。
    setAutoFillBackground(false);
}

void GlassDialog::setTheme(ThemeManager* theme) {
    if (!theme) {
        return;
    }
    theme_ = theme;
    // 主题切换时重绘
    connect(theme_, &ThemeManager::styleChanged, this, [this](ThemeStyle) { update(); });
    update();
}

void GlassDialog::paintEvent(QPaintEvent* e) {
    QPainter p(this);
    const QRect r = rect();
    const bool  dark = theme_ && (theme_->style() == ThemeStyle::Dark);

    // 底色：竖直线性渐变，比纯色有层次
    QLinearGradient g(0, 0, 0, r.height());
    if (dark) {
        g.setColorAt(0.0, QColor(18, 32, 54));
        g.setColorAt(1.0, QColor(12, 22, 38));
    } else {
        g.setColorAt(0.0, QColor(248, 251, 255));
        g.setColorAt(1.0, QColor(232, 241, 253));
    }
    p.fillRect(r, g);

    // 顶部一道很淡的高光，和主窗口观感一致
    QLinearGradient gloss(0, 0, 0, r.height() * 0.35);
    gloss.setColorAt(0.0, QColor(255, 255, 255, dark ? 18 : 70));
    gloss.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.fillRect(QRect(0, 0, r.width(), static_cast<int>(r.height() * 0.35)), gloss);

    // 基类继续（子控件由 Qt 单独绘制，这里不需要再调 setAttribute）
    QDialog::paintEvent(e);
}

}  // namespace bw
