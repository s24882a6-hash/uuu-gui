#include "mainwindow.h"
#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QLocale>
#include <QSettings>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    // Identifies the QSettings storage path (org/app) for the default QSettings()
    // constructor used throughout the app. Keep "UUUFlashTool" to preserve the
    // existing settings location. The user-facing title is a separate tr() string.
    app.setApplicationName("UUUFlashTool");
    app.setOrganizationName("UUUFlashTool");
    app.setApplicationVersion(APP_VERSION);
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    app.setDesktopFileName(QStringLiteral("UUUFlashTool"));
#endif
#ifndef Q_OS_MAC
    // On macOS the Dock uses the bundle's .icns (rounded, safe-area); setting a
    // window icon here would override the native safe-area variant. Other
    // platforms use PNG frames so the glow looks the same even on older Qt.
    QIcon windowIcon;
    const QDir iconDirectory(QStringLiteral(":/icons/png"));
    for (const QString& name : iconDirectory.entryList(QDir::Files))
        windowIcon.addFile(iconDirectory.filePath(name));
    app.setWindowIcon(windowIcon);
#endif

    // Apply saved color scheme before any window is created.
    MainWindow::applyTheme(QSettings().value("theme", "system").toString());

    // Set default language on first run (detect system locale)
    {
        QSettings appSettings;
        if (appSettings.value("language").toString().isEmpty()) {
            QString lang = (QLocale::system().language() == QLocale::Russian) ? "ru" : "en";
            appSettings.setValue("language", lang);
        }
    }
    // Translator is managed by MainWindow::applyLanguage via m_translator

    MainWindow w;
    w.show();
    return app.exec();
}
