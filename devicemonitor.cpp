#include "devicemonitor.h"
#include "vendorids.h"
#ifdef Q_OS_ANDROID
#include "androidusb.h"
#endif
#include <QMap>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#ifdef HAVE_LIBUSB
#  include <libusb.h>

// "1-2.4" — bus number plus the chain of hub port numbers, the same form
// Linux sysfs uses. Unlike "bus:addr" it identifies the physical socket and
// survives the USB re-enumeration that follows a boot/flash.
static QString usbPortPath(libusb_device* dev)
{
    uint8_t ports[8] = {};
    const int n = libusb_get_port_numbers(dev, ports, sizeof(ports));
    if (n <= 0) return {};
    QString path = QString::number(libusb_get_bus_number(dev));
    for (int i = 0; i < n; ++i)
        path += (i == 0 ? '-' : '.') + QString::number(ports[i]);
    return path;
}
#endif

// ──────────────────────────────────────────────────────────────────────────────
// UsbDevice helpers
// ──────────────────────────────────────────────────────────────────────────────

QString UsbDevice::displayName() const
{
    QString name;
    if (!product.isEmpty())
        name = product;
    else if (!chip.isEmpty())
        name = QString("NXP %1").arg(chip);
    else
        name = QString("NXP %1:%2").arg(vendorId, 4, 16, QLatin1Char('0'))
                                    .arg(productId, 4, 16, QLatin1Char('0'));

    if (!serialNumber.isEmpty())
        name += QString(" [%1]").arg(serialNumber);
    else if (!portPath.isEmpty())
        name += QString(" [%1]").arg(portPath);
    else if (!busId.isEmpty())
        name += QString(" [%1]").arg(busId);

    return name;
}

QString UsbDevice::portLabel() const
{
    return portPath.isEmpty() ? busId : portPath;
}

QString UsbDevice::tooltip() const
{
    QStringList parts;
    if (!portPath.isEmpty())
        parts << QObject::tr("USB bus %1, port %2").arg(busNumber)
                                                    .arg(portPath.section('-', 1));
    if (!busId.isEmpty())
        parts << QObject::tr("address %1").arg(busId);
    if (!chip.isEmpty())
        parts << chip + (protocol.isEmpty() ? QString() : " " + protocol);
    if (!serialNumber.isEmpty())
        parts << QObject::tr("serial %1").arg(serialNumber);
    return parts.join(QStringLiteral(" · "));
}

// ──────────────────────────────────────────────────────────────────────────────
// DeviceMonitorThread
// ──────────────────────────────────────────────────────────────────────────────

DeviceMonitorThread::DeviceMonitorThread(QObject* parent)
    : QThread(parent)
{}

void DeviceMonitorThread::stop()
{
    m_stop = true;
}

void DeviceMonitorThread::setHelperPath(const QString& path)
{
    QMutexLocker lk(&m_helperMutex);
    m_helperPath = path;
}

bool DeviceMonitorThread::isNxpDevice(quint16 vid)
{
    for (uint16_t sdpVid : kSdpVendorIds)
        if (vid == sdpVid) return true;
    return false;
}

// Parse "uuu-helper list" output: one JSON object per line, e.g.
//   {"event":"device","path":"1:12","chip":"MX865","pro":"SDPS:",
//    "vid":8137,"pid":326,"bcd":2,"serial":"221DB000727DE5AC"}
QList<UsbDevice> DeviceMonitorThread::parseHelperList(const QByteArray& output)
{
    QList<UsbDevice> devices;

    for (const QByteArray& rawLine : output.split('\n')) {
        const QByteArray line = rawLine.trimmed();
        if (line.isEmpty()) continue;

        QJsonParseError err{};
        QJsonDocument doc = QJsonDocument::fromJson(line, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) continue;

        const QJsonObject obj = doc.object();
        if (obj.value("event").toString() != "device") continue;

        const QString path = obj.value("path").toString();
        if (path.split(':').size() != 2) continue;   // expect "bus:addr"

        quint16 vid = static_cast<quint16>(obj.value("vid").toInt());
        if (!isNxpDevice(vid)) continue;

        UsbDevice dev;
        dev.busId        = path;
        dev.vendorId     = vid;
        dev.productId    = static_cast<quint16>(obj.value("pid").toInt());
        dev.chip         = obj.value("chip").toString();
        dev.protocol     = obj.value("pro").toString();
        dev.serialNumber = obj.value("serial").toString();

        devices << dev;
    }

    return devices;
}

