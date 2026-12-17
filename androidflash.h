#pragma once
#include "devicemonitor.h"
#include "firmwarepreset.h"
#include <QThread>
#include <QList>
#include <QStringList>
#include <QHash>
#include <atomic>
#include <mutex>
#ifdef Q_OS_ANDROID
#include "androidusb.h"
class QTimer;
#endif

// In-process flashing engine for Android.
//
// Android apps cannot spawn the desktop uuu-helper and cannot open
// /dev/bus/usb directly. Instead libuuu is linked into the app and the USB
// devices come from android.hardware.usb.UsbManager: a background thread asks
// for permission, opens the device to obtain its fd and registers it with
// libuuu's platform-device layer (libusb_wrap_sys_device). libuuu then drives
// the board exactly as on the desktop, including re-enumeration between
// phases (the thread keeps syncing and registers the new fd automatically).
class AndroidFlashRunner : public QThread
{
    Q_OBJECT
public:
    explicit AndroidFlashRunner(QObject* parent = nullptr);
    ~AndroidFlashRunner() override;

    void configure(const UsbDevice& device, const FirmwarePreset& preset,
                   const QList<QStringList>& phases);
    void requestCancel();

signals:
    void progressChanged(int percent);
    void phaseChanged(int current, int total);
    void logLine(QString line);
    void finished(bool success, QString error, bool permission);

protected:
    void run() override;

public:
    void handleNotify(int type, const QString& str, quint64 total, quint64 index, int status);

private:
    struct NotifyState {
        std::mutex  mtx;
        quint64     transSize = 0;
        int         lastPct = -1;
        int         lastLoggedPct = 0;
        int         cmdStatus = 0;
        QString     err;
        QString     lastWait;
    };

    void resetPhaseState();
    void syncOnce();
    bool matchesDevice(const AndroidUsb::Device& d, int nxpCount) const;

    UsbDevice          m_device;
    FirmwarePreset     m_preset;
    QList<QStringList> m_phases;

    QByteArray m_androidName;
    QString    m_serial;
    quint16    m_vid = 0;
    quint16    m_pid = 0;

    std::atomic<bool> m_stopSync{false};
    std::atomic<bool> m_cancel{false};
    NotifyState       m_state;
    QTimer*           m_syncTimer = nullptr;
    QHash<QString, QString> m_registered;
    QHash<QString, qint64>  m_lastRequest;
};
