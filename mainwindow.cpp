#include "mainwindow.h"
#include "combobox.h"
#include "overlay.h"
#include "logdialog.h"
#include "vendorids.h"
#include "presetdialog.h"
#include "deviceitemwidget.h"
#include "settingsdialog.h"
#include "apppaths.h"
#include "firmwarefileswidget.h"

#include <QApplication>
#include <QEvent>
#include <QStyle>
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

// Mobile (narrow) overrides: flat sections without card borders, larger touch
// targets. Applied on the mobile page container only, so the desktop splitter
// keeps the compact card styling.
QString buildMobileStyleSheet(const ThemeTokens& t)
{
    QString qss = QStringLiteral(R"QSS(
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; border: none; }
QGroupBox {
    background: transparent;
    border: none;
    border-radius: 0;
    margin-top: 10px;
    padding: 2px 0 4px 0;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 2px;
    padding: 0;
    color: $text;
    font-size: 15px;
    font-weight: 600;
}
QPushButton {
    min-height: 42px;
    padding: 8px 14px;
    border-radius: 10px;
}
QPushButton#modalClose {
    min-height: 0;
    min-width: 0;
    padding: 0;
    font-size: 24px;
}
QComboBox {
    min-height: 58px;
    border-radius: 10px;
}
QLineEdit, QSpinBox {
    min-height: 40px;
}
#modalPanel QPushButton {
    min-height: 40px;
    max-height: 40px;
    padding: 0 16px;
}
#modalPanel QLineEdit,
#modalPanel QSpinBox {
    min-height: 40px;
    max-height: 40px;
    padding: 0 12px;
}
#modalPanel QComboBox {
    min-height: 40px;
    max-height: 40px;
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
#deviceItem { border: none; }
)QSS");

    qss.replace("$borderStrong", t.borderStrong.name());
    qss.replace("$textDim", t.textDim.name());
    qss.replace("$selection", t.selection.name());
    qss.replace("$accent", t.accent.name());
    qss.replace("$border", t.border.name());
    qss.replace("$raised", t.raised.name());
    qss.replace("$panel", t.panel.name());
    qss.replace("$input", t.input.name());
    qss.replace("$text", t.text.name());
    qss.replace("$bg", t.bg.name());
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
}

void MainWindow::setupUi()
{
    auto* central = new QWidget(this);
    setCentralWidget(central);

    auto* content = new QWidget(central);
    auto* root = new QVBoxLayout(content);
    root->setSpacing(6);
    root->setContentsMargins(8, 8, 8, 8);

    m_splitter = new QSplitter(Qt::Horizontal, central);
    m_splitter->addWidget(makePresetsPanel());
    m_splitter->addWidget(makeDevicesPanel());
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({220, 680});
    m_groupDevices->setMinimumWidth(360);
    root->addWidget(m_splitter, 1);

    m_mobileScroll = new QScrollArea(central);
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
    m_mobileScroll->setWidget(mobileContainer);
    m_mobileScroll->hide();
    root->addWidget(m_mobileScroll, 1);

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
        // Settings/preset first, device list below (as on the desktop layout).
        m_mobileScroll->setStyleSheet(buildMobileStyleSheet(g_tokens));
        if (m_overlay) m_overlay->setStyleSheet(buildMobileStyleSheet(g_tokens));
        m_groupDevices->setMinimumWidth(0);
        m_mobileLayout->addWidget(m_groupPresets);
        m_mobileLayout->addWidget(m_groupDevices, 1);
        m_groupDevices->show();
        m_groupPresets->show();
        m_mobileScroll->show();
    } else {
        while (QLayoutItem* item = m_mobileLayout->takeAt(0))
            delete item;
        m_mobileScroll->hide();
        m_groupDevices->setMinimumWidth(360);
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
    updateDevicesScrollHeight();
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

void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    applyResponsiveLayout(width() < 600);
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

    m_noDevicesLbl = new QLabel(tr("No connected devices"), container);
    m_noDevicesLbl->setAlignment(Qt::AlignCenter);
    m_noDevicesLbl->setStyleSheet("color: gray; font-style: italic; padding: 20px;");
    m_devicesLayout->addWidget(m_noDevicesLbl);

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
        if (m_narrow && m_mobileScroll)
            m_mobileScroll->setStyleSheet(buildMobileStyleSheet(g_tokens));
        if (m_narrow && m_overlay)
            m_overlay->setStyleSheet(buildMobileStyleSheet(g_tokens));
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
    m_presetFiles->setPreset(selectedPreset());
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
    m_noDevicesLbl->setVisible(false);

    auto* w = new DeviceItemWidget(dev, this);
    m_deviceWidgets[dev.busId] = w;
    m_devicesLayout->addWidget(w);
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

    if (m_deviceWidgets.isEmpty())
        m_noDevicesLbl->setVisible(true);
    QTimer::singleShot(0, this, [this]() { updateDevicesScrollHeight(); });
}

void MainWindow::onMonitoringUnavailable(QString reason)
{
    m_noDevicesLbl->setText(tr("USB monitoring unavailable.\n%1").arg(reason));
    m_noDevicesLbl->setVisible(true);
}

// ──────────────────────────────────────────────────────────────────────────────

void MainWindow::flashDevice(DeviceItemWidget* widget, const FirmwarePreset& preset)
{
    if (m_helperPath.isEmpty() || !QFileInfo::exists(m_helperPath)) {
        Modal::warning(tr("Helper not found"),
            tr("The bundled uuu-helper executable is missing."));
        return;
    }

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
#ifdef Q_OS_WIN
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
    s.setValue("geometry",         saveGeometry());
    s.setValue("selectedPresetId", m_presetCombo->currentData().toString());

    QJsonArray arr;
    for (const auto& p : m_presets)
        arr << p.toJson();
    s.setValue("presets", QJsonDocument(arr).toJson(QJsonDocument::Compact));
}
