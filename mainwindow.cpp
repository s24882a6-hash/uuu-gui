#include "mainwindow.h"
#include "combobox.h"
#include "overlay.h"
#ifdef Q_OS_ANDROID
#include "androidusb.h"
#endif
#include "logdialog.h"
#include "vendorids.h"
#include "presetdialog.h"
#include "deviceitemwidget.h"
#include "settingsdialog.h"
#include "apppaths.h"
#include "firmwarefileswidget.h"

#include <QAbstractButton>
#include <QApplication>
#include <QEvent>
#include <QPainter>
#include <QStyle>
#include <QIcon>
#include <QFrame>
#include <QFontMetrics>
#include <QResizeEvent>
#include <QStyleHints>
#include <QGroupBox>
#include <QCloseEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QEventLoop>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QTimer>
#include <QSplitter>
#include <QStackedLayout>

#include <QVBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

// Best-effort: overwrite this copy's characters before releasing the buffer.
// Implicitly-shared copies elsewhere are not covered — QString cannot
// guarantee full erasure.
static void wipePassword(QString& s)
{
    s.fill(QChar('\0'));
    s.clear();
}

// Mobile-only Material-style switch used in the options card. Desktop keeps
// the existing checkboxes (same underlying state, kept in sync).
class SheetElideLabel : public QLabel
{
public:
    explicit SheetElideLabel(const QString& text, QWidget* parent = nullptr)
        : QLabel(text, parent), m_full(text)
    {
        setTextFormat(Qt::PlainText);
    }

    QSize minimumSizeHint() const override
    {
        return QSize(40, QLabel::minimumSizeHint().height());
    }

    void setFullText(const QString& t)
    {
        m_full = t;
        setToolTip(t);
        updateElided();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        updateElided();
    }

private:
    void updateElided()
    {
        const QString t = fontMetrics().elidedText(m_full, Qt::ElideRight, width());
        if (text() != t) QLabel::setText(t);
    }

    QString m_full;
};

class ToggleSwitch : public QAbstractButton
{
public:
    explicit ToggleSwitch(QWidget* parent = nullptr) : QAbstractButton(parent)
    {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFixedSize(56, 48);
        setFocusPolicy(Qt::StrongFocus);
    }

    QSize sizeHint() const override { return QSize(56, 48); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        // Material 3 switch: 52x32 track, 24dp thumb off / 28dp thumb on.
        const QRectF track(2, 8, 52, 32);
        auto colorProp = [](const char* name, const QColor& fallback) {
            const QVariant v = qApp->property(name);
            return v.isValid() ? QColor(v.toString()) : fallback;
        };
        const QColor primary   = colorProp("m3SwitchOn", palette().color(QPalette::Link));
        const QColor onPrimary = colorProp("m3SwitchOnThumb", palette().color(QPalette::BrightText));
        const QColor trackOff  = colorProp("m3SwitchOff", palette().color(QPalette::Dark));
        const QColor outline   = colorProp("m3SwitchOutline", palette().color(QPalette::Mid));
        const QColor thumbOff  = colorProp("m3SwitchOffThumb", palette().color(QPalette::Light));

        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(primary);
            p.drawRoundedRect(track, 16, 16);
            const qreal d = 24;
            const QRectF thumb(track.right() - d - 4, track.center().y() - d / 2, d, d);
            p.setBrush(onPrimary);
            p.drawEllipse(thumb);
        } else {
            p.setPen(QPen(outline, 2));
            p.setBrush(trackOff);
            p.drawRoundedRect(track.adjusted(1, 1, -1, -1), 15, 15);
            const qreal d = 16;
            const QRectF thumb(track.left() + 8, track.center().y() - d / 2, d, d);
            p.setBrush(thumbOff);
            p.drawEllipse(thumb);
        }
    }
};

// ──────────────────────────────────────────────────────────────────────────────

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , m_monitor(new DeviceMonitor(this))
{
    setWindowTitle(tr("UUU Flash Tool") + " v" + QCoreApplication::applicationVersion());
    setMinimumSize(320, 480);

    setupUi();
    loadSettings();
    refreshPresetList(QSettings().value("selectedPresetId").toString());

    m_helperPath = AppPaths::helper();

    connect(m_monitor, &DeviceMonitor::deviceConnected,
            this, &MainWindow::onDeviceConnected);
    connect(m_monitor, &DeviceMonitor::deviceDisconnected,
            this, &MainWindow::onDeviceDisconnected);
    connect(m_monitor, &DeviceMonitor::monitoringUnavailable,
            this, &MainWindow::onMonitoringUnavailable);

    applySettings();
    m_monitor->start();

    // Also persist the window geometry when the app quits without closeEvent.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() { saveSettings(); });
}

MainWindow::~MainWindow()
{
    m_monitor->stop();
    wipePassword(m_sessionPassword);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    saveSettings();
    event->accept();
}

void MainWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    // Don't start with a widget focused (the accent focus outline) until the
    // user tabs/clicks into it.
    setFocusPolicy(Qt::StrongFocus);
    setFocus();
}

void MainWindow::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
    QMainWindow::changeEvent(event);
}

void MainWindow::retranslateUi()
{
    setWindowTitle(tr("UUU Flash Tool") + " v" + QCoreApplication::applicationVersion());
    if (m_groupPresets) m_groupPresets->setTitle(tr("Firmware Presets"));
    if (m_groupDevices) m_groupDevices->setTitle(tr("Connected Devices"));
    m_btnAdd->setText(tr("Add"));
    m_btnEdit->setText(tr("Edit"));
    m_btnDelete->setText(tr("Delete"));
    m_noDevicesLbl->setText(tr("No connected devices"));
    m_btnSettings->setText(tr("Settings"));
    m_autoFlash->setText(tr("Auto-flash on connect"));
    m_chkRebootAfter->setText(tr("Reboot after flash"));
    if (m_mobilePresetsTitle) m_mobilePresetsTitle->setText(tr("Firmware Presets"));
    if (m_mobileBtnSettings) {
        m_mobileBtnSettings->setToolTip(tr("Settings"));
        m_mobileBtnSettings->setAccessibleName(tr("Settings"));
    }
    if (m_mobileOptAutoLbl) m_mobileOptAutoLbl->setText(tr("Auto-flash on connect"));
    if (m_mobileOptRebootLbl) m_mobileOptRebootLbl->setText(tr("Reboot after flash"));
    if (m_swAutoFlash) m_swAutoFlash->setAccessibleName(tr("Auto-flash on connect"));
    if (m_swRebootAfter) m_swRebootAfter->setAccessibleName(tr("Reboot after flash"));
    updatePresetFilesLabel();
}

void MainWindow::applyLanguage(const QString& lang)
{
    qApp->removeTranslator(&m_translator);
    if (lang == "ru" && m_translator.load(":/i18n/UUUFlashTool_ru.qm"))
        qApp->installTranslator(&m_translator);
    // Qt sends LanguageChange to all widgets automatically
}

// ──────────────────────────────────────────────────────────────────────────────

