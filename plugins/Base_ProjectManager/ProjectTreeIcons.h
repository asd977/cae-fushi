#pragma once

#include <QHash>
#include <CaeWorkflowIcons.h>
#include <QIcon>
#include <QString>

// Reuse the same small SVG symbols as the ribbon toolbar. Keeping this
// presentation mapping independent of titles also supports renamed nodes.
namespace ProjectTreeIcons {
inline QIcon icon(const QString& name)
{
    static QHash<QString, QIcon> cache;
    auto it = cache.constFind(name);
    if (it != cache.constEnd()) return it.value();
    const QIcon result(name.startsWith(QStringLiteral("opt-")) ||
                       name.startsWith(QStringLiteral("analysis-"))
        ? CaeWorkflowIcons::icon(name)
        : QIcon(QStringLiteral(":/resources/menu/minimal/") + name + QStringLiteral(".svg")));
    // SVG registration may finish after the project tree is built. Do not
    // cache a null icon forever, and never replace a valid icon with it.
    if (!result.pixmap(18, 18).isNull()) {
        cache.insert(name, result);
        return result;
    }
    // Missing resources use one neutral placeholder instead of a misleading
    // analysis-case icon. Never cache an invalid SVG as a valid icon.
    const QIcon fallback(QStringLiteral(":/resources/menu/minimal/tree-generic.svg"));
    return fallback;
}

inline QString symbol(const QString& module, const QString& kind, bool moduleRoot)
{
    // Stable, project-wide small-icon vocabulary. A kind always has the same
    // shape in a tree: solids share the cube; material instances share the
    // material tile; distinct operations have distinct symbols.
    static const QHash<QString, QString> kinds = {
        {"GeometryRoot", "tree-geometry"}, {"ImportGeometry", "tree-geometry-import"},
        {"StepAssemblyGroup", "tree-group"}, {"GeometryGroup", "tree-group"},
        {"GeometryDomainGroup", "tree-group"},
        {"StepImportPart", "tree-solid"}, {"GeometryInputRef", "tree-geometry-ref"},
        {"MeshRoot", "tree-mesh"}, {"MeshBase", "tree-mesh-size"},
        {"SmeshTet", "tree-mesh-tet"}, {"SmeshPartition", "tree-mesh-partition"},
        {"SmeshSweep", "tree-mesh-sweep"}, {"VolumeControl", "tree-mesh-size"},
        {"FaceControl", "tree-mesh-face"}, {"EdgeControl", "tree-mesh-edge"},
        {"BoundaryLayer", "tree-mesh-layer"},
        {"MeshEdit", "tree-mesh-tools"},
        {"MeshQuality", "tree-mesh-quality"},
        {"CaseMaterials", "tree-material-library"},
        {"CaseMaterialInstance", "tree-material-item"},
        {"material_root", "tree-material-library"},
        {"MaterialMetal", "tree-material-item"},
        {"MaterialElectrolyte", "tree-material-item"},
        {"MaterialThinFilm", "tree-material-item"},
        {"physical_field_root", "tree-analysis-case"},
        {"CorrosionPhysics", "tree-physics"},
        {"CorrosionBoundaryRoot", "tree-boundary"},
        {"CorrosionBcElectrode", "tree-physics"},
        {"CorrosionBcGround", "tree-initial"},
        {"CorrosionBcPotential", "tree-thermal"},
        {"CorrosionBcImpressedCurrent", "tree-numerics"},
        {"CorrosionBcInsulation", "tree-mesh-face"},
        {"CorrosionSolver", "tree-run"},
        {"AnalysisRoot", "tree-analysis"}, {"AnalysisCase", "tree-analysis-case"},
        {"SolveControl", "tree-run"},
        {"CasePhysics", "tree-physics"}, {"CasePowerSource", "tree-thermal"},
        {"CaseBoundaries", "tree-boundary"}, {"CaseBoundaryFeature", "tree-boundary"},
        {"CaseNumerics", "tree-numerics"}, {"CaseInitialField", "tree-initial"},
        {"CaseTurbulenceEstimate", "tree-physics"},
        {"OptimizationRoot", "tree-optimization"},
        {"OptimizationProfile", "tree-plan"},
        {"OptimizationResults", "tree-results"},
        {"PostProcessingRoot", "tree-results"},
        {"nephogram", "post-nephogram"}, {"vector", "post-vector"},
        {"streamline", "post-streamline"},
        {"slice", "post-slice"}, {"block", "post-block"},
        {"isosurface", "post-isosurface"},
        {"isosurfaceseg", "post-isosurface-seg"},
        {"curve", "post-curve"}, {"contour_reader", "post-probe"},
        {"derivative", "post-derived"}, {"animation", "post-animation"},
        {"result_arrange", "post-arrange"}
    };
    const auto found = kinds.constFind(kind);
    if (found != kinds.constEnd()) return found.value();
    if (module == QLatin1String("Geometry")) {
        const QString type = kind.toLower();
        if (type.contains(QLatin1String("sketch")) ||
            type.contains(QLatin1String("profile")) ||
            type.contains(QLatin1String("wire"))) return QStringLiteral("tree-sketch");
        if (type.contains(QLatin1String("import")))
            return QStringLiteral("tree-geometry-import");
        if (type.contains(QLatin1String("group")))
            return QStringLiteral("tree-group");
        return moduleRoot ? QStringLiteral("tree-geometry") : QStringLiteral("tree-solid");
    }
    if (module == QLatin1String("Mesh")) return moduleRoot
        ? QStringLiteral("tree-mesh") : QStringLiteral("tree-mesh-size");
    if (module == QLatin1String("Material")) return moduleRoot
        ? QStringLiteral("tree-material-library") : QStringLiteral("tree-material-item");
    if (module == QLatin1String("PhysicalField") || module == QLatin1String("PreProcessing"))
        return QStringLiteral("tree-boundary");
    if (module == QLatin1String("Optimization")) return moduleRoot
        ? QStringLiteral("tree-optimization") : QStringLiteral("tree-plan");
    if (module == QLatin1String("PostProcessing")) return moduleRoot
        ? QStringLiteral("tree-results") : QStringLiteral("tree-generic");
    if (module == QLatin1String("TmsrExt") || module == QLatin1String("Solver"))
        return moduleRoot ? QStringLiteral("tree-analysis") : QStringLiteral("tree-analysis-case");
    return moduleRoot ? QStringLiteral("tree-project") : QStringLiteral("tree-generic");
}
}
