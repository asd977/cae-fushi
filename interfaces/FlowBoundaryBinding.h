#pragma once
#include <GeometryEntityBinding.h>
#include <QJsonObject>
#include <QVector>
#include <algorithm>

namespace FlowBoundaryBinding
{
inline QJsonArray capture(int selection, const QJsonObject& meshState, const QJsonArray& faces)
{
    QJsonArray references;
    if (GeometryEntityBinding::isGeometrySelection(selection))
    {
        const auto ref = GeometryEntityBinding::find(faces, GeometryEntityBinding::geometryId(selection));
        if (!ref.isEmpty()) references.append(ref);
        return references;
    }
    const auto mappings = meshState.value("face_patches").toObject();
    for (auto it = mappings.begin(); it != mappings.end(); ++it)
    {
        if (!it.value().toArray().contains(selection)) continue;
        const auto ref = GeometryEntityBinding::find(meshState.value("faces").toArray(), it.key().toInt());
        if (!ref.isEmpty()) references.append(ref);
    }
    return references;
}
inline QVector<int> resolve(int selection, const QJsonObject& bindings, const QString& savedMeshId,
    const QJsonObject& meshState, const QJsonArray& currentFaces, QString* error = nullptr)
{
    auto fail = [&](const QString& reason) { if (error) *error = reason; return QVector<int>{}; };
    const auto references = bindings.value(QString::number(selection)).toArray();
    if (references.isEmpty())
    {
        if (selection <= 0) return fail(QStringLiteral("几何面对应信息缺失，请重新选择"));
        const QString token = bindings.value(QStringLiteral("mesh_id:%1").arg(selection)).toString(savedMeshId);
        if (!token.isEmpty() && token != meshState.value("mesh_id").toString())
            return fail(QStringLiteral("网格已重新生成，原网格边界缺少几何对应信息，请重新选择"));
        return {selection};
    }
    QSet<int> ids;
    const auto meshFaces = meshState.value("faces").toArray();
    const auto mappings = meshState.value("face_patches").toObject();
    for (const auto& value : references)
    {
        const auto reference = value.toObject();
        if (!GeometryEntityBinding::resolve(reference, currentFaces))
            return fail(QStringLiteral("几何面已变化或对应关系不唯一，请重新选择"));
        const int meshFace = GeometryEntityBinding::resolve(reference, meshFaces);
        const auto patches = mappings.value(QString::number(meshFace)).toArray();
        if (!meshFace || patches.isEmpty())
            return fail(QStringLiteral("所选几何面尚未对应到网格边界，请生成网格或检查边界分组"));
        for (const auto& patch : patches) if (patch.toInt() > 0) ids.insert(patch.toInt());
    }
    QVector<int> result(ids.begin(), ids.end());
    std::sort(result.begin(), result.end());
    return result;
}
// Resolve into a copy for case generation. Project selections remain CAD-based.
inline bool resolveProject(QJsonObject& project, const QJsonObject& meshState,
    const QJsonArray& currentFaces, const QSet<int>& availablePatches, QString* error)
{
    QJsonArray output;
    QSet<int> assigned;
    for (const auto& value : project.value("pages").toArray())
    {
        auto page = value.toObject();
        const QString type = page.value("type").toString();
        if (!type.startsWith("physical_")) { output.append(page); continue; }
        const auto selections = page.value("boundary_phys_ids").toArray();
        if (selections.isEmpty())
        {
            if (error) *error = QStringLiteral("%1 尚未选择边界").arg(page.value("title").toString(type));
            return false;
        }
        QSet<int> pageIds;
        for (const auto& selection : selections)
        {
            QString reason;
            const auto ids = resolve(selection.toInt(), page.value("geometry_bindings").toObject(),
                page.value("mesh_id").toString(), meshState, currentFaces, &reason);
            if (ids.isEmpty()) {
                if (error) *error = QStringLiteral("%1：%2").arg(page.value("title").toString(type), reason);
                return false;
            }
            for (int id : ids)
            {
                if (!availablePatches.contains(id))
                { if (error) *error = QStringLiteral("所选边界 #%1 在当前网格中不存在").arg(id); return false; }
                pageIds.insert(id);
            }
        }
        QJsonArray ids;
        for (int id : pageIds)
        {
            if (assigned.contains(id))
            { if (error) *error = QStringLiteral("边界 #%1 被多个物理条件重复使用，请保留一个条件").arg(id); return false; }
            assigned.insert(id); ids.append(id);
        }
        page["boundary_phys_ids"] = ids;
        output.append(page);
    }
    project["pages"] = output;
    return true;
}
}