namespace {

// Palette + stylesheet tokens shared by every platform: the app always uses
// Qt's Fusion style with this palette and stylesheet, so macOS, Windows and
// Linux render the same dark graphite UI.
struct ThemeTokens {
    QColor bg, panel, card, raised, raisedHover, input;
    QColor border, borderStrong;
    QColor text, textDim, textFaint;
    QColor accent, accentHover, selection;
    QColor green, red, orange;
};

ThemeTokens darkTokens()
{
    return {
        QColor("#18191A"), QColor("#1D1E1F"), QColor("#242526"), QColor("#2B2C2D"),
        QColor("#343536"), QColor("#303132"),
        QColor("#353637"), QColor("#454647"),
        QColor("#ECECEC"), QColor("#A8A8A8"), QColor("#6F7070"),
        QColor("#3F86F7"), QColor("#4D9FFF"), QColor("#3A3A3B"),
        QColor("#3BD47F"), QColor("#FF625F"), QColor("#F29A4A")
    };
}

ThemeTokens lightTokens()
{
    return {
        QColor("#F4F4F4"), QColor("#FAFAFA"), QColor("#FFFFFF"), QColor("#FFFFFF"),
        QColor("#ECECEC"), QColor("#FFFFFF"),
        QColor("#DADADA"), QColor("#BDBDBD"),
        QColor("#1B1B1B"), QColor("#5F5F5F"), QColor("#8A8A8A"),
        QColor("#2F7BF6"), QColor("#1E6BEA"), QColor("#DDE7FB"),
        QColor("#1E9E58"), QColor("#D8433F"), QColor("#C97A25")
    };
}

QString buildStyleSheet(const ThemeTokens& t)
{
    QString qss = QStringLiteral(R"QSS(
QMainWindow, QDialog { background: $bg; }
QGroupBox {
    background: $panel;
    border: 1px solid $border;
    border-radius: 14px;
    margin-top: 12px;
    padding: 12px;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 14px;
    padding: 0 6px;
    color: $textDim;
    font-weight: 600;
}
QPushButton {
    background: $raised;
    color: $text;
    border: 1px solid $borderStrong;
    border-radius: 8px;
    min-height: 30px;
    padding: 6px 12px;
}
QPushButton:hover { background: $raisedHover; }
QPushButton:pressed { background: $input; }
QPushButton:disabled { background: $panel; color: $textFaint; border-color: $border; }
QComboBox, QLineEdit, QSpinBox, QPlainTextEdit, QTextEdit {
    background: $input;
    color: $text;
    border: 1px solid $border;
    border-radius: 8px;
    padding: 4px 8px;
    selection-background-color: $accent;
    selection-color: #ffffff;
}
QComboBox:hover, QLineEdit:hover, QSpinBox:hover, QPlainTextEdit:hover { border-color: $borderStrong; }
QComboBox:focus, QLineEdit:focus, QSpinBox:focus, QPlainTextEdit:focus { border-color: $accent; }
QComboBox {
    min-height: 42px;
    padding: 0 34px 0 12px;
    border-color: $borderStrong;
    selection-background-color: $selection;
    selection-color: $text;
    combobox-popup: 0;
}
QComboBox:hover { border-color: $textFaint; }
QComboBox::drop-down {
    subcontrol-origin: padding;
    subcontrol-position: center right;
    border: none;
    width: 30px;
}
QComboBox::down-arrow { image: url(:/icons/theme/chevron-down.svg); width: 16px; height: 16px; }
QComboBoxPrivateContainer { background: transparent; border: none; }
QComboBox QAbstractItemView {
    background: $card;
    color: $text;
    border: 1px solid $borderStrong;
    border-radius: 10px;
    padding: 4px;
    outline: none;
    selection-background-color: $selection;
    selection-color: $text;
}
QComboBox QAbstractItemView::item {
    min-height: 28px;
    padding: 5px 10px;
    color: $text;
}
QSpinBox { padding-right: 28px; }
QSpinBox::up-button, QSpinBox::down-button {
    subcontrol-origin: border;
    width: 24px;
    border: none;
    background: transparent;
}
QSpinBox::up-button { subcontrol-position: top right; margin: 4px 4px 0 0; }
QSpinBox::down-button { subcontrol-position: bottom right; margin: 0 4px 4px 0; }
QSpinBox::up-button:hover, QSpinBox::down-button:hover { background: $raisedHover; border-radius: 5px; }
QSpinBox::up-button:pressed, QSpinBox::down-button:pressed { background: $selection; border-radius: 5px; }
QSpinBox::up-arrow { image: url(:/icons/theme/chevron-up.svg); width: 11px; height: 11px; }
QSpinBox::down-arrow { image: url(:/icons/theme/chevron-down.svg); width: 11px; height: 11px; }
QSpinBox::up-arrow:disabled, QSpinBox::down-arrow:disabled { image: none; }
QCheckBox, QRadioButton { color: $text; spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator {
    width: 16px; height: 16px;
    border: 1px solid $borderStrong;
    background: $input;
}
QCheckBox::indicator { border-radius: 4px; }
QRadioButton::indicator { border-radius: 8px; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: $accent; }
QCheckBox::indicator:checked, QRadioButton::indicator:checked {
    background: $accent;
    border-color: $accent;
    image: url(:/icons/theme/check.svg);
}
QRadioButton::indicator:checked { image: url(:/icons/theme/dot.svg); }
#devicePort, #devicePhase { color: $textDim; }
#devicePort { font-size: 11px; }
#devicePhase { font-size: 10px; }
#emptyTitle { color: $textDim; font-size: 15px; }
#emptyHint { color: $textFaint; font-size: 13px; }
#emptyBadge {
    background: $card;
    color: $textDim;
    border-radius: 28px;
    font-size: 11px;
    font-weight: 600;
}
QScrollBar:vertical { background: transparent; width: 12px; margin: 4px 2px; }
QScrollBar::handle:vertical { background: $borderStrong; border-radius: 4px; min-height: 32px; }
QScrollBar::handle:vertical:hover { background: $textFaint; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 2px 4px; }
QScrollBar::handle:horizontal { background: $borderStrong; border-radius: 4px; min-width: 32px; }
QScrollBar::handle:horizontal:hover { background: $textFaint; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; background: none; border: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QSplitter::handle { background: transparent; }
QToolTip {
    background: $card;
    color: $text;
    border: 1px solid $borderStrong;
    border-radius: 6px;
    padding: 4px 6px;
}
#modalCard {
    background: $panel;
    border: 1px solid $borderStrong;
    border-radius: 16px;
}
#modalCard[page="true"] {
    background: $bg;
    border-radius: 0;
    border: none;
}
#sheetHandle { background: #49454F; border-radius: 2px; }
#modalCard[sheet="true"] {
    background: $panel;
    border: none;
    border-top-left-radius: 20px;
    border-top-right-radius: 20px;
    border-bottom-left-radius: 0;
    border-bottom-right-radius: 0;
}
#modalCard[page="true"] #modalTitle {
    font-size: 20px;
}
#modalTitle {
    background: transparent;
    border: none;
    color: $text;
    font-size: 16px;
    font-weight: 600;
}
QPushButton#modalClose {
    background: transparent;
    border: none;
    border-radius: 10px;
    color: $textDim;
    font-size: 22px;
    padding: 0;
}
QPushButton#modalClose:hover {
    background: $raisedHover;
    color: $text;
}
#modalPanel {
    background: transparent;
}
#modalPanel QPushButton {
    min-height: 30px;
    max-height: 30px;
    min-width: 88px;
    padding: 0 14px;
}
#modalPanel QPushButton#iconButton {
    min-width: 32px;
    padding: 0;
}
#modalPanel QLineEdit,
#modalPanel QSpinBox {
    min-height: 30px;
    max-height: 30px;
    padding: 0 10px;
}
#modalPanel QComboBox {
    min-height: 30px;
    max-height: 30px;
}
#modalPanel QLabel#modalSectionTitle {
    color: $text;
    font-weight: 600;
    font-size: 14px;
    padding: 0;
}
#modalPanel QFormLayout {
    spacing: 10px;
}
#modalScroll {
    background: transparent;
    border: none;
}
)QSS");

    // Longest tokens first so "$raised" does not eat "$raisedHover".
    qss.replace("$raisedHover", t.raisedHover.name());
    qss.replace("$borderStrong", t.borderStrong.name());
    qss.replace("$accentHover", t.accentHover.name());
    qss.replace("$textFaint", t.textFaint.name());
    qss.replace("$textDim", t.textDim.name());
    qss.replace("$selection", t.selection.name());
    qss.replace("$accent", t.accent.name());
    qss.replace("$border", t.border.name());
    qss.replace("$raised", t.raised.name());
    qss.replace("$panel", t.panel.name());
    qss.replace("$input", t.input.name());
    qss.replace("$green", t.green.name());
    qss.replace("$orange", t.orange.name());
    qss.replace("$card", t.card.name());
    qss.replace("$text", t.text.name());
    qss.replace("$red", t.red.name());
    qss.replace("$bg", t.bg.name());
    return qss;
}

