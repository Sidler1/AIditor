#include "ContextBuilder.h"

#include <QDir>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "lsp/LspClient.h"
#include "plugins/PathConfinement.h"

namespace {

using ContextKind = Action::ContextKind;

constexpr qsizetype kBytesPerToken = 4; // an estimate, for any model
constexpr qsizetype kMaxFile = 2 * 1024 * 1024;
constexpr int kSurroundingLines = 50; // on each side

// No list may use up the budget on its own.
constexpr qsizetype kMaxDiagnostics = 20;
constexpr qsizetype kMaxSignatures = 100;
constexpr qsizetype kMaxReferences = 30;
constexpr qsizetype kMaxEntryLength = 200;

// Lines from 0, both included. Empty if to is before from.
struct LineRange {
    int from = 0;
    int to = -1;

    bool isEmpty() const
    {
        return to < from;
    }
    bool contains(int line) const
    {
        return line >= from && line <= to;
    }
    int distanceTo(int line) const
    {
        return line < from ? from - line : qMax(0, line - to);
    }
    LineRange united(LineRange other) const
    {
        return {qMin(from, other.from), qMax(to, other.to)};
    }
    bool operator==(const LineRange &) const = default;
};

class Lines {
public:
    explicit Lines(const QString &text)
        : m_text(text)
    {
        // A line break at the very end only ends the last line.
        for (qsizetype i = text.indexOf(u'\n'); i >= 0 && i + 1 < text.size();
             i = text.indexOf(u'\n', i + 1))
            m_starts.append(i + 1);
    }

