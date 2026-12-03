#pragma once
#include <FlowBoundaryBinding.h>
#include <struct/MeshMap.h>

namespace FlowBoundaryCandidates
{
// Collapse only a verified one-face/one-patch pair. Aggregated, split, stale
// and imported mesh groups remain available for explicit mesh selection.
inline QVector<MeshTagSet> build(const QJsonArray& faces, const QJsonObject& meshState,
    const QVector<MeshTagSet>& meshPatches)
{
    QVector<MeshTagSet> result;
    QSet<int> geometryIds;
    for (const auto& value : faces) {
        const int id = value.toObject().value("id").toInt();
        if (id <= 0) continue;
        geometryIds.insert(id);
        MeshTagSet set;
        set.key = {QStringLiteral("Geometry"), 2, GeometryEntityBinding::selectionId(id)};
        set.name = QStringLiteral("几何面 #%1").arg(id);
        result.append(set);
    }
    for (const auto& patch : meshPatches) {
        const auto refs = FlowBoundaryBinding::capture(patch.key.id, meshState, faces);
        bool equivalent = false;
        if (refs.size() == 1) {
            const int currentId = GeometryEntityBinding::resolve(refs[0].toObject(), faces);
            const QJsonObject bindings{{QString::number(patch.key.id), refs}};
            equivalent = geometryIds.contains(currentId) &&
                FlowBoundaryBinding::resolve(patch.key.id, bindings, {}, meshState, faces) == QVector<int>{patch.key.id};
        }
        if (!equivalent) result.append(patch);
    }
    return result;
}
}
