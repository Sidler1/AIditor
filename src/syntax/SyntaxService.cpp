#include "SyntaxService.h"

#include <utility>

namespace {
constexpr int kDebounceMs = 25;
}

SyntaxService::SyntaxService(QObject *parent)
    : QObject(parent)
{
    m_pool.setMaxThreadCount(1); // a canceled parse ends before the next one starts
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
    m_text = m_supported ? text : QString();
    schedule(0);
}

void SyntaxService::edit(int position, int removed, const QString &added)
{
    if (!m_supported)
        return;
    m_text.replace(position, removed, added);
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
    m_pool.start([this, languageId = m_languageId, text = m_text, previous = m_tree,
                  stop = m_stop.get_token()] {
        SyntaxTree tree = SyntaxTree::parse(languageId, text, previous, stop);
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

// Freeing the tree of a large file takes too long for the UI thread.
void SyntaxService::releaseOnWorker(SyntaxTree tree)
{
    if (!tree.isNull())
        m_pool.start([tree = std::move(tree)] {});
}
