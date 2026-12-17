#pragma once
#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

class SettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget* parent = nullptr);

signals:
    void languageChanged(const QString& lang);
    void themeChanged(const QString& theme);
    void settingsSaved();
    void deletePresetsRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;

private slots:
    void browseLogDir();
    void save();

private:
    void setupUi();
    void loadFromSettings();
    void retranslateUi();

    QPushButton* m_deletePresets = nullptr;
    QWidget*     m_generalSection = nullptr;
    QWidget*     m_logsSection    = nullptr;
    QLabel*      m_generalTitle   = nullptr;
    QLabel*      m_logsTitle      = nullptr;
    QLabel*      m_langLabel     = nullptr;
    QComboBox*   m_langCombo     = nullptr;
    QLabel*      m_themeLabel    = nullptr;
    QComboBox*   m_themeCombo    = nullptr;
    QCheckBox*   m_chkSaveLogs = nullptr;
    QLineEdit*   m_logDirEdit  = nullptr;
    QPushButton* m_logDirBrowse = nullptr;
};
