#pragma once

#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QThreadPool>

#include <chrono>
#include <expected>
#include <functional>

#include "PackageBuilder.h"
#include "context/StructuredContext.h"

struct BuiltContext {
    QJsonArray items;     // for PackageInput::builtContext
    int tokens = 0;       // estimated, never more than Action::contextTokens
    bool reduced = false; // something did not fit
};

// Chooses what a run sends about the open file, by fixed rules and within the
// budget of the action. The rules and the order in which parts are left out:
// docs/features/ai-actions.md, "Context within a budget".
//
// Works only when asked, on a worker thread, and reads no memory of the AI.
class ContextBuilder : public QObject {
    Q_OBJECT

public:
    // Otherwise the reason why the run cannot be sent, for the user.
    using Result = std::expected<BuiltContext, QString>;
    using Handler = std::function<void(const Result &result)>;

    // Without an answer of the language server in this time, it goes on without.
    static constexpr std::chrono::milliseconds kServerWait{2000};

    explicit ContextBuilder(QObject *parent = nullptr,
                            std::chrono::milliseconds serverWait = kServerWait);
    ~ContextBuilder() override;

    // Calls handler exactly once, on the thread of this object and never before
    // this call returns. Only the destructor drops open requests without a call.
    // For languageId and client see StructuredContextProvider::request().
    void request(const PackageInput &input, const QString &languageId, LspClient *client,
                 Handler handler);

    // The same with a known structure, whose parts may all be missing. Equal
    // arguments give equal results. Takes time for a large file.
    static Result build(const PackageInput &input, const StructuredContext &structure);

    // Whether a run of this action gets its context from here: if it lists
    // "surroundings". With "file" it gets the whole file, see PackageBuilder.
    static bool isUsedBy(const Action &action);

    // The local checks: why this cannot be sent; empty if it can. Reads the disk.
    static QString check(const PackageInput &input);

private:
    void askStructure(quint64 id, const PackageInput &input, const QString &languageId,
                      LspClient *client);
    void finish(quint64 id, const Result &result); // on the worker

    std::chrono::milliseconds m_serverWait;
    QHash<quint64, Handler> m_handlers; // of open requests
    quint64 m_lastId = 0;
    StructuredContextProvider m_structure;
    QThreadPool m_pool;
};
