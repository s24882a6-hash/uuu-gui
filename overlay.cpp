#include "overlay.h"

#include <QDialog>
#include <QEventLoop>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <atomic>

namespace {
OverlayHost* s_instance = nullptr;
std::atomic<bool> s_open{false};
}

OverlayHost::OverlayHost(QWidget* parent)
    : QWidget(parent)
{
    setObjectName("overlayHost");
    setFocusPolicy(Qt::StrongFocus);
    setVisible(false);

    m_card = new QFrame(this);
    m_card->setObjectName("modalCard");
    auto* cardLayout = new QVBoxLayout(m_card);
    cardLayout->setContentsMargins(18, 16, 18, 18);
    cardLayout->setSpacing(12);

    // Material 3 drag handle, shown only in modal bottom-sheet mode.
    m_handle = new QFrame(m_card);
    m_handle->setObjectName("sheetHandle");
    m_handle->setFixedSize(32, 4);
    m_handle->hide();
    cardLayout->addWidget(m_handle, 0, Qt::AlignHCenter);

    auto* header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(6);
    m_title = new QLabel(m_card);
    m_title->setObjectName("modalTitle");
    m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    header->addWidget(m_title, 1);

    m_close = new QPushButton(QStringLiteral("\u00D7"), m_card); // ×
    m_close->setObjectName("modalClose");
    m_close->setFlat(true);
    m_close->setCursor(Qt::PointingHandCursor);
    m_close->setFixedSize(44, 44);
    m_close->setToolTip(tr("Close"));
    header->addWidget(m_close, 0, Qt::AlignVCenter);
    cardLayout->addLayout(header);

    m_scroll = new QScrollArea(m_card);
    m_scroll->setObjectName("modalScroll");
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scroll->viewport()->setAutoFillBackground(false);
    cardLayout->addWidget(m_scroll, 1);

    connect(m_close, &QPushButton::clicked, this, &OverlayHost::close);
}

OverlayHost* OverlayHost::instance()
{
    return s_instance;
}

bool OverlayHost::anyOpen()
{
    return s_open.load();
}

bool OverlayHost::isOpen() const
{
    return !m_stack.isEmpty();
}

QWidget* OverlayHost::panel() const
{
    return m_stack.isEmpty() ? nullptr : m_stack.last().panel;
}

bool OverlayHost::hasBottomSheet() const
{
    for (const Entry& e : m_stack)
        if (e.panel && e.panel->property("bottomSheet").toBool())
            return true;
    return false;
}

void OverlayHost::open(QWidget* panel, bool dismissOnScrim, bool owned)
{
    if (!panel) return;
    s_instance = this;
    panel->setWindowFlags(Qt::Widget);
    panel->setObjectName(QStringLiteral("modalPanel"));
    // Panels keep their natural height (content stays at the top of the page)
    // unless they opt into expanding vertically (device log).
    const bool expandV = panel->sizePolicy().verticalPolicy() == QSizePolicy::Expanding;
    panel->setSizePolicy(QSizePolicy::Expanding,
                         expandV ? QSizePolicy::Expanding : QSizePolicy::Maximum);

    m_stack.push_back({panel, dismissOnScrim, owned});
    showTop();
    s_open = true;
    setVisible(true);
    raise();
    setFocus();
}

void OverlayHost::showTop()
{
    if (m_stack.isEmpty()) {
        hide();
        return;
    }
    if (QWidget* old = m_scroll->widget()) {
        // Clear focus first: taking the widget out while one of its children is
        // focused makes QScrollArea::focusNextPrevChild() crash in Qt.
        old->clearFocus();
        setFocus(Qt::OtherFocusReason);
        m_scroll->takeWidget();
        old->removeEventFilter(this);
        old->hide();
        old->setParent(this);
    }

    Entry& e = m_stack.last();
    e.panel->installEventFilter(this);
    m_scroll->setWidget(e.panel);
    e.panel->show();
    m_scroll->verticalScrollBar()->setValue(0);
    m_title->setText(e.panel->windowTitle());
    layoutCard();
    // Panel sizeHint settles after the first layout pass (wrapped labels,
    // hidden rows) — refit the card once it does.
    QTimer::singleShot(0, this, [this]() { layoutCard(); });
}

void OverlayHost::close()
{
    if (m_stack.isEmpty()) return;

    const Entry e = m_stack.takeLast();
    QWidget* top = e.panel;
    if (m_scroll->widget() == top) {
        top->clearFocus();
        setFocus(Qt::OtherFocusReason);
        m_scroll->takeWidget();
        top->removeEventFilter(this);
        top->hide();
        top->setParent(this);
    }
    if (!m_stack.isEmpty())
        showTop();
    else {
        s_open = false;
        hide();
    }

    emit panelClosed(top);
    if (e.owned)
        top->deleteLater();
}

