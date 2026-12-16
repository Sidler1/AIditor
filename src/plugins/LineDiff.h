#pragma once

#include <QList>
#include <QString>

// A unified diff of two texts, ready to be shown: every row of the review is
// one line of text plus its entry in lines. No UI; call between() outside the
// UI thread, since it reads both texts in full.
struct LineDiff {
    enum class Kind { Context, Removed, Added, Gap };
    struct Line {
        Kind kind = Kind::Context;
        int oldLine = 0; // from 1; 0 if the line is not in the old text
        int newLine = 0; // from 1; 0 if the line is not in the new text
    };

    QString text;      // the lines, joined with "\n"
    QList<Line> lines; // one per line of text; Gap stands for skipped lines
    int blocks = 0;    // runs of changed lines
    int added = 0;
    int removed = 0;
    bool hiddenCharacters = false; // a line of text has at least one, see markHidden

    static LineDiff between(const QString &oldText, const QString &newText);

    // Draws characters that are invisible or change the order or number of the
    // visible ones as "[U+200B]" (docs/design/ai-actions-and-memory.md §3.7).
    // Tabs stay. Sets *found if there was one.
    static QString markHidden(QStringView text, bool *found = nullptr);
    // Whether markHidden() draws it as a code. True for a line feed.
    static bool isHidden(char32_t c);
};