QPalette buildPalette(const ThemeTokens& t)
{
    QPalette p;
    p.setColor(QPalette::Window,          t.bg);
    p.setColor(QPalette::WindowText,      t.text);
    p.setColor(QPalette::Base,            t.input);
    p.setColor(QPalette::AlternateBase,   t.card);
    p.setColor(QPalette::ToolTipBase,     t.card);
    p.setColor(QPalette::ToolTipText,     t.text);
    p.setColor(QPalette::Text,            t.text);
    p.setColor(QPalette::Button,          t.raised);
    p.setColor(QPalette::ButtonText,      t.text);
    p.setColor(QPalette::BrightText,      t.red);
    p.setColor(QPalette::Link,            t.accent);
    p.setColor(QPalette::Highlight,       t.selection);
    p.setColor(QPalette::HighlightedText, t.text);
    p.setColor(QPalette::PlaceholderText, t.textFaint);
    p.setColor(QPalette::Mid,             t.borderStrong);
    p.setColor(QPalette::Dark,            t.border);
    p.setColor(QPalette::Disabled, QPalette::WindowText,      t.textFaint);
    p.setColor(QPalette::Disabled, QPalette::Text,            t.textFaint);
    p.setColor(QPalette::Disabled, QPalette::ButtonText,      t.textFaint);
    p.setColor(QPalette::Disabled, QPalette::HighlightedText, t.textFaint);
    p.setColor(QPalette::Disabled, QPalette::Base,            t.panel);
    p.setColor(QPalette::Disabled, QPalette::Button,          t.panel);
    return p;
}

ThemeTokens g_tokens = darkTokens();

// Mobile (narrow) look: Material 3 tonal palette (blue seed), pill buttons,
// 48dp touch targets, 12dp cards, 16dp screen margins.
struct MobileColors {
    QColor bg, surface, surfaceHigh, surfaceHigher;
    QColor onSurface, onSurfaceVar, outline;
    QColor primary, onPrimary, onPrimaryContainer;
    QColor secondaryContainer, onSecondaryContainer, error;
};

// Mobile uses the exact same dark graphite palette as the desktop window
// (accent colour is reserved for switches/progress/selection like on desktop).
MobileColors mobileColors(const ThemeTokens& t)
{
    return { t.bg, t.panel, t.raised, t.raisedHover,
             t.text, t.textDim, t.borderStrong,
             t.accent, QColor("#FFFFFF"), t.accentHover,
             t.raised, t.text, t.red };
}

QPalette mobilePalette(const ThemeTokens& t)
{
    return buildPalette(t);
}

QString buildMobileStyleSheet(const ThemeTokens& t)
{
    const MobileColors m = mobileColors(t);
    QString qss = QStringLiteral(R"QSS(
QScrollArea#mobileRoot { background: $bg; border: none; }
QScrollArea#mobileRoot > QWidget > QWidget { background: transparent; border: none; }
QGroupBox {
    background: transparent;
    border: none;
    border-radius: 0;
    margin-top: 16px;
    padding: 0;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 0;
    padding: 0;
    color: $text;
    font-size: 16px;
    font-weight: 600;
}
QFrame#mobileCard {
    background: $surface;
    border: none;
    border-radius: 12px;
}
#modalCard { background: $panel; }
#modalCard[page="true"] { background: $bg; }
#modalCard[sheet="true"] { background: $panel; }
#modalTitle { color: $text; }
QPushButton#modalClose { color: $textDim; }
QPushButton {
    min-height: 48px;
    padding: 0 20px;
    border: 1px solid $border;
    border-radius: 24px;
    background: $raised;
    color: $text;
    font-size: 14px;
    font-weight: 500;
}
QPushButton:hover { background: $raisedHover; border-color: $border; }
QPushButton:pressed { background: $input; }
QPushButton:disabled { background: $panel; color: $textFaint; border-color: $border; }
QPushButton#iconButton {
    min-height: 48px;
    max-height: 48px;
    min-width: 48px;
    max-width: 48px;
    padding: 0;
    background: transparent;
    border: none;
    border-radius: 24px;
}
QPushButton#iconButton:hover { background: $raised; }
QPushButton#modalClose {
    min-height: 0;
    min-width: 0;
    padding: 0;
    background: transparent;
    border: none;
    border-radius: 24px;
    font-size: 24px;
}
QPushButton#presetRow {
    min-height: 56px;
    max-height: 56px;
    padding: 0;
    background: $raised;
    border: none;
    border-radius: 12px;
}
QPushButton#presetRow:hover { background: $raisedHover; }
QLabel#presetRowName {
    background: transparent;
    color: $text;
    font-size: 16px;
    font-weight: 500;
}
QLabel#presetRowChevron { background: transparent; }
QPushButton#primaryButton {
    background: $raised;
    color: $text;
    border: 1px solid $border;
    font-weight: 600;
}
QPushButton#primaryButton:hover { background: $raisedHover; }
QPushButton#primaryButton:disabled { background: $panel; color: $textFaint; }
QPushButton#tonalButton {
    background: transparent;
    color: $text;
    border: 1px solid $border;
}
QPushButton#tonalButton:hover { background: $raised; }
QFrame#presetListContainer {
    background: $raised;
    border: none;
    border-radius: 12px;
}
QScrollArea#presetListScroll { background: transparent; border: none; }
QScrollArea#presetListScroll > QWidget > QWidget { background: transparent; border: none; }
QPushButton#sheetItem {
    min-height: 56px;
    max-height: 56px;
    padding: 0;
    text-align: left;
    background: transparent;
    border: none;
    border-radius: 12px;
}
QPushButton#sheetItem:hover { background: $raisedHover; }
QPushButton#sheetItem:checked { background: $selection; color: $text; }
QLabel#sheetItemName {
    background: transparent;
    color: $text;
    font-size: 16px;
}
QLabel#sheetItemCheck {
    background: transparent;
    color: $accent;
    font-size: 18px;
    font-weight: 700;
}
QComboBox {
    min-height: 56px;
    border-radius: 12px;
    background: $raised;
    border: 1px solid $border;
    color: $text;
}
QLineEdit, QSpinBox {
    min-height: 48px;
    border-radius: 8px;
    background: $raised;
    border: 1px solid $border;
    color: $text;
}
QPlainTextEdit, QTextEdit {
    border-radius: 8px;
    background: $raised;
    border: 1px solid $border;
    color: $text;
}
#modalPanel QPushButton {
    min-height: 40px;
    max-height: 40px;
    padding: 0 16px;
    border-radius: 20px;
}
#modalPanel QPushButton#iconButton {
    min-width: 40px;
    min-height: 40px;
    max-height: 40px;
    padding: 0;
    border-radius: 20px;
}
#modalPanel QPushButton#sheetItem {
    min-height: 56px;
    max-height: 56px;
    padding: 0;
    border-radius: 12px;
}
#modalPanel QPushButton#sheetPrimary {
    min-height: 48px;
    max-height: 48px;
    padding: 0 20px;
    background: $raised;
    color: $text;
    border: 1px solid $border;
    font-weight: 600;
}
#modalPanel QPushButton#sheetSecondary {
    min-height: 48px;
    max-height: 48px;
    padding: 0 20px;
    background: $panel;
    color: $text;
    border: 1px solid $border;
}
#modalPanel QPushButton#dangerButton {
    min-height: 48px;
    max-height: 48px;
    padding: 0 20px;
    background: transparent;
    color: $red;
    border: 1px solid $outline;
}
#modalPanel QLineEdit,
#modalPanel QSpinBox {
    min-height: 40px;
    max-height: 40px;
    padding: 0 12px;
    border-radius: 8px;
}
#modalPanel QComboBox {
    min-height: 40px;
    max-height: 40px;
    border-radius: 8px;
}
#modalCard[sheet="true"] {
    border-top-left-radius: 28px;
    border-top-right-radius: 28px;
}
#modalCard[sheet="true"] #modalTitle {
    font-size: 20px;
    font-weight: 600;
}
QLabel#cardTitle { font-size: 16px; font-weight: 600; }
QLabel#optLabel, QLabel#deviceName { font-size: 16px; }
QLabel#deviceStatus, QLabel#devicePct { font-size: 14px; }
QLabel#devicePort, QLabel#devicePhase { color: $textDim; font-size: 12px; }
QLabel#emptyTitle { color: $textDim; font-size: 16px; }
#deviceItem {
    background: $surface;
    border: none;
    border-radius: 12px;
}
QCheckBox {
    spacing: 10px;
    padding: 6px 0;
}
QCheckBox::indicator, QRadioButton::indicator {
    width: 20px;
    height: 20px;
}
QCheckBox::indicator { border-radius: 5px; }
QRadioButton::indicator { border-radius: 10px; }
)QSS");

    qss.replace("$onSecondaryContainer", m.onSecondaryContainer.name());
    qss.replace("$onPrimaryContainer", m.onPrimaryContainer.name());
    qss.replace("$secondaryContainer", m.secondaryContainer.name());
    qss.replace("$onPrimary", m.onPrimary.name());
    const QColor primaryHover = (t.bg.lightness() < 128) ? m.primary.lighter(112)
                                                          : m.primary.darker(110);
    qss.replace("$primaryContainer", primaryHover.name());
    qss.replace("$raisedHover", m.surfaceHigher.name());
    qss.replace("$borderStrong", m.outline.name());
    qss.replace("$accentHover", m.primary.name());
    qss.replace("$textFaint", m.outline.name());
    qss.replace("$textDim", m.onSurfaceVar.name());
    qss.replace("$selection", m.secondaryContainer.name());
    qss.replace("$surfaceHigher", m.surfaceHigher.name());
    qss.replace("$surfaceHigh", m.surfaceHigh.name());
    qss.replace("$accent", m.primary.name());
    qss.replace("$primary", m.primary.name());
    qss.replace("$outline", m.outline.name());
    qss.replace("$border", m.outline.name());
    qss.replace("$raised", m.surfaceHigh.name());
    qss.replace("$surface", m.surface.name());
    qss.replace("$panel", m.surface.name());
    qss.replace("$input", m.surfaceHigh.name());
    qss.replace("$green", t.green.name());
    qss.replace("$orange", t.orange.name());
    qss.replace("$card", m.surface.name());
    qss.replace("$text", m.onSurface.name());
    qss.replace("$red", m.error.name());
    qss.replace("$bg", m.bg.name());
    return qss;
}

} // namespace

