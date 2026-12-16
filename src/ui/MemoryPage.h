#pragma once

#include <QHash>
#include <QPointer>
#include <QWidget>

#include <functional>

#include "MemoryDialogs.h"
#include "ai/MemoryService.h"

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// Settings page for the notes of the assistants and for the modes that say what
// an assistant may do with them.
//
// Edited texts are kept until save() or "Save". Everything else is done at once.
class MemoryPage : public QWidget {
    Q_OBJECT

public:
    explicit MemoryPage(QWidget *parent = nullptr);

    // Reads the notes. Without this call the page stays empty.
    void setService(MemoryService *service);
    // Shows what waits for the user, if there is anything.
    void showSuggestions();

    // Saves the edited texts. If one cannot be saved, the page shows it.
    void save(const std::function<void(bool saved)> &done);

private:
    enum class Filter { Notes, Suggestions, NotReviewed, Archive };
    struct Draft {
        int version; // of the entry the user has changed
        QString text;
    };
    // A function of MemoryStore with everything but these two filled in.
    using Change = std::function<void(bool warningSeen, const MemoryStore::Done &done)>;

    QWidget *createModes();
    QWidget *createDetails();
    QPushButton *addButton(const char *name, const QString &text, void (MemoryPage::*slot)());

    void updateAll();
    void updatePlugins();
    void updateModes();
    void chooseMode(QComboBox *box, MemoryScope scope);
    void updateList();
    void updateDetails();
    void showEntry(const MemoryEntry &entry, MemoryScope scope);
    void showSuggestion(const MemorySuggestion &suggestion, MemoryScope scope);
    void showText(const QString &text, bool editable);
    void textEdited();
    void showNotice(const QString &text, bool warning = false);

    // Carries out a change and shows what went wrong. Asks first if the text needs a
    // warning. done is also called after a failure.
    void perform(const Change &change, const std::function<void(bool ok)> &done = {});
    void saveText();
    void discardText();
    void togglePinned();
    void archiveOrRestore();
    void showHistory();
    void deleteEntry();
    void unlock();
    void moveToOtherScope();
    void keep();
    void undo();
    void acceptSuggestion();
    void editSuggestion();
    void rejectSuggestion();
    void addNote();
    void askForNote(MemoryScope scope, const QString &text);
    void showLog();

    Filter filter() const;
    void setFilter(Filter filter);
    QString currentId() const;
    // Runs visit for each readable file.
    void eachDocument(const std::function<void(const MemoryDocument &)> &visit) const;
    const MemoryEntry *entry(const QString &id) const;
    const MemorySuggestion *suggestion(const QString &id) const;
    const PluginManifest *manifest() const; // of the plugin whose modes are shown
    MemoryUi::PluginNames pluginNames() const;

    QPointer<MemoryService> m_service;
    PluginHost *m_host = nullptr;
    QHash<QString, Draft> m_drafts; // by entry
    bool m_loading = false;         // the text is being filled
    bool m_editsSuggestion = false;
    QString m_shown; // the entry or suggestion in the details

    QComboBox *m_plugin = nullptr;
    QComboBox *m_userMode = nullptr;
    QComboBox *m_projectMode = nullptr;
    QWidget *m_modeRow = nullptr;
    QLabel *m_modeNote = nullptr;
    QLabel *m_modeWarning = nullptr;
    QString m_checked;          // plugin, project and modes the next flag belongs to
    bool m_autoChanged = false; // the files of the plugin changed since Auto was chosen

    QComboBox *m_filter;
    QListWidget *m_list;
    QLabel *m_empty;
    QLabel *m_state = nullptr;
    QLabel *m_before = nullptr; // the text a suggestion wants to replace
    QPlainTextEdit *m_text = nullptr;
    QLabel *m_problem = nullptr;
    QLabel *m_info = nullptr;
    QLabel *m_outside = nullptr;
    QWidget *m_details = nullptr;
    QWidget *m_buttons = nullptr;
    QHash<QString, QPushButton *> m_button;
    QWidget *m_confirmProject;
    QLabel *m_notice;
};
