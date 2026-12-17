#pragma once
#include <QProgressBar>

// Flat rounded progress bar drawn by hand: the stylesheet chunk keeps square
// corners and disappears at low percentages (1-2%), so paint it directly with
// a minimum pill width instead.
class ProgressBar : public QProgressBar
{
public:
    explicit ProgressBar(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;
};