void MainWindow::applyTheme(const QString& theme)
{
    // Same look on every OS: never use the native platform style (macOS/Windows
    // render controls differently) — Fusion + our palette + stylesheet.
    const ThemeTokens tokens = (theme == "light") ? lightTokens() : darkTokens();
    // setStyle() must not run twice: re-setting it on a live window resets the
    // splitter layout (the presets panel jumps wide and stops shrinking).
    if (QApplication::style()->objectName().compare("fusion", Qt::CaseInsensitive) != 0)
        QApplication::setStyle("Fusion");
    QApplication::setPalette(buildPalette(tokens));
    qApp->setStyleSheet(buildStyleSheet(tokens));
    g_tokens = tokens;
    qApp->setProperty("mobileCardColor", tokens.panel.name());
    qApp->setProperty("m3SwitchOn", tokens.accent.name());
    qApp->setProperty("m3SwitchOnThumb", QColor("#FFFFFF").name());
    qApp->setProperty("m3SwitchOff", tokens.input.name());
    qApp->setProperty("m3SwitchOutline", tokens.borderStrong.name());
    qApp->setProperty("m3SwitchOffThumb", tokens.textDim.name());
#ifdef Q_OS_ANDROID
    {
        const bool lightBg = tokens.bg.lightness() > 128;
        const quint32 argb = 0xFF000000u | static_cast<quint32>(tokens.bg.rgb() & 0xFFFFFF);
        AndroidUsb::applySystemBars(argb, lightBg);
    }
#endif
}

void MainWindow::setupUi()
{
    auto* central = new QWidget(this);
    setCentralWidget(central);

    auto* content = new QWidget(central);
    auto* root = new QVBoxLayout(content);
    root->setSpacing(6);
    root->setContentsMargins(8, 8, 8, 8);
    m_rootLayout = root;

    m_splitter = new QSplitter(Qt::Horizontal, central);
    m_splitter->addWidget(makePresetsPanel());
    m_splitter->addWidget(makeDevicesPanel());
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({220, 680});
    m_groupDevices->setMinimumWidth(360);
    root->addWidget(m_splitter, 1);

    m_mobileScroll = new QScrollArea(central);
    m_mobileScroll->setObjectName("mobileRoot");
    m_mobileScroll->setFrameShape(QFrame::NoFrame);
    m_mobileScroll->setWidgetResizable(true);
    m_mobileScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_mobileScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_mobileScroll->setStyleSheet("QScrollArea { background: transparent; border: none; }"
                                  " QScrollArea > QWidget > QWidget { background: transparent; border: none; }");
    m_mobileScroll->viewport()->setAutoFillBackground(false);
    auto* mobileContainer = new QWidget(m_mobileScroll);
    mobileContainer->setAutoFillBackground(false);
    m_mobileLayout = new QVBoxLayout(mobileContainer);
    m_mobileLayout->setContentsMargins(0, 0, 0, 0);
    m_mobileLayout->setSpacing(8);
    m_mobileLayout->setContentsMargins(16, 16, 16, 24);
    m_mobileLayout->setSpacing(16);
    m_mobileScroll->setWidget(mobileContainer);
    m_mobileScroll->hide();
    root->addWidget(m_mobileScroll, 1);

    m_mobilePresetCard  = makeMobilePresetCard();
    m_mobileOptionsCard = qobject_cast<QFrame*>(makeMobileOptionsCard());
    m_mobilePresetCard->hide();
    m_mobileOptionsCard->hide();

    auto* stack = new QStackedLayout(central);
    stack->setStackingMode(QStackedLayout::StackAll);
    stack->addWidget(content);
    m_overlay = new OverlayHost(central);
    m_overlay->hide();
    stack->addWidget(m_overlay);
}

void MainWindow::applyResponsiveLayout(bool narrow)
{
    if (narrow == m_narrow) return;
    m_narrow = narrow;

    if (narrow) {
        m_wideSizes = m_splitter->sizes();
        m_splitter->hide();
        // Mobile: compact preset card + options card above the device list.
        // The desktop presets panel stays hidden inside the splitter.
        m_mobileScroll->setStyleSheet(buildMobileStyleSheet(g_tokens));
        m_mobileScroll->setPalette(mobilePalette(g_tokens));
        if (m_rootLayout) m_rootLayout->setContentsMargins(0, 0, 0, 0);
        if (m_overlay) {
            m_overlay->setStyleSheet(buildMobileStyleSheet(g_tokens));
            m_overlay->setPalette(mobilePalette(g_tokens));
        }
        m_groupDevices->setMinimumWidth(0);
        m_groupDevices->layout()->setContentsMargins(0, 0, 0, 0);
        m_devicesLayout->setSpacing(10);
        m_mobileLayout->addWidget(m_mobilePresetCard);
        m_mobileLayout->addWidget(m_mobileOptionsCard);
        m_mobileLayout->addWidget(m_groupDevices, 1);
        m_mobilePresetCard->show();
        m_mobileOptionsCard->show();
        m_groupDevices->show();
        m_mobileScroll->show();
        updateMobilePresetSummary();
    } else {
        while (QLayoutItem* item = m_mobileLayout->takeAt(0))
            delete item;
        m_mobilePresetCard->hide();
        m_mobileOptionsCard->hide();
        m_mobileScroll->hide();
        if (m_overlay) {
            // The preset picker is a mobile-only bottom sheet; on desktop the
            // presets panel is already visible, so close it instead of leaving
            // a stuck compact sheet over the desktop layout.
            while (m_overlay->hasBottomSheet() && m_overlay->isOpen())
                m_overlay->close();
            // Drop mobile pill-button styles/palette so dialogs opened after
            // returning to desktop use the normal desktop stylesheet.
            m_overlay->setStyleSheet(QString());
            m_overlay->setPalette(buildPalette(g_tokens));
        }
        if (m_rootLayout) m_rootLayout->setContentsMargins(8, 8, 8, 8);
        m_devicesLayout->setSpacing(2);
        m_groupDevices->setMinimumWidth(360);
        m_groupDevices->layout()->setContentsMargins(9, 9, 9, 9);
        m_groupPresets->setMinimumWidth(0);
        m_splitter->addWidget(m_groupPresets);
        m_splitter->addWidget(m_groupDevices);
        m_splitter->setStretchFactor(0, 0);
        m_splitter->setStretchFactor(1, 1);
        m_splitter->show();
        const QList<int> sizes = m_wideSizes;
        if (sizes.size() == 2 && sizes[0] >= 180 && sizes[1] >= 320)
            m_splitter->setSizes(sizes);
        else
            m_splitter->setSizes({295, 835});
    }
    setEmptyStateVisible(m_deviceWidgets.isEmpty());
    updateDevicesScrollHeight();
}

