#pragma once
#include "MeshTetSurface.h"
#include <QByteArray>
#include <QSet>
#include <vtkIdList.h>
#include <vtkCellTypes.h>
#include <map>
#include <vector>

namespace MeshDomainSurface {
// Extract each volume region once, reusing the input point table. Retain only
// external/domain-interface facets, never all interior tetrahedron faces.
inline vtkSmartPointer<vtkPolyData> build(vtkUnstructuredGrid* grid)
{
    if (!grid || !grid->GetPoints()) return nullptr;
    auto* regions = grid->GetCellData()->GetArray("RegionId");
    if (!regions || regions->GetNumberOfTuples() != grid->GetNumberOfCells()) return nullptr;
    std::map<int, std::vector<vtkIdType>> groups;
    for (vtkIdType cid = 0; cid < grid->GetNumberOfCells(); ++cid) {
        if (vtkCellTypes::GetDimension(grid->GetCellType(cid)) != 3) return nullptr;
        groups[static_cast<int>(regions->GetTuple1(cid))].push_back(cid);
    }
    if (groups.size() <= 1) {
        if (auto tetrahedra = MeshTetSurface::build(grid)) return tetrahedra;
        // A single selected region may contain Hex/Wedge/Pyramid cells too.
        // Keep using the native geometry extractor below instead of falling
        // back to hashing every interior volume face in the display widget.
    }
    auto out = vtkSmartPointer<vtkPolyData>::New();
    out->SetPoints(grid->GetPoints());
    out->GetPointData()->ShallowCopy(grid->GetPointData());
    out->GetCellData()->CopyAllocate(grid->GetCellData(), 0);
    auto polys = vtkSmartPointer<vtkCellArray>::New();
    auto ownerIds = vtkSmartPointer<vtkIdTypeArray>::New(); ownerIds->SetName("vtkOriginalCellIds");
    auto faceIds = vtkSmartPointer<vtkIdTypeArray>::New(); faceIds->SetName("vtkOriginalFaceIds");
    auto faceKeys = vtkSmartPointer<vtkIdTypeArray>::New(); faceKeys->SetName("vtkOriginalFaceKeys");
    auto* originalCells = grid->GetCellData()->GetArray("vtkOriginalCellIds");
    QHash<QByteArray, vtkIdType> emittedFaces;
    auto neighbours=vtkSmartPointer<vtkIdTypeArray>::New();neighbours->SetName("vtkNeighbourCellIds");
    auto ids = vtkSmartPointer<vtkIdList>::New();
    for (const auto& [region, cells] : groups) {
        auto subset = vtkSmartPointer<vtkUnstructuredGrid>::New(); subset->SetPoints(grid->GetPoints());
        subset->Allocate(cells.size());
        for (auto cid : cells) {
            const auto type = grid->GetCellType(cid);
            if (type == VTK_POLYHEDRON) grid->GetFaceStream(cid, ids);
            else grid->GetCellPoints(cid, ids);
            subset->InsertNextCell(type, ids);
        }
        auto extractor = vtkSmartPointer<vtkGeometryFilter>::New();
        extractor->SetInputData(subset); extractor->MergingOff();
        extractor->PassThroughCellIdsOn(); extractor->PassThroughPointIdsOn();
        extractor->SetOriginalCellIdsName("CAE_DomainOwner");
        extractor->SetOriginalPointIdsName("CAE_DomainPoint"); extractor->Update();
        auto* surface = extractor->GetOutput();
        auto* owners = vtkIdTypeArray::SafeDownCast(surface->GetCellData()->GetArray("CAE_DomainOwner"));
        auto* sourcePoints = vtkIdTypeArray::SafeDownCast(surface->GetPointData()->GetArray("CAE_DomainPoint"));
        if (!owners || (!sourcePoints && surface->GetPoints() != grid->GetPoints())) return nullptr;
        vtkIdType count; const vtkIdType* facePoints;
        surface->GetPolys()->InitTraversal();
        for (vtkIdType fid = 0; surface->GetPolys()->GetNextCell(count, facePoints); ++fid) {
            const auto localOwner = owners->GetValue(fid);
            if (localOwner < 0 || localOwner >= static_cast<vtkIdType>(cells.size())) return nullptr;
            const auto cid = cells[localOwner];
            std::vector<vtkIdType> polygon(count);
            for (vtkIdType p = 0; p < count; ++p) polygon[p] = sourcePoints ? sourcePoints->GetValue(facePoints[p]) : facePoints[p];
            auto sorted = polygon; std::sort(sorted.begin(), sorted.end());
            const QByteArray key(reinterpret_cast<const char*>(sorted.data()), sorted.size()*sizeof(vtkIdType));
            const auto neighbour=originalCells ? static_cast<vtkIdType>(originalCells->GetTuple1(cid)) : cid;
            const auto previous=emittedFaces.constFind(key);
            if (previous!=emittedFaces.cend()) {
                neighbours->SetValue(previous.value(),neighbour);
                continue; // Shared domain interface is rendered once, with both cell owners.
            }
            emittedFaces.insert(key,polys->GetNumberOfCells());
            neighbours->InsertNextValue(-1);
            int localFace = -1;
            if (grid->GetCellType(cid) == VTK_TETRA && count == 3) {
                vtkIdType n; const vtkIdType* tetra; grid->GetCellPoints(cid,n,tetra);
                for (int f=0; f<4; ++f) {
                    const auto* local = vtkTetra::GetFaceArray(f);
                    std::array<vtkIdType,3> candidate{tetra[local[0]],tetra[local[1]],tetra[local[2]]};
                    std::sort(candidate.begin(),candidate.end());
                    if (std::equal(candidate.begin(),candidate.end(),sorted.begin())) { localFace=f; break; }
                }
            } else {
                auto* cell = grid->GetCell(cid);
                for (int f=0; f<cell->GetNumberOfFaces(); ++f) {
                    auto* face = cell->GetFace(f); std::vector<vtkIdType> candidate;
                    for (vtkIdType p=0;p<face->GetNumberOfPoints();++p) candidate.push_back(face->GetPointId(p));
                    std::sort(candidate.begin(),candidate.end());
                    if (candidate==sorted) { localFace=f; break; }
                }
            }
            if (localFace < 0) return nullptr;
            const auto dst = polys->GetNumberOfCells();
            polys->InsertNextCell(count, polygon.data());
            out->GetCellData()->CopyData(grid->GetCellData(),cid,dst);
            const auto original = originalCells ? static_cast<vtkIdType>(originalCells->GetTuple1(cid)) : cid;
            ownerIds->InsertNextValue(original); faceIds->InsertNextValue(localFace);
            faceKeys->InsertNextValue(MeshSubEntityKey::encode(original,localFace));
        }
    }
    out->SetPolys(polys);
    out->GetCellData()->AddArray(ownerIds); out->GetCellData()->AddArray(faceIds); out->GetCellData()->AddArray(faceKeys);
    out->GetCellData()->AddArray(neighbours);
    auto pointIds = vtkSmartPointer<vtkIdTypeArray>::New(); pointIds->SetName("vtkOriginalPointIds");
    pointIds->SetNumberOfValues(grid->GetNumberOfPoints());
    auto* originalPoints = grid->GetPointData()->GetArray("vtkOriginalPointIds");
    for (vtkIdType pid=0;pid<grid->GetNumberOfPoints();++pid)
        pointIds->SetValue(pid, originalPoints ? static_cast<vtkIdType>(originalPoints->GetTuple1(pid)) : pid);
    out->GetPointData()->AddArray(pointIds);
    return out;
}
}
