#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QMultiHash>
#include <QHash>
#include <QSet>
#include <struct/MeshMap.h>
#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkUnstructuredGrid.h>

namespace MeshCadBoundaryMapping
{
inline QJsonObject build(vtkUnstructuredGrid* grid, const QJsonArray& faces,
    const QVector<MeshTagSet>& patches, QJsonObject facePatches = {})
{
    // A logical CAD face may have many prepared/Partition subfaces. The
    // recovered CAD_FACE_<original> patch is keyed by the source CAD face,
    // not by one temporary SMESH ShapeID.
    const bool originalUsesUi = grid && grid->GetFieldData() &&
        grid->GetFieldData()->GetArray("CadFaceUiMap");
    QHash<int, int> logicalPatchByOriginal;
    for (const auto& patch : patches) {
        if (patch.source != QStringLiteral("CAE:OriginalCADFace") ||
            !patch.name.startsWith(QStringLiteral("CAD_FACE_"))) continue;
        bool ok = false;
        const int id = patch.name.mid(9).toInt(&ok);
        if (ok && id > 0) logicalPatchByOriginal.insert(id, patch.key.id);
    }
    if (!logicalPatchByOriginal.isEmpty())
        for (const auto& value : faces) {
            const QJsonObject face = value.toObject();
            const int uiId = face.value("id").toInt();
            const int originalId = originalUsesUi ? uiId : face.value("brep_index").toInt();
            if (uiId <= 0 || !logicalPatchByOriginal.contains(originalId)) continue;
            QJsonArray ids = facePatches.value(QString::number(uiId)).toArray();
            const int patchId = logicalPatchByOriginal.value(originalId);
            if (!ids.contains(patchId)) ids.append(patchId);
            facePatches.insert(QString::number(uiId), ids);
        }
    auto* directUi = grid && grid->GetFieldData()

        ? grid->GetFieldData()->GetArray("CadFaceUiMap") : nullptr;
    if (directUi && directUi->GetNumberOfComponents() == 2)
    {
        QHash<int,int> shapeToPatch;
        for (const auto& patch : patches)
            if (patch.name.startsWith(QStringLiteral("SMESH_FACE_")))
                shapeToPatch.insert(patch.name.mid(11).toInt(), patch.key.id);
        for (vtkIdType i = 0; i < directUi->GetNumberOfTuples(); ++i)
        {
            const int shapeId = int(directUi->GetComponent(i, 0));
            const int uiId = int(directUi->GetComponent(i, 1));
            if (uiId > 0 && shapeToPatch.contains(shapeId))
            {
                const QString key = QString::number(uiId);
                const int patchId = shapeToPatch.value(shapeId);
                QJsonArray ids = facePatches.value(key).toArray();
                if (!ids.contains(patchId)) ids.append(patchId);
                facePatches.insert(key, ids);
            }
        }
        return facePatches;
    }
    auto* descriptors = grid && grid->GetFieldData()
        ? grid->GetFieldData()->GetArray("CadBoundaryDescriptors") : nullptr;
    auto* brepMap = grid && grid->GetFieldData()
        ? grid->GetFieldData()->GetArray("CadFaceBrepMap") : nullptr;
    if(brepMap && brepMap->GetNumberOfComponents()==2) {
        QMultiHash<int,int> uiByBrep;QHash<int,int> patchByShape;
        for(const auto& value:faces){const auto f=value.toObject();const int index=f.value("brep_index").toInt();
            if(index>0 && f.value("id").toInt()>0)uiByBrep.insert(index,f.value("id").toInt());}
        for(const auto& patch:patches)if(patch.name.startsWith(QStringLiteral("SMESH_FACE_")))patchByShape.insert(patch.name.mid(11).toInt(),patch.key.id);
        for(vtkIdType i=0;i<brepMap->GetNumberOfTuples();++i){const int shape=int(brepMap->GetComponent(i,0));
            if(!patchByShape.contains(shape))continue;const int patch=patchByShape.value(shape);
            for(int ui:uiByBrep.values(int(brepMap->GetComponent(i,1)))){const QString key=QString::number(ui);auto ids=facePatches.value(key).toArray();
                if(!ids.contains(patch))ids.append(patch);facePatches[key]=ids;}}
        return facePatches;
    }
    // Only deterministic mesh -> original BREP face indices are accepted.
    // Older 5-component descriptors lack topology identity. Do not guess a
    // boundary by integrating/comparing CAD face area and centroid: similar
    // faces can collide, and it makes regular boundary refresh expensive.
    if (descriptors && descriptors->GetNumberOfComponents() == 6) {
        QMultiHash<int, int> uiByBrep;
        for (const auto& value : faces) {
            const QJsonObject face = value.toObject();
            const int index = face.value("brep_index").toInt();
            const int uiId = face.value("id").toInt();
            if (index > 0 && uiId > 0) uiByBrep.insert(index, uiId);
        }
        QHash<int, int> patchByShape;
        for (const auto& patch : patches)
            if (patch.name.startsWith(QStringLiteral("SMESH_FACE_")))
                patchByShape.insert(patch.name.mid(11).toInt(), patch.key.id);
        for (vtkIdType i = 0; i < descriptors->GetNumberOfTuples(); ++i) {
            const int shapeId = int(descriptors->GetComponent(i, 0));
            const int brepIndex = int(descriptors->GetComponent(i, 5));
            if (!patchByShape.contains(shapeId)) continue;
            const int patchId = patchByShape.value(shapeId);
            for (int uiId : uiByBrep.values(brepIndex)) {
                const QString key = QString::number(uiId);
                QJsonArray ids = facePatches.value(key).toArray();
                if (!ids.contains(patchId)) ids.append(patchId);
                facePatches.insert(key, ids);
            }
        }
    }
    return facePatches;
}
}
