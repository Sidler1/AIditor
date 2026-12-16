#pragma once

#include <QHash>
#include <QObject>
#include <QThreadPool>

#include <functional>
#include <optional>
#include <stop_token>

#include "lsp/LspTypes.h"
#include "syntax/SyntaxTree.h"

class LspClient;

// What is known about the code at one position. Each part is missing on its own
// if nothing can tell; an empty list means there are none.
struct StructuredContext {
    // Both need a grammar for the language. Positions are QString indexes.
    std::optional<SyntaxSymbol> scope;             // innermost function or class, if inside of one
    std::optional<QList<SyntaxSymbol>> signatures; // see SyntaxTree::symbols()

    // Both need a running language server.
    std::optional<QList<LspLocation>> references;    // includes the declaration
    std::optional<QList<LspDiagnostic>> diagnostics; // of the whole file
};

struct CodePosition {
    QString path;
    QString languageId; // an id of LanguageRegistry
    QString text;       // of the whole file, lines end with "\n"
    int offset = 0;     // a cursor position in text
};

// Collects the structured context of a position from the syntax tree and the
// language server. Parsing runs on a worker thread, and nothing waits for the
// server; everything else belongs to the thread of the object.
class StructuredContextProvider : public QObject {
    Q_OBJECT

public:
    using Handler = std::function<void(const StructuredContext &context)>;

    explicit StructuredContextProvider(QObject *parent = nullptr);
    ~StructuredContextProvider() override;

    // Calls handler exactly once, never before this call returns. A server that
    // does not answer delays it by the request timeout of the client. Only the
    // destructor drops open requests without a call.
    //
    // The client may be null, in any state, and deleted meanwhile. It only knows
    // files that are open there, and must have been given the same text.
    void request(const CodePosition &position, LspClient *client, Handler handler);

private:
    struct Request {
        CodePosition position;
        Handler handler;
        StructuredContext context;
    };

    void addSyntax(quint64 id);

    QHash<quint64, Request> m_requests; // open ones
    quint64 m_lastId = 0;
    std::stop_source m_stop;
    QThreadPool m_pool;
};
