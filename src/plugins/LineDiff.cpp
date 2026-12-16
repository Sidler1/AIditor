#include "LineDiff.h"

#include <QHash>

#include <algorithm>

namespace {

constexpr qsizetype kContextLines = 3;
// Bounds time and memory of the search. Texts that differ in more lines are
// shown as one large block, which is still correct.
constexpr int kMaxDistance = 2000;

struct Range {
    char32_t first;
    char32_t last;
};

// The list of §3.7, and what QPlainTextEdit takes for a line break: it would
// show one line of a file as two.
constexpr Range kHidden[] = {
    {0x0000, 0x0008},   {0x000A, 0x001F},   {0x007F, 0x009F},   {0x00AD, 0x00AD},
    {0x034F, 0x034F},   {0x061C, 0x061C},   {0x115F, 0x1160},   {0x17B4, 0x17B5},
    {0x180E, 0x180E},   {0x200B, 0x200F},   {0x2028, 0x202E},   {0x2060, 0x2064},
    {0x2066, 0x2069},   {0x3164, 0x3164},   {0xFDD0, 0xFDEF},   {0xFE00, 0xFE0F},
    {0xFEFF, 0xFEFF},   {0xFFA0, 0xFFA0},   {0xE0000, 0xE007F}, {0xE0100, 0xE01EF},
};

// A run of lines that are equal (removed == added), or one change.
struct Step {
    bool equal = false;
    qsizetype removed = 0;
    qsizetype added = 0;
};

void append(QList<Step> &steps, bool equal, qsizetype removed, qsizetype added)
{
    if (removed == 0 && added == 0)
        return;
    if (steps.isEmpty() || steps.constLast().equal != equal)
        steps.append({equal, 0, 0});
    steps.last().removed += removed;
    steps.last().added += added;
}

// Myers, "An O(ND) Difference Algorithm" (1986), greedy variant. Lines are
// given as numbers, equal lines have the same one.
QList<Step> shortestEdit(QList<int>::const_iterator a, int n, QList<int>::const_iterator b, int m)
{
    if (n == 0 || m == 0) {
        QList<Step> steps;
        append(steps, false, n, m);
        return steps;
    }
    const int max = int(std::min<qint64>(qint64(n) + m, kMaxDistance));
    // furthest[k + max + 1]: how far into a one gets on diagonal k.
    QList<int> furthest(2 * max + 3, 0);
    QList<QList<int>> history; // diagonals -d..d before round d
    for (int d = 0; d <= max; ++d) {
        history.append(furthest.sliced(max + 1 - d, 2 * d + 1));
        for (int k = -d; k <= d; k += 2) {
            const int at = k + max + 1;
            const bool down =
                k == -d || (k != d && furthest.at(at - 1) < furthest.at(at + 1));
            int x = down ? furthest.at(at + 1) : furthest.at(at - 1) + 1;
            while (x < n && x - k < m && a[x] == b[x - k])
                ++x;
            furthest[at] = x;
            if (x < n || x - k < m)
                continue;

            // Found: walk back through the rounds.
            QList<Step> reversed;
            int y = x - k;
            for (int round = d; round > 0; --round) {
                const QList<int> &before = history.at(round);
                const int diagonal = x - y;
                const auto reached = [&before, round](int diag) { return before.at(diag + round); };
                const bool wasDown =
                    diagonal == -round ||
                    (diagonal != round && reached(diagonal - 1) < reached(diagonal + 1));
                const int fromX = wasDown ? reached(diagonal + 1) : reached(diagonal - 1);
                const int fromY = fromX - (wasDown ? diagonal + 1 : diagonal - 1);
                const int equal = std::min(x - fromX, y - fromY);
                append(reversed, true, equal, equal);
                append(reversed, false, wasDown ? 0 : 1, wasDown ? 1 : 0);
                x = fromX;
                y = fromY;
            }
            append(reversed, true, x, x);
            std::reverse(reversed.begin(), reversed.end());
            return reversed;
        }
    }
    QList<Step> steps;
    append(steps, false, n, m);
    return steps;
}

QList<Step> compare(const QList<int> &a, const QList<int> &b)
{
    const qsizetype shorter = std::min(a.size(), b.size());
    qsizetype head = 0;
    while (head < shorter && a.at(head) == b.at(head))
        ++head;
    qsizetype tail = 0;
    while (tail < shorter - head && a.at(a.size() - 1 - tail) == b.at(b.size() - 1 - tail))
        ++tail;

    QList<Step> steps;
    append(steps, true, head, head);
    for (const Step &step : shortestEdit(a.cbegin() + head, int(a.size() - head - tail),
                                         b.cbegin() + head, int(b.size() - head - tail)))
        append(steps, step.equal, step.removed, step.added);
    append(steps, true, tail, tail);
    return steps;
}

} // namespace

