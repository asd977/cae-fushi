#pragma once
#include <FlowPatchNames.h>
#include <algorithm>

// Shared by the creation dialog and mesh export. Allocate collision suffixes
// in tag-ID order, never in the iteration order of a hash table.
namespace FlowRegionNames {
inline QVector<MeshTagSet> zones(const MshPickMap& map, bool includeMerged = true)
{
    if (includeMerged) {
        QVector<MeshTagSet> merged;
        for (const auto& set : map.tagSets)
            if (set.key.category == QStringLiteral("SolverRegion") && set.key.dim == 3 && !set.cellIds.isEmpty())
                merged.append(set);
        if (!merged.isEmpty()) {
            std::sort(merged.begin(), merged.end(), [](const auto& a, const auto& b) { return a.key.id < b.key.id; });
            return merged;
        }
    }
    bool explicitZones = false;
    for (const auto& set : map.tagSets)
        if (set.key.category == QStringLiteral("CellZone") && set.key.dim == 3 && !set.cellIds.isEmpty()) explicitZones = true;
    QVector<MeshTagSet> result;
    for (const auto& set : map.tagSets)
        if (set.key.dim == 3 && !set.cellIds.isEmpty() && set.key.category ==
            (explicitZones ? QStringLiteral("CellZone") : QStringLiteral("Physical"))) result.append(set);
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.key.id < b.key.id; });
    return result;
}
inline bool restoreMergedZones(MshPickMap& map)
{
    QMap<int, QVector<MeshIdType>> raw;
    for (const auto& zone : zones(map, false)) raw.insert(zone.key.id, zone.cellIds);
    for (auto& set : map.tagSets) {
        if (set.key.category != QStringLiteral("SolverRegion") || !set.cellIds.isEmpty()) continue;
        const auto parts = set.source.split(QLatin1Char(','));
        for (const auto& part : parts) {
            bool ok = false;
            const int id = part.toInt(&ok);
            if (!ok || !raw.contains(id)) return false;
            set.cellIds += raw.value(id);
        }
    }
    return true;
}
inline QMap<int, QString> names(const QVector<MeshTagSet>& sets)
{
    QMap<int, QString> requested, result;
    for (const auto& set : sets) requested[set.key.id] = FlowPatchNames::word(set.name, QStringLiteral("cellZones_%1").arg(set.key.id));
    const QSet<QString> reserved(requested.cbegin(), requested.cend());
    QSet<QString> used;
    for (auto it = requested.cbegin(); it != requested.cend(); ++it) {
        QString name = it.value(); int suffix = 2;
        if (used.contains(name)) do { name = it.value() + QStringLiteral("_%1").arg(suffix++); }
            while (used.contains(name) || reserved.contains(name));
        result[it.key()] = name; used.insert(name);
    }
    return result;
}
}