void OverlayHost::layoutCard()
{
    if (m_stack.isEmpty()) return;
    const int W = width();
    const int H = height();
    const bool compact = W < 600;

    // card chrome: top/bottom margins (16+18) + header (40) + spacing (12)
    constexpr int kChrome = 96;

    const QSize hint = m_stack.last().panel->sizeHint();
    const int maxH = compact ? H - 32 : H - 40;
    // Panels marked "fullPage" (settings, preset editor) open as their own
    // screen: flush with the edges, no rounded corners or outer margins.
    // Full-page presentation is a narrow-screen (mobile) behaviour only; on
    // desktop the same panels stay centered modal cards.
    const bool pageMode = compact && m_stack.last().panel->property("fullPage").toBool();
    // Modal bottom sheet (Material 3): full-width, anchored to the bottom on
    // compact widths, at most half the screen height with internal scrolling.
    const bool sheetMode = compact && m_stack.last().panel->property("bottomSheet").toBool();
    if (m_scroll)
        m_scroll->setVerticalScrollBarPolicy(sheetMode ? Qt::ScrollBarAlwaysOff
                                                       : Qt::ScrollBarAsNeeded);

    if (m_card->property("page").toBool() != pageMode) {
        m_card->setProperty("page", pageMode);
        m_card->style()->unpolish(m_card);
        m_card->style()->polish(m_card);
    }
    if (m_card->property("sheet").toBool() != sheetMode) {
        m_card->setProperty("sheet", sheetMode);
        m_card->style()->unpolish(m_card);
        m_card->style()->polish(m_card);
    }
    if (m_handle)
        m_handle->setVisible(sheetMode);
    if (pageMode) {
        // Keep a readable column on wide windows, full width on phones.
        const int hpad = compact ? 18 : qMax(18, (W - 720) / 2);
        m_card->layout()->setContentsMargins(hpad, 16, hpad, 20);
        m_card->setGeometry(0, 0, W, H);
        return;
    }
    if (sheetMode) {
        m_card->layout()->setContentsMargins(16, 12, 16, 20);
        const int maxSheet = qMax(200, H / 2);
        const int sh = qBound(qMin(160, maxSheet), hint.height() + kChrome + 16, maxSheet);
        m_card->setGeometry(0, H - sh, W, sh);
        return;
    }
    m_card->layout()->setContentsMargins(18, 16, 18, 18);

    const int maxW = compact ? W - 32 : qMin(680, W - 64);
    const int cw   = compact ? maxW : qBound(qMin(420, maxW), hint.width(), maxW);
    const int ch   = qBound(qMin(160, maxH), hint.height() + kChrome, maxH);
    m_card->setGeometry((W - cw) / 2, (H - ch) / 2, cw, ch);
}

void OverlayHost::paintEvent(QPaintEvent* /*event*/)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(0, 0, 0, 150));
}

void OverlayHost::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const int closeSize = width() < 600 ? 48 : 44;
    if (m_close->width() != closeSize)
        m_close->setFixedSize(closeSize, closeSize);
    layoutCard();
}

void OverlayHost::mousePressEvent(QMouseEvent* event)
{
    // Desktop: clicking the dimmed backdrop dismisses the modal. On narrow
    // (mobile) layouts the backdrop does not close it. Clicks that bubbled up
    // from inside the card never dismiss it either.
    const bool insideCard = m_card->geometry().contains(event->pos());
    const bool sheet = !m_stack.isEmpty() &&
                       m_stack.last().panel->property("bottomSheet").toBool();
    if ((width() >= 600 || sheet) && !insideCard && !m_stack.isEmpty())
        close();
    event->accept();
}

