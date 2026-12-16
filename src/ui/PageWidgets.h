#pragma once

#include <QObject>
#include <QString>

class QLabel;
class QPushButton;
class QWidget;

// What the pages of the settings are made of. The object names are styled in
// dark.qss.

// Wraps, and never reads its text as markup.
QLabel *textLabel(const char *objectName, const QString &text, QWidget *parent);

// Titled separator between settings groups (IntelliJ style): a 13px title
// with a 1px hairline filling the rest of the row.
QWidget *sectionHeader(const QString &text, QWidget *parent);

// Not the button for Enter, which belongs to the OK button of the dialog.
QPushButton *button(const char *objectName, const QString &text, QWidget *parent);

// Sets a property the stylesheet looks at.
void setFlag(QWidget *widget, const char *name, bool value);

// Scrolling a page must not change the value under the mouse.
class WheelGuard : public QObject {
public:
    using QObject::QObject;

    void guard(QWidget *widget);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
};
