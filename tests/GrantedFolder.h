#pragma once

#include <QCoreApplication>
#include <QDir>

// Template of a QTemporaryDir that a plugin may be granted. The folder for temporary
// files can lie in /run, which is refused; then it is one next to the test.
inline QString grantedFolderTemplate()
{
    const QString temporary = QFileInfo(QDir::tempPath()).canonicalFilePath();
    const bool refused = (temporary + '/').startsWith("/run/");
    return (refused ? QCoreApplication::applicationDirPath() : temporary) + "/aiditor-test-XXXXXX";
}
