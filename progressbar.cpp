#include "progressbar.h"
#include <QPainter>

ProgressBar::ProgressBar(QWidget* parent)
    : QProgressBar(parent)
{
    setTextVisible(false);
    setFixedHeight(12);
}

void ProgressBar::paintEvent(QPaintEvent* /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal radius = r.height() / 2.0;

    // Palette tokens: Highlight = track, Link = accent fill (set in applyTheme).
    const QColor track = palette().color(QPalette::Highlight);
    const QColor fill  = palette().color(QPalette::Link);

    p.setPen(Qt::NoPen);
    p.setBrush(track);
    p.drawRoundedRect(r, radius, radius);

    const int span = qMax(1, maximum() - minimum());
    if (value() > minimum()) {
        const qreal frac = qBound(0.0, qreal(value() - minimum()) / span, 1.0);
        // Never thinner than a round pill, so 1% stays visible.
        const qreal w = qMin(r.width(), qMax(r.height(), r.width() * frac));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(r.left(), r.top(), w, r.height()), radius, radius);
    }
}
