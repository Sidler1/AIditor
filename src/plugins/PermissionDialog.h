#pragma once

#include <QDialog>
#include <QStringList>

struct PluginManifest;

// Asks the user to confirm every right a plugin's manifest asks for, one line
// each. Rights missing from `approved` are marked as new if the user confirmed
// others before. reason says why it asks again, if it does. Accepted means: all
// of them.
class PermissionDialog : public QDialog {
    Q_OBJECT

public:
    PermissionDialog(const PluginManifest &manifest, const QStringList &approved, bool sandboxed,
                     const QString &reason = {}, QWidget *parent = nullptr);

private:
    static QString describePermission(const QString &permission);
};