    LineRange all() const
    {
        return {0, int(m_starts.size()) - 1};
    }
    int at(qsizetype position) const
    {
        return int(std::ranges::upper_bound(m_starts, position) - m_starts.begin()) - 1;
    }
    qsizetype start(int line) const
    {
        return m_starts.at(line);
    }
    qsizetype end(int line) const // without the line break
    {
        if (line < all().to)
            return start(line + 1) - 1;
        return m_text.endsWith(u'\n') ? m_text.size() - 1 : m_text.size();
    }
    QStringView text(LineRange range) const
    {
        return QStringView(m_text).sliced(start(range.from), end(range.to) - start(range.from));
    }

private:
    const QString &m_text;
    QList<qsizetype> m_starts{0};
};

struct Selected {
    qsizetype start = 0;
    qsizetype end = 0;
    LineRange lines; // the line of the cursor if nothing is selected
    LineRange whole; // lines that are selected from start to end
};

Selected selectedIn(const PackageInput &input, const Lines &lines)
{
    Selected result;
    result.start = qBound(0, input.selectionStart, input.text.size());
    result.end = qBound(result.start, input.selectionEnd, input.text.size());
    // A selection up to a line end does not include the next line.
    result.lines = {lines.at(result.start), lines.at(qMax(result.start, result.end - 1))};
    if (input.context.hasSelection) {
        result.whole = result.lines;
        if (result.start > lines.start(result.lines.from))
            ++result.whole.from;
        if (result.end < lines.end(result.lines.to))
            --result.whole.to;
    }
    return result;
}

ContextPart selectionPart(const PackageInput &input, const Selected &selected, qsizetype number)
{
    QStringView text =
        QStringView(input.text).sliced(selected.start, selected.end - selected.start);
    if (text.endsWith(u'\n'))
        text.chop(1);
    return {.number = int(number),
            .kind = QStringLiteral("selection"),
            .firstLine = selected.lines.from + 1,
            .lastLine = selected.lines.to + 1,
            .text = text.toString()};
}

// In bytes, with the frame and what escaping adds.
qsizetype sizeOf(const ContextPart &part, const PackageInput &input)
{
    const QJsonObject item = PackageBuilder::contextItem(part, input.context);
    return item.value(QStringLiteral("text")).toString().toUtf8().size();
}

qsizetype tokensFor(qsizetype bytes)
{
    return (bytes + kBytesPerToken - 1) / kBytesPerToken;
}

// The largest number up to max that fits, or -1. Expects that less fits better.
template <typename Fits>
int largest(int max, Fits fits)
{
    if (fits(max))
        return max;
    int good = -1;
    int bad = max;
    while (bad - good > 1) {
        const int middle = good + (bad - good) / 2;
        (fits(middle) ? good : bad) = middle;
    }
    return good;
}

QString shortLine(const QString &text)
{
    QString result = text.simplified();
    if (result.size() <= kMaxEntryLength)
        return result;
    result.truncate(result.at(kMaxEntryLength - 1).isHighSurrogate() ? kMaxEntryLength - 1
                                                                     : kMaxEntryLength);
    return result + u'…';
}

// One line of a list.
struct Entry {
    int line = 0; // in the open file; the list is shown in this order
    QString text;
};

QString numbered(int line, const QString &text)
{
    return QStringLiteral("%1: %2").arg(line + 1).arg(text);
}

// Errors first, then the nearest ones.
QList<Entry> diagnosticEntries(const QList<LspDiagnostic> &diagnostics, LineRange near)
{
    using Severity = LspDiagnostic::Severity;
    QList<LspDiagnostic> chosen = diagnostics;
    chosen.removeIf([](const LspDiagnostic &d) { return d.severity > Severity::Warning; });
    std::ranges::sort(chosen, {}, [near](const LspDiagnostic &d) {
        return std::tuple(d.severity, near.distanceTo(d.range.start.line), d.range.start.line,
                          d.range.start.character, d.message);
    });
    QList<Entry> entries;
    for (const LspDiagnostic &d : std::as_const(chosen)) {
        const QString name =
            d.severity == Severity::Error ? QStringLiteral("error: ") : QStringLiteral("warning: ");
        entries.append(
            {d.range.start.line, numbered(d.range.start.line, name + shortLine(d.message))});
    }
    return entries;
}

// The nearest ones first, without those whose code is sent anyway.
QList<Entry> signatureEntries(const QList<SyntaxSymbol> &symbols, const Lines &lines,
                              LineRange sent)
{
    QList<Entry> entries;
    for (const SyntaxSymbol &symbol : symbols) {
        const int line = lines.at(symbol.start);
        if (!sent.contains(line))
            entries.append({line, numbered(line, shortLine(symbol.signature))});
    }
    std::ranges::stable_sort(entries, {},
                             [sent](const Entry &entry) { return sent.distanceTo(entry.line); });
    return entries;
}

// The nearest ones of the open file first, then those in other files of the
// project, without their text: the assistant can read them.
QList<Entry> referenceEntries(const QList<LspLocation> &references, const PackageInput &input,
                              const Lines &lines, LineRange sent)
{
    const QString openFile = QDir::cleanPath(input.context.filePath);
    struct Place {
        bool elsewhere;
        int distance;
        QString path; // in the project
        int line;
    };
    QList<Place> places;
    for (const LspLocation &reference : references) {
        TemplateContext target = input.context;
        target.filePath = reference.path;
        const bool elsewhere = QDir::cleanPath(reference.path) != openFile;
        const QString path = elsewhere ? TemplateRenderer::pathInProject(target)
                                       : TemplateRenderer::shownPath(input.context);
        const int line = reference.range.start.line;
        const bool known = elsewhere || lines.all().contains(line);
        if (path.isEmpty() || !known || (!elsewhere && sent.contains(line)))
            continue;
        places.append({elsewhere, elsewhere ? 0 : sent.distanceTo(line), path, line});
    }
    std::ranges::sort(places, {}, [](const Place &place) {
        return std::tie(place.elsewhere, place.distance, place.path, place.line);
    });

    QList<Entry> entries;
    QSet<QString> seen; // a line can use the name twice
    for (const Place &place : std::as_const(places)) {
        QString text = place.path + u':' + QString::number(place.line + 1);
        if (seen.contains(text))
            continue;
        seen.insert(text);
        if (!place.elsewhere)
            text +=
                QStringLiteral(": ") + shortLine(lines.text({place.line, place.line}).toString());
        // Other files keep their order behind the open one.
        entries.append({place.elsewhere ? lines.all().to + 1 : place.line, text});
    }
    return entries;
}

// What to attach after the local checks.
struct Plan {
    QString problem;
    QList<ContextKind> kinds; // the first one is "ctx-1"
    bool leftOut = false;

