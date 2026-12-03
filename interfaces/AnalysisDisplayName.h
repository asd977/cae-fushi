#pragma once

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>
#include <QFileInfo>

namespace AnalysisDisplayName {

// Legacy auto-generated names are displayed consistently as analyses. This
// only affects presentation; the directory, UUID and stored YAML stay intact.
inline QString normalize(const QString& value)
{
    const QString name = value.trimmed();
    static const QRegularExpression oldDefault(QStringLiteral("^工况\\s*([1-9][0-9]*)$"));
    const auto match = oldDefault.match(name);
    return match.hasMatch() ? QStringLiteral("分析 %1").arg(match.captured(1)) : name;
}

inline QString fromDirectory(const QString& directory)
{
    QString name = QFileInfo(directory).fileName();
    QFile file(QDir(directory).filePath(QStringLiteral("thorswan_gui.json")));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject gui = QJsonDocument::fromJson(file.readAll()).object();
        const QString saved = gui.value(QStringLiteral("displayName")).toString().trimmed();
        if (!saved.isEmpty()) {
            // Explicit custom names must never be rewritten, even if the user
            // deliberately typed a name that looks like a legacy default.
            if (gui.value(QStringLiteral("displayNameManual")).toBool())
                return saved;
            name = saved;
        }
    }
    return normalize(name);
}

} // namespace AnalysisDisplayName
