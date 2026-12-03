#pragma once
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStringList>

namespace ProjectHistory {
inline QString normalized(const QString& path){return QDir::cleanPath(QFileInfo(path).absoluteFilePath());}
inline QStringList recent(){return QSettings().value(QStringLiteral("project/recentFiles")).toStringList();}
inline QStringList pinned(){return QSettings().value(QStringLiteral("project/pinnedFiles")).toStringList();}
inline void remember(const QString& path){
    if(path.isEmpty())return;const auto value=normalized(path);auto list=recent();list.removeAll(value);list.prepend(value);while(list.size()>20)list.removeLast();
    QSettings settings;settings.setValue(QStringLiteral("project/recentFiles"),list);settings.setValue(QStringLiteral("project/currentManifest"),value);
}
inline void pin(const QString& path,bool enabled){if(path.isEmpty())return;auto list=pinned();const auto value=normalized(path);list.removeAll(value);if(enabled)list.prepend(value);QSettings().setValue(QStringLiteral("project/pinnedFiles"),list);}
}
