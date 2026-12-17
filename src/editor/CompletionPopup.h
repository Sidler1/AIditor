#pragma once

#include <QListWidget>

#include "lsp/LspTypes.h"

// The list of completions at the caret. A child of the editor's viewport that
// never takes the focus: the editor keeps it and passes the keys on. Labels are
// plain text.
class CompletionPopup : public QListWidget {
    Q_OBJECT

public:
    static constexpr int kVisibleRows = 10;

    explicit CompletionPopup(QWidget *parent);

    // In the order to show them.
    void setItems(const QList<LspCompletionItem> &items);
    // Shows the items whose filter text has the characters of typed in this
    // order, case ignored; those that start with it first. Selects the first one
    // and returns how many there are. Never asks the server.
    int filter(const QString &typed);
    // The selected item, or nullptr.
    const LspCompletionItem *currentCompletion() const;
    // Moves the selection; one step past an end goes to the other end.
    void moveCurrent(int rows);
    // Below the word that starts at wordStart, or above it if there is no room.
    // In the coordinates of the parent.
    void place(const QRect &wordStart);

signals:
    // An item was clicked.
    void chosen();

private:
    QList<LspCompletionItem> m_items;
    int m_rowWidth = 0; // of the widest row
};
