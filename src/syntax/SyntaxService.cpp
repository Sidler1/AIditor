#include "SyntaxService.h"

#include <limits>
#include <utility>

namespace {
constexpr int kDebounceMs = 25;
}

SyntaxService::SyntaxService(QObject *parent)
    : QObject(parent)
{
    m_pool.setMaxThreadCount(1); // one job at a time, because all of them use m_text
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &SyntaxService::startParse);
}

SyntaxService::~SyntaxService()
{
    m_stop.request_stop();
    m_pool.waitForDone(); // the worker posts its result to this object
}

void SyntaxService::setDocument(const QString &languageId, const QString &text)
{
    if (languageId != m_languageId) {
        m_languageId = languageId;
        m_supported = SyntaxTree::supports(languageId);
        releaseOnWorker(std::exchange(m_tree, {}));
    }
    m_edits = {{0, std::numeric_limits<int>::max(), m_supported ? text : QString()}};
    if (!m_supported)
        m_pool.start([this, edits = std::exchange(m_edits, {})] { applyEdits(edits); });
    schedule(0);
}

void SyntaxService::edit(int position, int removed, const QString &added)
{
    if (!m_supported)
        return;
    m_edits.append({position, removed, added});
    schedule(kDebounceMs);
}

bool SyntaxService::isPending() const
{
    return m_pending;
}

const SyntaxTree &SyntaxService::tree() const
{
    return m_tree;
}

void SyntaxService::schedule(int delayMs)
{
    m_stop.request_stop();
    m_pending = m_supported;
    if (m_supported)
        m_debounce.start(delayMs);
    else
        m_debounce.stop();
}

void SyntaxService::startParse()
{
    m_stop = std::stop_source();
    m_pool.start([this, languageId = m_languageId, edits = std::exchange(m_edits, {}),
                  previous = m_tree, stop = m_stop.get_token()] {
        applyEdits(edits); // even if canceled: the next parse builds on them
        SyntaxTree tree = SyntaxTree::parse(languageId, m_text, previous, stop);
        QMetaObject::invokeMethod(
            this,
            [this, tree = std::move(tree), stop]() mutable {
                if (stop.stop_requested()) { // the text has changed meanwhile
                    releaseOnWorker(std::move(tree));
                    return;
                }
                releaseOnWorker(std::exchange(m_tree, std::move(tree)));
                m_pending = false;
                emit parsed();
            },
            Qt::QueuedConnection);
    });
}

void SyntaxService::applyEdits(const QList<Edit> &edits)
{
    for (const Edit &edit : edits) {
        if (edit.position == 0 && edit.removed >= m_text.size())
            m_text = edit.added;
        else
            m_text.replace(edit.position, edit.removed, edit.added);
    }
}

// Freeing the tree of a large file takes too long for the UI thread.
void SyntaxService::releaseOnWorker(SyntaxTree tree)
{
    if (!tree.isNull())
        m_pool.start([tree = std::move(tree)] {});
}
