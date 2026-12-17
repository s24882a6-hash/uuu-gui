#pragma once
#include <QDialog>

class QPlainTextEdit;

class LogDialog : public QDialog
{
    Q_OBJECT
protected:
    void showEvent(QShowEvent* event) override;

public:
    explicit LogDialog(const QString& deviceName, QWidget* parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

public slots:
    void appendLine(const QString& line);
    void setStatus(const QString& status);

private:
    QPlainTextEdit* m_log   = nullptr;
    QString         m_title;
};
