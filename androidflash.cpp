#include "androidflash.h"

#ifdef Q_OS_ANDROID

#include "libuuu.h"
#include "usbplatform.h"
#include "vendorids.h"

#include <QHash>
#include <QJsonDocument>
#include <QMetaObject>
#include <QSet>
#include <QTimer>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>

using namespace std::chrono;

// ── emmc_all template (same as uuu-helper) ──────────────────────────────────

static const char* kEmmcAllTemplate =
    "uuu_version 1.4.149\n"
    "SDP: boot -f _flash.bin -scanlimited 0x800000\n"
    "SDPS: boot -scanterm -f _flash.bin -scanlimited 0x800000\n"
    "SDPU: delay 1000\n"
    "SDPU: write -f _flash.bin -offset 0x57c00\n"
    "SDPU: jump -scanlimited 0x800000\n"
    "SDPV: delay 1000\n"
    "SDPV: write -f _flash.bin -skipspl -scanterm -scanlimited 0x800000\n"
    "SDPV: jump -scanlimited 0x800000\n"
    "FB: ucmd setenv fastboot_dev mmc\n"
    "FB: ucmd setenv mmcdev ${emmc_dev}\n"
    "FB: ucmd mmc dev ${emmc_dev}\n"
    "FB: flash -raw2sparse all _image\n"
    "FB: flash -scanterm -scanlimited 0x800000 bootloader _flash.bin\n"
    "FB: ucmd if env exists emmc_ack; then ; else setenv emmc_ack 0; fi;\n"
    "FB: ucmd mmc partconf ${emmc_dev} ${emmc_ack} 1 0\n"
    "FB: done\n";

static bool is_compressed(const std::string& path)
{
    auto ends = [&](const char* ext) {
        return path.size() >= std::strlen(ext) &&
               path.compare(path.size() - std::strlen(ext), std::string::npos, ext) == 0;
    };
    return ends(".zst") || ends(".bz2") || ends(".gz") || ends(".xz");
}

static std::string substitute_tokens(const std::string& tmpl,
                                     const std::string& flashBin,
                                     const std::string& image)
{
    std::string out, tok;
    const std::string imageToken = is_compressed(image)
        ? "\"" + image + "/*\""
        : "\"" + image + "\"";
    auto flush = [&]() {
        if (tok == "_flash.bin")    out += "\"" + flashBin + "\"";
        else if (tok == "_image")   out += imageToken;
        else                        out += tok;
        tok.clear();
    };
    for (char c : tmpl) {
        if (c == ' ' || c == '\n' || c == '\t') {
            flush();
            out += c;
        } else {
            tok += c;
        }
    }
    flush();
    return out;
}

static std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ── libuuu notify callback ──────────────────────────────────────────────────

static int androidNotifyCb(uuu_notify nt, void* data)
{
    auto* self = static_cast<AndroidFlashRunner*>(data);
    if (!self) return 0;
    const QString str = nt.str ? QString::fromUtf8(nt.str) : QString();
    const int type = static_cast<int>(nt.type);
    const quint64 total = nt.total;
    const quint64 index = nt.index;
    const int status = nt.status;
    QMetaObject::invokeMethod(self, [self, type, str, total, index, status]() {
        self->handleNotify(type, str, total, index, status);
    }, Qt::QueuedConnection);
    return 0;
}

// ── AndroidFlashRunner ─────────────────────────────────────────────────────

AndroidFlashRunner::AndroidFlashRunner(QObject* parent)
    : QThread(parent)
{
    // Runs on the GUI thread when the worker finishes: stop USB polling and
    // release Java-side UsbDeviceConnections there (JNI stays on the GUI thread).
    connect(this, &QThread::finished, this, [this]() {
        if (m_syncTimer) m_syncTimer->stop();
        AndroidUsb::closeAll();
    });
}

AndroidFlashRunner::~AndroidFlashRunner()
{
    requestCancel();
    m_stopSync = true;
    if (isRunning())
        wait(5000);
}

void AndroidFlashRunner::configure(const UsbDevice& device, const FirmwarePreset& preset,
                                   const QList<QStringList>& phases)
{
    m_device = device;
    m_preset = preset;
    m_phases = phases;
    m_androidName = device.androidName.toUtf8();
    m_serial = device.serialNumber;
    m_vid = device.vendorId;
    m_pid = device.productId;
    m_stopSync = false;
    m_cancel = false;

    // USB enumeration/permission/open goes through JNI, so it runs on the GUI
    // thread (QTimer) while libuuu itself runs in this worker thread.
    AndroidUsb::init();
    m_registered.clear();
    m_lastRequest.clear();
    if (!m_syncTimer) {
        m_syncTimer = new QTimer(this);
        m_syncTimer->setInterval(300);
        connect(m_syncTimer, &QTimer::timeout, this, &AndroidFlashRunner::syncOnce);
    }
    if (!m_syncTimer->isActive())
        m_syncTimer->start();
}

void AndroidFlashRunner::requestCancel()
{
    m_cancel = true;
    // Wake libuuu's wait loops; transfers themselves finish their current step.
    uuu_set_wait_timeout(2);
    uuu_set_wait_next_timeout(1);
}