#ifdef HAVE_LIBUSB
// The helper only reports "bus:addr"; fill in the physical port chain from
// libusb so the UI can show which socket the board is plugged into.
static void enrichPortPaths(QMap<QString, UsbDevice>& devices)
{
    if (devices.isEmpty()) return;

    libusb_context* ctx = nullptr;
    if (libusb_init(&ctx) < 0) return;

    libusb_device** list = nullptr;
    const ssize_t count = libusb_get_device_list(ctx, &list);

    for (ssize_t i = 0; i < count; ++i) {
        const quint8 bus  = libusb_get_bus_number(list[i]);
        const quint8 addr = libusb_get_device_address(list[i]);
        auto it = devices.find(QString("%1:%2").arg(bus).arg(addr));
        if (it == devices.end()) continue;
        it->busNumber = bus;
        it->address   = addr;
        it->portPath  = usbPortPath(list[i]);
    }

    if (list) libusb_free_device_list(list, 1);
    libusb_exit(ctx);
}
#endif

QMap<QString, UsbDevice> DeviceMonitorThread::scanViaHelper()
{
    QString helperPath;
    {
        QMutexLocker lk(&m_helperMutex);
        helperPath = m_helperPath;
    }

    if (helperPath.isEmpty()) return {};

    QProcess proc;
    // Always list without elevation — enumerating devices doesn't need root, and
    // sudo without a terminal would block waiting for a password.
    proc.setProgram(helperPath);
    proc.setArguments({"list"});
    proc.start();
    if (!proc.waitForFinished(3000)) {
        proc.kill();
        proc.waitForFinished(1000);
    }

    // JSON events arrive on stderr (stdout is unreliable from a GUI parent on
    // Windows); parseHelperList skips any non-JSON lines.
    QMap<QString, UsbDevice> result;
    for (const UsbDevice& dev : parseHelperList(proc.readAllStandardError()))
        result[dev.busId] = dev;
#ifdef HAVE_LIBUSB
    enrichPortPaths(result);
#endif
    return result;
}

QMap<QString, UsbDevice> DeviceMonitorThread::scanViaLibusb()
{
    QMap<QString, UsbDevice> result;
#ifndef HAVE_LIBUSB
    return result;
#else
    libusb_context* ctx = nullptr;
    if (libusb_init(&ctx) < 0) return result;

    libusb_device** list = nullptr;
    ssize_t count = libusb_get_device_list(ctx, &list);

    for (ssize_t i = 0; i < count; ++i) {
        libusb_device_descriptor desc{};
        if (libusb_get_device_descriptor(list[i], &desc) != 0) continue;
        if (!isNxpDevice(desc.idVendor)) continue;

        quint8 bus  = libusb_get_bus_number(list[i]);
        quint8 addr = libusb_get_device_address(list[i]);
        QString id  = QString("%1:%2").arg(bus).arg(addr);

        UsbDevice dev;
        dev.busId      = id;
        dev.busNumber  = bus;
        dev.address    = addr;
        dev.portPath   = usbPortPath(list[i]);
        dev.vendorId   = desc.idVendor;
        dev.productId  = desc.idProduct;

        libusb_device_handle* handle = nullptr;
        if (libusb_open(list[i], &handle) == 0) {
            unsigned char buf[256] = {};
            if (desc.iProduct &&
                libusb_get_string_descriptor_ascii(handle, desc.iProduct, buf, sizeof(buf)) > 0)
                dev.product = QString::fromLatin1(reinterpret_cast<char*>(buf));
            if (desc.iSerialNumber &&
                libusb_get_string_descriptor_ascii(handle, desc.iSerialNumber, buf, sizeof(buf)) > 0)
                dev.serialNumber = QString::fromLatin1(reinterpret_cast<char*>(buf));
            libusb_close(handle);
        }

        result[id] = dev;
    }

    if (list) libusb_free_device_list(list, 1);
    libusb_exit(ctx);
    return result;
#endif
}

