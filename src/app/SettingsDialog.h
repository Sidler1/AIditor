#pragma once

#include <QDialog>
#include <QFont>
#include <QHash>
#include <QJsonObject>
#include <QKeySequence>
#include <QList>
#include <QPointer>

class QAction;
class QCheckBox;
class QFontComboBox;
class QLineEdit;
class QKeySequenceEdit;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QStackedWidget;
class QVBoxLayout;
class ActionsPage;
class MemoryPage;
class MemoryService;
class PluginHost;
struct TemplateContext;

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    void accept() override;

signals:
    // Settings were persisted (Apply or OK); the window re-applies them to
    // the open editors without waiting for the dialog to close.
    void applied();
    // "Install Plugin…" on the Plugins page; the window owns the install flow.
    void installPluginRequested();
    // A plugin was removed on the Plugins page; the list of plugins has changed.
    void pluginsChanged();

public:
    // Lets the dialog show/edit the app's keyboard shortcuts.
    void setCommands(const QList<QAction *> &commands);

    // Lets the Plugins page list installed plugins and enable/disable them
    // (same PluginHost the Plugins menu drives). Optional: without a host the
    // page only shows the sandbox/path sections.
    void setPluginHost(PluginHost *host);
    // Re-lists the installed plugins (e.g. after an install).
    void refreshPluginRows();

    // Reads the AI actions of the project in context, whose values the preview
    // shows. Without this call the page "AI actions" stays empty.
    void setActionContext(const TemplateContext &context);

    // Without this call the page "AI memory" stays empty.
    void setMemory(MemoryService *memory);
    void showMemory(); // selects that page, with the suggestions if there are any

    // Selects a settings category (sidebar row / page index).
    void setCurrentPage(int index);

    // Persisted editor settings (QSettings, with defaults); used by the
    // editor on construction and by MainWindow when settings change.
    static QFont editorFont();
    static int editorTabWidth();
    static bool editorIndentWithSpaces();
    static bool trimTrailingWhitespaceOnSave();

    // Stable per-command key for persisting a shortcut override.
    static QString commandKey(const QAction *action);
    // Re-apply persisted shortcut overrides to live actions (call at startup).
    // Remembers the keys the code gave each action first, for Reset.
    static void applyShortcutOverrides(const QList<QAction *> &commands);
    // The keys the code gave the action, before any override.
    static QList<QKeySequence> defaultShortcuts(QAction *action);
    // Whether pressing one of them would also start or finish the other:
    // equal, or one is the start of the other (Ctrl+K and Ctrl+K, Ctrl+C).
    static bool shortcutsCollide(const QKeySequence &a, const QKeySequence &b);

private:
    QWidget *createAppearancePage();
    QWidget *createKeyboardPage();
    QWidget *createAdvancedPage();
    QWidget *createPluginsPage();
    QWidget *createLanguageServersPage();
    void addPath();
    void removeSelectedPaths();
    // Persists everything and then closes the dialog, if asked to. Does nothing
    // while an AI action, a note or the JSON is not valid. Shared by Apply and OK.
    void applySettings(bool close);
    void saveShortcuts();
    // The other command one of the row's keys collides with, or -1.
    int shortcutConflict(int row) const;
    // Shows or hides the conflict line of every changed row; false if one is left.
    bool checkShortcuts();
    void setShortcutKeys(int row, const QList<QKeySequence> &keys);
    // Fills the JSON pane and remembers its content, so that saving writes only edits.
    void showStoredJson();
    // Shows what is wrong with the JSON below its field, or removes the error.
    bool checkAdvancedJson();
    void saveAdvancedJson(); // the JSON must be valid
    void saveLanguageServers();
    // Shows the approved rights of the plugin's row and whether they can be taken back.
    void updatePluginRights(const QString &id);
    // Asks, then uninstalls the plugin and removes its row.
    void removePlugin(const QString &id);

    QListWidget *m_categories;
    QStackedWidget *m_pages;
    ActionsPage *m_actionsPage;
    MemoryPage *m_memoryPage;
    QFontComboBox *m_fontBox;
    QSpinBox *m_fontSize;
    QSpinBox *m_tabWidth;
    QCheckBox *m_indentWithSpaces;
    QCheckBox *m_trimTrailingWs;
    QLineEdit *m_excludeFolders = nullptr; // search/excludeFolders, comma-separated
    QListWidget *m_paths;

    QList<QAction *> m_commands;
    // QPointer: a menu rebuild (e.g. installing a plugin from this dialog)
    // deletes menu-owned actions while the dialog is open; saveShortcuts()
    // must see them as null, not dangling.
    struct ShortcutRow {
        QPointer<QAction> action;
        QKeySequenceEdit *edit;
        QList<QKeySequence> defaults; // what Reset brings back
        QList<QKeySequence> initial;  // the action's keys when the page was filled
        QList<QKeySequence> keys;     // what Apply sets; the field shows the first
        QWidget *conflictLine;
        QLabel *conflict;
        QPushButton *takeOver;
        QPushButton *reset;
    };
    QList<ShortcutRow> m_shortcutRows;
    QScrollArea *m_keyboardScroll = nullptr;
    bool m_settingShortcut = false; // a field changes because of setShortcutKeys
    struct ServerRow {
        QString languageId;
        QCheckBox *enabled;
        QLineEdit *command;
    };
    QList<ServerRow> m_serverRows;
    QLineEdit *m_serverPaths = nullptr;
    QWidget *m_keyboardPage = nullptr;
    QPlainTextEdit *m_jsonEdit = nullptr;
    QLabel *m_jsonProblem = nullptr;
    QJsonObject m_jsonOriginal; // editor/* snapshot shown in the JSON pane

    PluginHost *m_pluginHost = nullptr;
    QVBoxLayout *m_pluginRows = nullptr; // one row widget per plugin
    struct PluginRow {
        QWidget *row;
        QCheckBox *check;     // enabled
        QLabel *rights;       // approved rights, one line each
        QPushButton *revoke;  // "Take back rights"
    };
    QHash<QString, PluginRow> m_pluginRowWidgets; // by plugin id
};
