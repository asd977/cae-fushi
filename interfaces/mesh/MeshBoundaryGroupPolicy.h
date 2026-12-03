#pragma once

#include <struct/MeshMap.h>
#include <QVector>
#include <QSet>
#include <algorithm>

// Final boundary groups have a physical/user-defined meaning. Surface fragments
// produced solely by SMESH CAD Partition or by automatic display grouping do not.
// This policy does not depend on a CAD model and therefore also works for meshes
// imported with explicit OpenFOAM/Gmsh boundary groups.
namespace MeshBoundaryGroupPolicy
{
inline bool isTemporaryMeshingPatch(const MeshTagSet& set)
{
    if (set.key.dim != 2 || set.key.category != QStringLiteral("BoundaryPatch"))
        return false;
    // A renamed group is a user decision even if its initial members came from
    // an SMESH face. Only untouched algorithm-generated labels are transient.
    return (set.source == QStringLiteral("SMESH:CadBoundary") &&
            set.name.startsWith(QStringLiteral("SMESH_FACE_"))) ||
           (set.source == QStringLiteral("SMESH:AutoBoundaryPatch") &&
            set.name.startsWith(QStringLiteral("AutoPatch_")));
}

inline bool isExplicitBoundary(const MeshTagSet& set)
{
    if (set.key.dim != 2 || set.faceKeys.isEmpty())
        return false;
    if (set.key.category == QStringLiteral("SolverPatch") ||
        set.key.category == QStringLiteral("Physical"))
        return true;
    return set.key.category == QStringLiteral("BoundaryPatch") &&
           !isTemporaryMeshingPatch(set);
}

// One authoritative patch category for solver export and boundary display.
inline QVector<MeshTagSet> solverPatches(const MshPickMap& map)
{
    QString category=QStringLiteral("Physical");
    for(const auto& set:map.tagSets)
        if(isExplicitBoundary(set) && set.key.category==QLatin1String("BoundaryPatch"))
            category=QStringLiteral("BoundaryPatch");
    for(const auto& set:map.tagSets)
        if(isExplicitBoundary(set) && set.key.category==QLatin1String("SolverPatch"))
            category=QStringLiteral("SolverPatch");
    QVector<MeshTagSet> result;
    for(const auto& set:map.tagSets)
        if(set.key.category==category && isExplicitBoundary(set))result.append(set);
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.key.id<b.key.id;});
    return result;
}

// Remove only transient mesh-algorithm-generated groups. Never rewrite an
// imported/user-named Patch or a manually configured SolverPatch.
inline bool removeTemporaryPatches(MshPickMap& pick)
{
    QVector<MeshTagKey> remove;
    for (auto it = pick.tagSets.cbegin(); it != pick.tagSets.cend(); ++it)
        if (isTemporaryMeshingPatch(it.value()))
            remove.append(it.key());
    if (remove.isEmpty()) return false;
    QSet<MeshTagKey> removed;
    for (const MeshTagKey& key : remove) {
        removed.insert(key);
        pick.tagSets.remove(key);
    }
    for (auto it = pick.pointIdToBoundaryTags.begin();
         it != pick.pointIdToBoundaryTags.end();) {
        QVector<MeshTagKey>& tags = it.value();
        tags.erase(std::remove_if(tags.begin(), tags.end(),
            [&removed](const MeshTagKey& tag) { return removed.contains(tag); }), tags.end());
        if (tags.isEmpty()) it = pick.pointIdToBoundaryTags.erase(it);
        else ++it;
    }
    return true;
}
}
