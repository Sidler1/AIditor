#pragma once

#include "SyntaxTree.h"

#include <QList>
#include <QObject>
#include <QThreadPool>
#include <QTimer>

#include <stop_token>

// Keeps the syntax tree of one document up to date. Parsing runs on a worker
// thread; everything else belongs to the thread of the object. A change during
// a parse cancels it, so parsed() only ever reports the latest text.
class SyntaxService : public QObject {
    Q_OBJECT

public:
    explicit SyntaxService(QObject *parent = nullptr);
    ~SyntaxService() override;

    // Replaces the document and parses it without delay. Without a grammar for
    // the language, the tree stays null and parsed() is not emitted.
    void setDocument(const QString &languageId, const QString &text);

    // Reports a change of the text. Parses when no other follows shortly.
    void edit(int position, int removed, const QString &added);

    // True while the text is newer than tree().
    bool isPending() const;

    // The last finished tree, null before the first one. While isPending(), its
    // positions refer to an older text.
    const SyntaxTree &tree() const;

signals:
    // tree() matches the text. It is null if the text could not be parsed.
    void parsed();

private:
    struct Edit {
        int position;
        int removed;
        QString added;
    };

    void schedule(int delayMs);
    void startParse();
    void applyEdits(const QList<Edit> &edits);
    void releaseOnWorker(SyntaxTree tree);

    QString m_languageId;
    QList<Edit> m_edits; // not yet in m_text
    QString m_text;      // only used on the worker: changing it can copy all of it
    bool m_supported = false;
    bool m_pending = false;
    SyntaxTree m_tree;
    QTimer m_debounce;
    std::stop_source m_stop; // of the latest parse
    QThreadPool m_pool;
};
