#pragma once

#include <QList>
#include <QString>

#include "lsp/LspTypes.h"

class QTextDocument;

// The diagnostics of one text as offsets that follow its changes, so that they
// stay at their place until the server has checked the new text.
class DiagnosticMarks {
public:
    using Severity = LspDiagnostic::Severity; // a smaller value is worse

    struct Mark {
        int start = 0;
        int end = 0; // exclusive, always behind start
        Severity severity = Severity::Error;
        QString text;
    };

    void set(const QTextDocument *document, const QList<LspDiagnostic> &diagnostics);
    // In the text, removed characters at position became added ones.
    void move(int position, int removed, int added);

    bool isEmpty() const
    {
        return m_marks.isEmpty();
    }
    // Ordered by start.
    const QList<Mark> &all() const
    {
        return m_marks;
    }
    // The texts of all marks that contain the character at offset.
    QStringList textsAt(int offset) const;
    // The first mark that starts behind offset, or the very first one.
    const Mark *next(int offset) const;

private:
    QList<Mark> m_marks;
};
