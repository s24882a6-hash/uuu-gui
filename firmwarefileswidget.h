#pragma once

#include "firmwarepreset.h"
#include <QWidget>

class QLabel;
class ElidedFileLabel;

class FirmwareFilesWidget : public QWidget
{
    Q_OBJECT
public:
    explicit FirmwareFilesWidget(QWidget* parent = nullptr);
    void setPreset(const FirmwarePreset* preset);

protected:
    void changeEvent(QEvent* event) override;

private:
    void refresh();
    FirmwarePreset m_preset;
    bool m_hasPreset = false;
    QWidget* m_rows[3];
    QLabel* m_captions[3];
    ElidedFileLabel* m_names[3];
};
