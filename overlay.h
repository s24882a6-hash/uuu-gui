#pragma once
#include <QWidget>
#include <QVector>

class QFrame;
class QLabel;
class QPushButton;
class QScrollArea;

// In-window modal layer: keeps dialogs inside the main window (dimmed scrim +
// rounded card) instead of spawning separate OS windows, so the app behaves
// the same on desktop and on phones/tablets. Supports nested panels (e.g. a
// confirm dialog on top of settings).
class OverlayHost : public QWidget
{
    Q_OBJECT
public:
    explicit OverlayHost(QWidget* parent = nullptr);

    // Show a panel (a QWidget/QDialog laid out as a page). With owned=true the
    // host deletes the panel when it closes; persistent panels (device logs)
    // pass owned=false and stay alive between opens.
    void open(QWidget* panel, bool dismissOnScrim = true, bool owned = true);
    void close();
    bool isOpen() const;
    bool hasBottomSheet() const;
    QWidget* panel() const;

    static OverlayHost* instance();
    static bool anyOpen();

signals:
    void panelClosed(QWidget* panel);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Entry {
        QWidget* panel  = nullptr;
        bool     dismiss = true;
        bool     owned   = true;
    };

    void showTop();
    void layoutCard();

    QVector<Entry> m_stack;
    QFrame*        m_card   = nullptr;
    QFrame*        m_handle = nullptr;
    QLabel*        m_title  = nullptr;
    QPushButton*   m_close  = nullptr;
    QScrollArea*   m_scroll = nullptr;
};

// Small in-window prompts replacing QMessageBox / QInputDialog.
namespace Modal {
void info(const QString& title, const QString& text);
void warning(const QString& title, const QString& text);
bool confirm(const QString& title, const QString& text,
             const QString& yesText = QString(),
             const QString& noText  = QString());
bool promptText(const QString& title, const QString& label,
                bool password, QString& out);
// Custom multi-choice; returns the clicked option index, or -1 for cancel / close.
int choose(const QString& title, const QString& text, const QStringList& options);
}
