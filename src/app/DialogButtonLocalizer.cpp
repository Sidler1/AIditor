#include "DialogButtonLocalizer.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileDialog>
#include <QPushButton>

namespace {

QString englishText(QDialogButtonBox::StandardButton button)
{
    switch (button) {
    case QDialogButtonBox::Ok:
        return QStringLiteral("OK");
    case QDialogButtonBox::Save:
        return QStringLiteral("Save");
    case QDialogButtonBox::SaveAll:
        return QStringLiteral("Save All");
    case QDialogButtonBox::Open:
        return QStringLiteral("Open");
    case QDialogButtonBox::Yes:
        return QStringLiteral("&Yes");
    case QDialogButtonBox::YesToAll:
        return QStringLiteral("Yes to &All");
    case QDialogButtonBox::No:
        return QStringLiteral("&No");
    case QDialogButtonBox::NoToAll:
        return QStringLiteral("N&o to All");
    case QDialogButtonBox::Abort:
        return QStringLiteral("Abort");
    case QDialogButtonBox::Retry:
        return QStringLiteral("Retry");
    case QDialogButtonBox::Ignore:
        return QStringLiteral("Ignore");
    case QDialogButtonBox::Close:
        return QStringLiteral("Close");
    case QDialogButtonBox::Cancel:
        return QStringLiteral("Cancel");
    case QDialogButtonBox::Discard:
        return QStringLiteral("Discard");
    case QDialogButtonBox::Help:
        return QStringLiteral("Help");
    case QDialogButtonBox::Apply:
        return QStringLiteral("Apply");
    case QDialogButtonBox::Reset:
        return QStringLiteral("Reset");
    case QDialogButtonBox::RestoreDefaults:
        return QStringLiteral("Restore Defaults");
    case QDialogButtonBox::NoButton:
        break;
    }
    return {};
}

} // namespace

DialogButtonLocalizer::DialogButtonLocalizer(QApplication *app)
    : QObject(app)
{
    app->installEventFilter(this);
}

bool DialogButtonLocalizer::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::Show)
        return false;
    const auto *box = qobject_cast<QDialogButtonBox *>(watched);
    // A file dialog drawn by Qt labels its buttons itself, such as "Choose".
    if (!box || qobject_cast<QFileDialog *>(box->window()))
        return false;
    for (QAbstractButton *button : box->buttons()) {
        const QString text = englishText(box->standardButton(button));
        if (!text.isEmpty())
            button->setText(text);
    }
    return false;
}
