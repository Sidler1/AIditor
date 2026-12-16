#include "PageWidgets.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>

QLabel *textLabel(const char *objectName, const QString &text, QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setObjectName(QLatin1String(objectName));
    label->setTextFormat(Qt::PlainText); // titles and paths must not become markup
    label->setWordWrap(true);
    label->setText(text);
    return label;
}

QWidget *sectionHeader(const QString &text, QWidget *parent)
{
    auto *row = new QWidget(parent);
    auto *label = new QLabel(text, row);
    label->setObjectName(QStringLiteral("settingsSectionTitle"));
    auto *line = new QFrame(row);
    line->setObjectName(QStringLiteral("settingsSectionLine"));
    line->setFrameShape(QFrame::NoFrame);
    line->setFixedHeight(1);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(10);
    layout->addWidget(label);
    layout->addWidget(line, 1);
    return row;
}

QPushButton *button(const char *objectName, const QString &text, QWidget *parent)
{
    auto *result = new QPushButton(text, parent);
    result->setObjectName(QLatin1String(objectName));
    result->setAutoDefault(false);
    return result;
}

void setFlag(QWidget *widget, const char *name, bool value)
{
    if (widget->property(name).toBool() == value)
        return;
    widget->setProperty(name, value);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

void WheelGuard::guard(QWidget *widget)
{
    widget->setFocusPolicy(Qt::StrongFocus);
    widget->installEventFilter(this);
}

bool WheelGuard::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::Wheel || static_cast<QWidget *>(watched)->hasFocus())
        return false;
    event->ignore();
    return true;
}
