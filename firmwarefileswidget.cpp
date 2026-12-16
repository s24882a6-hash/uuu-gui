#include "firmwarefileswidget.h"

#include <QEvent>
#include <QFileInfo>
#include <QLabel>
#include <QResizeEvent>
#include <QVBoxLayout>

class ElidedFileLabel : public QLabel
{
public:
    explicit ElidedFileLabel(QWidget* parent) : QLabel(parent)
    {
        setObjectName("fileName");
        setTextFormat(Qt::PlainText);
        setMinimumWidth(0);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setTextInteractionFlags(Qt::TextSelectableByMouse);
    }

    void setFile(const QString& path, const QString& emptyText)
    {
        const QFileInfo file(path);
        m_name = path.isEmpty() ? emptyText : file.fileName();
        setToolTip(path.isEmpty() ? emptyText : file.absoluteFilePath());
        setAccessibleName(m_name);
        QPalette colors = parentWidget()->palette();
        if (!file.isFile()) colors.setColor(QPalette::WindowText, Qt::red);
        setPalette(colors);
        updateText();
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        updateText();
    }

private:
    void updateText()
    {
        setText(fontMetrics().elidedText(m_name, Qt::ElideMiddle, contentsRect().width()));
    }
    QString m_name;
};

FirmwareFilesWidget::FirmwareFilesWidget(QWidget* parent) : QWidget(parent)
{
    setObjectName("firmwareFiles");
    setMinimumWidth(0);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 6, 0, 0);
    layout->setSpacing(10);
    for (int i = 0; i < 3; ++i) {
        m_rows[i] = new QWidget(this);
        auto* row = new QVBoxLayout(m_rows[i]);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(2);
        m_captions[i] = new QLabel(m_rows[i]);
        m_captions[i]->setObjectName("fileCaption");
        m_captions[i]->setForegroundRole(QPalette::WindowText);
        QFont captionFont = m_captions[i]->font();
        captionFont.setPointSize(qMax(captionFont.pointSize() - 1, 7));
        m_captions[i]->setFont(captionFont);
        m_names[i] = new ElidedFileLabel(m_rows[i]);
        row->addWidget(m_captions[i]);
        row->addWidget(m_names[i]);
        layout->addWidget(m_rows[i]);
    }
    hide();
}

void FirmwareFilesWidget::setPreset(const FirmwarePreset* preset)
{
    m_hasPreset = preset != nullptr;
    if (preset) m_preset = *preset;
    refresh();
}

void FirmwareFilesWidget::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange || event->type() == QEvent::PaletteChange
        || event->type() == QEvent::StyleChange)
        refresh();
}

void FirmwareFilesWidget::refresh()
{
    if (!m_hasPreset) {
        hide();
        return;
    }
    QList<QPair<QString, QString>> files;
    if (m_preset.type == FirmwarePreset::Type::EmmcAll4G)
        files.append({tr("USB boot image"), m_preset.bin4gPath});
    files.append({m_preset.type == FirmwarePreset::Type::SimpleBin ? tr("Boot image") : tr("Bootloader"),
                  m_preset.binPath});
    if (m_preset.type != FirmwarePreset::Type::SimpleBin)
        files.append({tr("System image"), m_preset.wicPath});

    for (int i = 0; i < 3; ++i) {
        m_rows[i]->setVisible(i < files.size());
        if (i < files.size()) {
            m_captions[i]->setText(files[i].first);
            m_names[i]->setFile(files[i].second, tr("Not specified"));
        }
    }
    show();
}
