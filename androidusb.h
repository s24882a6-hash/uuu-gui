#pragma once
#include <QString>
#include <QVector>
#include <QtGlobal>

#ifdef Q_OS_ANDROID

// Thin JNI layer over org.uuu.flashtool.UsbBridge.
//
// Android grants USB access only through android.hardware.usb.UsbManager: the
// user approves each attached device and the framework hands out a file
// descriptor. The descriptor is then wrapped by libusb (inside libuuu) with
// libusb_wrap_sys_device(), so libuuu keeps using its ordinary usbfs transport.
namespace AndroidUsb {

struct Device {
    QString name;        // UsbManager device name, e.g. /dev/bus/usb/001/002
    quint16 vid = 0;
    quint16 pid = 0;
    quint16 bcd = 0;
    QString serial;
    bool    granted = false;
};

void init();
QVector<Device> list();
void requestPermission(const QString& name);
int  openDevice(const QString& name);   // returns fd or -1
void closeDevice(const QString& name);
void closeAll();

// All-files storage access (Android 11+: MANAGE_EXTERNAL_STORAGE).
bool hasStorageAccess();
void requestStorageAccess();

void applySystemBars(quint32 argbBg, bool darkIcons);

// Opens the Android document picker (SAF) and waits for the result.
// Returns the filesystem path (or cache copy) or an empty string on cancel.
QString pickFile(const QString& title, bool directory);

} // namespace AndroidUsb

#endif // Q_OS_ANDROID
