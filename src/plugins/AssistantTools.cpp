#include "AssistantTools.h"

#include "PathConfinement.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStringConverter>

#include <algorithm>
#include <expected>
#include <limits>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

// From docs/design/ai-actions-and-memory.md §3.3, §4.5 and §4.6.
constexpr qsizetype kMaxArgumentBytes = 256 * 1024;
constexpr qsizetype kMaxReadLines = 2000;
constexpr qsizetype kMaxReadBytes = 64 * 1024;
constexpr qsizetype kMaxListedFiles = 1000;
constexpr qsizetype kMaxMemoryText = 600;
constexpr qsizetype kMaxMemoryReason = 200;
constexpr qsizetype kMaxLabel = 200;
// Not in the design: they bound the work behind a single call.
constexpr qint64 kMaxFileBytes = 8 * 1024 * 1024;
constexpr qsizetype kMaxVisitedEntries = 50'000;
constexpr qsizetype kMaxEditsPerCall = 100;

ToolResult invalid(const QString &text)
{
    return ToolResult::error(QStringLiteral("invalid_arguments"), text);
}

ToolResult refused(const QString &text)
{
    return ToolResult::error(QStringLiteral("path_refused"), text);
}

ToolResult notFound(const QString &path)
{
    return ToolResult::error(QStringLiteral("not_found"),
                             QStringLiteral("There is no file \"%1\".").arg(path));
}

ToolResult limitReached(const QString &text)
{
    return ToolResult::error(QStringLiteral("limit_reached"), text);
}

bool matchesAny(const QString &name, std::initializer_list<QLatin1StringView> candidates)
{
    return std::any_of(candidates.begin(), candidates.end(), [&name](QLatin1StringView other) {
        return name.compare(other, Qt::CaseInsensitive) == 0;
    });
}

// Git runs commands from there (§2.9).
bool isGitFolder(const QString &name)
{
    return matchesAny(name, {QLatin1StringView(".git")});
}

bool isSecretFolder(const QString &name)
{
    return matchesAny(
        name, {QLatin1StringView(".ssh"), QLatin1StringView(".aws"), QLatin1StringView(".gnupg")});
}

// The list of §2.4, compared without case to be on the safe side.
bool isSecretFile(const QString &name)
{
    return matchesAny(name, {QLatin1StringView(".env"), QLatin1StringView("id_rsa"),
                             QLatin1StringView("id_ed25519"), QLatin1StringView(".netrc")}) ||
           name.startsWith(QLatin1StringView(".env."), Qt::CaseInsensitive) ||
           name.endsWith(QLatin1StringView(".pem"), Qt::CaseInsensitive) ||
           name.endsWith(QLatin1StringView(".key"), Qt::CaseInsensitive);
}

bool isSecretPath(const QStringList &components)
{
    return std::any_of(components.cbegin(), components.cend(), isSecretFolder) ||
           (!components.isEmpty() && isSecretFile(components.last()));
}

struct ProjectPath {
    QString absolute; // canonical
    QString relative; // to the canonical root; empty for the root itself

    QStringList components() const
    {
        return relative.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    }
};

std::expected<ProjectPath, ToolResult> resolveInProject(const QString &projectRoot,
                                                        const QString &path)
{
    if (projectRoot.isEmpty())
        return std::unexpected(refused(QStringLiteral("No project is open.")));
    const std::optional<QString> root = PathConfinement::resolve(projectRoot, QStringLiteral("."));
    const std::optional<QString> target = PathConfinement::resolve(projectRoot, path);
    if (!root || !target) {
        return std::unexpected(
            refused(QStringLiteral("The path is outside the project or cannot be used: \"%1\".")
                        .arg(path)));
    }
    const qsizetype prefix = root->endsWith(QLatin1Char('/')) ? root->size() : root->size() + 1;
    ProjectPath result{*target, target->mid(prefix)};
    const QStringList parts = result.components();
    if (std::any_of(parts.cbegin(), parts.cend(), isGitFolder))
        return std::unexpected(refused(QStringLiteral("Paths inside .git are not available.")));
    return result;
}

#ifdef Q_OS_UNIX

