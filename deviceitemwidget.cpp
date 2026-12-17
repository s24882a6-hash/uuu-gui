#include "deviceitemwidget.h"
#include "progressbar.h"
#include "flashworker.h"
#include "logdialog.h"
#include <QDateTime>
#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QCheckBox>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QFrame>
#include <QSettings>

// QLabel whose minimum width does not follow the full text: it elides to the
// available width, so device rows can shrink on narrow screens.
class ElidedLabel : public QLabel
{
public:
    explicit ElidedLabel(const QString& text, QWidget* parent = nullptr)
        : QLabel(text, parent), m_full(text) {}

    void setElideMode(Qt::TextElideMode mode)
    {
        m_mode = mode;
        updateElided();
    }

    QSize minimumSizeHint() const override
    {
        return QSize(40, QLabel::minimumSizeHint().height());
    }
    QSize sizeHint() const override
    {
        return QSize(fontMetrics().horizontalAdvance(m_full) + 2,
                     QLabel::sizeHint().height());
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        updateElided();
    }
    void changeEvent(QEvent* event) override
    {
        QLabel::changeEvent(event);
        updateElided();
    }

private:
    void updateElided()
    {
        const QString t = fontMetrics().elidedText(m_full, m_mode, width());
        if (text() != t)
            QLabel::setText(t);
    }

    QString m_full;
    Qt::TextElideMode m_mode = Qt::ElideRight;
};

DeviceItemWidget::DeviceItemWidget(const UsbDevice& device, QWidget* parent)
    : QWidget(parent)
    , m_device(device)
{
    setAutoFillBackground(false);
    // Needed so the stylesheet background (mobile card) is painted on this
    // custom QWidget subclass.
    setAttribute(Qt::WA_StyledBackground, true);

    m_check = new QCheckBox(this);
    m_check->setChecked(true);
    m_check->setVisible(false); // selection checkbox is desktop-only

    // Device icon placeholder + name
    m_lblName = new ElidedLabel(device.displayName(), this);
    m_lblName->setObjectName("deviceName");
    m_lblName->setMinimumWidth(0);

    // Physical USB socket, e.g. "USB 1-2.4" — stable across re-enumeration
    const QString port = device.portLabel();
    if (!port.isEmpty()) {
        m_lblPort = new QLabel(tr("USB %1").arg(port), this);
        m_lblPort->setObjectName("devicePort");
        m_lblPort->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_lblPort->setToolTip(device.tooltip());
        m_lblPort->setMinimumWidth(60);
    }
    if (!device.tooltip().isEmpty())
        setToolTip(device.tooltip());

    m_lblStatus = new QLabel(tr("Idle"), this);
    m_lblStatus->setObjectName("deviceStatus");

    m_lblPhase = new QLabel(this);
    m_lblPhase->setObjectName("devicePhase");
    m_lblPhase->setAlignment(Qt::AlignCenter);
    m_lblPhase->setVisible(false);

    m_bar = new ProgressBar(this);
    m_bar->setRange(0, 100);
    m_bar->setValue(0);
    m_bar->setTextVisible(false);
    m_bar->setMinimumWidth(100);

    m_lblPct = new QLabel("0%", this);
    m_lblPct->setObjectName("devicePct");
    m_lblPct->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_lblPct->setFixedWidth(38);

    m_btnFlash = new QPushButton(tr("Flash"), this);
    m_btnFlash->setObjectName("primaryButton");
    m_btnLog   = new QPushButton(tr("Logs"), this);
    m_btnLog->setObjectName("tonalButton");

    setObjectName("deviceItem");

    rebuildLayout(false);

    connect(m_btnLog,   &QPushButton::clicked,         this, &DeviceItemWidget::showLog);
    connect(m_btnFlash, &QPushButton::clicked, this, [this]() {
        if (isFlashing())
            cancelFlash();
        else
            emit flashRequested();
    });
}

