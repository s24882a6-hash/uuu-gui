#include "androidusb.h"

#ifdef Q_OS_ANDROID

#include <QCoreApplication>
#include <jni.h>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJniEnvironment>
#include <QJniObject>
#include <QtCore/qcoreapplication_platform.h>
#include <QEventLoop>
#include <QMetaObject>
#include <QMutex>
#include "overlay.h"

namespace {

constexpr const char* kUsbBridge = "org/uuu/flashtool/UsbBridge";
constexpr const char* kStorageBridge = "org/uuu/flashtool/StorageBridge";
constexpr const char* kFilePickerBridge = "org/uuu/flashtool/FilePickerBridge";

QMutex    g_pickMutex;
QEventLoop* g_pickLoop = nullptr;
QString   g_pickResult;

QJniObject activityContext()
{
    return QJniObject(QNativeInterface::QAndroidApplication::context());
}

} // namespace

namespace AndroidUsb {

void init()
{
    QJniObject ctx = activityContext();
    if (!ctx.isValid()) return;
    QJniObject::callStaticMethod<void>(kUsbBridge, "init",
                                       "(Landroid/content/Context;)V",
                                       ctx.object());
    QJniEnvironment env;
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

QVector<Device> list()
{
    QVector<Device> result;
    QJniObject str = QJniObject::callStaticObjectMethod(
        kUsbBridge, "list", "()Ljava/lang/String;");
    QJniEnvironment env;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return result;
    }
    const QByteArray json = str.toString().toUtf8();
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isArray()) return result;

    for (const QJsonValue& v : doc.array()) {
        const QJsonObject o = v.toObject();
        Device d;
        d.name    = o.value("name").toString();
        d.vid     = static_cast<quint16>(o.value("vid").toInt());
        d.pid     = static_cast<quint16>(o.value("pid").toInt());
        d.bcd     = static_cast<quint16>(o.value("bcd").toInt());
        d.serial  = o.value("serial").toString();
        d.granted = o.value("granted").toBool();
        if (!d.name.isEmpty())
            result << d;
    }
    return result;
}

void requestPermission(const QString& name)
{
    QJniObject jname = QJniObject::fromString(name);
    QJniObject::callStaticMethod<jint>(kUsbBridge, "requestPermission",
                                       "(Ljava/lang/String;)I",
                                       jname.object());
    QJniEnvironment env;
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

int openDevice(const QString& name)
{
    QJniObject jname = QJniObject::fromString(name);
    jint fd = QJniObject::callStaticMethod<jint>(kUsbBridge, "open",
                                                 "(Ljava/lang/String;)I",
                                                 jname.object());
    QJniEnvironment env;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return -1;
    }
    return static_cast<int>(fd);
}

void closeDevice(const QString& name)
{
    QJniObject jname = QJniObject::fromString(name);
    QJniObject::callStaticMethod<void>(kUsbBridge, "close",
                                       "(Ljava/lang/String;)V",
                                       jname.object());
    QJniEnvironment env;
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

void closeAll()
{
    QJniObject::callStaticMethod<void>(kUsbBridge, "closeAll", "()V");
    QJniEnvironment env;
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

bool hasStorageAccess()
{
    QJniObject ctx = activityContext();
    if (!ctx.isValid()) return false;
    jboolean ok = QJniObject::callStaticMethod<jboolean>(
        kStorageBridge, "hasAccess", "(Landroid/content/Context;)Z",
        ctx.object());
    QJniEnvironment env;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    return ok;
}

void requestStorageAccess()
{
    QJniObject ctx = activityContext();
    if (!ctx.isValid()) return;
    QJniObject::callStaticMethod<void>(kStorageBridge, "requestAccess",
                                       "(Landroid/content/Context;)V",
                                       ctx.object());
    QJniEnvironment env;
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

QString pickFile(const QString& title, bool directory)
{
    QJniObject ctx = activityContext();
    if (!ctx.isValid()) return {};
    QJniObject jtitle = QJniObject::fromString(title);

    QEventLoop loop;
    {
        QMutexLocker lk(&g_pickMutex);
        g_pickLoop = &loop;
        g_pickResult.clear();
    }
    QJniObject::callStaticMethod<void>(kFilePickerBridge, "pick",
                                       "(Landroid/content/Context;Ljava/lang/String;Z)V",
                                       ctx.object(), jtitle.object(),
                                       static_cast<jboolean>(directory));
    QJniEnvironment env;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        QMutexLocker lk(&g_pickMutex);
        g_pickLoop = nullptr;
        return {};
    }
    loop.exec();
    QMutexLocker lk(&g_pickMutex);
    g_pickLoop = nullptr;
    return g_pickResult;
}

void applySystemBars(quint32 argbBg, bool darkIcons)
{
    QJniObject ctx = activityContext();
    if (!ctx.isValid()) return;
    QJniObject::callStaticMethod<void>(kStorageBridge, "setSystemBars",
                                       "(Landroid/content/Context;IZ)V",
                                       ctx.object(),
                                       static_cast<jint>(argbBg),
                                       static_cast<jboolean>(darkIcons));
    QJniEnvironment env;
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

} // namespace AndroidUsb

// Called from FilePickerBridge.onActivityResult on the Android UI thread.
extern "C" JNIEXPORT void JNICALL
Java_org_uuu_flashtool_FilePickerBridge_nativeFilePicked(JNIEnv* env, jclass, jstring jpath)
{
    QString path;
    if (jpath) {
        const char* utf = env->GetStringUTFChars(jpath, nullptr);
        if (utf) {
            path = QString::fromUtf8(utf);
            env->ReleaseStringUTFChars(jpath, utf);
        }
    }
    if (QCoreApplication* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(app, [path]() {
            QMutexLocker lk(&g_pickMutex);
            g_pickResult = path;
            if (g_pickLoop)
                g_pickLoop->quit();
        }, Qt::QueuedConnection);
    }
}

// Called from MainActivity.onBackPressed on the Android UI thread.
extern "C" JNIEXPORT jboolean JNICALL
Java_org_uuu_flashtool_MainActivity_nativeBack(JNIEnv*, jclass)
{
    if (!OverlayHost::anyOpen())
        return JNI_FALSE;
    if (QCoreApplication* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(app, []() {
            if (OverlayHost* h = OverlayHost::instance())
                h->close();
        }, Qt::QueuedConnection);
    }
    return JNI_TRUE;
}

#endif // Q_OS_ANDROID