// Opens a canonical path one component at a time and follows no link on the
// way. The path was free of links when it was checked, so a link that shows up
// now was put there to lead the unsandboxed host out of the project.
int openWithoutLinks(const QString &canonicalPath, int flags)
{
#ifdef O_PATH
    constexpr int kAccess = O_PATH; // enough to pass through, needs no read right
#else
    constexpr int kAccess = O_RDONLY;
#endif
    constexpr int kFolder = kAccess | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    const QByteArray path = QFile::encodeName(canonicalPath);
    qsizetype start = 1; // behind the leading slash
    int folder = ::open("/", kFolder);
    while (folder >= 0) {
        const qsizetype slash = path.indexOf('/', start);
        const QByteArray name = slash < 0 ? path.mid(start) : path.mid(start, slash - start);
        // O_NONBLOCK: opening a FIFO must not wait for a writer.
        const int next =
            ::openat(folder, name.isEmpty() ? "." : name.constData(),
                     slash < 0 ? flags | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC : kFolder);
        const int error = errno;
        ::close(folder);
        errno = error;
        if (slash < 0)
            return next;
        folder = next;
        start = slash + 1;
    }
    return -1;
}

std::expected<QByteArray, ToolResult> readRegularFile(const ProjectPath &path)
{
    const int fd = openWithoutLinks(path.absolute, O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT || errno == ENOTDIR)
            return std::unexpected(notFound(path.relative));
        return std::unexpected(
            refused(QStringLiteral("\"%1\" cannot be opened.").arg(path.relative)));
    }
    QFile file;
    struct stat info;
    const bool regular = fstat(fd, &info) == 0 && S_ISREG(info.st_mode);
    if (!regular || !file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return std::unexpected(refused(QStringLiteral("\"%1\" is not a file.").arg(path.relative)));
    }
    // Reads one byte more than allowed instead of trusting the size: the file
    // may grow meanwhile, and files in /proc claim to be empty.
    QByteArray bytes = file.read(kMaxFileBytes + 1);
    if (bytes.size() > kMaxFileBytes) {
        return std::unexpected(
            limitReached(QStringLiteral("\"%1\" is larger than 8 MiB.").arg(path.relative)));
    }
    return bytes;
}

struct FolderEntry {
    QString name;
    bool folder = false;
};

// Files and folders, sorted by name; links and special files are left out.
// Takes at most budget entries and lowers it by the number seen.
std::optional<QList<FolderEntry>> readFolder(const QString &canonicalPath, qsizetype &budget)
{
    const int fd = openWithoutLinks(canonicalPath, O_RDONLY | O_DIRECTORY);
    if (fd < 0)
        return std::nullopt;
    DIR *dir = ::fdopendir(fd);
    if (!dir) {
        ::close(fd);
        return std::nullopt;
    }
    QList<FolderEntry> entries;
    while (budget > 0) {
        const dirent *entry = ::readdir(dir);
        if (!entry)
            break;
        const QByteArray raw(entry->d_name);
        if (raw == "." || raw == "..")
            continue;
        --budget;
        struct stat info;
        if (fstatat(fd, entry->d_name, &info, AT_SYMLINK_NOFOLLOW) != 0 ||
            (!S_ISREG(info.st_mode) && !S_ISDIR(info.st_mode)))
            continue;
        const QString name = QFile::decodeName(raw);
        // Such a name could not be read later, or would fake a second line.
        if (QFile::encodeName(name) != raw || std::any_of(name.cbegin(), name.cend(), [](QChar c) {
                return c.category() == QChar::Other_Control;
            }))
            continue;
        entries.append({name, S_ISDIR(info.st_mode)});
    }
    ::closedir(dir);
    std::sort(entries.begin(), entries.end(),
              [](const FolderEntry &a, const FolderEntry &b) { return a.name < b.name; });
    return entries;
}

#else // PathConfinement refuses every path there, so these are never reached.

struct FolderEntry {
    QString name;
    bool folder = false;
};

std::expected<QByteArray, ToolResult> readRegularFile(const ProjectPath &path)
{
    return std::unexpected(notFound(path.relative));
}

std::optional<QList<FolderEntry>> readFolder(const QString &, qsizetype &)
{
    return std::nullopt;
}

#endif

