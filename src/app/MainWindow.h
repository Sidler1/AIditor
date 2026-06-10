#pragma once

#include <QMainWindow>

class QLabel;
class QTabWidget;
class EditorWidget;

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
    bool save();
    bool saveAs();
    void closeTab(int index);
    void updateCursorPosition();
    void updateWindowTitle();

private:
    static QString tabTitle(const EditorWidget *editor);

    EditorWidget *currentEditor() const;
    EditorWidget *addEditorTab(const QString &path = {});
    bool maybeSave(EditorWidget *editor);

    QTabWidget *m_tabs;
    QLabel *m_cursorLabel;
};
