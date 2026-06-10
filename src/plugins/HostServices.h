#pragma once

#include <QString>

// Editor functionality exposed to plugins, implemented by the app shell.
// Every method maps to a permission-gated JSON-RPC method in PluginHost.
class HostServices {
public:
    virtual ~HostServices() = default;

    virtual QString projectRootPath() const = 0;
    virtual QString activeFilePath() const = 0;
    virtual QString activeFileText() const = 0;
    virtual QString selectedText() const = 0;
    virtual void insertAtCursor(const QString &text) = 0;
    virtual void showMessage(const QString &text) = 0;
};