void MainWindow::setEmptyStateVisible(bool visible)
{
    if (!m_emptyState) return;
    m_emptyState->setVisible(visible);
    if (m_devicesLayout)
        m_devicesLayout->setAlignment((visible && m_narrow) ? Qt::AlignCenter : Qt::AlignTop);
}

void MainWindow::updateDevicesScrollHeight()
{
    if (!m_devicesScroll || !m_devicesContainer) return;

    // The device list always owns its own scrollbar (also on narrow screens,
    // where the card takes the remaining height under the presets).
    m_devicesScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_devicesScroll->setMinimumHeight(0);
    m_devicesScroll->setMaximumHeight(QWIDGETSIZE_MAX);
}

void MainWindow::updateDeviceItemBorders()
{
    if (!m_devicesLayout) return;
    QList<DeviceItemWidget*> items;
    for (int i = 0; i < m_devicesLayout->count(); ++i) {
        auto* w = qobject_cast<DeviceItemWidget*>(m_devicesLayout->itemAt(i)->widget());
        if (w) items << w;
    }
    for (int i = 0; i < items.size(); ++i)
        items.at(i)->setLastInList(i == items.size() - 1);
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    applyResponsiveLayout(width() < 600);
    if (m_narrow)
        updateMobilePresetSummary();
}

QWidget* MainWindow::makePresetsPanel()
{
    m_groupPresets = new QGroupBox(tr("Firmware Presets"), this);
    m_groupPresets->setMinimumWidth(0);
    auto* group  = m_groupPresets;
    auto* layout = new QVBoxLayout(group);

    auto* btnRow = new QHBoxLayout;
    m_btnAdd    = new QPushButton(tr("Add"),    group);
    m_btnEdit   = new QPushButton(tr("Edit"),   group);
    m_btnDelete = new QPushButton(tr("Delete"), group);
    m_btnAdd->setMinimumWidth(0);
    m_btnEdit->setMinimumWidth(0);
    m_btnDelete->setMinimumWidth(0);
    btnRow->addWidget(m_btnAdd);
    btnRow->addWidget(m_btnEdit);
    btnRow->addWidget(m_btnDelete);
    layout->addLayout(btnRow);

    m_presetCombo = new ComboBox(group);
    // Long preset names must not dictate the panel's minimum width: size the
    // field from a short stub and elide its text instead.
    m_presetCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_presetCombo->setMinimumContentsLength(6);
    m_presetCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(m_presetCombo);

    m_presetFiles = new FirmwareFilesWidget(group);
    layout->addWidget(m_presetFiles);

    layout->addStretch();

    m_autoFlash      = new QCheckBox(tr("Auto-flash on connect"), group);
    m_chkRebootAfter = new QCheckBox(tr("Reboot after flash"), group);
    layout->addWidget(m_autoFlash);
    layout->addWidget(m_chkRebootAfter);

    m_btnSettings = new QPushButton(tr("Settings"), group);
    layout->addWidget(m_btnSettings);

    connect(m_btnAdd,    &QPushButton::clicked, this, &MainWindow::addPreset);
    connect(m_btnSettings, &QPushButton::clicked, this, &MainWindow::openSettings);
    connect(m_btnEdit,   &QPushButton::clicked, this, &MainWindow::editPreset);
    connect(m_btnDelete, &QPushButton::clicked, this, &MainWindow::deletePreset);
    connect(m_presetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
        FirmwarePreset* p = selectedPreset();
        bool has = p != nullptr;
        m_btnEdit->setEnabled(has);
        m_btnDelete->setEnabled(has);
        updatePresetFilesLabel();
        QSettings().setValue("selectedPresetId", m_presetCombo->currentData().toString());
    });

    return group;
}

QWidget* MainWindow::makeMobilePresetCard()
{
    auto* section = new QWidget(this);
    section->setObjectName("mobilePresetSection");
    auto* lay = new QVBoxLayout(section);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    auto* header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(4);
    m_mobilePresetsTitle = new QLabel(tr("Firmware Presets"), section);
    m_mobilePresetsTitle->setObjectName("cardTitle");
    header->addWidget(m_mobilePresetsTitle, 1, Qt::AlignVCenter);

    m_mobileBtnSettings = new QPushButton(section);
    m_mobileBtnSettings->setObjectName("iconButton");
    m_mobileBtnSettings->setIcon(QIcon(":/icons/theme/settings.svg"));
    m_mobileBtnSettings->setIconSize(QSize(24, 24));
    m_mobileBtnSettings->setToolTip(tr("Settings"));
    m_mobileBtnSettings->setAccessibleName(tr("Settings"));
    m_mobileBtnSettings->setCursor(Qt::PointingHandCursor);
    header->addWidget(m_mobileBtnSettings, 0, Qt::AlignVCenter);
    lay->addLayout(header);

    m_mobilePresetRow = new QPushButton(section);
    m_mobilePresetRow->setObjectName("presetRow");
    m_mobilePresetRow->setCursor(Qt::PointingHandCursor);
    auto* rowLay = new QHBoxLayout(m_mobilePresetRow);
    rowLay->setContentsMargins(16, 0, 16, 0);
    rowLay->setSpacing(8);
    m_mobilePresetName = new SheetElideLabel(QString(), m_mobilePresetRow);
    m_mobilePresetName->setObjectName("presetRowName");
    m_mobilePresetName->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_mobilePresetName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    rowLay->addWidget(m_mobilePresetName, 1);
    auto* chevron = new QLabel(m_mobilePresetRow);
    chevron->setObjectName("presetRowChevron");
    chevron->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    chevron->setPixmap(QIcon(":/icons/theme/chevron-down.svg").pixmap(20, 20));
    rowLay->addWidget(chevron, 0, Qt::AlignVCenter);
    lay->addWidget(m_mobilePresetRow);

    connect(m_mobilePresetRow, &QPushButton::clicked, this, &MainWindow::showPresetSheet);
    connect(m_mobileBtnSettings, &QPushButton::clicked, this, &MainWindow::openSettings);
    return section;
}

QWidget* MainWindow::makeMobileOptionsCard()
{
    auto* card = new QFrame(this);
    card->setObjectName("mobileCard");
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    auto addRow = [&](const QString& text, ToggleSwitch** swOut,
                      QCheckBox* checkbox, QLabel** labelOut) {
        auto* row = new QWidget(card);
        row->setMinimumHeight(56);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(16, 0, 12, 0);
        h->setSpacing(10);
        auto* lbl = new QLabel(text, row);
        lbl->setObjectName("optLabel");
        lbl->setWordWrap(true);
        h->addWidget(lbl, 1);
        auto* sw = new ToggleSwitch(row);
        sw->setChecked(checkbox->isChecked());
        sw->setAccessibleName(text);
        h->addWidget(sw, 0, Qt::AlignVCenter);
        connect(sw, &QAbstractButton::toggled, checkbox, &QCheckBox::setChecked);
        connect(checkbox, &QCheckBox::toggled, sw, &QAbstractButton::setChecked);
        lay->addWidget(row);
        *swOut = sw;
        if (labelOut) *labelOut = lbl;
    };

    addRow(tr("Auto-flash on connect"), &m_swAutoFlash, m_autoFlash, &m_mobileOptAutoLbl);
    addRow(tr("Reboot after flash"), &m_swRebootAfter, m_chkRebootAfter, &m_mobileOptRebootLbl);
    return card;
}

