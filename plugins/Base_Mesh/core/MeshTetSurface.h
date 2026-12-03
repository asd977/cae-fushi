#pragma once

#include "../MeshSubEntityKey.h"
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkDataArray.h>
#include <vtkGeometryFilter.h>
#include <vtkIdTypeArray.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkSmartPointer.h>
#include <vtkTetra.h>
#include <vtkUnsignedCharArray.h>
#include <vtkUnstructuredGrid.h>
#include <array>
#include <algorithm>

namespace MeshTetSurface
{
// The common large Tet4 case uses VTK's native surface extractor instead of
// allocating a Qt hash entry and owner vectors for every internal volume face.
// Return null for unsupported grids, allowing the existing mixed-cell path.
inline vtkSmartPointer<vtkPolyData> build(vtkUnstructuredGrid* grid)
{
    if (!grid || !grid->GetPoints() || grid->GetNumberOfCells() == 0) return nullptr;
    auto* types = grid->GetCellTypesArray();
    if (!types || types->GetNumberOfTuples() != grid->GetNumberOfCells()) return nullptr;
    for (vtkIdType cid = 0; cid < grid->GetNumberOfCells(); ++cid)
        if (types->GetValue(cid) != VTK_TETRA) return nullptr;

    auto extractor = vtkSmartPointer<vtkGeometryFilter>::New();
    extractor->SetInputData(grid);
    extractor->MergingOff();
    extractor->PassThroughCellIdsOn();
    extractor->PassThroughPointIdsOn();
    extractor->SetOriginalCellIdsName("CAE_SurfaceOwnerCellId");
    extractor->SetOriginalPointIdsName("CAE_SurfaceSourcePointId");
    extractor->Update();
    vtkPolyData* surface = extractor->GetOutput();
    auto* owners = vtkIdTypeArray::SafeDownCast(surface->GetCellData()->GetArray("CAE_SurfaceOwnerCellId"));
    auto* points = vtkIdTypeArray::SafeDownCast(surface->GetPointData()->GetArray("CAE_SurfaceSourcePointId"));
    // MergingOff can reuse the input point table without emitting a pass-through
    // array. In that case output point ids already are input point ids.
    if (!owners || (!points && surface->GetPoints() != grid->GetPoints())) return nullptr;

    auto out = vtkSmartPointer<vtkPolyData>::New();
    out->ShallowCopy(surface);
    // Explicitly restore input point indices, even when a VTK build compacts
    // points. This is required by point picking and saved boundary mappings.
    out->SetPoints(grid->GetPoints());
    out->GetPointData()->ShallowCopy(grid->GetPointData());
    auto polys = vtkSmartPointer<vtkCellArray>::New();
    polys->AllocateEstimate(surface->GetNumberOfPolys(), 3);
    auto originalCells = vtkSmartPointer<vtkIdTypeArray>::New();
    auto originalFaces = vtkSmartPointer<vtkIdTypeArray>::New();
    auto faceKeys = vtkSmartPointer<vtkIdTypeArray>::New();
    originalCells->SetName("vtkOriginalCellIds");
    originalFaces->SetName("vtkOriginalFaceIds");
    faceKeys->SetName("vtkOriginalFaceKeys");
    const vtkIdType faceCount = surface->GetNumberOfPolys();
    originalCells->SetNumberOfValues(faceCount);
    originalFaces->SetNumberOfValues(faceCount);
    faceKeys->SetNumberOfValues(faceCount);
    auto* sourceCellIds = grid->GetCellData()->GetArray("vtkOriginalCellIds");
    vtkIdType count = 0;
    const vtkIdType* ids = nullptr;
    surface->GetPolys()->InitTraversal();
    for (vtkIdType fid = 0; fid < faceCount; ++fid)
    {
        if (!surface->GetPolys()->GetNextCell(count, ids) || count != 3) return nullptr;
        const vtkIdType owner = owners->GetValue(fid);
        if (owner < 0 || owner >= grid->GetNumberOfCells()) return nullptr;
        std::array<vtkIdType, 3> triangle;
        for (int i = 0; i < 3; ++i) triangle[i] = points ? points->GetValue(ids[i]) : ids[i];
        polys->InsertNextCell(3, triangle.data());
        std::sort(triangle.begin(), triangle.end());
        vtkIdType cellPointCount;
        const vtkIdType* cellPoints = nullptr;
        grid->GetCellPoints(owner, cellPointCount, cellPoints);
        if (cellPointCount != 4) return nullptr;
        int localFace = -1;
        for (int face = 0; face < 4; ++face)
        {
            const vtkIdType* local = vtkTetra::GetFaceArray(face);
            std::array<vtkIdType, 3> candidate{cellPoints[local[0]], cellPoints[local[1]], cellPoints[local[2]]};
            std::sort(candidate.begin(), candidate.end());
            if (candidate == triangle) { localFace = face; break; }
        }
        if (localFace < 0) return nullptr;
        const vtkIdType originalOwner = sourceCellIds && owner < sourceCellIds->GetNumberOfTuples()
            ? static_cast<vtkIdType>(sourceCellIds->GetTuple1(owner)) : owner;
        originalCells->SetValue(fid, originalOwner);
        originalFaces->SetValue(fid, localFace);
        faceKeys->SetValue(fid, MeshSubEntityKey::encode(originalOwner, localFace));
    }
    out->SetPolys(polys);
    out->GetCellData()->RemoveArray("CAE_SurfaceOwnerCellId");
    out->GetCellData()->AddArray(originalCells);
    out->GetCellData()->AddArray(originalFaces);
    out->GetCellData()->AddArray(faceKeys);
    auto neighbours = vtkSmartPointer<vtkIdTypeArray>::New();
    neighbours->SetName("vtkNeighbourCellIds");
    neighbours->SetNumberOfValues(faceCount);neighbours->FillValue(-1);
    out->GetCellData()->AddArray(neighbours);
    auto originalPoints = vtkSmartPointer<vtkIdTypeArray>::New();
    originalPoints->SetName("vtkOriginalPointIds");
    originalPoints->SetNumberOfValues(grid->GetNumberOfPoints());
    auto* sourcePointIds = grid->GetPointData()->GetArray("vtkOriginalPointIds");
    for (vtkIdType pid = 0; pid < grid->GetNumberOfPoints(); ++pid)
        originalPoints->SetValue(pid, sourcePointIds && pid < sourcePointIds->GetNumberOfTuples()
            ? static_cast<vtkIdType>(sourcePointIds->GetTuple1(pid)) : pid);
    out->GetPointData()->AddArray(originalPoints);
    return out;
}
}
