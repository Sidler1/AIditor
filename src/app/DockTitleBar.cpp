#include "DockTitleBar.h"

#include <QDockWidget>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

DockTitleBar::DockTitleBar(QDockWidget *dock, const QString &title,
                           const QString &hideIconName)
    : QWidget(dock)
    , m_label(new QLabel(title, this))
{
    setObjectName(QStringLiteral("dockTitleBar"));
    // Plain QWidget subclasses skip the stylesheet background otherwise.
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(28);

    m_label->setObjectName(QStringLiteral("dockTitleLabel"));

    auto *hideButton = new QToolButton(this);
    hideButton->setObjectName(QStringLiteral("dockHideButton"));
    hideButton->setAutoRaise(true);
    hideButton->setFocusPolicy(Qt::NoFocus);
    hideButton->setIcon(QIcon(QStringLiteral(":/theme/icons/") + hideIconName +
                              QStringLiteral(".svg")));
    hideButton->setIconSize(QSize(16, 16));
    hideButton->setToolTip(tr("Hide"));
    connect(hideButton, &QToolButton::clicked, dock, &QWidget::hide);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(12, 0, 8, 0);
    layout->setSpacing(4);
    layout->addWidget(m_label);
    layout->addStretch(1);
    layout->addWidget(hideButton);
}

void DockTitleBar::setText(const QString &text)
{
    m_label->setText(text);
}

void DockTitleBar::addWidget(QWidget *widget)
{
    auto *box = static_cast<QHBoxLayout *>(layout());
    box->insertWidget(box->count() - 1, widget);
}

void DockTitleBar::setCompact(bool compact)
{
    setFixedHeight(compact ? 0 : 28);
}
