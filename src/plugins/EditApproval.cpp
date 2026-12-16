#include "EditApproval.h"

#include <algorithm>
#include <expected>
#include <utility>

namespace {

// Line ends as the editor stores them, so that texts can be compared.
QString normalized(QString text)
{
    text.replace(QLatin1StringView("\r\n"), QLatin1StringView("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    text.replace(QChar(QChar::ParagraphSeparator), QLatin1Char('\n'));
    return text;
}

struct Occurrence {
    qsizetype first = -1;
    bool repeated = false;
};

// Knuth-Morris-Pratt: the time grows only linearly, also for texts a plugin
// picks to be slow. needle must not be empty.
template <typename Sequence>
Occurrence findOccurrence(const Sequence &text, const Sequence &needle)
{
    QList<qsizetype> fallback(needle.size(), 0);
    for (qsizetype i = 1, matched = 0; i < needle.size(); ++i) {
        while (matched > 0 && needle.at(i) != needle.at(matched))
            matched = fallback.at(matched - 1);
        if (needle.at(i) == needle.at(matched))
            ++matched;
        fallback[i] = matched;
    }
    Occurrence found;
    for (qsizetype i = 0, matched = 0; i < text.size(); ++i) {
        while (matched > 0 && text.at(i) != needle.at(matched))
            matched = fallback.at(matched - 1);
        if (text.at(i) == needle.at(matched))
            ++matched;
        if (matched < needle.size())
            continue;
        if (found.first >= 0) {
            found.repeated = true;
            break;
        }
        found.first = i + 1 - needle.size();
        matched = fallback.at(matched - 1);
    }
    return found;
}

QList<QStringView> linesWithoutTrailingSpaces(QStringView text)
{
    QList<QStringView> lines = text.split(QLatin1Char('\n'));
    for (QStringView &line : lines) {
        while (line.endsWith(QLatin1Char(' ')) || line.endsWith(QLatin1Char('\t')))
            line.chop(1);
    }
    return lines;
}

// Replaces oldText, which has to be in the text exactly once (§2.9, point 3):
// first compared exactly, then by whole lines without the spaces at their ends.
std::expected<QString, ToolResult> applyEdit(QString text, const TextEdit &edit)
{
    const QString oldText = normalized(edit.oldText);
    QString newText = normalized(edit.newText);
    const auto ambiguous = [] {
        return std::unexpected(ToolResult::error(
            QStringLiteral("edit_ambiguous"),
            QStringLiteral("\"oldText\" is in the file more than once. Include more lines.")));
    };

    const Occurrence exact = findOccurrence(QStringView(text), QStringView(oldText));
    if (exact.repeated)
        return ambiguous();
    if (exact.first >= 0)
        return text.replace(exact.first, oldText.size(), newText);

    QList<QStringView> wanted = linesWithoutTrailingSpaces(oldText);
    const bool wholeLines = wanted.size() > 1 && wanted.constLast().isEmpty();
    if (wholeLines) // ends with a line break, which is handled below
        wanted.removeLast();
    const Occurrence similar = findOccurrence(linesWithoutTrailingSpaces(text), wanted);
    if (similar.repeated)
        return ambiguous();
    if (similar.first < 0) {
        return std::unexpected(ToolResult::error(
            QStringLiteral("edit_no_match"),
            QStringLiteral("\"oldText\" is not in the file. Read the file again.")));
    }
    const QList<QStringView> lines = QStringView(text).split(QLatin1Char('\n'));
    const QStringView first = lines.at(similar.first);
    const QStringView last = lines.at(similar.first + wanted.size() - 1);
    const qsizetype start = first.data() - text.constData();
    qsizetype end = last.data() + last.size() - text.constData();
    if (wholeLines) {
        if (end < text.size())
            ++end; // the line break belongs to oldText
        else if (newText.endsWith(QLatin1Char('\n')))
            newText.chop(1); // the last line of the file has none
    }
    return text.replace(start, end - start, newText);
}

std::expected<QString, ToolResult> applyEdits(QString text, const QList<TextEdit> &edits)
{
    for (const TextEdit &edit : edits) {
        auto next = applyEdit(std::move(text), edit);
        if (!next)
            return next;
        text = std::move(*next);
    }
    return text;
}

// Files that can change how tools behave (§2.9), compared without case.
bool affectsTools(const QString &path)
{
    static const QStringList files{
        QStringLiteral("AGENTS.md"),      QStringLiteral("CLAUDE.md"),
        QStringLiteral("GEMINI.md"),      QStringLiteral(".mcp.json"),
        QStringLiteral(".gitattributes"), QStringLiteral(".gitmodules")};
    static const QStringList folders{
        QStringLiteral(".aiditor"), QStringLiteral(".agents"),     QStringLiteral(".claude"),
        QStringLiteral(".cursor"),  QStringLiteral(".clinerules"), QStringLiteral(".vscode"),
        QStringLiteral(".zed"),     QStringLiteral(".github")};
    QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (!parts.isEmpty() && files.contains(parts.takeLast(), Qt::CaseInsensitive))
        return true;
    return std::any_of(parts.cbegin(), parts.cend(), [](const QString &part) {
        return folders.contains(part, Qt::CaseInsensitive);
    });
}

} // namespace

EditApproval::EditApproval(EditBuffers *buffers, QObject *parent)
    : QObject(parent)
    , m_buffers(buffers)
{
    m_pool.setMaxThreadCount(1);
}

EditApproval::~EditApproval()
{
    m_pool.waitForDone(); // the worker posts its results to this object
}

void EditApproval::setProjectRoot(const QString &projectRoot)
{
    m_projectRoot = projectRoot;
    ++m_generation;
    m_requests.clear();
    if (std::exchange(m_entries, {}).isEmpty())
        return;
    emit changed();
}

QList<EditApproval::Change> EditApproval::pending() const
{
    QList<Change> changes;
    for (const Entry &entry : m_entries)
        changes.append(entry.change);
    return changes;
}

EditApproval::Entry *EditApproval::find(const QString &path)
{
    const auto it = std::find_if(m_entries.begin(), m_entries.end(),
                                 [&path](const Entry &entry) { return entry.change.path == path; });
    return it == m_entries.end() ? nullptr : &*it;
}

void EditApproval::remove(const QString &path)
{
    if (m_entries.removeIf([&path](const Entry &entry) { return entry.change.path == path; }) > 0)
        emit changed();
}

void EditApproval::setState(const QString &path, State state, bool canUpdate)
{
    if (Entry *entry = find(path)) {
        entry->change.state = state;
        entry->change.canUpdate = canUpdate;
        emit changed();
    }
}

void EditApproval::enqueue(Request request)
{
    m_requests.enqueue(std::move(request));
    startNext();
}

void EditApproval::startNext()
{
    while (!m_busy && !m_requests.isEmpty()) {
        const Work work = m_requests.dequeue()();
        if (!work)
            continue;
        m_busy = true;
        m_pool.start([this, work, generation = m_generation] {
            const Finish finish = work();
            QMetaObject::invokeMethod(
                this,
                [this, finish, generation] {
                    m_busy = false;
                    if (finish && generation == m_generation)
                        finish();
                    startNext();
                },
                Qt::QueuedConnection);
        });
    }
}

void EditApproval::propose(const EditProposal &proposal, Answer answer)
{
    if (!answer)
        answer = [](const ToolResult &) {};
    enqueue([this, proposal, answer]() -> Work {
        const Entry *known = find(proposal.path);
        // Otherwise the change builds on the one that is under review.
        const bool startOver = !known || known->change.state != State::Ready;
        Entry entry;
        if (known)
            entry = *known;
        entry.change.path = proposal.path;
        entry.change.pluginId = proposal.pluginId;
        entry.change.affectsTools = affectsTools(proposal.path);
        entry.absolutePath = proposal.absolutePath;
        if (!known || known->runId != proposal.runId) {
            std::shared_ptr<Entry> before;
            if (known) {
                before = std::make_shared<Entry>(*known);
                before->before.reset(); // one step back is enough
            }
            entry.before = before;
            entry.runId = proposal.runId;
        }
        const std::optional<QString> buffer =
            startOver ? m_buffers->bufferText(proposal.absolutePath) : std::nullopt;

        return [this, proposal, answer, entry, buffer, startOver, isKnown = known != nullptr,
                root = m_projectRoot]() mutable -> Finish {
            const auto fail = [&answer](const ToolResult &error) -> Finish {
                return [answer, error] { answer(error); };
            };
            const bool secret = AssistantTools::mayContainSecrets(proposal.path);
            // Whether oldText matches would tell the plugin what is in a file
            // that read_file refuses to show.
            if (secret && !proposal.content) {
                return fail(ToolResult::error(
                    QStringLiteral("path_refused"),
                    QStringLiteral("\"%1\" may contain secrets.").arg(proposal.path)));
            }

            QList<TextEdit> edits = proposal.edits;
            bool unsaved = false;
            if (startOver) {
                const auto file =
                    AssistantTools::readForReview(root, proposal.path, proposal.absolutePath);
                if (!file)
                    return fail(file.error());
                if (entry.replaced && !proposal.content) {
                    return fail(ToolResult::error(
                        QStringLiteral("edit_no_match"),
                        QStringLiteral("The file has changed since you suggested a complete new "
                                       "text for it. Read it again and send \"content\".")));
                }
                unsaved = buffer && *buffer != normalized(file->text);
                entry.change.newFile = !buffer && !file->exists;
                entry.change.state = State::Ready;
                entry.change.canUpdate = false;
                entry.base = buffer ? *buffer : normalized(file->text);
                entry.result = entry.base;
                edits = std::exchange(entry.edits, {}) + edits; // again, on the new text
            }

            const QString before = entry.result;
            if (proposal.content) {
                entry.result = normalized(*proposal.content);
                entry.replaced = true;
                entry.edits.clear();
            } else {
                auto result = applyEdits(before, edits);
                if (!result) {
                    ToolResult error = result.error();
                    if (unsaved)
                        error.text += QStringLiteral(" It has unsaved changes in the editor.");
                    return fail(error);
                }
                entry.result = std::move(*result);
                entry.edits += edits;
            }
            // An empty new file is a change, although both texts are equal.
            const bool nothingLeft = entry.result == entry.base && !entry.change.newFile;
            const bool noEffect = isKnown ? !startOver && entry.result == before : nothingLeft;
            if (noEffect && !secret) {
                return fail(ToolResult::error(
                    QStringLiteral("invalid_arguments"),
                    QStringLiteral("The change leaves the file as it is.")));
            }
            entry.change.diff = LineDiff::between(entry.base, entry.result);

            return [this, entry, answer, nothingLeft]() mutable {
                const QString path = entry.change.path;
                if (nothingLeft) {
                    remove(path);
                } else {
                    entry.change.revision = ++m_lastRevision;
                    if (Entry *old = find(path))
                        *old = entry;
                    else
                        m_entries.append(entry);
                    emit changed();
                }
                answer(ToolResult::suggested(path));
            };
        };
    });
}

void EditApproval::accept(const QString &path, int revision)
{
    enqueue([this, path, revision]() -> Work {
        const Entry *entry = find(path);
        if (!entry || entry->change.revision != revision || entry->change.state != State::Ready)
            return {};
        const std::optional<QString> buffer = m_buffers->bufferText(entry->absolutePath);
        if (buffer && *buffer != entry->base) {
            setState(path, State::Conflict, !entry->replaced);
            return {};
        }
        AcceptedEdit edit{m_projectRoot, entry->absolutePath,   entry->base,
                          entry->result, entry->change.newFile, {}};

        return [this, path, edit, isOpen = buffer.has_value(),
                canUpdate = !entry->replaced]() mutable -> Finish {
            // Right before the change: the path may lead elsewhere by now.
            const auto file =
                AssistantTools::readForReview(edit.projectRoot, path, edit.absolutePath);
            if (!file)
                return [this, path] { setState(path, State::Blocked); };
            if (!isOpen) {
                if (file->exists == edit.newFile || normalized(file->text) != edit.oldText)
                    return [this, path, canUpdate] { setState(path, State::Conflict, canUpdate); };
                edit.fileContent = file->bytes;
            }
            return [this, path, edit, canUpdate] {
                if (m_buffers->applyEdit(edit)) // compares once more, with the buffer
                    remove(path);
                else
                    setState(path, State::Conflict, canUpdate);
            };
        };
    });
}

void EditApproval::reject(const QString &path)
{
    enqueue([this, path]() -> Work {
        remove(path);
        return {};
    });
}

void EditApproval::discardRun(const QString &runId)
{
    // In the queue, so that suggestions which are still being compared go as well.
    enqueue([this, runId]() -> Work {
        bool found = false;
        for (Entry &entry : m_entries) {
            if (entry.runId != runId)
                continue;
            found = true;
            if (const std::shared_ptr<const Entry> before = entry.before) {
                entry = *before;
                entry.change.revision = ++m_lastRevision;
            }
        }
        m_entries.removeIf([&runId](const Entry &entry) { return entry.runId == runId; });
        if (found)
            emit changed();
        return {};
    });
}

void EditApproval::update(const QString &path)
{
    enqueue([this, path]() -> Work {
        const Entry *known = find(path);
        if (!known || known->change.state != State::Conflict || !known->change.canUpdate)
            return {};
        const std::optional<QString> buffer = m_buffers->bufferText(known->absolutePath);

        return [this, path, entry = *known, buffer, root = m_projectRoot]() mutable -> Finish {
            const auto file = AssistantTools::readForReview(root, path, entry.absolutePath);
            if (!file)
                return [this, path] { setState(path, State::Blocked); };
            entry.base = buffer ? *buffer : normalized(file->text);
            auto result = applyEdits(entry.base, entry.edits);
            if (!result)
                return [this, path] { setState(path, State::Conflict, false); };
            entry.result = std::move(*result);
            if (entry.result == entry.base) // the file already has the change
                return [this, path] { remove(path); };
            entry.change.diff = LineDiff::between(entry.base, entry.result);
            entry.change.state = State::Ready;
            entry.change.canUpdate = false;
            return [this, entry]() mutable {
                if (Entry *old = find(entry.change.path)) {
                    entry.change.revision = ++m_lastRevision;
                    *old = entry;
                    emit changed();
                }
            };
        };
    });
}
