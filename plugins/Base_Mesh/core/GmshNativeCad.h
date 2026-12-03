#pragma once

#include <NativeCadSnapshot.h>
#include <BOPAlgo_Builder.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopTools_ListIteratorOfListOfShape.hxx>
#include <gmsh.h>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>
#include <chrono>

namespace GmshNativeCad
{
using UiTags = std::map<int, std::vector<int>>;
struct Imported
{
    std::array<UiTags, 4> tags;
    TopoDS_Shape shape; // Hold the imported topology through the worker run.
    double conformalSeconds = 0.0;
    double importSeconds = 0.0;
    double mappingSeconds = 0.0;
};

inline Imported import(const NativeCadSnapshot& source, bool conformal,
                       double tolerance, const std::set<int>& selectedSolids = {})
{
    Imported result;
    const auto& solids = source.entities[3];
    TopoDS_Compound input;
    BRep_Builder compoundBuilder;
    compoundBuilder.MakeCompound(input);
    TopTools_ListOfShape arguments;
    for (int id = 1; id <= solids.Extent(); ++id) {
        if (!selectedSolids.empty() && !selectedSolids.count(id)) continue;
        arguments.Append(solids(id));
        compoundBuilder.Add(input, solids(id));
    }
    for (int id : selectedSolids)
        if (id <= 0 || id > solids.Extent()) throw std::runtime_error("Selected CAD solid no longer exists");
    // Preserve free faces/curves in mixed CAD models as well as solid boundaries.
    // A selected-body preview intentionally excludes entities outside its bodies.
    if (selectedSolids.empty()) {
        TopTools_IndexedMapOfShape covered;
        TopExp::MapShapes(input, covered);
        for (int dim = 2; dim >= 0; --dim)
            for (int id = 1; id <= source.entities[dim].Extent(); ++id) {
                const auto& entity = source.entities[dim](id);
                if (covered.Contains(entity)) continue;
                arguments.Append(entity);
                compoundBuilder.Add(input, entity);
                TopExp::MapShapes(entity, covered);
            }
    }
    result.shape = selectedSolids.empty() ? source.shape : TopoDS_Shape(input);

    BOPAlgo_Builder partition;
    using Clock = std::chrono::steady_clock;
    auto stageStart = Clock::now();
    const bool fragmented = conformal && arguments.Extent() > 1;
    if (fragmented) {
        partition.SetArguments(arguments);
        partition.SetNonDestructive(Standard_True);
        partition.SetToFillHistory(Standard_True);
        partition.SetRunParallel(Standard_True);
        partition.SetFuzzyValue(tolerance);
        partition.Perform();
        if (partition.HasErrors()) throw std::runtime_error("OCC conformal partition failed");
        result.shape = partition.Shape();
    }
    result.conformalSeconds = std::chrono::duration<double>(Clock::now() - stageStart).count();
    if (result.shape.IsNull()) throw std::runtime_error("Native CAD snapshot is empty");
    gmsh::vectorpair imported;
    stageStart = Clock::now();
    gmsh::model::occ::importShapesNativePointer(&result.shape, imported, true);
    result.importSeconds = std::chrono::duration<double>(Clock::now() - stageStart).count();
    stageStart = Clock::now();

    const TopAbs_ShapeEnum types[] = {TopAbs_VERTEX, TopAbs_EDGE, TopAbs_FACE, TopAbs_SOLID};
    for (int dim = 0; dim < 4; ++dim) {
        TopTools_IndexedMapOfShape finalEntities;
        TopExp::MapShapes(result.shape, types[dim], finalEntities);
        std::map<int, int> volumeOwners;
        for (int id = 1; id <= source.entities[dim].Extent(); ++id) {
            const auto& original = source.entities[dim](id);
            TopTools_IndexedMapOfShape descendants;
            if (finalEntities.Contains(original)) descendants.Add(original);
            if (fragmented) {
                auto collect = [&](const TopTools_ListOfShape& history) {
                    for (TopTools_ListIteratorOfListOfShape it(history); it.More(); it.Next())
                        if (it.Value().ShapeType() == types[dim] && finalEntities.Contains(it.Value()))
                            descendants.Add(it.Value());
                };
                collect(partition.Modified(original));
                collect(partition.Generated(original));
            }
            std::set<int> tags;
            for (int child = 1; child <= descendants.Extent(); ++child) {
                // Reimporting the SAME native TShape returns its existing tag.
                // This also handles coincident faces and a face split into many
                // descendants, without geometry signatures or tag-order guesses.
                auto entity = descendants(child);
                gmsh::vectorpair existing;
                gmsh::model::occ::importShapesNativePointer(&entity, existing, true);
                if (existing.size() != 1 || existing.front().first != dim)
                    throw std::runtime_error("Native CAD subshape has no unambiguous Gmsh tag");
                tags.insert(existing.front().second);
            }
            if (!tags.empty()) {
                result.tags[dim][id] = {tags.begin(), tags.end()};
                if (dim == 3) for (int tag : tags) {
                    const auto inserted = volumeOwners.emplace(tag, id);
                    if (!inserted.second && inserted.first->second != id)
                        throw std::runtime_error("Overlapping CAD solids have ambiguous material ownership");
                }
            }
            if (selectedSolids.empty() && dim >= 1 && descendants.IsEmpty())
                throw std::runtime_error("OCC partition lost a CAD entity; boundary bindings cannot be published");
        }
    }
    gmsh::model::occ::synchronize();
    result.mappingSeconds = std::chrono::duration<double>(Clock::now() - stageStart).count();
    return result;
}
}
