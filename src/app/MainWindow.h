#pragma once

#include <QMainWindow>

class QComboBox;
class QLabel;
class QTabWidget;
class EditorWidget;
class FileTreeDock;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

    void openFile(const QString &path);
    int tabCount() const;

public slots:
    void newFile();

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void open();
    void openFolder();
    bool save();
    bool saveAs();
    void closeTab(int index);
    void updateCursorPosition();
    void updateWindowTitle();
    void updateLanguageBox();

private:
    static QString tabTitle(const EditorWidget *editor);

    EditorWidget *currentEditor() const;
    EditorWidget *addEditorTab(const QString &path = {});
    bool maybeSave(EditorWidget *editor);

    QTabWidget *m_tabs;
    QLabel *m_cursorLabel;
    QComboBox *m_languageBox;
    FileTreeDock *m_fileTree;
};
