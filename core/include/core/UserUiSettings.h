#ifndef USER_UI_SETTINGS_H
#define USER_UI_SETTINGS_H

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QString>

// The shipped <exe>/config/file.ini is a *legacy/default* configuration.
// Layout, window geometry and theme are user preferences, not build artifacts:
// save them outside the installation tree so rebuilding/reinstalling cannot
// silently replace the last-used layout. Migrate the old INI only once.
namespace UserUiSettings
{
inline QString legacyFilePath()
{
    return QDir(QCoreApplication::applicationDirPath())
        .filePath(QStringLiteral("config/file.ini"));
}

inline QString filePath()
{
    if (QFile::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/portable.ini"))) {
        const auto directory = QCoreApplication::applicationDirPath() + QStringLiteral("/settings");
        QDir().mkpath(directory);
        return directory + QStringLiteral("/ui.ini");
    }
    const QString userDir =
        QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (userDir.isEmpty() || !QDir().mkpath(userDir))
    {
        qWarning() << "[UI layout] Cannot create user settings directory:" << userDir;
        return legacyFilePath();
    }

    const QString target = QDir(userDir).filePath(QStringLiteral("file.ini"));
    if (!QFile::exists(target))
    {
        const QString legacy = legacyFilePath();
        if (QFile::exists(legacy) && !QFile::copy(legacy, target))
            qWarning() << "[UI layout] Cannot migrate legacy settings:" << legacy;
    }
    return target;
}
} // namespace UserUiSettings

#endif // USER_UI_SETTINGS_H
