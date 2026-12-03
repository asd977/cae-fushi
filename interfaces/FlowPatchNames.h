#pragma once
#include <struct/MeshMap.h>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

// The mesh and all field dictionaries must use the same unique ASCII names.
// Resolve collisions in ID order, independent of QHash iteration order.
namespace FlowPatchNames {
inline QString word(QString name, const QString& fallback) {
    name = name.trimmed();
    name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_]+")), QStringLiteral("_"));
    name.replace(QRegularExpression(QStringLiteral("_+")), QStringLiteral("_"));
    while (name.startsWith('_')) name.remove(0, 1);
    while (name.endsWith('_')) name.chop(1);
    if (name.isEmpty()) name = fallback;
    if (!name.at(0).isLetter() && name.at(0) != '_') name.prepend(QStringLiteral("patch_"));
    return name;
}
inline QMap<int, QString> names(const QVector<MeshTagSet>& patches) {
    QMap<int, QString> requested, result;
    for (const auto& patch : patches)
        if (patch.key.dim == 2 && patch.key.id > 0 && !patch.faceKeys.isEmpty())
            requested[patch.key.id] = word(patch.name, QStringLiteral("patch_%1").arg(patch.key.id));
    // Reserve every requested name so a generated suffix cannot steal another
    // patch's existing name (e.g. wall, wall, wall_2).
    const QSet<QString> reserved(requested.cbegin(), requested.cend());
    QSet<QString> used;
    for (auto it = requested.cbegin(); it != requested.cend(); ++it) {
        QString name = it.value();
        int suffix = 2;
        if (used.contains(name)) {
            do { name = it.value() + QStringLiteral("_%1").arg(suffix++); }
            while (used.contains(name) || reserved.contains(name));
        }
        result[it.key()] = name; used.insert(name);
    }
    return result;
}
}
