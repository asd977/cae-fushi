#pragma once
#include <struct/MeshMap.h>
#include <vtkCellData.h>
#include <vtkIntArray.h>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>

namespace MeshDomainDisplay {
// Older Gmsh snapshots can lack RegionId while mesh_map.json has every domain.
inline void synchronize(vtkUnstructuredGrid* grid, const MshPickMap& pick)
{
    if (!grid || !grid->GetCellData()) return;
    bool hasPhysicalDomains = false;
    for (const auto& set : pick.tagSets)
        if (set.key.category == "Physical" && set.key.dim == pick.meshDim &&
            set.key.id > 0 && !set.cellIds.isEmpty()) { hasPhysicalDomains = true; break; }
    if (!hasPhysicalDomains) return; // Keep OpenFOAM Region/CellZone semantics.
    auto ids = vtkSmartPointer<vtkIntArray>::New();
    ids->SetName("RegionId");
    ids->SetNumberOfTuples(grid->GetNumberOfCells());
    ids->FillComponent(0, 0);
    for (const auto& set : pick.tagSets) {
        if (set.key.category != "Physical" || set.key.dim != pick.meshDim || set.key.id <= 0) continue;
        for (auto cid : set.cellIds) {
            if (cid < 0 || cid >= grid->GetNumberOfCells()) continue;
            const auto previous = ids->GetValue(cid);
            if (previous == 0 || set.key.id < previous) ids->SetValue(cid, set.key.id);
        }
    }
    auto* existing = grid->GetCellData()->GetArray("RegionId");
    bool same = existing && existing->GetNumberOfTuples() == grid->GetNumberOfCells();
    for (vtkIdType cid = 0; same && cid < grid->GetNumberOfCells(); ++cid)
        same = existing->GetTuple1(cid) == ids->GetValue(cid);
    if (same) return;
    grid->GetCellData()->AddArray(ids);
    grid->GetCellData()->RemoveArray("RegionName"); // Old names no longer match ids.
    grid->Modified();
}
}