QWidget* MainWindow::makeDevicesPanel()
{
    m_groupDevices = new QGroupBox(tr("Connected Devices"), this);
    auto* group    = m_groupDevices;
    auto* layout   = new QVBoxLayout(group);

    auto* scroll     = new QScrollArea(group);
    m_devicesScroll  = scroll;
    // Flat look: no inset frame and no own background — the device list sits
    // directly on the group box background, without a nested container.
    scroll->setFrameShape(QFrame::NoFrame);
    // Scope the transparent rule to the scroll area and its content widget —
    // a bare stylesheet on the container would cascade to the row buttons.
    scroll->setStyleSheet("QScrollArea { background: transparent; border: none; }"
                          " QScrollArea > QWidget > QWidget { background: transparent; border: none; }");
    scroll->viewport()->setAutoFillBackground(false);
    auto* container  = new QWidget(scroll);
    m_devicesContainer = container;
    container->setAutoFillBackground(false);
    m_devicesLayout  = new QVBoxLayout(container);
    m_devicesLayout->setContentsMargins(0, 0, 0, 0);
    m_devicesLayout->setAlignment(Qt::AlignTop);
    m_devicesLayout->setSpacing(2);

    m_emptyState = new QWidget(container);
    m_emptyState->setObjectName("emptyState");
    m_emptyState->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    auto* emptyLay = new QVBoxLayout(m_emptyState);
    emptyLay->setContentsMargins(16, 24, 16, 24);
    emptyLay->setSpacing(0);
    emptyLay->setAlignment(Qt::AlignCenter);

    m_noDevicesLbl = new QLabel(tr("No connected devices"), m_emptyState);
    m_noDevicesLbl->setObjectName("emptyTitle");
    m_noDevicesLbl->setAlignment(Qt::AlignCenter);
    m_noDevicesLbl->setWordWrap(true);
    // Wrapped labels need an explicit two-line minimum height: in a scroll
    // container the layout otherwise measures one line and clips the glyphs.
    m_noDevicesLbl->setMinimumHeight(m_noDevicesLbl->fontMetrics().lineSpacing() * 2 + 6);
    emptyLay->addWidget(m_noDevicesLbl);

    m_devicesLayout->addWidget(m_emptyState);

    container->setLayout(m_devicesLayout);
    scroll->setWidget(container);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(scroll);

    return group;
}

// ──────────────────────────────────────────────────────────────────────────────

void MainWindow::openSettings()
{
    auto* dlg = new SettingsDialog(this);
    dlg->setProperty("fullPage", true);
    connect(dlg, &SettingsDialog::languageChanged, this, &MainWindow::applyLanguage);
    connect(dlg, &SettingsDialog::themeChanged,   this, [this](const QString& t) {
        MainWindow::applyTheme(t);
        if (m_narrow && m_mobileScroll) {
            m_mobileScroll->setStyleSheet(buildMobileStyleSheet(g_tokens));
            m_mobileScroll->setPalette(mobilePalette(g_tokens));
        }
        if (m_narrow && m_overlay) {
            m_overlay->setStyleSheet(buildMobileStyleSheet(g_tokens));
            m_overlay->setPalette(mobilePalette(g_tokens));
        }
    });
    connect(dlg, &SettingsDialog::settingsSaved, this, [this]() {
        applySettings();
    });
    connect(dlg, &SettingsDialog::deletePresetsRequested, this, [this]() {
        m_presets.clear();
        refreshPresetList();
        saveSettings();
    });
    m_overlay->open(dlg, true, true);
}

void MainWindow::applySettings()
{
    if (m_helperPath.isEmpty() || !QFileInfo::exists(m_helperPath)) {
        // No bundled helper — DeviceMonitor will fall back to libusb if available.
        m_monitor->setHelperPath({});
    } else {
        m_monitor->setHelperPath(m_helperPath);
    }
}

// ──────────────────────────────────────────────────────────────────────────────

void MainWindow::refreshPresetList(const QString& selectId)
{
    QString selectedId = selectId.isEmpty() ? m_presetCombo->currentData().toString()
                                            : selectId;

    {
        // Rebuilding the list must not persist a temporary selection.
        QSignalBlocker blocker(m_presetCombo);
        m_presetCombo->clear();
        for (const auto& p : m_presets)
            m_presetCombo->addItem(p.name, p.id);

        int idx = m_presetCombo->findData(selectedId);
        m_presetCombo->setCurrentIndex(idx >= 0 ? idx : (m_presetCombo->count() > 0 ? 0 : -1));
    }

    bool has = selectedPreset() != nullptr;
    m_btnEdit->setEnabled(has);
    m_btnDelete->setEnabled(has);
    updatePresetFilesLabel();
    QSettings().setValue("selectedPresetId", m_presetCombo->currentData().toString());
}

void MainWindow::updatePresetFilesLabel()
{
    const FirmwarePreset* preset = selectedPreset();
    m_presetFiles->setPreset(preset);
    updateMobilePresetSummary();
}

void MainWindow::updateMobilePresetSummary()
{
    if (!m_mobilePresetRow || !m_mobilePresetName) return;
    const FirmwarePreset* p = selectedPreset();
    if (!p) {
        static_cast<SheetElideLabel*>(m_mobilePresetName)->setFullText(tr("Select preset"));
        m_mobilePresetRow->setAccessibleName(tr("Select preset"));
    } else {
        static_cast<SheetElideLabel*>(m_mobilePresetName)->setFullText(p->name);
        m_mobilePresetRow->setAccessibleName(p->name);
    }
}

