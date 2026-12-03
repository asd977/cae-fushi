#pragma once

#include <struct/MeshMap.h>
#include "MeshBoundaryIndex.h"
#include <vtkFieldData.h>
#include <vtkDataArray.h>
#include <vtkIdTypeArray.h>
#include <vtkTypeInt64Array.h>
#include <vtkPolyData.h>
#include <vtkCellData.h>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <vtkStringArray.h>
#include <QSet>
#include <QMap>
#include <QHash>
#include <limits>

namespace MeshCadBoundary
{
// A CAD Partition can create many meshing faces from one original BREP face.
// Only an explicit SMESH shape -> ORIGINAL BREP/UI face map is authoritative;
// never infer ownership from orientation, position or the partition face id.
struct OriginalFaceRecovery
{
    QMap<int, QVector<MeshIdType>> faceKeys;
    QMap<int, QSet<MeshIdType>> pointIds;
    int unmapped = 0;
};

inline OriginalFaceRecovery recoverOriginalExteriorFaces(
    vtkUnstructuredGrid* grid, vtkPolyData* surface)
{
    OriginalFaceRecovery result;
    if (!grid || !surface || !grid->GetFieldData() || !surface->GetCellData())
        return result;
    auto* surfaceKeys = vtkIdTypeArray::SafeDownCast(
        surface->GetCellData()->GetArray("vtkOriginalFaceKeys"));
    auto* connectivity = grid->GetFieldData()->GetArray("CadBoundaryConnectivity");
    // Base_Geometry identity has priority over the pre-SMESH BREP index.
    // The latter may already contain thousands of manual partition faces.
    auto* origins = grid->GetFieldData()->GetArray("CadFaceUiMap");
    if (!origins) origins = grid->GetFieldData()->GetArray("CadFaceBrepMap");
    if (!surfaceKeys || surfaceKeys->GetNumberOfTuples() != surface->GetNumberOfCells() ||
        !connectivity || !origins || origins->GetNumberOfComponents() != 2 ||
        grid->GetNumberOfPoints() > std::numeric_limits<int>::max())
        return result;

    QHash<int, int> originalByShape;
    QSet<int> conflictingShapes;
    for (vtkIdType i = 0; i < origins->GetNumberOfTuples(); ++i)
    {
        const int shapeId = int(origins->GetComponent(i, 0));
        const int originalId = int(origins->GetComponent(i, 1));
        if (shapeId <= 0 || originalId <= 0) continue;
        auto existing = originalByShape.constFind(shapeId);
        if (existing != originalByShape.cend() && existing.value() != originalId)
            conflictingShapes.insert(shapeId);
        else originalByShape.insert(shapeId, originalId);
    }
    for (int shape : conflictingShapes) originalByShape.remove(shape);
    if (originalByShape.isEmpty()) return result;

    // Build a lookup using the actual EXTERIOR facets of this volume grid.
    // Internal meshing/Partition interfaces are deliberately excluded.
    QHash<QByteArray, MeshIdType> exterior;
    exterior.reserve(int(surface->GetNumberOfCells()));
    for (vtkIdType f = 0; f < surface->GetNumberOfCells(); ++f)
    {
        auto* face = surface->GetCell(f);
        if (!face || face->GetNumberOfPoints() < 3) continue;
        QVector<int> ids;
        ids.reserve(int(face->GetNumberOfPoints()));
        for (vtkIdType v = 0; v < face->GetNumberOfPoints(); ++v)
            ids.append(int(face->GetPointId(v)));
        exterior.insert(MeshBoundaryIndex::faceKey(ids), MeshIdType(surfaceKeys->GetValue(f)));
    }

    // Each SMESH facet has a prepared shape id. Translate that id to the
    // original CAD face BEFORE assigning a physical boundary identity.
    QHash<MeshIdType, int> ownerByKey;
    const vtkIdType values = connectivity->GetNumberOfTuples();
    for (vtkIdType at = 0; at + 2 <= values; )
    {
        const int shapeId = int(connectivity->GetComponent(at++, 0));
        const int n = int(connectivity->GetComponent(at++, 0));
        if (n < 3 || n > grid->GetNumberOfPoints() || at + n > values) break;
        const int originalId = originalByShape.value(shapeId, 0);
        if (!originalId) { at += n; continue; }
        QVector<int> ids;
        ids.reserve(n);
        bool valid = true;
        for (int j = 0; j < n; ++j)
        {
            const qint64 pid = qint64(connectivity->GetComponent(at++, 0));
            valid &= pid >= 0 && pid < grid->GetNumberOfPoints();
            ids.append(int(pid));
        }
        if (!valid) continue;
        const auto found = exterior.constFind(MeshBoundaryIndex::faceKey(ids));
        if (found == exterior.cend()) continue;
        const MeshIdType key = found.value();
        const auto previous = ownerByKey.constFind(key);
        if (previous != ownerByKey.cend() && previous.value() != originalId)
            ownerByKey.insert(key, -1); // conflicting provenance: leave unassigned
        else if (previous == ownerByKey.cend())
            ownerByKey.insert(key, originalId);
    }
    for (vtkIdType f = 0; f < surface->GetNumberOfCells(); ++f)
    {
        const MeshIdType key = MeshIdType(surfaceKeys->GetValue(f));
        const int originalId = ownerByKey.value(key, 0);
        if (originalId <= 0) { ++result.unmapped; continue; }
        result.faceKeys[originalId].append(key);
        auto* face = surface->GetCell(f);
        if (!face) continue;
        auto& points = result.pointIds[originalId];
        for (vtkIdType p = 0; p < face->GetNumberOfPoints(); ++p)
            points.insert(MeshIdType(face->GetPointId(p)));
    }
    return result;
}
inline void preserve(vtkUnstructuredGrid* grid, const MshPickMap& pick)
{
    // Legacy VTK writes vtkIdType fields as 32-bit IDs. An explicit int64
    // array is required for the marker bit and local face index to survive.
    auto keys = vtkSmartPointer<vtkTypeInt64Array>::New();
    keys->SetName("CAE_BoundaryPatchKeys");
    keys->SetNumberOfComponents(2);
    QJsonArray metadata;
    for (const auto& patch : pick.tagSets) {
        if (patch.key.category != "BoundaryPatch" || patch.key.dim != 2) continue;
        metadata.append(QJsonObject{{"id", patch.key.id}, {"name", patch.name}, {"source", patch.source}});
        for (auto key : patch.faceKeys) {
            const vtkTypeInt64 row[]{patch.key.id, vtkTypeInt64(key)};
            keys->InsertNextTypedTuple(row);
        }
    }
    auto names = vtkSmartPointer<vtkStringArray>::New();
    names->SetName("CAE_BoundaryPatchMetadata");
    names->InsertNextValue(QJsonDocument(metadata).toJson(QJsonDocument::Compact).toStdString());
    grid->GetFieldData()->AddArray(keys);
    grid->GetFieldData()->AddArray(names);
}

// Surface connectivity is metadata, not additional cells in the volume grid.
// Use only exterior facets, so an internal material interface cannot become a wall.
inline QSet<MeshIdType> attach(vtkUnstructuredGrid* grid, vtkPolyData* surface, MshPickMap& pick,
                               bool importCadPartitionFragments = true)
{
    QSet<MeshIdType> attached;
    auto* connectivity = grid && grid->GetFieldData()
        ? grid->GetFieldData()->GetArray("CadBoundaryConnectivity") : nullptr;
    auto* keys = surface && surface->GetCellData()
        ? vtkIdTypeArray::SafeDownCast(surface->GetCellData()->GetArray("vtkOriginalFaceKeys")) : nullptr;
    if (!keys || keys->GetNumberOfValues() != surface->GetNumberOfCells()) return attached;
    auto* savedKeys = vtkTypeInt64Array::SafeDownCast(grid->GetFieldData()->GetArray("CAE_BoundaryPatchKeys"));
    auto* metadata = vtkStringArray::SafeDownCast(grid->GetFieldData()->GetAbstractArray("CAE_BoundaryPatchMetadata"));
    if (savedKeys && savedKeys->GetNumberOfComponents() == 2 && metadata && metadata->GetNumberOfValues() == 1) {
        QSet<MeshIdType> validKeys;
        for (vtkIdType i = 0; i < keys->GetNumberOfValues(); ++i) validKeys.insert(keys->GetValue(i));
        for (const auto& value : QJsonDocument::fromJson(QByteArray::fromStdString(metadata->GetValue(0))).array()) {
            const auto entry = value.toObject();
            const int id = entry.value("id").toInt();
            if (id <= 0) continue;
            MeshTagSet patch;
            patch.key = {QStringLiteral("BoundaryPatch"), 2, id};
            patch.name = entry.value("name").toString();
            patch.source = entry.value("source").toString();
            pick.tagSets.insert(patch.key, patch);
        }
        for (vtkIdType i = 0; i < savedKeys->GetNumberOfTuples(); ++i) {
            vtkTypeInt64 row[2];
            savedKeys->GetTypedTuple(i, row);
            const int id = int(row[0]);
            const MeshIdType key = row[1];
            const MeshTagKey patchKey{QStringLiteral("BoundaryPatch"), 2, id};
            auto patch = pick.tagSets.find(patchKey);
            if (patch == pick.tagSets.end() || !validKeys.contains(key) || attached.contains(key)) continue;
            patch->faceKeys.append(key);
            attached.insert(key);
        }
        return attached;
    }
    if (!importCadPartitionFragments || !connectivity) return attached;
    QHash<QByteArray, MeshIdType> exterior;
    for (vtkIdType i = 0; i < surface->GetNumberOfCells(); ++i) {
        auto* face = surface->GetCell(i);
        QVector<int> ids;
        for (vtkIdType n = 0; n < face->GetNumberOfPoints(); ++n) ids.append(int(face->GetPointId(n)));
        exterior.insert(MeshBoundaryIndex::faceKey(ids), keys->GetValue(i));
    }
    const vtkIdType size = connectivity->GetNumberOfTuples();
    for (vtkIdType index = 0; index + 2 <= size;) {
        const int shapeId = int(connectivity->GetComponent(index++, 0));
        const int count = int(connectivity->GetComponent(index++, 0));
        if (count < 3 || count > grid->GetNumberOfPoints() || index + count > size) break;
        QVector<int> ids;
        bool valid = shapeId > 0;
        for (int n = 0; n < count; ++n) {
            const int point = int(connectivity->GetComponent(index++, 0));
            valid = valid && point >= 0 && point < grid->GetNumberOfPoints();
            ids.append(point);
        }
        if (!valid) continue;
        const auto found = exterior.constFind(MeshBoundaryIndex::faceKey(ids));
        if (found == exterior.cend() || attached.contains(found.value())) continue;
        MeshTagKey key{QStringLiteral("BoundaryPatch"), 2, shapeId};
        auto& patch = pick.tagSets[key];
        patch.key = key;
        patch.name = QStringLiteral("SMESH_FACE_%1").arg(shapeId);
        patch.source = QStringLiteral("SMESH:CadBoundary");
        patch.faceKeys.append(found.value());
        attached.insert(found.value());
    }
    return attached;
}
}
