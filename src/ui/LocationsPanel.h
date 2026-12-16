#pragma once

#include <QDockWidget>
#include <QHash>
#include <QThreadPool>

#include <atomic>
#include <functional>

#include "lsp/LspTypes.h"

class DockTitleBar;
class QLabel;
class QTreeWidget;

// Panel below the editor with places in the code, grouped by file: references,
// or the definitions to choose from. Enter or a double click opens one.
class LocationsPanel : public QDockWidget {
    Q_OBJECT

public:
    explicit LocationsPanel(QWidget *parent = nullptr);
    ~LocationsPanel() override;

    // Empties the panel; paths inside of root are shown relative to it.
    void setProjectRoot(const QString &root);
    // Opens the panel as soon as the lines are read, which happens in the
    // background. openTexts has the files that are open in the editor, by path.
    void showLocations(const QString &title, const QList<LspLocation> &locations,
                       const QHash<QString, QString> &openTexts);

signals:
    void activated(const LspLocation &location);

private:
    struct Row {
        LspLocation location;
        QString line; // without indentation; empty if the file cannot be read
    };

    static QList<Row> readRows(QList<LspLocation> locations,
                               const QHash<QString, QString> &openTexts,
                               const std::function<bool()> &isCanceled);
    void fill(const QString &title, const QList<Row> &rows);

    QString m_root;
    DockTitleBar *m_titleBar;
    QLabel *m_summary; // in the title bar
    QTreeWidget *m_tree;
    QList<Row> m_rows;                     // an item has its index
    std::atomic<quint64> m_generation = 0; // of the last call, to drop older rows
    QThreadPool m_readers;                 // last, so that nothing is read after the rest is gone
};
