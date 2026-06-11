#pragma once

#include <QWidget>

class QAction;
class QLabel;
class QLineEdit;

// Inline find/replace bar overlaid on the active editor group, below its tab
// bar (Ctrl+F / Ctrl+H). Pure UI: emits requests; MainWindow routes them to
// the current editor and keeps the bar positioned.
class FindBar : public QWidget {
    Q_OBJECT

public:
    explicit FindBar(QWidget *parent = nullptr);

    // Shows the bar; prefills the search field when initialText is non-empty.
    void open(bool withReplace, const QString &initialText = {});
    QString searchTerm() const;
    bool caseSensitive() const;
    bool wholeWord() const;
    bool regex() const;

public slots:
    // current = 1-based index of the active match (0 = not on a match).
    void setMatchCount(int current, int total);

signals:
    void searchChanged(const QString &term, bool caseSensitive, bool wholeWord, bool regex);
    void findRequested(bool backward);
    void replaceRequested(const QString &replacement);
    void replaceAllRequested(const QString &replacement);
    void closeRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void emitSearchChanged();
    // Keeps the match counter glued inside the find field's right end, just
    // before the in-field toggles (IntelliJ-style).
    void positionMatchCounter();

    QLineEdit *m_find;
    QLineEdit *m_replace;
    // Toggles live inside the find field (trailing actions, IntelliJ-style).
    QAction *m_caseAction;
    QAction *m_wholeWordAction;
    QAction *m_regexAction;
    QLabel *m_matches;     // child of the find field, overlaid before the toggles
    QWidget *m_replaceRow; // the replace-row button cluster (field is separate)
};
