#pragma once

#include <QDialog>
#include <QFont>
#include <QList>

class QAction;
class QCheckBox;
class QFontComboBox;
class QKeySequenceEdit;
class QListWidget;
class QPlainTextEdit;
class QSpinBox;
class QStackedWidget;

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    void accept() override;

    // Lets the dialog show/edit the app's keyboard shortcuts.
    void setCommands(const QList<QAction *> &commands);

    // Persisted editor settings (QSettings, with defaults); used by the
    // editor on construction and by MainWindow when settings change.
    static QFont editorFont();
    static int editorTabWidth();
    static bool trimTrailingWhitespaceOnSave();

    // Stable per-command key for persisting a shortcut override.
    static QString commandKey(const QAction *action);
    // Re-apply persisted shortcut overrides to live actions (call at startup).
    static void applyShortcutOverrides(const QList<QAction *> &commands);

private:
    QWidget *createAppearancePage();
    QWidget *createKeyboardPage();
    QWidget *createAdvancedPage();
    QWidget *createPluginsPage();
    void addPath();
    void removeSelectedPaths();
    void saveShortcuts();
    void saveAdvancedJson();

    QListWidget *m_categories;
    QStackedWidget *m_pages;
    QFontComboBox *m_fontBox;
    QSpinBox *m_fontSize;
    QSpinBox *m_tabWidth;
    QCheckBox *m_trimTrailingWs;
    QListWidget *m_paths;

    QList<QAction *> m_commands;
    QList<QPair<QAction *, QKeySequenceEdit *>> m_shortcutEdits;
    QWidget *m_keyboardPage = nullptr;
    QPlainTextEdit *m_jsonEdit = nullptr;
};