// One-row layout on desktop, stacked card on narrow (phone) width.
void DeviceItemWidget::rebuildLayout(bool compact)
{
    m_compact = compact;

    if (QLayout* old = layout()) {
        while (QLayoutItem* item = old->takeAt(0))
            delete item;
        delete old;
    }

    // Reset per-mode sizing before applying the chosen layout.
    m_lblStatus->setMinimumWidth(0);
    m_lblStatus->setMaximumWidth(QWIDGETSIZE_MAX);
    m_lblPhase->setFixedWidth(30);
    m_bar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_bar->setFixedHeight(12);
    for (QPushButton* b : {m_btnFlash, m_btnLog}) {
        b->setMinimumWidth(0);
        b->setMaximumWidth(QWIDGETSIZE_MAX);
        b->setMinimumHeight(0);
        b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    if (!compact) {
        static_cast<ElidedLabel*>(m_lblName)->setElideMode(Qt::ElideRight);
        m_check->setVisible(true);
        updateContainerStyle();
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(6, 4, 6, 4);
        row->setSpacing(8);
        row->addWidget(m_check);
        row->addWidget(m_lblName, 2);

        // Physical USB socket, e.g. "USB 1-2.4" — stable across re-enumeration
        if (m_lblPort) {
            m_lblPort->setMinimumWidth(60);
            m_lblPort->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            row->addWidget(m_lblPort);
        }
        m_lblStatus->setFixedWidth(80);
        row->addWidget(m_lblStatus);
        row->addWidget(m_lblPhase);
        row->addWidget(m_bar, 1);
        row->addWidget(m_lblPct);
        m_btnFlash->setFixedWidth(82);
        m_btnLog->setFixedWidth(58);
        row->addWidget(m_btnFlash);
        row->addWidget(m_btnLog);
        return;
    }

    m_check->setVisible(false);
    // Keep both ends of the serial number visible on narrow cards.
    static_cast<ElidedLabel*>(m_lblName)->setElideMode(Qt::ElideMiddle);
    updateContainerStyle();

    auto* col = new QVBoxLayout(this);
    col->setContentsMargins(16, 16, 16, 16);
    col->setSpacing(6);

    col->addWidget(m_lblName);
    if (m_lblPort) {
        m_lblPort->setMinimumWidth(0);
        m_lblPort->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        col->addWidget(m_lblPort);
    }

    auto* mid = new QHBoxLayout;
    mid->setSpacing(8);
    mid->addWidget(m_lblStatus);
    mid->addStretch(1);
    mid->addWidget(m_lblPhase);
    mid->addWidget(m_lblPct);
    col->addLayout(mid);

    m_bar->setFixedHeight(4);
    col->addWidget(m_bar);

    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    for (QPushButton* b : {m_btnFlash, m_btnLog}) {
        b->setMinimumHeight(48);
        b->setMaximumHeight(48);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    m_btnLog->setFixedWidth(96);
    actions->addWidget(m_btnFlash, 1);
    actions->addWidget(m_btnLog);
    col->addLayout(actions);
}

void DeviceItemWidget::setLastInList(bool last)
{
    if (m_lastInList == last) return;
    m_lastInList = last;
    updateContainerStyle();
}

void DeviceItemWidget::updateContainerStyle()
{
    if (m_compact) {
        // Mobile M3 surface color is published by MainWindow; labels must stay
        // transparent so the card surface shows through.
        const QString card = qApp->property("mobileCardColor").toString();
        const QString cardColor = card.isEmpty()
            ? palette().color(QPalette::AlternateBase).name() : card;
        setStyleSheet(QString("#deviceItem { background: %1; border: none; border-radius: 12px; }"
                              "#deviceItem QLabel { background: transparent; }")
                          .arg(cardColor));
        return;
    }
    setStyleSheet(m_lastInList
        ? "#deviceItem { background: transparent; border-bottom: none; }"
        : "#deviceItem { background: transparent; border-bottom: 1px solid palette(mid); }");
}

void DeviceItemWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const bool compact = width() < 620;
    if (compact != m_compact)
        rebuildLayout(compact);
}

DeviceItemWidget::~DeviceItemWidget()
{
    if (m_logFile.isOpen()) {
        m_logStream.flush();
        m_logFile.close();
    }
}

bool DeviceItemWidget::isChecked() const
{
    return m_check->isChecked();
}

bool DeviceItemWidget::isFlashing() const
{
    return m_worker && m_worker->isActive();
}

bool DeviceItemWidget::recentlyFinishedFlash() const
{
    // The worker finishes slightly before the USB disconnect event arrives on
    // the main thread; treat a just-finished device as still re-enumerating.
    return m_finishTimer.isValid() && m_finishTimer.elapsed() < 5000;
}

QString DeviceItemWidget::logTitle() const
{
    const QString port = m_device.portLabel();
    return port.isEmpty() ? m_device.displayName()
                          : QString("%1 · USB %2").arg(m_device.displayName(), port);
}

void DeviceItemWidget::ensureWorker()
{
    if (m_worker) return;
    m_worker = new FlashWorker(this);
    connect(m_worker, &FlashWorker::progressChanged, this, &DeviceItemWidget::onProgress);
    connect(m_worker, &FlashWorker::phaseChanged,    this, &DeviceItemWidget::onPhaseChanged);
    connect(m_worker, &FlashWorker::logLine,         this, &DeviceItemWidget::onLogLine);
    connect(m_worker, &FlashWorker::finished,        this, &DeviceItemWidget::onFlashFinished);
    // Surface elevation needs to the main window, which owns the session password.
    connect(m_worker, &FlashWorker::permissionError, this, &DeviceItemWidget::permissionDenied);
    connect(m_worker, &FlashWorker::authFailed,      this, &DeviceItemWidget::authFailed);
}

void DeviceItemWidget::flash(const QString& helperPath,
                              const FirmwarePreset& preset,
                              bool rebootAfter,
                              const QString& password)
{
    if (isFlashing()) return;

    ensureWorker();
    m_helperPath = helperPath;
    m_worker->setHelperPath(helperPath);
    m_worker->setPreset(preset);
    m_worker->setDevice(m_device);
    m_worker->setRebootAfterFlash(rebootAfter);
    m_worker->setElevation(!password.isEmpty(), password);

    if (!m_logDialog)
        ensureLogDialog();
    else
        m_logDialog->setStatus(tr("Flashing…"));

    // Open log file if enabled in settings
    if (m_logFile.isOpen()) {
        m_logStream.flush();
        m_logFile.close();
    }
    QSettings s;
    if (s.value("saveLogs", false).toBool()) {
        QString dir = s.value("logDir").toString();
        if (!dir.isEmpty() && QDir().mkpath(dir)) {
            // Sanitize a copy — replace() would mutate m_device.busId in place,
            // breaking the --path device filter on the next flash.
            QString deviceId = !m_device.serialNumber.isEmpty() ? m_device.serialNumber
                             : !m_device.portPath.isEmpty()    ? m_device.portPath
                                                               : QString(m_device.busId).replace(':', '-');
            QString ts   = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
            QString name = QString("flash_%1_%2.log").arg(deviceId, ts);
            m_logFile.setFileName(QDir(dir).filePath(name));
            if (m_logFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
                m_logStream.setDevice(&m_logFile);
                m_logStream.setEncoding(QStringConverter::Utf8);
                m_logStream << "=== Flash log: " << logTitle()
                            << "  " << QDateTime::currentDateTime().toString(Qt::ISODate)
                            << " ===\n";
            }
        }
    }

    m_finishTimer.invalidate();
    setFlashingState(true);
    m_worker->start();
}

void DeviceItemWidget::cancelFlash()
{
    if (m_worker) m_worker->cancel();
}

void DeviceItemWidget::retryFlash(const QString& password)
{
    if (!m_worker) return;
    if (m_logDialog)
        m_logDialog->appendLine(password.isEmpty()
            ? tr("Retrying…")
            : tr("Retrying with administrator privileges…"));
    m_worker->setElevation(!password.isEmpty(), password);
    m_finishTimer.invalidate();
    setFlashingState(true);
    m_worker->start();
}

bool DeviceItemWidget::isElevated() const
{
    return m_worker && m_worker->isElevated();
}

void DeviceItemWidget::abortFlash(const QString& message)
{
    m_finishTimer.start();
    if (m_logFile.isOpen()) {
        m_logStream << "\n=== FAILED: " << message << " ===\n";
        m_logStream.flush();
        m_logFile.close();
    }
    setFlashingState(false);
    m_lblStatus->setText(tr("Error"));
    m_lblStatus->setStyleSheet("color: red; font-weight: bold;");
    if (m_logDialog) {
        m_logDialog->appendLine(QString("\n[ERROR] %1").arg(message));
        m_logDialog->setStatus(tr("Error"));
    }
    emit flashDone(false);
}

void DeviceItemWidget::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(event);
}