#ifdef Q_OS_ANDROID
// Chip/protocol names matching libuuu's built-in config table (libuuu/config.cpp).
static void describeNxp(quint16 vid, quint16 pid, QString* chip, QString* proto)
{
    struct Row { quint16 vid; quint16 pid; const char* proto; const char* chip; };
    static const Row rows[] = {
        {0x1fc9, 0x012f, "SDPS:", "MX8QXP"}, {0x1fc9, 0x0129, "SDPS:", "MX8QM"},
        {0x1fc9, 0x0147, "SDPS:", "MX8DXL"}, {0x15a2, 0x004f, "SDPS:", "MX28"},
        {0x1fc9, 0x013e, "SDPS:", "MX815"},  {0x1fc9, 0x0146, "SDPS:", "MX865"},
        {0x1fc9, 0x014a, "SDPS:", "MX8ULP"}, {0x1fc9, 0x014b, "SDPS:", "MX8ULP"},
        {0x1fc9, 0x014e, "SDPS:", "MX93"},   {0x1fc9, 0x0159, "SDPS:", "MX91"},
        {0x1fc9, 0x015d, "SDPS:", "MX95"},   {0x1fc9, 0x015c, "SDPS:", "MX95"},
        {0x1fc9, 0x0027, "SDPS:", "MX943"},  {0x1fc9, 0x0028, "SDPS:", "MX952"},
        {0x15a2, 0x0076, "SDP:",  "MX7D"},   {0x15a2, 0x0054, "SDP:",  "MX6Q"},
        {0x15a2, 0x0061, "SDP:",  "MX6D"},   {0x15a2, 0x0063, "SDP:",  "MX6SL"},
        {0x15a2, 0x0071, "SDP:",  "MX6SX"},  {0x15a2, 0x007d, "SDP:",  "MX6UL"},
        {0x15a2, 0x0080, "SDP:",  "MX6ULL"}, {0x1fc9, 0x0128, "SDP:",  "MX6SLL"},
        {0x1fc9, 0x0126, "SDP:",  "MX7ULP"}, {0x1fc9, 0x0135, "SDP:",  "MXRT106X"},
        {0x1fc9, 0x0134, "SDP:",  "MX8MM"},  {0x1fc9, 0x012b, "SDP:",  "MX8MQ"},
        {0x0525, 0xb4a4, "SDPU:", "SPL"},    {0x1fc9, 0x0151, "SDPV:", "SPL1"},
        {0x3016, 0x1001, "SDPU:", "SPL"},    {0x066f, 0x9afe, "FBK:",  ""},
        {0x066f, 0x9bff, "FBK:",  ""},       {0x1fc9, 0x0153, "FBK:",  ""},
        {0x0525, 0xa4a5, "FB:",   ""},       {0x18d1, 0x0d02, "FB:",   ""},
        {0x3016, 0x0001, "FB:",   ""},       {0x1fc9, 0x0152, "FB:",   ""},
        {0x0483, 0x0afb, "FB:",   ""},
    };
    for (const Row& r : rows) {
        if (r.vid == vid && r.pid == pid) {
            if (chip)  *chip = QString::fromLatin1(r.chip);
            if (proto) *proto = QString::fromLatin1(r.proto);
            return;
        }
    }
}

QMap<QString, UsbDevice> DeviceMonitorThread::scanViaAndroid()
{
    QMap<QString, UsbDevice> result;
    for (const AndroidUsb::Device& d : AndroidUsb::list()) {
        if (!isNxpDevice(d.vid)) continue;

        // "/dev/bus/usb/001/002" -> bus 1, address 2
        int bus = 0, addr = 0;
        const QStringList parts = d.name.split('/');
        if (parts.size() >= 2) {
            bus  = parts.at(parts.size() - 2).toInt();
            addr = parts.at(parts.size() - 1).toInt();
        }
        const QString id = bus && addr ? QString("%1:%2").arg(bus).arg(addr) : d.name;

        UsbDevice dev;
        dev.busId         = id;
        dev.busNumber     = static_cast<quint8>(bus);
        dev.address       = static_cast<quint8>(addr);
        dev.androidName   = d.name;
        dev.vendorId      = d.vid;
        dev.productId     = d.pid;
        dev.serialNumber  = d.serial;
        describeNxp(d.vid, d.pid, &dev.chip, &dev.protocol);
        result[id] = dev;

        if (!d.granted)
            AndroidUsb::requestPermission(d.name);
    }
    return result;
}
#endif

QSet<QString> DeviceMonitorThread::passiveNxpSet()
{
    QSet<QString> result;
#ifdef HAVE_LIBUSB
    libusb_context* ctx = nullptr;
    if (libusb_init(&ctx) < 0) return result;

    libusb_device** list = nullptr;
    ssize_t count = libusb_get_device_list(ctx, &list);

    for (ssize_t i = 0; i < count; ++i) {
        libusb_device_descriptor desc{};
        if (libusb_get_device_descriptor(list[i], &desc) != 0) continue;
        if (!isNxpDevice(desc.idVendor)) continue;
        result << QString("%1:%2").arg(libusb_get_bus_number(list[i]))
                                  .arg(libusb_get_device_address(list[i]));
    }

    if (list) libusb_free_device_list(list, 1);
    libusb_exit(ctx);
#endif
    return result;
}

