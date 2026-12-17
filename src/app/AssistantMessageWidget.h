#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTimer;
class QVBoxLayout;

// One transcript turn: a small role caption, then the message body as a stack
// of markdown labels, one for each block, and code blocks.
//
// Text that arrives in pieces is collected and shown at most every 50 ms. Only
// the last block is rendered again; the ones before it are finished.
class AssistantMessageWidget : public QWidget {
public:
    AssistantMessageWidget(const QString &role, bool accent, QWidget *parent);

    // All of it, also what is not shown yet.
    QString text() const
    {
        return m_text;
    }

    void appendText(const QString &text); // shown soon
    void showPending();                   // shows everything now

    void setBusyDots(int count); // -1 hides the placeholder

private:
    struct Shown {
        bool code;
        QString text;
        QString markdown; // of a label: what it was rendered from
        QWidget *widget;
    };

    void render();
    // Puts the prose of this segment into its label, with the link targets it needs.
    void renderProse(Shown &shown, const QStringList &linkTargets);
    void dropSegmentsFrom(qsizetype index);

    QLabel *m_role;
    QLabel *m_busyLabel;
    QVBoxLayout *m_body;
    QTimer *m_renderTimer; // runs until the next text may be shown

    QString m_text;
    qsizetype m_shownSize = 0;
    QList<Shown> m_shown;
    qsizetype m_finished = 0;  // so many of m_shown do not change any more
    qsizetype m_tailStart = 0; // where the text after them starts
    QStringList m_finishedTargets;
    QStringList m_linkTargets; // also from the tail
};