// Remembers only the last star, so a hostile pattern cannot make it explode.
template <typename Pattern, typename Text, typename IsStar, typename Matches>
bool wildcardMatch(const Pattern &pattern, const Text &text, IsStar isStar, Matches matches)
{
    qsizetype p = 0;
    qsizetype t = 0;
    qsizetype star = -1;
    qsizetype starText = 0;
    while (t < text.size()) {
        if (p < pattern.size() && isStar(pattern.at(p))) {
            star = p++;
            starText = t;
        } else if (p < pattern.size() && matches(pattern.at(p), text.at(t))) {
            ++p;
            ++t;
        } else if (star >= 0) {
            p = star + 1;
            t = ++starText;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && isStar(pattern.at(p)))
        ++p;
    return p == pattern.size();
}

// "*" and "?" stay within a name, "**" stands for any number of folders. A
// pattern without a slash is compared with the file name alone.
bool matchesGlob(const QString &glob, const QString &path)
{
    const auto nameMatches = [](const QString &pattern, const QString &name) {
        return wildcardMatch(
            pattern, name, [](QChar c) { return c == QLatin1Char('*'); },
            [](QChar p, QChar c) { return p == QLatin1Char('?') || p == c; });
    };
    if (!glob.contains(QLatin1Char('/')))
        return nameMatches(glob, path.section(QLatin1Char('/'), -1));
    return wildcardMatch(
        glob.split(QLatin1Char('/')), path.split(QLatin1Char('/')),
        [](const QString &part) { return part == QLatin1StringView("**"); }, nameMatches);
}

// §4.4: file content can neither close its frame nor open a new one.
QString escapeFrame(QString text)
{
    static const QRegularExpression re(QStringLiteral("<(?=/?aiditor-)"),
                                       QRegularExpression::CaseInsensitiveOption);
    return text.replace(re, QStringLiteral("&lt;"));
}

QString escapeAttribute(QString text)
{
    for (QChar &c : text) {
        if (c.category() == QChar::Other_Control)
            c = QLatin1Char(' ');
    }
    return text.toHtmlEscaped();
}

// Reads an optional line number; nullopt if it is not a whole number from 1.
std::optional<qint64> lineArgument(const QJsonObject &arguments, const QString &key, qint64 absent)
{
    if (!arguments.contains(key))
        return absent;
    const qint64 line = arguments.value(key).toInteger(0);
    return line >= 1 ? std::optional(line) : std::nullopt;
}

// Same rules as EditorWidget::decodeDiskContent, so that the model sees the
// text its edits will be compared with.
std::expected<QString, ToolResult> decodeText(const QByteArray &bytes, const QString &path)
{
    QByteArrayView encoded = bytes;
    if (encoded.startsWith(QByteArrayView("\xEF\xBB\xBF", 3)))
        encoded = encoded.sliced(3);
    QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    QString text = decoder.decode(encoded);
    if (decoder.hasError() || bytes.contains('\0')) {
        return std::unexpected(
            ToolResult::error(QStringLiteral("not_allowed"),
                              QStringLiteral("\"%1\" is not a UTF-8 text file.").arg(path)));
    }
    text.replace(QLatin1StringView("\r\n"), QLatin1StringView("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

ToolResult readFile(const QString &projectRoot, const QJsonObject &arguments)
{
    const QString requested = arguments.value(QStringLiteral("path")).toString();
    if (requested.isEmpty())
        return invalid(QStringLiteral("\"path\" must be a path relative to the project."));
    const std::optional<qint64> start = lineArgument(arguments, QStringLiteral("startLine"), 1);
    const std::optional<qint64> end =
        lineArgument(arguments, QStringLiteral("endLine"), std::numeric_limits<qint64>::max());
    if (!start || !end || *end < *start) {
        return invalid(QStringLiteral(
            "\"startLine\" and \"endLine\" must be whole numbers from 1, in this order."));
    }

    const auto path = resolveInProject(projectRoot, requested);
    if (!path)
        return path.error();
    if (isSecretPath(path->components()))
        return refused(QStringLiteral("\"%1\" may contain secrets.").arg(path->relative));

    const auto bytes = readRegularFile(*path);
    if (!bytes)
        return bytes.error();
    auto decoded = decodeText(*bytes, path->relative);
    if (!decoded)
        return decoded.error();
    QString text = std::move(*decoded);
    if (text.endsWith(QLatin1Char('\n')))
        text.chop(1);

    const QList<QStringView> lines = QStringView(text).split(QLatin1Char('\n'));
    if (*start > lines.size()) {
        return invalid(QStringLiteral("\"%1\" has only %2 lines.")
                           .arg(path->relative, QString::number(lines.size())));
    }
    const qsizetype wanted = qMin(*end, qint64(lines.size()));
    qsizetype last = *start - 1; // number of the last line taken
    QByteArray taken;
    bool lineCut = false;
    while (last < wanted && last - *start + 1 < kMaxReadLines) {
        QByteArray line = lines.at(last).toUtf8();
        const qsizetype room = kMaxReadBytes - taken.size() - (last >= *start ? 1 : 0);
        if (line.size() > room) {
            if (last >= *start)
                break;
            // A single line over the limit: cut it, but not inside a character.
            qsizetype length = room;
            while (length > 0 && (uchar(line.at(length)) & 0xC0) == 0x80)
                --length;
            line.truncate(length);
            lineCut = true;
        }
        if (last >= *start)
            taken += '\n';
        taken += line;
        ++last;
        if (lineCut)
            break;
    }

    QString result =
        QStringLiteral("<aiditor-context kind=\"file\" path=\"%1\" lines=\"%2-%3\">\n%4\n"
                       "</aiditor-context>")
            .arg(escapeAttribute(path->relative), QString::number(*start), QString::number(last),
                 escapeFrame(QString::fromUtf8(taken)));
    if (lineCut)
        result += QStringLiteral("\nLine %1 is too long and was cut.").arg(last);
    if (last < wanted) {
        result += QStringLiteral("\nCut after line %1 of %2. Continue with startLine %3.")
                      .arg(last)
                      .arg(lines.size())
                      .arg(last + 1);
    }
    return ToolResult::success(QStringLiteral("ok"), result);
}

ToolResult listFiles(const QString &projectRoot, const QJsonObject &arguments,
                     const std::atomic_bool &cancelled)
{
    const QJsonValue folderValue = arguments.value(QStringLiteral("folder"));
    const QJsonValue globValue = arguments.value(QStringLiteral("glob"));
    const QString glob = globValue.toString();
    if ((!folderValue.isUndefined() && !folderValue.isString()) ||
        (!globValue.isUndefined() && !globValue.isString()) || glob.size() > kMaxLabel) {
        return invalid(QStringLiteral(
            "\"folder\" and \"glob\" must be texts, \"glob\" at most 200 characters."));
    }
    const QString requested = folderValue.toString();

    const auto base =
        resolveInProject(projectRoot, requested.isEmpty() ? QStringLiteral(".") : requested);
    if (!base)
        return base.error();
    const QStringList parts = base->components();
    if (std::any_of(parts.cbegin(), parts.cend(), isSecretFolder))
        return refused(QStringLiteral("\"%1\" may contain secrets.").arg(base->relative));

    const auto join = [](const QString &folder, const QString &name) {
        return folder.isEmpty() || folder.endsWith(QLatin1Char('/'))
                   ? folder + name
                   : folder + QLatin1Char('/') + name;
    };
    QStringList found;
    qsizetype budget = kMaxVisitedEntries;
    bool tooMany = false;
    QStringList pending{QString()}; // relative to base, next one last
    while (!pending.isEmpty() && budget > 0 && !tooMany && !cancelled) {
        const QString folder = pending.takeLast();
        const std::optional<QList<FolderEntry>> entries =
            readFolder(folder.isEmpty() ? base->absolute : join(base->absolute, folder), budget);
        if (!entries) {
            if (folder.isEmpty())
                return ToolResult::error(
                    QStringLiteral("not_found"),
                    QStringLiteral("There is no folder \"%1\".").arg(requested));
            continue; // unreadable or gone by now
        }
        QStringList subfolders;
        for (const FolderEntry &entry : *entries) {
            if (isGitFolder(entry.name))
                continue;
            const QString path = join(folder, entry.name);
            if (entry.folder) {
                if (!isSecretFolder(entry.name))
                    subfolders.prepend(path);
            } else if (!isSecretFile(entry.name) && (glob.isEmpty() || matchesGlob(glob, path))) {
                if (found.size() == kMaxListedFiles) {
                    tooMany = true;
                    break;
                }
                found.append(join(base->relative, path));
            }
        }
        pending += subfolders;
    }

    QString text =
        found.isEmpty() ? QStringLiteral("No files found.") : found.join(QLatin1Char('\n'));
    if (tooMany)
        text += QStringLiteral("\nCut after 1000 files. Use \"folder\" or \"glob\" to narrow it.");
    else if (budget <= 0)
        text += QStringLiteral("\nStopped after 50000 entries. Use \"folder\" to narrow it.");
    return ToolResult::success(QStringLiteral("ok"), text);
}

std::expected<EditProposal, ToolResult> proposeEdit(const QString &projectRoot,
                                                    const QJsonObject &arguments)
{
    const QString requested = arguments.value(QStringLiteral("path")).toString();
    if (requested.isEmpty()) {
        return std::unexpected(
            invalid(QStringLiteral("\"path\" must be a path relative to the project.")));
    }
    const QJsonValue content = arguments.value(QStringLiteral("content"));
    const QJsonValue edits = arguments.value(QStringLiteral("edits"));
    if (content.isUndefined() == edits.isUndefined()) {
        return std::unexpected(
            invalid(QStringLiteral("Give exactly one of \"edits\" and \"content\".")));
    }

    EditProposal proposal;
    if (!content.isUndefined()) {
        if (!content.isString())
            return std::unexpected(invalid(QStringLiteral("\"content\" must be a text.")));
        proposal.content = content.toString();
    } else {
        const QJsonArray list = edits.toArray();
        if (list.size() > kMaxEditsPerCall) {
            return std::unexpected(
                limitReached(QStringLiteral("At most 100 edits are possible in one call.")));
        }
        for (const QJsonValue &value : list) {
            const QJsonValue oldText = value[QStringLiteral("oldText")];
            const QJsonValue newText = value[QStringLiteral("newText")];
            if (oldText.toString().isEmpty() || !newText.isString()) {
                return std::unexpected(invalid(QStringLiteral(
                    "Each edit needs a non-empty text \"oldText\" and a text \"newText\".")));
            }
            proposal.edits.append({oldText.toString(), newText.toString()});
        }
        if (proposal.edits.isEmpty())
            return std::unexpected(invalid(QStringLiteral("\"edits\" must be a non-empty list.")));
    }

    const auto path = resolveInProject(projectRoot, requested);
    if (!path)
        return std::unexpected(path.error());
    const QFileInfo target(path->absolute);
    if (target.exists() && !target.isFile()) {
        return std::unexpected(refused(QStringLiteral("\"%1\" is not a file.").arg(requested)));
    }
    if (!target.exists() && !proposal.content)
        return std::unexpected(notFound(path->relative));
    proposal.path = path->relative;
    proposal.absolutePath = path->absolute;
    return proposal;
}

std::expected<MemoryProposal, ToolResult> proposeMemory(MemoryProposal::Operation operation,
                                                        const QJsonObject &arguments)
{
    using Operation = MemoryProposal::Operation;
    MemoryProposal proposal;
    proposal.operation = operation;

    if (operation == Operation::Add) {
        proposal.scope = arguments.value(QStringLiteral("scope")).toString();
        if (proposal.scope != QLatin1StringView("project") &&
            proposal.scope != QLatin1StringView("user")) {
            return std::unexpected(
                invalid(QStringLiteral("\"scope\" must be \"project\" or \"user\".")));
        }
    } else {
        proposal.entryId = arguments.value(QStringLiteral("id")).toString();
        proposal.version = arguments.value(QStringLiteral("version")).toInteger(0);
        if (proposal.entryId.isEmpty() || proposal.entryId.size() > kMaxLabel ||
            proposal.version < 1) {
            return std::unexpected(
                invalid(QStringLiteral("\"id\" and \"version\" must name an existing note.")));
        }
    }
    if (operation != Operation::Archive) {
        proposal.text = arguments.value(QStringLiteral("text")).toString().trimmed();
        if (proposal.text.isEmpty() || proposal.text.toUcs4().size() > kMaxMemoryText) {
            return std::unexpected(
                invalid(QStringLiteral("\"text\" must have 1 to 600 characters.")));
        }
    }
    const QJsonValue reason = arguments.value(QStringLiteral("reason"));
    proposal.reason = reason.toString();
    if (!reason.isString() || proposal.reason.toUcs4().size() > kMaxMemoryReason) {
        return std::unexpected(
            invalid(QStringLiteral("\"reason\" must be a text of at most 200 characters.")));
    }
    return proposal;
}

struct Tool {
    QString permission;
    QStringList arguments;
};

const QHash<QString, Tool> &tools()
{
    static const QHash<QString, Tool> table = {
        {QStringLiteral("read_file"),
         {QStringLiteral("assistant.context"),
          {QStringLiteral("path"), QStringLiteral("startLine"), QStringLiteral("endLine")}}},
        {QStringLiteral("list_files"),
         {QStringLiteral("assistant.context"), {QStringLiteral("folder"), QStringLiteral("glob")}}},
        {QStringLiteral("propose_edit"),
         {QStringLiteral("assistant.edit"),
          {QStringLiteral("path"), QStringLiteral("edits"), QStringLiteral("content")}}},
        {QStringLiteral("memory_add"),
         {QStringLiteral("assistant.memory"),
          {QStringLiteral("text"), QStringLiteral("scope"), QStringLiteral("reason")}}},
        {QStringLiteral("memory_update"),
         {QStringLiteral("assistant.memory"),
          {QStringLiteral("id"), QStringLiteral("version"), QStringLiteral("text"),
           QStringLiteral("reason")}}},
        {QStringLiteral("memory_archive"),
         {QStringLiteral("assistant.memory"),
          {QStringLiteral("id"), QStringLiteral("version"), QStringLiteral("reason")}}},
    };
    return table;
}

} // namespace

QString AssistantTools::requiredPermission(const QString &tool)
{
    return tools().value(tool).permission;
}

bool AssistantTools::mayContainSecrets(const QString &path)
{
    return isSecretPath(path.split(QLatin1Char('/'), Qt::SkipEmptyParts));
}

std::expected<ProjectText, ToolResult> AssistantTools::readForReview(const QString &projectRoot,
                                                                     const QString &path,
                                                                     const QString &absolutePath)
{
    const auto target = resolveInProject(projectRoot, path);
    if (!target)
        return std::unexpected(target.error());
    if (target->absolute != absolutePath) {
        return std::unexpected(
            refused(QStringLiteral("\"%1\" leads to another file than before.").arg(path)));
    }
    const auto bytes = readRegularFile(*target);
    if (!bytes) {
        if (bytes.error().code == QLatin1StringView("not_found"))
            return ProjectText{};
        return std::unexpected(bytes.error());
    }
    auto text = decodeText(*bytes, path);
    if (!text)
        return std::unexpected(text.error());
    return ProjectText{true, *bytes, std::move(*text)};
}

ToolOutcome AssistantTools::run(const QString &projectRoot, const QString &tool,
                                const QJsonObject &arguments, const std::atomic_bool &cancelled)
{
    if (QJsonDocument(arguments).toJson(QJsonDocument::Compact).size() > kMaxArgumentBytes)
        return {limitReached(QStringLiteral("The arguments are larger than 256 KiB.")), {}, {}};
    const QStringList known = tools().value(tool).arguments;
    for (const QString &key : arguments.keys()) {
        if (!known.contains(key)) {
            return {invalid(QStringLiteral("Unknown argument \"%1\".").arg(key.left(kMaxLabel))),
                    {},
                    {}};
        }
    }

    const auto memory = [&arguments](MemoryProposal::Operation operation) -> ToolOutcome {
        auto proposal = proposeMemory(operation, arguments);
        if (!proposal)
            return {proposal.error(), {}, {}};
        return {{}, {}, std::move(*proposal)};
    };
    if (tool == QLatin1StringView("read_file"))
        return {readFile(projectRoot, arguments), {}, {}};
    if (tool == QLatin1StringView("list_files"))
        return {listFiles(projectRoot, arguments, cancelled), {}, {}};
    if (tool == QLatin1StringView("propose_edit")) {
        auto proposal = proposeEdit(projectRoot, arguments);
        if (!proposal)
            return {proposal.error(), {}, {}};
        return {{}, std::move(*proposal), {}};
    }
    if (tool == QLatin1StringView("memory_add"))
        return memory(MemoryProposal::Operation::Add);
    if (tool == QLatin1StringView("memory_update"))
        return memory(MemoryProposal::Operation::Update);
    if (tool == QLatin1StringView("memory_archive"))
        return memory(MemoryProposal::Operation::Archive);
    return {
        ToolResult::error(QStringLiteral("not_allowed"), QStringLiteral("Unknown tool.")), {}, {}};
}