void DeviceMonitorThread::run()
{
    QMap<QString, UsbDevice> known;
    bool helperModeActive  = false;
    bool noLibusbWarned    = false;
#ifdef HAVE_LIBUSB
    QSet<QString> lastPassive;
    bool passivePrimed = false;
#endif
    int cyclesSinceHelperScan = 0;

    while (!m_stop) {
#ifdef Q_OS_ANDROID
        static bool androidInited = false;
        if (!androidInited) { AndroidUsb::init(); androidInited = true; }
        QMap<QString, UsbDevice> current = scanViaAndroid();

        for (auto it = current.cbegin(); it != current.cend(); ++it)
            if (!known.contains(it.key()))
                emit deviceConnected(it.value());
        for (auto it = known.cbegin(); it != known.cend(); ++it)
            if (!current.contains(it.key()))
                emit deviceDisconnected(it.key());
        known = current;
        msleep(500);
        continue;
#endif
#ifndef Q_OS_ANDROID
        QString helperPath;
        { QMutexLocker lk(&m_helperMutex); helperPath = m_helperPath; }

        QMap<QString, UsbDevice> current;

        if (!helperPath.isEmpty()) {
            if (!helperModeActive) {
                helperModeActive = true;
                noLibusbWarned   = false;
                // Clear known so we don't emit spurious disconnects when switching modes
                known.clear();
#ifdef HAVE_LIBUSB
                passivePrimed = false;
#endif
            }
#ifdef HAVE_LIBUSB
            // Cheap passive pre-check: only spawn the helper when the set of
            // NXP devices changed, or every ~5 s as a reconciliation pass
            // (serials/paths can change without the passive set noticing).
            const QSet<QString> passive = passiveNxpSet();
            const bool changed = !passivePrimed || passive != lastPassive;
            lastPassive   = passive;
            passivePrimed = true;
            if (!changed && ++cyclesSinceHelperScan < 10) {
                msleep(500);
                continue;
            }
#endif
            cyclesSinceHelperScan = 0;
            current = scanViaHelper();
        } else {
            if (helperModeActive) {
                // Switching away from helper mode — let known devices emit disconnects below
                helperModeActive = false;
                known.clear();
            }
#ifdef HAVE_LIBUSB
            current = scanViaLibusb();
#else
            if (!noLibusbWarned) {
                emit monitoringUnavailable(
                    "The bundled uuu-helper was not found.\n"
                    "Alternatively, install libusb and rebuild:\n"
                    "  macOS:   brew install libusb\n"
                    "  Linux:   sudo apt install libusb-1.0-0-dev\n"
                    "  Windows: vcpkg install libusb");
                noLibusbWarned = true;
            }
            msleep(500);
            continue;
#endif
        }

        // Emit added
        for (auto it = current.cbegin(); it != current.cend(); ++it)
            if (!known.contains(it.key()))
                emit deviceConnected(it.value());

        // Emit removed
        for (auto it = known.cbegin(); it != known.cend(); ++it)
            if (!current.contains(it.key()))
                emit deviceDisconnected(it.key());

        known = current;
        msleep(500);
#endif
    }
}

// ──────────────────────────────────────────────────────────────────────────────
// DeviceMonitor (facade on the main thread)
// ──────────────────────────────────────────────────────────────────────────────

DeviceMonitor::DeviceMonitor(QObject* parent)
    : QObject(parent)
    , m_thread(new DeviceMonitorThread(this))
{
    connect(m_thread, &DeviceMonitorThread::deviceConnected,
            this,     &DeviceMonitor::deviceConnected);
    connect(m_thread, &DeviceMonitorThread::deviceDisconnected,
            this,     &DeviceMonitor::deviceDisconnected);
    connect(m_thread, &DeviceMonitorThread::monitoringUnavailable,
            this,     &DeviceMonitor::monitoringUnavailable);
}

DeviceMonitor::~DeviceMonitor()
{
    stop();
}

void DeviceMonitor::start()
{
    if (!m_thread->isRunning())
        m_thread->start();
}

void DeviceMonitor::stop()
{
    if (m_thread->isRunning()) {
        m_thread->stop();
        m_thread->wait(4000); // > 3000ms proc.waitForFinished in scanViaHelper
    }
}

void DeviceMonitor::setHelperPath(const QString& path)
{
    m_thread->setHelperPath(path);
}
