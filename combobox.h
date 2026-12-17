#pragma once
#include <QComboBox>

// QComboBox that always drops its list below the field: the number of visible
// rows is capped to the space left under the combo, so with a long list the
// popup gets a scrollbar instead of flipping above / off-screen.
class ComboBox : public QComboBox
{
public:
    explicit ComboBox(QWidget* parent = nullptr);
    void showPopup() override;
};
