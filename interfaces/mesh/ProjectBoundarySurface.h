#pragma once

#include <FlowPatchNames.h>
#include <FlowRegionNames.h>
#include <mesh/MeshBoundaryGroupPolicy.h>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkIdTypeArray.h>
#include <vtkPolyData.h>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>
#include <algorithm>

// A view of the authoritative engineering mesh, not a second mesh reader.
// Face groups use the same keys/names as solver export. Internal interfaces
// use the source surface's two exact cell owners and the analysis region map.
namespace ProjectBoundarySurface {
struct Patch {
    QString region, name;
    vtkSmartPointer<vtkPolyData> surface;
    bool internal=false;
};
struct Result { QVector<Patch> patches; QString error; };

inline Result build(vtkUnstructuredGrid* grid, vtkPolyData* surface,
                    const MshPickMap& tags, const QJsonArray& regions)
{
    Result result;
    const auto fail=[&](const QString& message){result.error=message;result.patches.clear();return result;};
    if(!grid || !surface || surface->GetPoints()!=grid->GetPoints())
        return fail(QStringLiteral("工程网格表面尚未就绪。"));
    auto* owners=vtkIdTypeArray::SafeDownCast(surface->GetCellData()->GetArray("vtkOriginalCellIds"));
    auto* neighbours=vtkIdTypeArray::SafeDownCast(surface->GetCellData()->GetArray("vtkNeighbourCellIds"));
    auto* faceKeys=vtkIdTypeArray::SafeDownCast(surface->GetCellData()->GetArray("vtkOriginalFaceKeys"));
    const auto faceCount=surface->GetNumberOfCells();
    if(!owners || !neighbours || !faceKeys || owners->GetNumberOfValues()!=faceCount ||
       neighbours->GetNumberOfValues()!=faceCount || faceKeys->GetNumberOfValues()!=faceCount)
        return fail(QStringLiteral("工程网格缺少边界面的单元关联。"));

    QStringList names;
    QHash<int,int> sourceZones;
    QHash<MeshTagKey,int> solverZones;
    for(const auto& value:regions) {
        const auto region=value.toObject();
        const QString name=region.value("region").toString(region.value("name").toString());
        if(name.isEmpty())return fail(QStringLiteral("计算区缺少名称。"));
        const int index=names.size();names.append(name);
        const auto members=region.value("members").toArray();
        if(!members.isEmpty()) {
            for(const auto& member:members) {
                const auto item=member.toObject();const int id=item.value("id").toInt();
                if(sourceZones.contains(id) && sourceZones.value(id)!=index)
                    return fail(QStringLiteral("同一网格域被分配给多个计算区。"));
                sourceZones.insert(id,index);
            }
        } else if(region.value("category").toString()==QLatin1String("SolverRegion")) {
            solverZones.insert({QStringLiteral("SolverRegion"),3,region.value("id").toInt()},index);
        } else sourceZones.insert(region.value("id").toInt(),index);
    }
    QVector<int> regionOfCell(grid->GetNumberOfCells(),regions.isEmpty()?0:-1);
    if(regions.isEmpty())names.append(QString());
    const auto assign=[&](const MeshTagSet& zone,int index) {
        for(const auto cell:zone.cellIds) {
            if(cell<0 || cell>=regionOfCell.size())return false;
            auto& owner=regionOfCell[cell];
            if(owner>=0 && owner!=index)return false;
            owner=index;
        }
        return true;
    };
    for(const auto& zone:FlowRegionNames::zones(tags,false))
        if(sourceZones.contains(zone.key.id) && !assign(zone,sourceZones.value(zone.key.id)))
            return fail(QStringLiteral("网格单元的计算区归属冲突。"));
    for(auto it=solverZones.cbegin();it!=solverZones.cend();++it)
        if(!tags.tagSets.contains(it.key()) || !assign(tags.tagSets.value(it.key()),it.value()))
            return fail(QStringLiteral("工程网格中不存在分析所引用的计算区。"));
    if(std::find(regionOfCell.cbegin(),regionOfCell.cend(),-1)!=regionOfCell.cend())
        return fail(QStringLiteral("分析分区与工程网格不一致，请重新关联工程网格。"));

    // Source IDs can be explicitly retained by an imported/reordered grid.
    auto* original=vtkIdTypeArray::SafeDownCast(grid->GetCellData()->GetArray("vtkOriginalCellIds"));
    QHash<vtkIdType,vtkIdType> currentIds;
    if(original) {
        bool identity=original->GetNumberOfValues()==grid->GetNumberOfCells();
        for(vtkIdType i=0;identity && i<grid->GetNumberOfCells();++i)identity=original->GetValue(i)==i;
        if(!identity) {
            if(original->GetNumberOfValues()!=grid->GetNumberOfCells())return fail(QStringLiteral("原始单元编号不完整。"));
            for(vtkIdType i=0;i<grid->GetNumberOfCells();++i) {
                if(currentIds.contains(original->GetValue(i)))return fail(QStringLiteral("原始单元编号重复。"));
                currentIds.insert(original->GetValue(i),i);
            }
        }
    }
    const auto regionOf=[&](vtkIdType source) {
        const auto cell=currentIds.isEmpty()?source:currentIds.value(source,-1);
        return cell>=0 && cell<regionOfCell.size()?regionOfCell[cell]:-1;
    };

    const auto groups=MeshBoundaryGroupPolicy::solverPatches(tags);
    const auto patchNames=FlowPatchNames::names(groups);
    QHash<qint64,QString> patchOfFace;
    for(const auto& group:groups)for(const auto key:group.faceKeys) {
        if(patchOfFace.contains(key) && patchOfFace.value(key)!=patchNames.value(group.key.id))
            return fail(QStringLiteral("边界面同时属于多个求解分组。"));
        patchOfFace.insert(key,patchNames.value(group.key.id));
    }
    QString unassigned=QStringLiteral("defaultFaces");int suffix=2;
    while(patchNames.values().contains(unassigned))unassigned=QStringLiteral("defaultFaces_%1").arg(suffix++);
    const bool explicitPatches=!groups.isEmpty() && groups.first().key.category==QLatin1String("SolverPatch");
    QMap<QString,int> patchIndices;
    const auto append=[&](int region,const QString& name,bool internal,vtkIdType count,const vtkIdType* points) {
        const QString key=names[region]+QChar(0x1f)+name;
        if(!patchIndices.contains(key)) {
            Patch patch;patch.region=names[region];patch.name=name;patch.internal=internal;
            patch.surface=vtkSmartPointer<vtkPolyData>::New();patch.surface->SetPoints(grid->GetPoints());
            patch.surface->SetPolys(vtkSmartPointer<vtkCellArray>::New());
            patchIndices.insert(key,result.patches.size());result.patches.append(patch);
        }
        result.patches[patchIndices.value(key)].surface->GetPolys()->InsertNextCell(count,points);
    };
    vtkIdType count;const vtkIdType* points;surface->GetPolys()->InitTraversal();
    for(vtkIdType face=0;surface->GetPolys()->GetNextCell(count,points);++face) {
        const int a=regionOf(owners->GetValue(face));
        if(a<0)return fail(QStringLiteral("边界面的所属单元不存在。"));
        const auto neighbour=neighbours->GetValue(face);
        if(neighbour<0) {
            const QString name=patchOfFace.value(faceKeys->GetValue(face),unassigned);
            if(name==unassigned && explicitPatches)return fail(QStringLiteral("求解分组没有覆盖全部外边界面。"));
            append(a,name,false,count,points);
        } else {
            const int b=regionOf(neighbour);
            if(b<0)return fail(QStringLiteral("内部面的相邻单元不存在。"));
            if(a==b)continue;
            append(a,names[a]+QStringLiteral("_to_")+names[b],true,count,points);
            append(b,names[b]+QStringLiteral("_to_")+names[a],true,count,points);
        }
    }
    return result;
}
}
