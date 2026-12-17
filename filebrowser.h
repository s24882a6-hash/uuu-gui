#pragma once
#include <QString>
#include <QStringList>

class QWidget;

// File chooser used by the preset/settings dialogs.
// Desktop uses the native QFileDialog; Android shows an in-window browser
// (Qt Widgets has no native file dialog on Android and shared storage is
// reached through the "All files access" permission).
namespace FileBrowser {

QString getOpenFileName(QWidget* parent, const QString& title,
                        const QString& startPath, const QStringList& nameFilters);

QString getExistingDirectory(QWidget* parent, const QString& title,
                             const QString& startPath);

} // namespace FileBrowser