bool LineDiff::isHidden(char32_t c)
{
    return std::any_of(std::begin(kHidden), std::end(kHidden),
                       [c](Range range) { return c >= range.first && c <= range.last; });
}

QString LineDiff::markHidden(QStringView text, bool *found)
{
    QString result;
    result.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        char32_t c = text.at(i).unicode();
        const bool pair = text.at(i).isHighSurrogate() && i + 1 < text.size() &&
                          text.at(i + 1).isLowSurrogate();
        if (pair)
            c = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));
        if (isHidden(c)) {
            result += QStringLiteral("[U+%1]").arg(QString::number(c, 16).toUpper(), 4,
                                                   QLatin1Char('0'));
            if (found)
                *found = true;
        } else {
            result += text.sliced(i, pair ? 2 : 1);
        }
        if (pair)
            ++i;
    }
    return result;
}

LineDiff LineDiff::between(const QString &oldText, const QString &newText)
{
    // An empty text has no line, so that a new file has nothing removed.
    const auto split = [](QStringView text) {
        return text.isEmpty() ? QList<QStringView>{} : text.split(QLatin1Char('\n'));
    };
    const QList<QStringView> oldLines = split(oldText);
    const QList<QStringView> newLines = split(newText);
    QHash<QStringView, int> numbers;
    const auto number = [&numbers](const QList<QStringView> &lines) {
        QList<int> result;
        result.reserve(lines.size());
        for (const QStringView line : lines) {
            auto known = numbers.constFind(line);
            if (known == numbers.cend())
                known = numbers.insert(line, int(numbers.size()));
            result.append(*known);
        }
        return result;
    };
    const QList<int> a = number(oldLines);
    const QList<int> b = number(newLines);
    const QList<Step> steps = compare(a, b);

    LineDiff diff;
    const auto show = [&diff](Kind kind, QStringView line, qsizetype oldLine, qsizetype newLine) {
        if (!diff.lines.isEmpty())
            diff.text += QLatin1Char('\n');
        diff.text += markHidden(line, &diff.hiddenCharacters);
        diff.lines.append({kind, int(oldLine), int(newLine)});
    };
    qsizetype x = 0;
    qsizetype y = 0;
    for (qsizetype i = 0; i < steps.size(); ++i) {
        const Step &step = steps.at(i);
        if (step.equal) {
            // Context behind the change before and in front of the one after.
            const qsizetype behind = i > 0 ? kContextLines : 0;
            const qsizetype before = i + 1 < steps.size() ? kContextLines : 0;
            const bool gap = step.removed > behind + before;
            for (qsizetype line = 0; line < step.removed; ++line) {
                if (!gap || line < behind || line >= step.removed - before)
                    show(Kind::Context, oldLines.at(x + line), x + line + 1, y + line + 1);
                else if (line == behind && i > 0 && i + 1 < steps.size())
                    show(Kind::Gap, {}, 0, 0);
            }
        } else {
            for (qsizetype line = 0; line < step.removed; ++line)
                show(Kind::Removed, oldLines.at(x + line), x + line + 1, 0);
            for (qsizetype line = 0; line < step.added; ++line)
                show(Kind::Added, newLines.at(y + line), 0, y + line + 1);
            ++diff.blocks;
            diff.removed += int(step.removed);
            diff.added += int(step.added);
        }
        x += step.removed;
        y += step.added;
    }
    return diff;
}
