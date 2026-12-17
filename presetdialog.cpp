#include "presetdialog.h"
#include <QUuid>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QRadioButton>
#include <QPushButton>
#include <QLabel>
#include <QSpinBox>
#include "filebrowser.h"
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QDateTime>
#include <QRegularExpression>

PresetDialog::PresetDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("New Firmware Preset"));
    setupUi();
    onTypeChanged();
    validate();
}

PresetDialog::PresetDialog(const FirmwarePreset& preset, QWidget* parent)
    : QDialog(parent)
    , m_editId(preset.id)
{
    setWindowTitle(tr("Edit Firmware Preset"));
    setupUi();
    populate(preset);
    onTypeChanged();
    validate();
}

void PresetDialog::setupUi()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    // --- Name ---
    auto* formLayout = new QFormLayout;
    formLayout->setSpacing(10);
    formLayout->setRowWrapPolicy(QFormLayout::WrapAllRows);
    formLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_nameForm = formLayout;
    m_name = new QLineEdit(this);
    m_name->setPlaceholderText(tr("Leave empty for automatic name"));
    formLayout->addRow(tr("Preset name:"), m_name);
    root->addLayout(formLayout);

    // --- Type ---
    auto* typeSection = new QWidget(this);
    auto* typeVBox  = new QVBoxLayout(typeSection);
    typeVBox->setContentsMargins(0, 0, 0, 0);
    typeVBox->setSpacing(8);
    auto* typeTitle = new QLabel(tr("Flash type"), typeSection);
    typeTitle->setObjectName("modalSectionTitle");
    typeVBox->addWidget(typeTitle);
    m_rdSimple  = new QRadioButton(tr("Simple boot (file.bin)"), typeSection);
    m_rdEmmc    = new QRadioButton(tr("Full eMMC (bootloader + image.wic)"), typeSection);
    m_rdEmmc4g  = new QRadioButton(tr("Full eMMC + 4G (4G boot + eMMC)"), typeSection);
    m_rdSimple->setToolTip(QStringLiteral("uuu <file.bin>"));
    m_rdEmmc->setToolTip(QStringLiteral("uuu -b emmc_all <bootloader> <image.wic>"));
    m_rdEmmc4g->setToolTip(QStringLiteral("uuu <4g.bin> → uuu -b emmc_all <bootloader> <image.wic>"));
    m_rdEmmc4g->setChecked(true);
    typeVBox->addWidget(m_rdSimple);
    typeVBox->addWidget(m_rdEmmc);
    typeVBox->addWidget(m_rdEmmc4g);
    root->addWidget(typeSection);

    // --- Paths ---
    auto* pathSection = new QWidget(this);
    auto* pathVBox = new QVBoxLayout(pathSection);
    pathVBox->setContentsMargins(0, 0, 0, 0);
    pathVBox->setSpacing(10);
    auto* pathTitle = new QLabel(tr("Files"), pathSection);
    pathTitle->setObjectName("modalSectionTitle");
    pathVBox->addWidget(pathTitle);

    auto* pathLayout = new QFormLayout;
    m_pathForm = pathLayout;
    pathLayout->setContentsMargins(0, 0, 0, 0);
    pathLayout->setSpacing(10);
    pathLayout->setRowWrapPolicy(QFormLayout::WrapAllRows);
    pathLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    m_lblBin4g = new QLabel(tr("USB boot image (.bin):"), pathSection);
    auto* bin4gRow = new QHBoxLayout;
    bin4gRow->setContentsMargins(0, 0, 0, 0);
    bin4gRow->setSpacing(8);
    m_bin4gPath    = new QLineEdit(pathSection);
    m_bin4gPath->setPlaceholderText("path/to/imx-boot_4G.bin");
    m_btnBin4g     = new QPushButton(tr("Browse…"), pathSection);
    bin4gRow->addWidget(m_bin4gPath, /*stretch*/ 1);
    bin4gRow->addWidget(m_btnBin4g);
    pathLayout->addRow(m_lblBin4g, bin4gRow);

    m_lblBin = new QLabel(tr("Boot file (.bin / .imx):"), pathSection);
    auto* binRow   = new QHBoxLayout;
    binRow->setContentsMargins(0, 0, 0, 0);
    binRow->setSpacing(8);
    m_binPath      = new QLineEdit(pathSection);
    m_binPath->setPlaceholderText("path/to/imx-boot.bin");
    m_btnBin       = new QPushButton(tr("Browse…"), pathSection);
    binRow->addWidget(m_binPath, /*stretch*/ 1);
    binRow->addWidget(m_btnBin);
    pathLayout->addRow(m_lblBin, binRow);

    m_lblWic = new QLabel(tr("Image file (.wic):"), pathSection);
    auto* wicRow   = new QHBoxLayout;
    wicRow->setContentsMargins(0, 0, 0, 0);
    wicRow->setSpacing(8);
    m_wicPath      = new QLineEdit(pathSection);
    m_wicPath->setPlaceholderText("path/to/image.wic");
    m_btnWic       = new QPushButton(tr("Browse…"), pathSection);
    wicRow->addWidget(m_wicPath, /*stretch*/ 1);
    wicRow->addWidget(m_btnWic);
    pathLayout->addRow(m_lblWic, wicRow);

    m_lblDelay = new QLabel(tr("Delay between phases (s):"), pathSection);
    m_spinDelay = new QSpinBox(pathSection);
    m_spinDelay->setRange(1, 30);
    m_spinDelay->setValue(2);
    m_spinDelay->setToolTip(tr("Seconds to wait after Phase 1 before starting Phase 2.\n"
                               "Increase to 5–10 if device doesn't re-enumerate in time."));
    pathLayout->addRow(m_lblDelay, m_spinDelay);

    pathVBox->addLayout(pathLayout);
    root->addWidget(pathSection);

    // --- Buttons ---
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_btnOk     = buttons->button(QDialogButtonBox::Ok);
    m_btnCancel = buttons->button(QDialogButtonBox::Cancel);
    m_btnOk->setText(QObject::tr("OK"));
    m_btnCancel->setText(QObject::tr("Cancel"));
    root->addWidget(buttons);

    // --- Connections ---
    connect(m_rdSimple,  &QRadioButton::toggled, this, &PresetDialog::onTypeChanged);
    connect(m_rdEmmc,    &QRadioButton::toggled, this, &PresetDialog::onTypeChanged);
    connect(m_rdEmmc4g,  &QRadioButton::toggled, this, &PresetDialog::onTypeChanged);

    auto browseFile = [this](QLineEdit* field, const QString& title,
                             const QStringList& filters) {
        return [this, field, title, filters]() {
            QString path = FileBrowser::getOpenFileName(this, title, field->text(), filters);
            if (!path.isEmpty()) field->setText(path);
        };
    };
    const QStringList bootFilters = {QStringLiteral("*.bin"), QStringLiteral("*.imx")};
    const QStringList imageFilters = {QStringLiteral("*.wic"), QStringLiteral("*.wic.zst"),
                                      QStringLiteral("*.zst"), QStringLiteral("*.bz2"),
                                      QStringLiteral("*.gz")};
    connect(m_btnBin4g, &QPushButton::clicked, this,
            browseFile(m_bin4gPath, tr("Select 4G init file"), bootFilters));
    connect(m_btnBin,   &QPushButton::clicked, this,
            browseFile(m_binPath,   tr("Select boot file"), bootFilters));
    connect(m_btnWic,   &QPushButton::clicked, this,
            browseFile(m_wicPath,   tr("Select image file"), imageFilters));
    connect(m_name,      &QLineEdit::textChanged, this, &PresetDialog::validate);
    connect(m_bin4gPath, &QLineEdit::textChanged, this, &PresetDialog::validate);
    connect(m_binPath,   &QLineEdit::textChanged, this, &PresetDialog::validate);
    connect(m_wicPath,   &QLineEdit::textChanged, this, &PresetDialog::validate);
    connect(buttons,    &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons,    &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void PresetDialog::populate(const FirmwarePreset& p)
{
    m_name->setText(p.name);
    m_bin4gPath->setText(p.bin4gPath);
    m_binPath->setText(p.binPath);
    m_wicPath->setText(p.wicPath);
    m_spinDelay->setValue(p.phaseDelay);
    if (p.type == FirmwarePreset::Type::EmmcAll4G)
        m_rdEmmc4g->setChecked(true);
    else if (p.type == FirmwarePreset::Type::EmmcAll)
        m_rdEmmc->setChecked(true);
    else
        m_rdSimple->setChecked(true);
}

void PresetDialog::onTypeChanged()
{
    bool emmc   = m_rdEmmc->isChecked();
    bool emmc4g = m_rdEmmc4g->isChecked();
    bool needWic    = emmc || emmc4g;
    bool needBin4g  = emmc4g;

    m_lblBin4g->setVisible(needBin4g);
    m_bin4gPath->setVisible(needBin4g);
    m_btnBin4g->setVisible(needBin4g);

    m_lblWic->setVisible(needWic);
    m_wicPath->setVisible(needWic);
    m_btnWic->setVisible(needWic);

    m_lblDelay->setVisible(needBin4g);
    m_spinDelay->setVisible(needBin4g);

    m_lblBin->setText((emmc || emmc4g)
        ? tr("Bootloader (.bin / .imx):")
        : tr("Boot file (.bin / .imx):"));

    validate();
}

void PresetDialog::validate()
{
    if (!m_btnOk) return;
    auto exists = [](QLineEdit* e){ const QString t = e->text().trimmed(); return !t.isEmpty() && QFileInfo::exists(t); };

    bool ok = exists(m_binPath);

    if (m_rdEmmc->isChecked())
        ok = ok && exists(m_wicPath);
    else if (m_rdEmmc4g->isChecked())
        ok = ok && exists(m_bin4gPath) && exists(m_wicPath);

    const QString suggestion = autoName();
    m_name->setPlaceholderText(suggestion.isEmpty()
        ? tr("Leave empty for automatic name")
        : tr("Auto: %1").arg(suggestion));

    m_btnOk->setEnabled(ok);
}

QString PresetDialog::autoName() const
{
    // Name after the main payload: the .wic image for eMMC types,
    // otherwise the boot file.
    const QString mainPath = (m_rdEmmc->isChecked() || m_rdEmmc4g->isChecked())
        ? m_wicPath->text().trimmed()
        : m_binPath->text().trimmed();
    if (mainPath.isEmpty())
        return {};

    QString base = QFileInfo(mainPath).completeBaseName();
    base.remove(QRegularExpression("\\.(rootfs|wic)$"));
    if (base.isEmpty())
        return {};

    QString suffix;
    if (m_rdEmmc4g->isChecked())
        suffix = tr("eMMC + 4G");
    else if (m_rdEmmc->isChecked())
        suffix = tr("eMMC");
    else
        suffix = tr("Simple boot");
    return QStringLiteral("%1 (%2)").arg(base, suffix);
}

FirmwarePreset PresetDialog::preset() const
{
    FirmwarePreset p;
    p.id       = m_editId.isEmpty()
                     ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                     : m_editId;
    p.name     = m_name->text().trimmed();
    if (p.name.isEmpty()) {
        p.name = autoName();
        if (p.name.isEmpty())
            p.name = tr("Preset %1").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm"));
    }
    p.bin4gPath  = m_bin4gPath->text().trimmed();
    p.binPath    = m_binPath->text().trimmed();
    p.wicPath    = m_wicPath->text().trimmed();
    p.phaseDelay = m_spinDelay->value();
    if (m_rdEmmc4g->isChecked())
        p.type = FirmwarePreset::Type::EmmcAll4G;
    else if (m_rdEmmc->isChecked())
        p.type = FirmwarePreset::Type::EmmcAll;
    else
        p.type = FirmwarePreset::Type::SimpleBin;
    return p;
}

QSize PresetDialog::sizeHint() const
{
    // Desktop modal card is a bit wider than the natural form width.
    QSize s = QDialog::sizeHint();
    s.setWidth(qMax(s.width(), 620));
    return s;
}

void PresetDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    // No widget starts highlighted before the user interacts.
    setFocusPolicy(Qt::StrongFocus);
    setFocus();
}
