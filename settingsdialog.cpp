#include "settingsdialog.h"
#include "combobox.h"
#include "overlay.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include "filebrowser.h"
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Settings"));
    setupUi();
    loadFromSettings();
}

void SettingsDialog::setupUi()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);

    // --- General ---
    m_generalSection = new QWidget(this);
    auto* generalLayout = new QVBoxLayout(m_generalSection);
    generalLayout->setContentsMargins(0, 0, 0, 0);
    generalLayout->setSpacing(10);

    m_generalTitle = new QLabel(tr("General"), m_generalSection);
    m_generalTitle->setObjectName("modalSectionTitle");
    generalLayout->addWidget(m_generalTitle);

    auto* otherLayout = new QFormLayout;
    otherLayout->setContentsMargins(0, 0, 0, 0);
    otherLayout->setSpacing(10);
    otherLayout->setRowWrapPolicy(QFormLayout::WrapAllRows);
    otherLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    m_langCombo = new ComboBox(m_generalSection);
    m_langCombo->addItem("English", "en");
    m_langCombo->addItem("Русский", "ru");
    m_langLabel = new QLabel(tr("Language:"), m_generalSection);
    otherLayout->addRow(m_langLabel, m_langCombo);

    m_themeCombo = new ComboBox(m_generalSection);
    m_themeCombo->addItem(tr("System"),  "system");
    m_themeCombo->addItem(tr("Light"),   "light");
    m_themeCombo->addItem(tr("Dark"),    "dark");
    m_themeLabel = new QLabel(tr("Appearance:"), m_generalSection);
    otherLayout->addRow(m_themeLabel, m_themeCombo);

    generalLayout->addLayout(otherLayout);
    root->addWidget(m_generalSection);

    // --- Flash Logs ---
    m_logsSection = new QWidget(this);
    auto* logsLayout = new QVBoxLayout(m_logsSection);
    logsLayout->setContentsMargins(0, 0, 0, 0);
    logsLayout->setSpacing(10);

    m_logsTitle = new QLabel(tr("Flash Logs"), m_logsSection);
    m_logsTitle->setObjectName("modalSectionTitle");
    logsLayout->addWidget(m_logsTitle);

    m_chkSaveLogs = new QCheckBox(tr("Save logs to file"), m_logsSection);
    logsLayout->addWidget(m_chkSaveLogs);

    auto* dirRow   = new QHBoxLayout;
    dirRow->setContentsMargins(0, 0, 0, 0);
    dirRow->setSpacing(8);
    m_logDirEdit   = new QLineEdit(m_logsSection);
    m_logDirEdit->setPlaceholderText(tr("Log directory…"));
    m_logDirBrowse = new QPushButton(tr("Browse…"), m_logsSection);
    dirRow->addWidget(m_logDirEdit, 1);
    dirRow->addWidget(m_logDirBrowse);
    logsLayout->addLayout(dirRow);
    root->addWidget(m_logsSection);

    m_deletePresets = new QPushButton(tr("Delete all presets"), this);
    connect(m_deletePresets, &QPushButton::clicked, this, [this]() {
        if (!Modal::confirm(tr("Delete all presets"),
                tr("Delete all saved firmware presets?")))
            return;
        emit deletePresetsRequested();
        m_deletePresets->setEnabled(false);
    });

    root->addSpacing(4);
    root->addWidget(m_deletePresets, 0, Qt::AlignLeft);
    root->addStretch();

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
    m_generalTitle->setText(tr("General"));
    m_deletePresets->setText(tr("Delete all presets"));
    m_langLabel->setText(tr("Language:"));
    m_themeLabel->setText(tr("Appearance:"));
    m_themeCombo->setItemText(0, tr("System"));
    m_themeCombo->setItemText(1, tr("Light"));
    m_themeCombo->setItemText(2, tr("Dark"));
    m_logsTitle->setText(tr("Flash Logs"));
    m_chkSaveLogs->setText(tr("Save logs to file"));
    m_logDirEdit->setPlaceholderText(tr("Log directory…"));
    m_logDirBrowse->setText(tr("Browse…"));
}

void SettingsDialog::browseLogDir()
{
    QString dir = FileBrowser::getExistingDirectory(this, tr("Select log directory"),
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