void DeviceItemWidget::retranslateUi()
{
    m_btnLog->setText(tr("Logs"));
    // Re-apply flashing state so buttons/labels get correct translated text
    setFlashingState(isFlashing());
}

void DeviceItemWidget::onProgress(int pct)
{
    m_bar->setValue(pct);
    m_lblPct->setText(QString("%1%").arg(pct));
}

void DeviceItemWidget::onPhaseChanged(int current, int total)
{
    m_bar->setValue(0);
    m_lblPct->setText("0%");
    if (total > 1) {
        m_lblPhase->setText(QString("%1/%2").arg(current).arg(total));
        m_lblPhase->setVisible(true);
    } else {
        m_lblPhase->setVisible(false);
    }
}

void DeviceItemWidget::onLogLine(const QString& line)
{
    if (m_logDialog)
        m_logDialog->appendLine(line);
    if (m_logFile.isOpen())
        m_logStream << line << '\n';
}

void DeviceItemWidget::onFlashFinished(bool success, const QString& err)
{
    m_finishTimer.start();
    if (m_logFile.isOpen()) {
        m_logStream << (success ? "\n=== DONE ===" : QString("\n=== FAILED: %1 ===").arg(err)) << '\n';
        m_logStream.flush();
        m_logFile.close();
    }

    setFlashingState(false);
    emit flashDone(success);

    if (success) {
        m_lblStatus->setText(tr("Done"));
        m_lblStatus->setStyleSheet("color: green; font-weight: bold;");
        m_bar->setValue(100);
        m_lblPct->setText("100%");
        if (m_logDialog) m_logDialog->setStatus(tr("Done"));
    } else {
        m_lblStatus->setText(tr("Error"));
        m_lblStatus->setStyleSheet("color: red; font-weight: bold;");
        if (m_logDialog) {
            m_logDialog->appendLine(QString("\n[ERROR] %1").arg(err));
            m_logDialog->setStatus(tr("Error"));
        }
    }
}

LogDialog* DeviceItemWidget::ensureLogDialog()
{
    if (!m_logDialog)
        m_logDialog = new LogDialog(logTitle(), this);
    return m_logDialog;
}

void DeviceItemWidget::showLog()
{
    emit logRequested();
}

void DeviceItemWidget::setFlashingState(bool active)
{
    m_lblStatus->setText(active ? tr("Flashing…") : tr("Idle"));
    m_lblStatus->setStyleSheet(active ? "color: orange; font-weight: bold;" : "");
    m_btnFlash->setText(active ? tr("Cancel") : tr("Flash"));
    if (!active) { m_bar->setValue(0); m_lblPct->setText("0%"); m_lblPhase->setVisible(false); }
}