void AndroidFlashRunner::resetPhaseState()
{
    std::lock_guard<std::mutex> lk(m_state.mtx);
    m_state.transSize = 0;
    m_state.lastPct = -1;
    m_state.lastLoggedPct = 0;
    m_state.cmdStatus = 0;
    m_state.err.clear();
    m_state.lastWait.clear();
}

void AndroidFlashRunner::handleNotify(int type, const QString& str,
                                      quint64 total, quint64 index, int status)
{
    switch (type) {
    case uuu_notify::NOTIFY_DEV_ATTACH:
        emit logLine(QStringLiteral("Device attached: ") + str);
        break;
    case uuu_notify::NOTIFY_TRANS_SIZE:
    case uuu_notify::NOTIFY_DECOMPRESS_SIZE: {
        std::lock_guard<std::mutex> lk(m_state.mtx);
        m_state.transSize = total;
        m_state.lastPct = -1;
        m_state.lastLoggedPct = 0;
        break;
    }
    case uuu_notify::NOTIFY_TRANS_POS:
    case uuu_notify::NOTIFY_DECOMPRESS_POS: {
        int pctToEmit = -1;
        int milestone = -1;
        {
            std::lock_guard<std::mutex> lk(m_state.mtx);
            if (m_state.transSize) {
                int pct = static_cast<int>(index * 100 / m_state.transSize);
                if (pct > m_state.lastPct) {
                    m_state.lastPct = pct;
                    pctToEmit = pct < 99 ? pct : 99;
                }
                if (pct >= m_state.lastLoggedPct + 10 && pct < 100) {
                    m_state.lastLoggedPct = pct - (pct % 10);
                    milestone = m_state.lastLoggedPct;
                }
            }
        }
        if (pctToEmit >= 0) emit progressChanged(pctToEmit);
        if (milestone >= 0) emit logLine(QStringLiteral("  %1%").arg(milestone));
        break;
    }
    case uuu_notify::NOTIFY_CMD_START:
        if (!str.isEmpty()) emit logLine(QStringLiteral("$ ") + str);
        break;
    case uuu_notify::NOTIFY_CMD_INFO:
        if (!str.isEmpty()) emit logLine(str);
        break;
    case uuu_notify::NOTIFY_WAIT_FOR: {
        if (str.isEmpty()) break;
        std::lock_guard<std::mutex> lk(m_state.mtx);
        if (str != m_state.lastWait) {
            m_state.lastWait = str;
            emit logLine(QStringLiteral("Waiting: ") + str);
        }
        break;
    }
    case uuu_notify::NOTIFY_CMD_END: {
        if (status) {
            std::lock_guard<std::mutex> lk(m_state.mtx);
            m_state.cmdStatus |= status;
            if (m_state.err.isEmpty()) {
                const char* e = uuu_get_last_err_string();
                if (e && *e) m_state.err = QString::fromUtf8(e);
            }
        }
        break;
    }
    default:
        break;
    }
}

bool AndroidFlashRunner::matchesDevice(const AndroidUsb::Device& d, int nxpCount) const
{
    if (!m_serial.isEmpty())
        return d.serial.compare(m_serial, Qt::CaseInsensitive) == 0;
    // No serial: with a single board attached, follow it across re-enumeration.
    if (nxpCount == 1) return true;
    if (!m_androidName.isEmpty() && d.name == QString::fromUtf8(m_androidName))
        return true;
    return d.vid == m_vid && d.pid == m_pid;
}

void AndroidFlashRunner::syncOnce()
{
    using Clock = steady_clock;
    const QVector<AndroidUsb::Device> all = AndroidUsb::list();
    int nxpCount = 0;
    for (const auto& d : all) {
        for (const VendorId& v : kFlashVendorIds)
            if (d.vid == v.vid) { ++nxpCount; break; }
    }
    QSet<QString> present;
    const qint64 nowMs = duration_cast<milliseconds>(Clock::now().time_since_epoch()).count();
    for (const auto& d : all) {
        bool isFlash = false;
        for (const VendorId& v : kFlashVendorIds)
            if (d.vid == v.vid) { isFlash = true; break; }
        if (!isFlash || !matchesDevice(d, nxpCount)) continue;
        present.insert(d.name);

        if (!d.granted) {
            auto it = m_lastRequest.find(d.name);
            if (it == m_lastRequest.end() || nowMs - it.value() > 2000) {
                AndroidUsb::requestPermission(d.name);
                m_lastRequest.insert(d.name, nowMs);
            }
            continue;
        }
        if (m_registered.contains(d.name)) continue;

        const int fd = AndroidUsb::openDevice(d.name);
        if (fd < 0) continue;
        const QByteArray nameUtf8 = d.name.toUtf8();
        const QByteArray serialUtf8 = d.serial.toUtf8();
        const int rc = uuu_platform_add_device(nameUtf8.constData(),
                                               serialUtf8.constData(),
                                               d.vid, d.pid, d.bcd, fd);
        if (rc == 0) {
            m_registered.insert(d.name, d.name);
        } else {
            emit logLine(QObject::tr("USB: failed to open device (%1)").arg(rc));
            AndroidUsb::closeDevice(d.name);
        }
    }

    // Drop devices that detached (re-enumeration) or stopped matching.
    for (auto it = m_registered.begin(); it != m_registered.end();) {
        if (!present.contains(it.key())) {
            const QByteArray nameUtf8 = it.key().toUtf8();
            uuu_platform_remove_device(nameUtf8.constData());
            AndroidUsb::closeDevice(it.key());
            it = m_registered.erase(it);
        } else {
            ++it;
        }
    }
}

