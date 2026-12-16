#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>

#include <expected>
#include <functional>

#include "Action.h"

enum class ActionLayer { Global, Project };

// The files with the user's changes to actions, one for all projects and one per
// project. Both lie in the settings folder, never in the project: a cloned
// repository must not bring actions along.
class TemplateStore {
public:
    // Without a project root, or if it does not exist, there is no project layer.
    TemplateStore(const QString &configDir, const QString &projectRoot);

    // The settings folder of the app.
    static QString defaultConfigDir();
    // Names the files of a project. Not derived from anything inside the project,
    // which could name a foreign one.
    static QString projectKey(const QString &canonicalRoot);

    // The whole file if it has the known format, otherwise what is wrong with it.
    // The single actions are not checked.
    static std::expected<QJsonObject, QString> parse(const QByteArray &bytes);
    // A new file with these actions.
    static QJsonObject document(const QJsonObject &actions);

    void reload();
    QString path(ActionLayer layer) const;  // empty without a project
    QString error(ActionLayer layer) const; // why the file is ignored, if it is
    QJsonObject actions(ActionLayer layer) const;

    // Reads the files again, so that changes of another window are kept, and lets
    // change edit the actions of a layer. Writes them unless change returns
    // problems. An ignored file is never overwritten.
    using Change = std::function<ActionProblems(QJsonObject &actions)>;
    ActionProblems update(ActionLayer layer, const Change &change);

private:
    struct File {
        QString path;
        QString error;
        QJsonObject document;
    };

    const File &file(ActionLayer layer) const;
    File &file(ActionLayer layer);

    File m_global;
    File m_project;
    QString m_projectRoot; // canonical
};
