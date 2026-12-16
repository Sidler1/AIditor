#pragma once

#include <QDialog>

#include <functional>
#include <optional>

#include "ai/MemoryLog.h"
#include "ai/MemoryStore.h"

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
struct PluginManifest;

// Wording and questions of the page "AI memory". None of the dialogs changes
// anything itself.
namespace MemoryUi {
// The name of a plugin for its id.
using PluginNames = std::function<QString(const QString &id)>;

QString nameOf(MemoryScope scope);
QString timeText(const QDateTime &time);
// Every hidden character as a code such as "[U+200B]".
QString visible(const QString &text);
// "added by you on 2026-12-16 14:03"
QString changeText(const MemoryVersion &version, const PluginNames &names);
// Where a plugin may send what it gets. Empty if it has no network.
QString serversText(const PluginManifest &manifest);

// Other notes that say the same or come from the same conversation.
QList<const MemoryEntry *> related(const MemorySnapshot &files, const MemoryEntry &entry);

// The warning before the mode Auto. project: the name of the open folder.
bool confirmAuto(const PluginManifest &manifest, MemoryScope scope, const QString &project,
                 QWidget *parent);
// Before an entry is deleted or archived.
bool confirmDelete(const MemoryEntry &entry, const QList<const MemoryEntry *> &others,
                   QWidget *parent);
bool confirmArchive(const QList<const MemoryEntry *> &others, QWidget *parent);

// One line of the change log as a sentence.
QString logText(const MemoryLogLine &line, const PluginNames &names);
void showLog(const QList<MemoryLogLine> &lines, bool complete, const PluginNames &names,
             QWidget *parent);
} // namespace MemoryUi

// Asks for a note and the place it belongs to.
class MemoryNoteDialog : public QDialog {
public:
    MemoryNoteDialog(bool hasProject, MemoryScope scope, const QString &text, QWidget *parent);

    MemoryScope scope() const;
    QString text() const;

private:
    QComboBox *m_scope;
    QPlainTextEdit *m_text;
};

// The versions of one entry, the latest first.
class MemoryHistoryDialog : public QDialog {
public:
    MemoryHistoryDialog(const MemoryEntry &entry, const MemoryUi::PluginNames &names,
                        QWidget *parent);

    // After exec() returned Accepted: the version to use again, or empty if the
    // older versions are to be deleted.
    std::optional<int> chosenVersion() const
    {
        return m_chosen;
    }

private:
    void showVersion(int row);

    QList<MemoryVersion> m_versions;
    QListWidget *m_list;
    QPlainTextEdit *m_text;
    QLabel *m_reason;
    QPushButton *m_use;
    std::optional<int> m_chosen;
};
