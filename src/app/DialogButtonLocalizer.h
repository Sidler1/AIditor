#pragma once

#include <QObject>

class QApplication;

// The platform theme labels the standard buttons of a dialog in the language of
// the desktop, but the app is in English. This filter sets the English text when
// a QDialogButtonBox is shown, also inside a QMessageBox or a QInputDialog.
// Buttons added with their own text keep it, so use those for explicit verbs.
class DialogButtonLocalizer : public QObject {
public:
    // Works for the whole app as long as it exists.
    explicit DialogButtonLocalizer(QApplication *app);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
};
