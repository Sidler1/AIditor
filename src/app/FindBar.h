#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;
class QToolButton;

// Inline find/replace bar shown above the editor tabs (Ctrl+F / Ctrl+H).
// Pure UI: emits requests; MainWindow routes them to the current editor.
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

private:
    void emitSearchChanged();

    QLineEdit *m_find;
    QLineEdit *m_replace;
    QToolButton *m_caseButton;
    QToolButton *m_wholeWordButton;
    QToolButton *m_regexButton;
    QLabel *m_matches;
    QWidget *m_replaceRow;
};