    bool needsStructure() const
    {
        return problem.isEmpty() &&
               (kinds.contains(ContextKind::File) || kinds.contains(ContextKind::Surroundings));
    }
};

QString fileProblem(const PackageInput &input)
{
    if (input.text.size() > kMaxFile) {
        return QStringLiteral("The file is too large (%1 of %2 KiB).")
            .arg((input.text.size() + 1023) / 1024)
            .arg(kMaxFile / 1024);
    }
    const TemplateContext &context = input.context;
    if (!context.filePath.isEmpty() && !context.projectRoot.isEmpty() &&
        !PathConfinement::resolve(context.projectRoot, context.filePath))
        return QStringLiteral("The file is outside of the open project.");
    return {};
}

Plan planFor(const PackageInput &input)
{
    Plan plan;
    plan.problem = PackageBuilder::unmetNeed(input);
    if (!plan.problem.isEmpty())
        return plan;
    plan.kinds = TemplateRenderer::render(input.action, input.context).context;
    if (plan.kinds.isEmpty())
        return plan;

    const bool hasSelection = input.context.hasSelection;
    const bool needsNothing = input.action.needs == Action::Needs::Nothing;
    if (const QString problem = fileProblem(input); !problem.isEmpty()) {
        // The free prompt does not depend on the file that happens to be open.
        if (needsNothing && !hasSelection) {
            plan.kinds.clear();
            plan.leftOut = true;
        } else {
            plan.problem = problem;
        }
        return plan;
    }

    if (!plan.kinds.contains(ContextKind::Selection))
        return plan;
    const ContextPart part = selectionPart(input, selectedIn(input, Lines(input.text)), 1);
    if (!needsNothing && part.text.trimmed().isEmpty()) {
        plan.problem = QStringLiteral("The selection contains no text.");
        return plan;
    }
    // Never cut: an edit would then work on half of it.
    const qsizetype tokens = tokensFor(sizeOf(part, input));
    if (tokens > input.action.contextTokens) {
        plan.problem =
            QStringLiteral("The selection is too large for \"%1\" (about %2 of %3 tokens).")
                .arg(input.action.title, QString::number(tokens),
                     QString::number(input.action.contextTokens));
    }
    return plan;
}

// Fills the budget part by part, the most important one first. After the first
// part that had to be cut, nothing less important is added.
class Assembly {
public:
    Assembly(const PackageInput &input, const StructuredContext &structure,
             const QList<ContextKind> &kinds)
        : m_input(input)
        , m_structure(structure)
        , m_lines(input.text)
        , m_selected(selectedIn(input, m_lines))
        , m_room(input.action.contextTokens * kBytesPerToken)
        , m_nextNumber(int(kinds.size()) + 1)
    {
        if (const qsizetype index = kinds.indexOf(ContextKind::Selection); index >= 0) {
            m_selection = selectionPart(input, m_selected, index + 1);
            m_room -= sizeOf(*m_selection, input);
        }
        m_wholeFile = kinds.contains(ContextKind::File);
        if (m_wholeFile || kinds.contains(ContextKind::Surroundings))
            addSurroundings();
    }

    BuiltContext result() const
    {
        BuiltContext built;
        built.reduced = m_cut;
        QList<ContextPart> parts = m_lists;
        if (m_selection)
            parts.prepend(*m_selection);
        if (m_code)
            parts.prepend(*m_code);
        qsizetype bytes = 0;
        for (const ContextPart &part : std::as_const(parts)) {
            built.items.append(PackageBuilder::contextItem(part, m_input.context));
            bytes += sizeOf(part, m_input);
        }
        built.tokens = int(tokensFor(bytes));
        return built;
    }

private:
    // Everything but the selection itself.
    void addSurroundings()
    {
        // Without its selection in the package, the code grows around one line.
        m_anchor = m_selection || !m_input.context.hasSelection
                       ? m_selected.lines
                       : LineRange{m_selected.lines.from, m_selected.lines.from};
        m_scope = m_anchor;
        if (m_structure.scope) {
            const int start = m_structure.scope->start;
            m_scope = m_anchor.united(
                {m_lines.at(start), m_lines.at(start + m_structure.scope->length - 1)});
        }
        if (m_wholeFile && !m_input.context.hasSelection) {
            m_target = m_lines.all();
        } else {
            m_target =
                m_scope.united({qMax(0, m_selected.lines.from - kSurroundingLines),
                                qMin(m_lines.all().to, m_selected.lines.to + kSurroundingLines)});
        }

        if (m_structure.diagnostics) {
            addList(QStringLiteral("diagnostics"),
                    diagnosticEntries(*m_structure.diagnostics, m_selected.lines), kMaxDiagnostics);
        }
        m_window = m_anchor;
        growCode(m_scope);
        if (m_structure.signatures) {
            addList(QStringLiteral("signatures"),
                    signatureEntries(*m_structure.signatures, m_lines, m_window), kMaxSignatures);
        }
        if (m_structure.references) {
            addList(QStringLiteral("references"),
                    referenceEntries(*m_structure.references, m_input, m_lines, m_window),
                    kMaxReferences);
        }
        growCode(m_target);
    }