void OverlayHost::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && !m_stack.isEmpty()) {
        close();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

bool OverlayHost::eventFilter(QObject* watched, QEvent* event)
{
    if (!m_stack.isEmpty() && watched == m_stack.last().panel) {
        if (event->type() == QEvent::LayoutRequest) {
            layoutCard();
        } else if (event->type() == QEvent::WindowTitleChange) {
            m_title->setText(m_stack.last().panel->windowTitle());
        } else if (event->type() == QEvent::KeyPress &&
                   static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            close();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// ──────────────────────────────────────────────────────────────────────────────
// Modal helpers
// ──────────────────────────────────────────────────────────────────────────────

namespace {

// Simple panel with a wrapping text label and a row of buttons.
class MessagePanel : public QDialog
{
public:
    MessagePanel(const QString& title, const QString& text, const QString& label,
                 QWidget* parent = nullptr)
        : QDialog(parent)
    {
        setWindowTitle(title);
        auto* lay = new QVBoxLayout(this);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(14);

        if (!label.isEmpty()) {
            auto* l = new QLabel(label, this);
            l->setWordWrap(true);
            l->setTextFormat(Qt::PlainText);
            lay->addWidget(l);
        }
        if (!text.isEmpty()) {
            auto* t = new QLabel(text, this);
            t->setWordWrap(true);
            t->setTextFormat(Qt::PlainText);
            t->setTextInteractionFlags(Qt::TextSelectableByMouse);
            lay->addWidget(t);
        }

        buttonRow = new QHBoxLayout;
        buttonRow->setSpacing(8);
        buttonRow->addStretch(1);
        lay->addLayout(buttonRow);
    }

    QPushButton* addButton(const QString& text, bool primary = false)
    {
        auto* b = new QPushButton(text, this);
        if (primary)
            b->setDefault(true);
        buttonRow->addWidget(b);
        return b;
    }

    QHBoxLayout* buttonRow = nullptr;
};

void runPanel(OverlayHost* host, QWidget* panel)
{
    QEventLoop loop;
    QObject::connect(host, &OverlayHost::panelClosed, &loop,
                     [&](QWidget* p) { if (p == panel) loop.quit(); });
    host->open(panel);
    loop.exec();
}

} // namespace

namespace Modal {

void info(const QString& title, const QString& text)
{
    OverlayHost* host = OverlayHost::instance();
    if (!host) return;
    auto* panel = new MessagePanel(title, text, QString());
    QPushButton* ok = panel->addButton(QObject::tr("OK"), true);
    QObject::connect(ok, &QPushButton::clicked, panel, [host]() { host->close(); });
    runPanel(host, panel);
}

void warning(const QString& title, const QString& text)
{
    info(title, text);
}

bool confirm(const QString& title, const QString& text,
             const QString& yesText, const QString& noText)
{
    OverlayHost* host = OverlayHost::instance();
    if (!host) return false;
    auto* panel = new MessagePanel(title, text, QString());
    bool result = false;
    QPushButton* no  = panel->addButton(noText.isEmpty()  ? QObject::tr("No")  : noText);
    QPushButton* yes = panel->addButton(yesText.isEmpty() ? QObject::tr("Yes") : yesText, true);
    QObject::connect(no,  &QPushButton::clicked, panel, [&]() { result = false; host->close(); });
    QObject::connect(yes, &QPushButton::clicked, panel, [&]() { result = true;  host->close(); });
    runPanel(host, panel);
    return result;
}

bool promptText(const QString& title, const QString& label, bool password, QString& out)
{
    OverlayHost* host = OverlayHost::instance();
    if (!host) return false;
    auto* panel = new MessagePanel(title, QString(), label);
    auto* edit = new QLineEdit(panel);
    if (password)
        edit->setEchoMode(QLineEdit::Password);
    panel->layout()->addWidget(edit);

    bool accepted = false;
    QPushButton* cancel = panel->addButton(QObject::tr("Cancel"));
    QPushButton* ok     = panel->addButton(QObject::tr("OK"), true);
    QObject::connect(cancel, &QPushButton::clicked, panel, [host]() { host->close(); });
    auto accept = [&]() { out = edit->text(); accepted = true; host->close(); };
    QObject::connect(ok, &QPushButton::clicked, panel, accept);
    QObject::connect(edit, &QLineEdit::returnPressed, panel, accept);
    runPanel(host, panel);
    return accepted;
}

int choose(const QString& title, const QString& text, const QStringList& options)
{
    OverlayHost* host = OverlayHost::instance();
    if (!host) return -1;
    auto* panel = new MessagePanel(title, text, QString());
    int result = -1;
    for (int i = 0; i < options.size(); ++i) {
        QPushButton* b = panel->addButton(options.at(i), i == 0);
        QObject::connect(b, &QPushButton::clicked, panel, [&, i]() {
            result = i;
            host->close();
        });
    }
    QPushButton* cancel = panel->addButton(QObject::tr("Cancel"));
    QObject::connect(cancel, &QPushButton::clicked, panel, [host]() { host->close(); });
    runPanel(host, panel);
    return result;
}

} // namespace Modal
