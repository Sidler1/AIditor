#pragma once

#include <QWidget>

class QDockWidget;
class QLabel;

// JetBrains-style tool-window header: a 28px row with a muted 12px title on
// the left and a 16px "hide" chevron on the right (tool windows are hidden,
// never closed). Purely visual; hiding goes through QDockWidget::hide() so
// the View-menu toggle action stays in sync.
class DockTitleBar : public QWidget {
    Q_OBJECT

public:
    // hideIconName picks the chevron direction ("chevron-left" for left-edge
    // docks, "chevron-right" for right-edge ones).
    explicit DockTitleBar(QDockWidget *dock, const QString &title,
                          const QString &hideIconName);

    void setText(const QString &text);
    // Inserts a widget on the right side, before the hide button (e.g. the
    // Assistant's plugin selector) — keeps the island to ONE header row.
    void addWidget(QWidget *widget);
    // Collapses the bar to 0px while an external header (the Explorer|Search
    // switcher) already crowns the island; a dock title widget cannot be
    // removed, only flattened.
    void setCompact(bool compact);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

private:
    QLabel *m_label;
    bool m_compact = false;
};
