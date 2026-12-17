#include "filebrowser.h"

#ifdef Q_OS_ANDROID
#include "androidusb.h"

namespace FileBrowser {

QString getOpenFileName(QWidget*, const QString& title,
                        const QString&, const QStringList&)
{
    // System Android document picker (SAF); extension filters are not
    // supported by SAF, the picked file is mapped to a real/cache path.
    return AndroidUsb::pickFile(title, /*directory=*/false);
}

QString getExistingDirectory(QWidget*, const QString& title, const QString&)
{
    return AndroidUsb::pickFile(title, /*directory=*/true);
}

} // namespace FileBrowser

#else // desktop

#include <QFileDialog>

namespace FileBrowser {

QString getOpenFileName(QWidget* parent, const QString& title,
                        const QString& startPath, const QStringList& nameFilters)
{
    QString filter;
    if (!nameFilters.isEmpty()) {
        QList<QString> patterns;
        for (const QString& f : nameFilters) patterns << f;
        filter = QObject::tr("Firmware files (%1)").arg(patterns.join(' '));
    }
    return QFileDialog::getOpenFileName(parent, title, startPath, filter);
}

QString getExistingDirectory(QWidget* parent, const QString& title, const QString& startPath)
{
    return QFileDialog::getExistingDirectory(parent, title, startPath);
}

} // namespace FileBrowser

#endif