void MainWindow::showPresetSheet()
{
    auto* panel = new QDialog(this);
    panel->setWindowTitle(tr("Firmware Presets"));
    panel->setProperty("bottomSheet", true);
    panel->setObjectName("presetSheet");
    auto* lay = new QVBoxLayout(panel);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(12);

    // Scrollable list container: the actions below stay pinned while a long
    // preset list scrolls inside its own bounded container.
    auto* listFrame = new QFrame(panel);
    listFrame->setObjectName("presetListContainer");
    auto* listFrameLay = new QVBoxLayout(listFrame);
    listFrameLay->setContentsMargins(4, 4, 4, 4);
    listFrameLay->setSpacing(0);

    auto* scroll = new QScrollArea(listFrame);
    scroll->setObjectName("presetListScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    auto* content = new QWidget(scroll);
    content->setObjectName("presetListContent");
    auto* listLay = new QVBoxLayout(content);
    listLay->setContentsMargins(0, 0, 0, 0);
    listLay->setSpacing(0);

    const QString currentId = m_presetCombo->currentData().toString();
    if (m_presets.isEmpty()) {
        auto* empty = new QLabel(tr("No presets yet"), content);
        empty->setAlignment(Qt::AlignCenter);
        empty->setMinimumHeight(72);
        listLay->addWidget(empty);
    }
    QWidget* selectedRow = nullptr;
    for (int i = 0; i < m_presets.size(); ++i) {
        const auto& p = m_presets.at(i);
        const bool selected = p.id == currentId;
        auto* row = new QPushButton(content);
        if (selected) selectedRow = row;
        row->setObjectName("sheetItem");
        row->setCheckable(true);
        row->setChecked(selected);
        row->setCursor(Qt::PointingHandCursor);
        auto* rowLay = new QHBoxLayout(row);
        rowLay->setContentsMargins(16, 0, 16, 0);
        rowLay->setSpacing(10);
        auto* nameLbl = new SheetElideLabel(p.name, row);
        nameLbl->setObjectName("sheetItemName");
        nameLbl->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        nameLbl->setMinimumWidth(0);
        nameLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        rowLay->addWidget(nameLbl, 1);
        if (selected) {
            auto* check = new QLabel(QStringLiteral("\u2713"), row);
            check->setObjectName("sheetItemCheck");
            check->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            rowLay->addWidget(check, 0, Qt::AlignVCenter);
        }
        row->setAccessibleName(p.name);
        listLay->addWidget(row);
        connect(row, &QPushButton::clicked, this, [this, i]() {
            QTimer::singleShot(0, this, [this, i]() {
                m_overlay->close();
                if (i >= 0 && i < m_presetCombo->count())
                    m_presetCombo->setCurrentIndex(i);
            });
        });
    }
    listLay->addStretch(1);
    scroll->setWidget(content);
    listFrameLay->addWidget(scroll);
    if (selectedRow) {
        QTimer::singleShot(0, this, [scroll, selectedRow]() {
            scroll->ensureWidgetVisible(selectedRow, 0, 80);
        });
    }

    const int rows = qMax(1, m_presets.size());
    // Leave room for the sheet chrome and pinned actions so the overlay's
    // outer scroll area never scrolls (only the preset list inside does).
    const int maxListH = qMax(56, int(height() * 0.5) - 250);
    const int listH = qBound(64, rows * 56 + 8, maxListH);
    listFrame->setFixedHeight(listH);
    scroll->setFixedHeight(listH - 8);
    lay->addWidget(listFrame);

    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    const bool has = selectedPreset() != nullptr;
    auto* btnEdit = new QPushButton(tr("Edit"), panel);
    btnEdit->setObjectName("sheetSecondary");
    btnEdit->setEnabled(has);
    auto* btnDelete = new QPushButton(tr("Delete"), panel);
    btnDelete->setObjectName("dangerButton");
    btnDelete->setEnabled(has);
    actions->addWidget(btnEdit, 1);
    actions->addWidget(btnDelete, 1);
    lay->addLayout(actions);
    connect(btnEdit, &QPushButton::clicked, this, [this]() {
        QTimer::singleShot(0, this, [this]() { m_overlay->close(); editPreset(); });
    });
    connect(btnDelete, &QPushButton::clicked, this, [this]() {
        QTimer::singleShot(0, this, [this]() { m_overlay->close(); deletePreset(); });
    });

    auto* btnAdd = new QPushButton(tr("Add"), panel);
    btnAdd->setObjectName("sheetPrimary");
    lay->addWidget(btnAdd);
    connect(btnAdd, &QPushButton::clicked, this, [this]() {
        QTimer::singleShot(0, this, [this]() { m_overlay->close(); addPreset(); });
    });

    panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_overlay->open(panel, true, true);
}

void MainWindow::addPreset()
{
    auto* dlg = new PresetDialog(this);
    dlg->setProperty("fullPage", true);
    connect(dlg, &QDialog::accepted, this, [this, dlg]() {
        // preset() mints a fresh id on every call, so keep the one we store.
        const FirmwarePreset p = dlg->preset();
        m_overlay->close();
        m_presets << p;
        saveSettings();
        refreshPresetList(p.id);
    });
    connect(dlg, &QDialog::rejected, this, [this]() { m_overlay->close(); });
    m_overlay->open(dlg, true, true);
}

void MainWindow::editPreset()
{
    FirmwarePreset* p = selectedPreset();
    if (!p) return;

    const QString editId = p->id;
    auto* dlg = new PresetDialog(*p, this);
    dlg->setProperty("fullPage", true);
    connect(dlg, &QDialog::accepted, this, [this, dlg, editId]() {
        const FirmwarePreset edited = dlg->preset();
        m_overlay->close();
        for (auto& x : m_presets) {
            if (x.id == editId) {
                x = edited;
                break;
            }
        }
        saveSettings();
        refreshPresetList();
    });
    connect(dlg, &QDialog::rejected, this, [this]() { m_overlay->close(); });
    m_overlay->open(dlg, true, true);
}

void MainWindow::deletePreset()
{
    FirmwarePreset* p = selectedPreset();
    if (!p) return;

    if (!Modal::confirm(tr("Delete preset"),
            tr("Delete preset \"%1\"?").arg(p->name)))
        return;

    m_presets.removeIf([&](const FirmwarePreset& x){ return x.id == p->id; });
    saveSettings();
    refreshPresetList();
}

FirmwarePreset* MainWindow::selectedPreset()
{
    QString id = m_presetCombo->currentData().toString();
    for (auto& p : m_presets)
        if (p.id == id) return &p;
    return nullptr;
}

// ──────────────────────────────────────────────────────────────────────────────

void MainWindow::addDeviceWidget(const UsbDevice& dev)
{
    setEmptyStateVisible(false);

    auto* w = new DeviceItemWidget(dev, this);
    m_deviceWidgets[dev.busId] = w;
    m_devicesLayout->addWidget(w);
    updateDeviceItemBorders();
    QTimer::singleShot(0, this, [this]() { updateDevicesScrollHeight(); });

    connect(w, &DeviceItemWidget::flashRequested, this, [this, w](){
        if (w->isFlashing()) return;
        FirmwarePreset* p = selectedPreset();
        if (!p) {
            Modal::info(tr("No preset selected"),
                tr("Select a firmware preset from the list before flashing."));
            return;
        }
        flashDevice(w, *p);
    });

    connect(w, &DeviceItemWidget::permissionDenied, this, [this, w](){ onDevicePermissionError(w); });
    connect(w, &DeviceItemWidget::authFailed,       this, [this, w](){ onDeviceAuthFailed(w); });
    connect(w, &DeviceItemWidget::logRequested,     this, [this, w]() {
        m_overlay->open(w->ensureLogDialog(), true, /*owned=*/false);
    });
}

void MainWindow::onDeviceConnected(UsbDevice dev)
{
    // A flashing board re-enumerates (SDP → fastboot) under a new bus address.
    // libuuu re-finds it by serial inside the helper — don't add a duplicate row.
    if (!dev.serialNumber.isEmpty()) {
        for (auto* w : std::as_const(m_deviceWidgets)) {
            if (w->device().serialNumber == dev.serialNumber &&
                (w->isFlashing() || w->recentlyFinishedFlash()))
                return;
        }
    }

    auto* existing = m_deviceWidgets.value(dev.busId);
    if (existing) {
        if (existing->isFlashing()) return;
        m_deviceWidgets.remove(dev.busId);
        m_devicesLayout->removeWidget(existing);
        existing->deleteLater();
    }
    addDeviceWidget(dev);

    if (m_autoFlash->isChecked()) {
        FirmwarePreset* p = selectedPreset();
        if (p) {
            auto* w = m_deviceWidgets.value(dev.busId);
            if (w) flashDevice(w, *p);
        }
    }
}

void MainWindow::onDeviceDisconnected(QString busId)
{
    auto* w = m_deviceWidgets.value(busId);
    if (!w) return;

    // Keep the widget while ITS flash is active — the device is re-enumerating
    // between phases. isFlashing() alone is not enough: the worker finishes
    // slightly before the USB disconnect event arrives on the main thread,
    // hence the short post-flash grace period.
    if (w->isFlashing() || w->recentlyFinishedFlash())
        return;

    m_deviceWidgets.remove(busId);
    m_devicesLayout->removeWidget(w);
    w->deleteLater();
    updateDeviceItemBorders();

    if (m_deviceWidgets.isEmpty())
        setEmptyStateVisible(true);
    QTimer::singleShot(0, this, [this]() { updateDevicesScrollHeight(); });
}

void MainWindow::onMonitoringUnavailable(QString reason)
{
    m_noDevicesLbl->setText(tr("USB monitoring unavailable.\n%1").arg(reason));
    m_emptyState->setVisible(true);
}

// ──────────────────────────────────────────────────────────────────────────────

void MainWindow::flashDevice(DeviceItemWidget* widget, const FirmwarePreset& preset)
{
#ifdef Q_OS_ANDROID
    // libuuu keeps global state (one notify callback, global USB filters) and
    // has no way to abort an active transfer, so Android flashes one board at
    // a time.
    for (auto* w : std::as_const(m_deviceWidgets)) {
        if (w != widget && w->isFlashing()) {
            Modal::info(tr("Flashing in progress"),
                tr("Wait for the current flash to finish — on Android only one board is flashed at a time."));
            return;
        }
    }
#else
    if (m_helperPath.isEmpty() || !QFileInfo::exists(m_helperPath)) {
        Modal::warning(tr("Helper not found"),
            tr("The bundled uuu-helper executable is missing."));
        return;
    }
#endif

    if (!preset.isValid()) {
        Modal::warning(tr("Invalid preset"),
            tr("The selected preset has missing or invalid files."));
        return;
    }

    // Reuse the session password if a previous device already needed elevation.
    QString password = m_useElevation ? m_sessionPassword : QString();
    widget->flash(m_helperPath, preset, m_chkRebootAfter->isChecked(), password);
}

bool MainWindow::promptPassword(bool incorrect)
{
    bool ok = false;
    QString note = incorrect
        ? tr("Incorrect password — please try again.")
        : tr("Enter your password to flash with administrator privileges.");
    QString pw;
    ok = Modal::promptText(tr("Administrator password"), note, /*password=*/true, pw);
    if (!ok) return false;
    m_sessionPassword = pw;
    m_useElevation    = true;
    return true;
}

void MainWindow::onDevicePermissionError(DeviceItemWidget* widget)
{
#ifdef Q_OS_ANDROID
    widget->abortFlash(tr("Cannot access the USB device. Replug it and allow USB access for this app."));
#elif defined(Q_OS_WIN)
    widget->abortFlash(tr("Cannot access the device. Install the WinUSB driver (e.g. via Zadig)."));
#else
    // Already ran as root and still denied — a password won't help.
    if (widget->isElevated()) {
        widget->abortFlash(tr("Device access denied even with administrator privileges."));
        return;
    }
    requestElevation(widget, /*passwordWasWrong=*/false);
#endif
}

void MainWindow::onDeviceAuthFailed(DeviceItemWidget* widget)
{
    requestElevation(widget, /*passwordWasWrong=*/true);
}

#ifdef Q_OS_LINUX
bool MainWindow::installUdevRule()
{
    // Built from kFlashVendorIds (vendorids.h) — every VID libuuu's built-in
    // config matches against, across all phases and board vendors, kept in
    // sync in one place with uuu-helper's permission probe.
    // Comment lines in a udev rules file must start with '#' — udev doesn't
    // support a trailing inline comment on a rule line — so the label from
    // kFlashVendorIds goes on its own line above the rule it documents.
    QString rules;
    for (const VendorId& v : kFlashVendorIds)
        rules += QString("# %1\nSUBSYSTEM==\"usb\", ATTRS{idVendor}==\"%2\", MODE=\"0666\"\n")
                     .arg(v.label, QString::number(v.vid, 16).rightJustified(4, '0'));

    const QString script = QStringLiteral(
        "set -e\n"
        "cat > /etc/udev/rules.d/70-uuu-gui.rules <<'EOF'\n"
        "%1"
        "EOF\n"
        "udevadm control --reload\n"
        "udevadm trigger --subsystem-match=usb\n").arg(rules);

    // pkexec shows polkit's own authentication dialog, so the password never
    // passes through this process.
    QProcess proc;
    proc.start(QStringLiteral("pkexec"), {QStringLiteral("sh"), QStringLiteral("-c"), script});
    if (!proc.waitForStarted(3000)) {
        Modal::warning(tr("udev rule"),
            tr("pkexec is not available — falling back to sudo."));
        return false;
    }

    // Wait without blocking the event loop (the auth dialog may stay open a while).
    QEventLoop loop;
    connect(&proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            &loop, &QEventLoop::quit);
    if (proc.state() != QProcess::NotRunning)
        loop.exec();

    if (proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0)
        return true;
    Modal::warning(tr("udev rule"),
        tr("Failed to install the udev rule — falling back to sudo.\n%1")
            .arg(QString::fromUtf8(proc.readAllStandardError()).trimmed()));
    return false;
}
#endif

MainWindow::ElevationOutcome MainWindow::resolveElevation(bool passwordWasWrong)
{
#ifdef Q_OS_LINUX
    // Offer the permanent fix first: a udev rule installed via pkexec.
    if (!passwordWasWrong && !m_udevOfferDeclined) {
        const QString text =
            tr("Flashing needs access to the USB device.") + "\n\n" +
            tr("Installing a udev rule (recommended) grants permanent access to NXP "
               "devices — no password will be needed again.") + "\n\n" +
            tr("Alternatively, this flash can run via sudo with your password.");
        const int choice = Modal::choose(tr("Device access denied"), text,
            {tr("Install udev rule"), tr("Use sudo")});
        if (choice == 0) {
            if (installUdevRule())
                return ElevationOutcome::Unprivileged;
            // Installation failed — fall through to the sudo prompt.
        } else if (choice == 1) {
            m_udevOfferDeclined = true; // don't re-ask for every device this session
        } else {
            return ElevationOutcome::Aborted;
        }
    }
#endif
    return promptPassword(passwordWasWrong) ? ElevationOutcome::Elevated
                                            : ElevationOutcome::Aborted;
}

void MainWindow::requestElevation(DeviceItemWidget* widget, bool passwordWasWrong)
{
    // Reuse a known-good password without prompting.
    if (!passwordWasWrong && m_useElevation && !m_sessionPassword.isEmpty()) {
        widget->retryFlash(m_sessionPassword);
        return;
    }

    // A prompt is already open (its modal loop delivers other devices'
    // errors re-entrantly). Queue this device instead of stacking dialogs.
    if (m_promptInProgress) {
        if (!m_pendingElevation.contains(widget))
            m_pendingElevation << widget;
        return;
    }

    if (passwordWasWrong)
        wipePassword(m_sessionPassword);

    m_promptInProgress = true;
    const ElevationOutcome outcome = resolveElevation(passwordWasWrong);
    m_promptInProgress = false;

    // Devices that piled up while the dialog was open.
    QList<DeviceItemWidget*> pending = m_pendingElevation;
    m_pendingElevation.clear();

    switch (outcome) {
    case ElevationOutcome::Aborted: {
        const QString abortMsg = tr("Administrator privileges are required to flash this device.");
        widget->abortFlash(abortMsg);
        for (auto* w : pending) w->abortFlash(abortMsg);
        break;
    }
    case ElevationOutcome::Unprivileged:
        widget->retryFlash({});
        for (auto* w : pending) w->retryFlash({});
        break;
    case ElevationOutcome::Elevated:
        widget->retryFlash(m_sessionPassword);
        for (auto* w : pending) w->retryFlash(m_sessionPassword);
        break;
    }
}

// ──────────────────────────────────────────────────────────────────────────────

void MainWindow::loadSettings()
{
    QSettings s;

    applyLanguage(s.value("language", "en").toString());

    m_autoFlash->setChecked(s.value("autoFlash", false).toBool());
    m_chkRebootAfter->setChecked(s.value("rebootAfterFlash", false).toBool());
    if (s.contains("splitterState")) {
        m_splitter->restoreState(s.value("splitterState").toByteArray());
        // Reject stale/collapsed layouts (e.g. saved by an older build) that
        // would leave the device list with zero width.
        const QList<int> sizes = m_splitter->sizes();
        if (sizes.size() != 2 || sizes[0] < 180 || sizes[1] < 320)
            m_splitter->setSizes({295, 835});
    }
#ifndef Q_OS_ANDROID
    bool geometryRestored = false;
    if (s.contains("geometry"))
        geometryRestored = restoreGeometry(s.value("geometry").toByteArray());
    if (!geometryRestored) {
        // Default window: big enough for both panels on any screen.
        const QRect avail = screen() ? screen()->availableGeometry()
                                     : QRect(0, 0, 1280, 820);
        resize(qMin(1280, int(avail.width() * 0.85)),
               qMin(820,  int(avail.height() * 0.85)));
    }
#endif

    QByteArray presetsJson = s.value("presets").toByteArray();
    if (!presetsJson.isEmpty()) {
        QJsonDocument doc = QJsonDocument::fromJson(presetsJson);
        if (doc.isArray()) {
            for (const auto& val : doc.array())
                m_presets << FirmwarePreset::fromJson(val.toObject());
        }
    }
}

void MainWindow::saveSettings()
{
    QSettings s;
    s.setValue("autoFlash",        m_autoFlash->isChecked());
    s.setValue("rebootAfterFlash", m_chkRebootAfter->isChecked());
    s.setValue("splitterState",    m_splitter->saveState());
#ifndef Q_OS_ANDROID
    s.setValue("geometry",         saveGeometry());
#endif
    s.setValue("selectedPresetId", m_presetCombo->currentData().toString());

    QJsonArray arr;
    for (const auto& p : m_presets)
        arr << p.toJson();
    s.setValue("presets", QJsonDocument(arr).toJson(QJsonDocument::Compact));
}
