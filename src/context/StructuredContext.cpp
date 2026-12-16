#include "StructuredContext.h"

#include "lsp/LspClient.h"

#include <QPointer>

#include <utility>

namespace {

bool isNameCharacter(const QString &text, qsizetype index)
{
    if (index < 0 || index >= text.size())
        return false;
    const QChar c = text.at(index);
    return c.isLetterOrNumber() || c == u'_' || c.isSurrogate();
}

// Where to ask the server about the name at a cursor, which may also be right
// behind it. Nothing if there is no name.
std::optional<LspPosition> namePosition(const QString &text, qsizetype offset)
{
    if (!isNameCharacter(text, offset) && !isNameCharacter(text, --offset))
        return std::nullopt;
    const QStringView before = QStringView(text).first(offset);
    return LspPosition{int(before.count(u'\n')), int(offset - before.lastIndexOf(u'\n') - 1)};
}

} // namespace

StructuredContextProvider::StructuredContextProvider(QObject *parent)
    : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
}

StructuredContextProvider::~StructuredContextProvider()
{
    m_stop.request_stop();
    m_pool.waitForDone(); // the worker posts its result to this object
}

void StructuredContextProvider::request(const CodePosition &position, LspClient *client,
                                        Handler handler)
{
    const quint64 id = ++m_lastId;
    Request &request = m_requests[id];
    request.position = position;
    request.handler = std::move(handler);
    if (!client) {
        addSyntax(id);
        return;
    }
    const std::optional<LspPosition> name = namePosition(position.text, position.offset);
    if (!name) {
        request.context.diagnostics = client->diagnostics(position.path);
        addSyntax(id);
        return;
    }

    // A deleted client drops its requests without an answer.
    const QMetaObject::Connection clientGone = connect(
        client, &QObject::destroyed, this, [this, id] { addSyntax(id); }, Qt::QueuedConnection);
    client->references(position.path, *name,
                       [self = QPointer(this), client, clientGone,
                        id](const LspResult<QList<LspLocation>> &result) {
                           if (!self)
                               return;
                           disconnect(clientGone);
                           Request &request = self->m_requests[id];
                           if (result)
                               request.context.references = *result;
                           // Read now, since the server may have checked the text meanwhile.
                           request.context.diagnostics = client->diagnostics(request.position.path);
                           self->addSyntax(id);
                       });
}

// The last step: hands the context over when the worker is done.
void StructuredContextProvider::addSyntax(quint64 id)
{
    m_pool.start([this, id, position = m_requests[id].position, stop = m_stop.get_token()] {
        std::optional<SyntaxSymbol> scope;
        std::optional<QList<SyntaxSymbol>> signatures;
        const SyntaxTree tree =
            SyntaxTree::parse(position.languageId, position.text, SyntaxTree(), stop);
        if (!tree.isNull()) {
            scope = tree.enclosingSymbol(position.offset);
            signatures = tree.symbols();
        }
        QMetaObject::invokeMethod(
            this,
            [this, id, scope = std::move(scope), signatures = std::move(signatures)] {
                Request request = m_requests.take(id);
                request.context.scope = scope;
                request.context.signatures = signatures;
                request.handler(request.context);
            },
            Qt::QueuedConnection);
    });
}
