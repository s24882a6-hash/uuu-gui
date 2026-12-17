#include "combobox.h"
#include <QAbstractItemView>
#include <QApplication>
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>
#include <QStyledItemDelegate>

namespace {

// Paints the highlighted/hovered row as an inset rounded pill instead of the
// delegate's square full-width highlight.
class RoundedItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override
    {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);

        const bool selected = opt.state & QStyle::State_Selected;
        const bool hovered  = opt.state & QStyle::State_MouseOver;

        if (selected || hovered) {
            QColor c = opt.palette.color(QPalette::Highlight);
            if (hovered && !selected)
                c = c.lighter(112);
            const QRect r = opt.rect.adjusted(4, 2, -4, -2);
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);
            painter->setBrush(c);
            painter->drawRoundedRect(r, 6, 6);
            painter->restore();
        }

        // Let the style draw only the text/label, without its own highlight.
        opt.state &= ~(QStyle::State_Selected | QStyle::State_HasFocus
                       | QStyle::State_MouseOver);
        opt.backgroundBrush = Qt::NoBrush;
        QStyledItemDelegate::paint(painter, opt, index);
    }
};

} // namespace

ComboBox::ComboBox(QWidget* parent)
    : QComboBox(parent)
{
    // Force the popup view to exist now so our delegate sticks.
    view()->setItemDelegate(new RoundedItemDelegate(view()));
    view()->setMouseTracking(true);
}

void ComboBox::showPopup()
{
    const QRect avail = screen() ? screen()->availableGeometry()
                                 : QRect(0, 0, 1920, 1080);

    // Rows are capped to the space left under the field so a long list scrolls
    // inside the popup instead of running off-screen.
    constexpr int kMaxRows = 10;
    QAbstractItemView* v = view();
    int itemH = v ? v->sizeHintForRow(0) : 0;
    if (itemH <= 0) itemH = 30;
    constexpr int kPopupChrome = 12; // popup border + padding

    const int below = avail.bottom() - mapToGlobal(QPoint(0, height())).y();
    const int rows  = qBound(1, (below - kPopupChrome) / itemH, kMaxRows);
    const int maxH  = qMin(count(), rows) * itemH + kPopupChrome;
    if (v && count() > 0)
        v->setMaximumHeight(maxH);

    QComboBox::showPopup();

    // Always hang the list under the field: Qt may flip a long popup above the
    // combo (and off the top of the window), so put it back below explicitly,
    // clamped to the screen.
    QWidget* popup = QApplication::activePopupWidget();
    if (!popup) return;

    popup->setMaximumHeight(maxH);
    popup->resize(popup->width(), qMin(popup->height(), maxH));

    // The popup container paints a square frame behind the rounded list view;
    // make it transparent so only the rounded card is visible.
    popup->setAutoFillBackground(false);
    popup->setAttribute(Qt::WA_TranslucentBackground, true);
    popup->setStyleSheet("QComboBoxPrivateContainer { background: transparent; border: none; }");
    popup->update();

    const QPoint bottomLeft = mapToGlobal(QPoint(0, height() + 2));
    const int x = qBound(avail.left(), bottomLeft.x(),
                         qMax(avail.left(), avail.right() - popup->width()));
    int y = bottomLeft.y();
    if (y + popup->height() > avail.bottom())
        y = qMax(avail.top(), avail.bottom() - popup->height());
    popup->move(x, y);
}