void AndroidFlashRunner::run()
{
    // Serial filter survives the SDP -> fastboot re-enumeration.
    if (!m_serial.isEmpty())
        uuu_add_usbserial_no_filter(m_serial.toUtf8().constData());
    else if (!m_androidName.isEmpty())
        uuu_add_usbpath_filter(m_androidName.constData());

    uuu_register_notify_callback(androidNotifyCb, this);

    m_stopSync = false;

    bool ok = true;
    bool canceled = false;
    QString error;

    for (int i = 0; i < m_phases.size(); ++i) {
        if (m_cancel) { canceled = true; break; }

        emit phaseChanged(i + 1, m_phases.size());
        if (m_phases.size() > 1)
            emit logLine(QStringLiteral("--- Phase %1/%2 ---").arg(i + 1).arg(m_phases.size()));
        emit logLine(QStringLiteral("$ ") + m_phases.at(i).join(' '));

        resetPhaseState();

        // Parse phase arguments: --boot <file> | --emmcall <bl> <wic> | --cmd <cmd> [--besteffort]
        QString boot, bootloader, wic, cmd;
        bool haveBoot = false, haveEmmc = false, haveCmd = false, bestEffort = false;
        const QStringList& args = m_phases.at(i);
        for (int a = 0; a < args.size(); ++a) {
            const QString& arg = args.at(a);
            auto next = [&]() -> QString { return (a + 1 < args.size()) ? args.at(++a) : QString(); };
            if (arg == "--boot") { boot = next(); haveBoot = true; }
            else if (arg == "--emmcall") { bootloader = next(); wic = next(); haveEmmc = true; }
            else if (arg == "--cmd") { cmd = next(); haveCmd = true; }
            else if (arg == "--besteffort") bestEffort = true;
        }

        if (haveCmd) {
            uuu_set_wait_timeout(10);
            uuu_set_wait_next_timeout(3);
        } else {
            uuu_set_wait_timeout(180);
            uuu_set_wait_next_timeout(180);
        }

        int rc = 0;
        if (haveBoot) {
            rc = uuu_auto_detect_file(boot.toUtf8().constData());
            if (rc == 0) rc = uuu_wait_uuu_finish(0, 0);
        } else if (haveEmmc) {
            const std::string script = substitute_tokens(kEmmcAllTemplate,
                                                         bootloader.toStdString(),
                                                         wic.toStdString());
            rc = uuu_run_cmd_script(script.c_str(), 0);
            if (rc == 0) rc = uuu_wait_uuu_finish(0, 0);
        } else if (haveCmd) {
            const QByteArray script = QByteArrayLiteral("uuu_version 1.4.0\n") + cmd.toUtf8() + '\n';
            rc = uuu_run_cmd_script(script.constData(), 0);
            if (rc == 0) rc = uuu_wait_uuu_finish(0, 0);
        } else {
            error = QStringLiteral("No action specified");
            ok = false;
            break;
        }

        int cmdStatus = 0;
        {
            std::lock_guard<std::mutex> lk(m_state.mtx);
            cmdStatus = m_state.cmdStatus;
            if (error.isEmpty()) error = m_state.err;
        }
        const bool phaseOk = (rc == 0 && cmdStatus == 0) || bestEffort;
        if (m_cancel) { canceled = true; break; }
        if (!phaseOk) {
            ok = false;
            if (error.isEmpty()) {
                const char* e = uuu_get_last_err_string();
                if (e && *e) error = QString::fromUtf8(e);
            }
            if (error.isEmpty()) error = QStringLiteral("uuu failed (code %1)").arg(rc);
            break;
        }

        // Delay before next phase (device needs time to re-enumerate).
        if (i + 1 < m_phases.size()) {
            const bool nextIsReboot = m_phases.at(i + 1).contains("--cmd");
            int delaySec = m_preset.phaseDelay;
            if (nextIsReboot) delaySec = qMax(delaySec, 3);
            emit logLine(QStringLiteral("Waiting %1s before next phase…").arg(delaySec));
            for (int ms = 0; ms < delaySec * 1000; ms += 100) {
                if (m_cancel) { canceled = true; break; }
                std::this_thread::sleep_for(100ms);
            }
        }
    }

    m_stopSync = true;
    uuu_platform_clear_devices();

    if (canceled) {
        emit finished(false, QStringLiteral("Canceled"), false);
        return;
    }
    if (ok) emit progressChanged(100);
    emit finished(ok, error, false);
}

#endif // Q_OS_ANDROID
