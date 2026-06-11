#pragma once

#include <QList>
#include <QWidget>

class QAction;
class QLineEdit;
class QListWidget;

// VSCode-style command palette (Ctrl+Shift+P): a fuzzy-filtered list of every
// menu command; Enter triggers the selected one. A frameless popup over the
// main window. It does not own the actions — the window passes them in.
class CommandPalette : public QWidget
{
    Q_OBJECT

public:
    explicit CommandPalette(QWidget *parent = nullptr);

    // Show the palette populated from these actions (enabled, non-separator,
    // with visible text). Re-filters and focuses the input.
    void showWithCommands(const QList<QAction *> &actions);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void refilter(const QString &query);
    void accept();
    void reposition();

    QLineEdit *m_input;
    QListWidget *m_list;
    QList<QAction *> m_actions;
};
