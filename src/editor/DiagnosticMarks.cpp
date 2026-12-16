#include "DiagnosticMarks.h"

#include "TextPositions.h"

#include <QTextBlock>
#include <QTextDocument>

#include <algorithm>

namespace {

// Each one costs a little per key, and nobody reads that many.
constexpr qsizetype kMaxMarks = 2000;

QString describe(const LspDiagnostic &diagnostic)
{
    QStringList origin{diagnostic.source, diagnostic.code};
    origin.removeAll(QString());
    if (origin.isEmpty())
        return diagnostic.message;
    // Behind the first line; notes about other places may follow.
    QString text = diagnostic.message;
    const qsizetype lineEnd = text.indexOf(QLatin1Char('\n'));
    return text.insert(lineEnd < 0 ? text.size() : lineEnd,
                       QStringLiteral(" (%1)").arg(origin.join(QLatin1Char(' '))));
}

} // namespace

void DiagnosticMarks::set(const QTextDocument *document, const QList<LspDiagnostic> &diagnostics)
{
    m_marks.clear();
    for (const LspDiagnostic &diagnostic :
         diagnostics.first(std::min(diagnostics.size(), kMaxMarks))) {
        int start = TextPositions::toOffset(document, diagnostic.range.start);
        int end = TextPositions::toOffset(document, diagnostic.range.end);
        if (end <= start) {
            // An empty range still needs a character to be seen at: the next one,
            // or the last one of the line.
            const QTextBlock block = document->findBlock(start);
            if (start > block.position() && start == block.position() + block.length() - 1)
                --start;
            end = start + 1;
        }
        m_marks.append({start, end, diagnostic.severity, describe(diagnostic)});
    }
    std::ranges::stable_sort(m_marks, {}, &Mark::start);
}

void DiagnosticMarks::move(int position, int removed, int added)
{
    const int end = position + removed;
    const int shift = added - removed;
    m_marks.removeIf(
        [&](const Mark &mark) { return removed > 0 && mark.start >= position && mark.end <= end; });
    for (Mark &mark : m_marks) {
        if (mark.start >= end)
            mark.start += shift;
        else if (mark.start > position) // its beginning is gone
            mark.start = position + added;
        if (mark.end >= end && mark.end > position)
            mark.end += shift;
        else if (mark.end > position) // its end is gone
            mark.end = position;
    }
}

QStringList DiagnosticMarks::textsAt(int offset) const
{
    QStringList texts;
    for (const Mark &mark : m_marks) {
        if (mark.start > offset)
            break;
        if (offset < mark.end)
            texts.append(mark.text);
    }
    return texts;
}

const DiagnosticMarks::Mark *DiagnosticMarks::next(int offset) const
{
    if (m_marks.isEmpty())
        return nullptr;
    const auto it = std::ranges::upper_bound(m_marks, offset, {}, &Mark::start);
    return it == m_marks.cend() ? &m_marks.constFirst() : &*it;
}