    void addList(const QString &kind, QList<Entry> entries, qsizetype max)
    {
        if (m_cut || entries.isEmpty())
            return;
        const bool more = entries.size() > max;
        entries = entries.first(qMin(max, entries.size()));
        const auto partWith = [&](int count) {
            QList<Entry> shown = entries.first(count);
            std::ranges::stable_sort(shown, {}, &Entry::line);
            QStringList texts;
            for (const Entry &entry : std::as_const(shown))
                texts.append(entry.text);
            return ContextPart{.number = m_nextNumber,
                               .kind = kind,
                               .firstLine = 1,
                               .lastLine = m_lines.all().to + 1,
                               .reduced = more || count < entries.size(),
                               .text = texts.join(u'\n')};
        };
        const int count = largest(int(entries.size()), [&](int wanted) {
            return sizeOf(partWith(wanted), m_input) <= m_room - codeSize();
        });
        m_cut = count < entries.size();
        if (count <= 0)
            return;
        m_lists.append(partWith(count));
        m_room -= sizeOf(m_lists.constLast(), m_input);
        ++m_nextNumber;
    }

    // Widens the code evenly on both sides, up to the lines of limit.
    void growCode(LineRange limit)
    {
        if (m_cut)
            return;
        const LineRange base = m_window;
        const auto window = [&](int step) {
            return LineRange{qMax(limit.from, base.from - step), qMin(limit.to, base.to + step)};
        };
        const int max = qMax(base.from - limit.from, limit.to - base.to);
        const int step = largest(max, [&](int wanted) {
            const std::optional<ContextPart> part = codeFor(window(wanted));
            // A character has at least one byte, which spares converting a large text.
            return !part || (part->text.size() <= m_room && sizeOf(*part, m_input) <= m_room);
        });
        m_cut = step < max;
        if (step >= 0) {
            m_window = window(step);
            m_code = codeFor(m_window);
        } else if (!m_selection) {
            m_code = partOfLine();
        }
    }

    qsizetype codeSize() const
    {
        return m_code ? sizeOf(*m_code, m_input) : 0;
    }

    ContextPart codePart(LineRange window, const QString &text) const
    {
        const bool whole = window == m_lines.all();
        return {.number = 1,
                .kind = whole ? QStringLiteral("file") : QStringLiteral("surroundings"),
                .firstLine = window.from + 1,
                .lastLine = window.to + 1,
                .reduced = m_wholeFile ? !whole : window != m_target,
                .text = text};
    }

    // The lines as hunks of a diff, without those the selection shows in full.
    // Nothing if no line is left.
    std::optional<ContextPart> codeFor(LineRange window) const
    {
        const LineRange skipped = m_selection ? m_selected.whole : LineRange();
        QList<LineRange> ranges{window};
        if (!skipped.isEmpty())
            ranges = {{window.from, skipped.from - 1}, {skipped.to + 1, window.to}};
        QStringList hunks;
        for (const LineRange range : std::as_const(ranges)) {
            if (!range.isEmpty())
                hunks.append(hunkHeader(range) + u'\n' + m_lines.text(range).toString());
        }
        if (hunks.isEmpty())
            return std::nullopt;
        return codePart(window, hunks.join(u'\n'));
    }

    // As in "git diff", it names the function in which the hunk begins.
    QString hunkHeader(LineRange range) const
    {
        const QString lines =
            QStringLiteral("%1,%2").arg(range.from + 1).arg(range.to - range.from + 1);
        QString header = QStringLiteral("@@ -%1 +%1 @@").arg(lines);
        if (m_structure.scope) {
            const int start = m_structure.scope->start;
            const qsizetype hunk = m_lines.start(range.from);
            if (hunk > start && hunk < start + m_structure.scope->length)
                header += u' ' + shortLine(m_structure.scope->signature);
        }
        return header;
    }

