#include "settingsdialog.h"
#include "combobox.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Settings"));
    setMinimumWidth(460);
    setupUi();
    loadFromSettings();
}

void SettingsDialog::setupUi()
{
    auto* root = new QVBoxLayout(this);
    root->setSpacing(12);

    // --- Language ---
    m_generalGroup    = new QGroupBox(tr("General"), this);
    auto* otherGroup  = m_generalGroup;
    auto* otherLayout = new QFormLayout(otherGroup);

    m_langCombo = new ComboBox(otherGroup);
    m_langCombo->addItem("English", "en");
    m_langCombo->addItem("Русский", "ru");
    m_langLabel = new QLabel(tr("Language:"), otherGroup);
    otherLayout->addRow(m_langLabel, m_langCombo);

    m_themeCombo = new ComboBox(otherGroup);
    m_themeCombo->addItem(tr("System"),  "system");
    m_themeCombo->addItem(tr("Light"),   "light");
    m_themeCombo->addItem(tr("Dark"),    "dark");
    m_themeLabel = new QLabel(tr("Appearance:"), otherGroup);
    otherLayout->addRow(m_themeLabel, m_themeCombo);

    root->addWidget(otherGroup);

    // --- Flash Logs ---
    m_logsGroup      = new QGroupBox(tr("Flash Logs"), this);
    auto* logsGroup  = m_logsGroup;
    auto* logsLayout = new QVBoxLayout(logsGroup);

    m_chkSaveLogs = new QCheckBox(tr("Save logs to file"), logsGroup);
    logsLayout->addWidget(m_chkSaveLogs);

    auto* dirRow   = new QHBoxLayout;
    m_logDirEdit   = new QLineEdit(logsGroup);
    m_logDirEdit->setPlaceholderText(tr("Log directory…"));
    m_logDirBrowse = new QPushButton(tr("Browse…"), logsGroup);
    m_logDirBrowse->setFixedWidth(80);
    dirRow->addWidget(m_logDirEdit, 1);
    dirRow->addWidget(m_logDirBrowse);
    logsLayout->addLayout(dirRow);
    root->addWidget(logsGroup);

    m_deletePresets = new QPushButton(tr("Delete all presets"), this);
    connect(m_deletePresets, &QPushButton::clicked, this, [this]() {
        if (QMessageBox::question(this, tr("Delete all presets"),
                tr("Delete all saved firmware presets?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        emit deletePresetsRequested();
        m_deletePresets->setEnabled(false);
    });

    root->addStretch();
    root->addWidget(m_deletePresets, 0, Qt::AlignLeft);

    auto updateLogDirState = [this]() {
        m_logDirEdit->setEnabled(m_chkSaveLogs->isChecked());
        m_logDirBrowse->setEnabled(m_chkSaveLogs->isChecked());
    };
    updateLogDirState();

    connect(m_logDirBrowse, &QPushButton::clicked, this, &SettingsDialog::browseLogDir);
    connect(m_chkSaveLogs,  &QCheckBox::toggled,   this, [this, updateLogDirState]() {
        updateLogDirState();
        save();
    });
    connect(m_logDirEdit,   &QLineEdit::textChanged, this, [this]() { save(); });
    connect(m_langCombo, &QComboBox::currentIndexChanged, this, [this]() {
        emit languageChanged(m_langCombo->currentData().toString());
        save();
    });
    connect(m_themeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        emit themeChanged(m_themeCombo->currentData().toString());
        save();
    });
}

void SettingsDialog::loadFromSettings()
{
    // Block all auto-save signals while restoring values.
    // Without this, setting one widget triggers save() before the others are
    // populated, which can overwrite QSettings with incomplete data.
    QSignalBlocker b3(m_langCombo);
    QSignalBlocker b4(m_chkSaveLogs);
    QSignalBlocker b5(m_logDirEdit);
    QSignalBlocker b6(m_themeCombo);

    QSettings s;

    // Restore language (apply silently — already active in the app)
    QString savedLang = s.value("language", "en").toString();
    int lidx = m_langCombo->findData(savedLang);
    if (lidx >= 0) m_langCombo->setCurrentIndex(lidx);

    // Restore theme
    QString savedTheme = s.value("theme", "system").toString();
    int tidx = m_themeCombo->findData(savedTheme);
    if (tidx >= 0) m_themeCombo->setCurrentIndex(tidx);

    // Restore log settings
    m_chkSaveLogs->setChecked(s.value("saveLogs", false).toBool());
    m_logDirEdit->setText(s.value("logDir",
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString());
    m_logDirEdit->setEnabled(m_chkSaveLogs->isChecked());
    m_logDirBrowse->setEnabled(m_chkSaveLogs->isChecked());
}

void SettingsDialog::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange)
        retranslateUi();
    QDialog::changeEvent(event);
}

void SettingsDialog::retranslateUi()
{
    setWindowTitle(tr("Settings"));
    m_generalGroup->setTitle(tr("General"));
    m_deletePresets->setText(tr("Delete all presets"));
    m_langLabel->setText(tr("Language:"));
    m_themeLabel->setText(tr("Appearance:"));
    m_themeCombo->setItemText(0, tr("System"));
    m_themeCombo->setItemText(1, tr("Light"));
    m_themeCombo->setItemText(2, tr("Dark"));
    m_logsGroup->setTitle(tr("Flash Logs"));
    m_chkSaveLogs->setText(tr("Save logs to file"));
    m_logDirEdit->setPlaceholderText(tr("Log directory…"));
    m_logDirBrowse->setText(tr("Browse…"));
}

void SettingsDialog::browseLogDir()
{
    QString dir = QFileDialog::getExistingDirectory(this, tr("Select log directory"),
                                                    m_logDirEdit->text());
    if (!dir.isEmpty())
        m_logDirEdit->setText(dir);
}

void SettingsDialog::save()
{
    QSettings s;
    s.setValue("language",   m_langCombo->currentData().toString());
    s.setValue("theme",      m_themeCombo->currentData().toString());
    s.setValue("saveLogs",   m_chkSaveLogs->isChecked());
    s.setValue("logDir",     m_logDirEdit->text().trimmed());
    emit settingsSaved();
}

void SettingsDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    // No widget starts highlighted before the user interacts.
    setFocusPolicy(Qt::StrongFocus);
    setFocus();
}
