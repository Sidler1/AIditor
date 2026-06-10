#pragma once

#include <QPlainTextEdit>

// Core text editing widget. Currently backed by QPlainTextEdit; the public
// surface (load/save, file path, display name) is what the rest of the app
// depends on, so the backing implementation can be swapped later without
// touching callers.
class EditorWidget : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit EditorWidget(QWidget *parent = nullptr);

    QString filePath() const { return m_filePath; }
    QString displayName() const;

    bool loadFile(const QString &path);
    // Saves to the given path, or to the current file path if empty.
    bool saveFile(const QString &path = {});

    int lineNumberAreaWidth() const;
    void lineNumberAreaPaintEvent(QPaintEvent *event);

signals:
    void filePathChanged(const QString &path);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void setFilePath(const QString &path);
    void updateLineNumberAreaWidth();
    void updateLineNumberArea(const QRect &rect, int dy);
    void highlightCurrentLine();

    QString m_filePath;
    QWidget *m_lineNumberArea;
};