    // For a line that is too long: what is around the cursor.
    std::optional<ContextPart> partOfLine() const
    {
        const LineRange line = {m_anchor.from, m_anchor.from};
        const QString header = hunkHeader(line) + u'\n';
        ContextPart part = codePart(line, header);
        part.reduced = true;
        // A QChar has at most three bytes, and escaping adds at most a third.
        const qsizetype length = (m_room - sizeOf(part, m_input)) / 4;
        if (length <= 0)
            return std::nullopt;
        const qsizetype end = m_lines.end(line.from);
        qsizetype from =
            qMax(m_lines.start(line.from), qMin(m_selected.start - length / 2, end - length));
        qsizetype to = qMin(end, from + length);
        if (from >= to)
            return std::nullopt;
        if (m_input.text.at(from).isLowSurrogate())
            ++from;
        if (to > from && m_input.text.at(to - 1).isHighSurrogate())
            --to;
        part.text += QStringView(m_input.text).sliced(from, to - from);
        return part;
    }

    const PackageInput &m_input;
    const StructuredContext &m_structure;
    const Lines m_lines;
    const Selected m_selected;
    qsizetype m_room;         // in bytes, without m_code, which still grows
    int m_nextNumber;         // of the lists; those before belong to the task
    bool m_wholeFile = false; // asked for
    bool m_cut = false;

    LineRange m_anchor; // where the code starts to grow,
    LineRange m_scope;  // first to the function or class around it
    LineRange m_target; // and at last to all that is wanted
    LineRange m_window; // and how far it got

    std::optional<ContextPart> m_selection;
    std::optional<ContextPart> m_code;
    QList<ContextPart> m_lists;
};

} // namespace

ContextBuilder::ContextBuilder(QObject *parent, std::chrono::milliseconds serverWait)
    : QObject(parent)
    , m_serverWait(serverWait)
{
    m_pool.setMaxThreadCount(1);
}

ContextBuilder::~ContextBuilder()
{
    m_pool.waitForDone(); // the worker posts its result to this object
}

bool ContextBuilder::isUsedBy(const Action &action)
{
    return action.context.contains(ContextKind::Surroundings);
}

QString ContextBuilder::check(const PackageInput &input)
{
    return planFor(input).problem;
}

ContextBuilder::Result ContextBuilder::build(const PackageInput &input,
                                             const StructuredContext &structure)
{
    const Plan plan = planFor(input);
    if (!plan.problem.isEmpty())
        return std::unexpected(plan.problem);
    BuiltContext built = Assembly(input, structure, plan.kinds).result();
    built.reduced = built.reduced || plan.leftOut;
    return built;
}

void ContextBuilder::request(const PackageInput &input, const QString &languageId,
                             LspClient *client, Handler handler)
{
    const quint64 id = ++m_lastId;
    m_handlers.insert(id, std::move(handler));
    m_pool.start([this, id, input, languageId, client = QPointer(client)] {
        if (!planFor(input).needsStructure()) {
            finish(id, build(input, {}));
            return;
        }
        QMetaObject::invokeMethod(
            this, [=, this] { askStructure(id, input, languageId, client); }, Qt::QueuedConnection);
    });
}

void ContextBuilder::askStructure(quint64 id, const PackageInput &input, const QString &languageId,
                                  LspClient *client)
{
    // The server is asked about a name, so skip the indentation.
    qsizetype offset = qBound(0, input.selectionStart, input.text.size());
    const qsizetype end = qMin(input.selectionEnd, input.text.size());
    while (offset < end && input.text.at(offset).isSpace())
        ++offset;
    const CodePosition position{input.context.filePath, languageId, input.text, int(offset)};

    const auto done = std::make_shared<bool>(false);
    const auto use = [this, id, input, done](const StructuredContext &structure) {
        if (!std::exchange(*done, true))
            m_pool.start([=, this] { finish(id, build(input, structure)); });
    };
    m_structure.request(position, client, use);
    if (!client)
        return;
    QTimer::singleShot(m_serverWait, this, [this, position, done, use, client = QPointer(client)] {
        if (*done)
            return;
        m_structure.request(position, nullptr, [=](StructuredContext structure) {
            if (client)
                structure.diagnostics = client->diagnostics(position.path);
            use(structure);
        });
    });
}

void ContextBuilder::finish(quint64 id, const Result &result)
{
    QMetaObject::invokeMethod(
        this, [this, id, result] { m_handlers.take(id)(result); }, Qt::QueuedConnection);
}
