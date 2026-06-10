#pragma once

#include <QDialog>
#include <QFont>

class QFontComboBox;
class QListWidget;
class QSpinBox;
class QStackedWidget;

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    void accept() override;

    // Persisted editor settings (QSettings, with defaults); used by the
    // editor on construction and by MainWindow when settings change.
    static QFont editorFont();
    static int editorTabWidth();

private:
    QWidget *createAppearancePage();
    QWidget *createPluginsPage();
    void addPath();
    void removeSelectedPaths();

    QListWidget *m_categories;
    QStackedWidget *m_pages;
    QFontComboBox *m_fontBox;
    QSpinBox *m_fontSize;
    QSpinBox *m_tabWidth;
    QListWidget *m_paths;
};
