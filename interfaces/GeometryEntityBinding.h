#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

namespace GeometryEntityBinding
{
inline QJsonObject find(const QJsonArray& entities, int id)
{
    for (const auto& value : entities)
        if (value.toObject().value("id").toInt() == id) return value.toObject();
    return {};
}
inline int resolve(const QJsonObject& reference, const QJsonArray& entities)
{
    const QString owner = reference.value("geometry_uuid").toString();
    const QString revision = reference.value("topology_revision").toString();
    const int index = reference.value("subshape_index").toInt();
    const int dim = reference.value("dim").toInt();
    if (owner.isEmpty() || revision.isEmpty() || index <= 0 || dim < 1 || dim > 3) return 0;
    auto matches = [&](const QJsonObject& entity) {
        return entity.value("geometry_uuid").toString() == owner &&
            entity.value("topology_revision").toString() == revision &&
            entity.value("subshape_index").toInt() == index &&
            entity.value("dim").toInt() == dim;
    };
    const int id = reference.value("id").toInt();
    const auto sameId = find(entities, id);
    if (matches(sameId)) return id;
    int found = 0;
    for (const auto& value : entities)
    {
        const auto entity = value.toObject();
        if (!matches(entity)) continue;
        if (found) return 0; // Ambiguous references must be selected again.
        found = entity.value("id").toInt();
    }
    return found;
}
inline bool sameDomain(const QJsonArray& references, const QJsonArray& entities)
{
    if (references.isEmpty() || references.size() != entities.size()) return false;
    QSet<int> resolved;
    for (const auto& value : references)
    {
        const int id = resolve(value.toObject(), entities);
        if (!id || resolved.contains(id)) return false;
        resolved.insert(id);
    }
    return true;
}
inline int selectionId(int geometryId) { return -geometryId - 1; }
inline int geometryId(int selectionId) { return -selectionId - 1; }
inline bool isGeometrySelection(int id) { return id < -1; }
}
