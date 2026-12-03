#pragma once

#include <PublicConstants.h>
#include <PublicVariables.h>

#include "core/MeshWorkerBase.h"

#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QVariant>

#include <algorithm>
#include <cmath>

// Unified boundary-layer configuration shared by UI, controller and workers.
// Keep persistence/validation here so meshing pages do not include the heavy
// MeshBoundaryLayerWidget header just to read settings.
namespace MeshBoundaryLayerSettings
{
struct Config
{
    QString planUuid; // owning mesh plan; empty only for legacy projects
    bool enabled = false;
    int dimension = 3;
    double firstHeight = 0.1;
    double growthRate = 1.2;
    int layers = 10;
    // 3D SMESH ViscousLayers extrusion method:
    // -1=automatic official-method fallback, 0=Surface Offset + Smooth,
    // 1=Face Offset, 2=Node Offset.
    int extrusionMethod = -1;
    int sampling = 20;   // 旧工程兼容字段；当前 3D ViscousLayers 不使用。
    // true=all topological exterior faces, with wallIds used as exclusions;
    // false=only wallIds receive layers.
    bool automaticWall = true;
    QString wallIds;     // 原始 CAD Wall 或排除面 UI IDs。
    QString targetVolumeIds; // Empty = legacy assembly exterior; otherwise one-sided domain scope.
    bool limitToTargetVolumes = false;
    // 手动分块后的壁面，格式为 "region:face,region:face"。仅网格侧临时拓扑使用，
    // 不依赖建模历史；分块规则变化时会自动清空，避免旧局部编号错绑。
    QString partitionWallRefs;
};

inline double totalThickness(const Config& c)
{
    if (!(c.firstHeight > 0.0) || !(c.growthRate >= 1.0) ||
        !std::isfinite(c.firstHeight) || !std::isfinite(c.growthRate) || c.layers < 1)
        return 0.0;

    if (std::abs(c.growthRate - 1.0) < 1e-12)
        return c.firstHeight * c.layers;

    return c.firstHeight * (std::pow(c.growthRate, c.layers) - 1.0) /
           (c.growthRate - 1.0);
}

inline bool validate(const Config& c, QString* error = nullptr)
{
    if (error) error->clear();
    if(c.limitToTargetVolumes && c.targetVolumeIds.trimmed().isEmpty()) {
        if(error)*error=QStringLiteral("请至少选择一个边界层目标域。");
        return false;
    }
    if (c.dimension != 3)
    {
        if (error) *error = QStringLiteral("当前边界层仅支持三维体网格。");
        return false;
    }
    if (!(c.firstHeight > 0.0) || !std::isfinite(c.firstHeight))
    {
        if (error) *error = QStringLiteral("第一层高度必须大于 0。");
        return false;
    }
    if (!(c.growthRate >= 1.0) || !std::isfinite(c.growthRate))
    {
        if (error) *error = QStringLiteral("增长率必须大于等于 1。");
        return false;
    }
    if (c.layers < 1)
    {
        if (error) *error = QStringLiteral("边界层层数必须大于等于 1。");
        return false;
    }
    if (c.extrusionMethod < -1 || c.extrusionMethod > 2)
    {
        if (error) *error = QStringLiteral("边界层生成方式无效，请重新选择。");
        return false;
    }
    return true;
}


inline QJsonObject toJson(const Config& c)
{
    QJsonObject obj;
    obj[QStringLiteral("plan_uuid")] = c.planUuid.trimmed();
    obj[QStringLiteral("enabled")] = c.enabled;
    obj[QStringLiteral("dimension")] = c.dimension;
    obj[QStringLiteral("first_height")] = c.firstHeight;
    obj[QStringLiteral("growth_rate")] = c.growthRate;
    obj[QStringLiteral("layers")] = c.layers;
    obj[QStringLiteral("extrusion_method")] = c.extrusionMethod;
    obj[QStringLiteral("sampling")] = c.sampling;
    obj[QStringLiteral("automatic_wall")] = c.automaticWall;
    obj[QStringLiteral("wall_ids")] = c.wallIds.trimmed();
    obj[QStringLiteral("target_volume_ids")] = c.targetVolumeIds.trimmed();
    obj[QStringLiteral("limit_to_target_volumes")] = c.limitToTargetVolumes;
    obj[QStringLiteral("partition_wall_refs")] = c.partitionWallRefs.trimmed();
    return obj;
}

inline Config fromJson(const QJsonObject& obj)
{
    Config c;
    if (obj.isEmpty()) return c;

    c.planUuid = obj.value(QStringLiteral("plan_uuid")).toString().trimmed();
    c.enabled = obj.value(QStringLiteral("enabled")).toBool(false);
    const int storedDimension = obj.value(QStringLiteral("dimension")).toInt(3);
    c.dimension = 3;
    // 旧工程若保存的是 2D Gmsh BoundaryLayer，清理后不能把它误解释为
    // 3D SMESH ViscousLayers；保留参数值供用户参考，但默认关闭该旧配置。
    if (storedDimension != 3) c.enabled = false;
    c.firstHeight = obj.value(QStringLiteral("first_height")).toDouble(0.1);
    c.growthRate = obj.value(QStringLiteral("growth_rate")).toDouble(1.2);
    c.layers = std::max(1, obj.value(QStringLiteral("layers")).toInt(10));
    c.extrusionMethod = obj.value(QStringLiteral("extrusion_method")).toInt(-1);
    if (c.extrusionMethod < -1 || c.extrusionMethod > 2) c.extrusionMethod = -1;
    c.sampling = std::max(2, obj.value(QStringLiteral("sampling")).toInt(20));
    c.wallIds = obj.value(QStringLiteral("wall_ids")).toString().trimmed();
    c.targetVolumeIds = obj.value(QStringLiteral("target_volume_ids")).toString().trimmed();
    c.limitToTargetVolumes = obj.value(QStringLiteral("limit_to_target_volumes")).toBool(!c.targetVolumeIds.isEmpty());
    c.partitionWallRefs = obj.value(QStringLiteral("partition_wall_refs")).toString().trimmed();
    // Old projects did not persist the mode explicitly: non-empty IDs meant manual.
    c.automaticWall = obj.contains(QStringLiteral("automatic_wall"))
        ? obj.value(QStringLiteral("automatic_wall")).toBool(true)
        : (c.wallIds.isEmpty() && c.partitionWallRefs.isEmpty());
    return c;
}

inline Config load()
{
    Config c;
    c.targetVolumeIds = PublicVariables::instance().get(QStringLiteral("mesh.boundaryLayer.targetVolumeIds")).toString().trimmed();
    const auto limit=PublicVariables::instance().get(QStringLiteral("mesh.boundaryLayer.limitToTargetVolumes"));
    c.limitToTargetVolumes=limit.isValid()?limit.toBool():!c.targetVolumeIds.isEmpty();
    const QVariant planUuid = PublicVariables::instance().get(QStringLiteral("mesh.boundaryLayer.planUuid"));
    const QVariant enabled = PublicVariables::instance().get(PublicConstants::kMeshBoundaryLayerEnabled);
    const QVariant dim = PublicVariables::instance().get(PublicConstants::kMeshBoundaryLayerDimension);
    const QVariant h1 = PublicVariables::instance().get(PublicConstants::kMeshBoundaryLayerFirstHeight);
    const QVariant ratio = PublicVariables::instance().get(PublicConstants::kMeshBoundaryLayerGrowthRate);
    const QVariant layers = PublicVariables::instance().get(PublicConstants::kMeshBoundaryLayerLayers);
    const QVariant sampling = PublicVariables::instance().get(PublicConstants::kMeshBoundaryLayerSampling);
    const QVariant extrusionMethod = PublicVariables::instance().get(QStringLiteral("mesh.boundaryLayer.extrusionMethod"));
    const QVariant wallIds = PublicVariables::instance().get(PublicConstants::kMeshBoundaryLayerWallIds);
    const QVariant partitionWallRefs = PublicVariables::instance().get(QStringLiteral("mesh.boundaryLayer.partitionWallRefs"));
    const QVariant automaticWall = PublicVariables::instance().get(QStringLiteral("mesh.boundaryLayer.automaticWall"));

    if (planUuid.isValid()) c.planUuid = planUuid.toString().trimmed();
    if (enabled.isValid()) c.enabled = enabled.toBool();
    c.dimension = 3;
    // 同上：历史 2D Gmsh 边界层不自动迁移成 3D SMESH 边界层。
    if (dim.isValid() && dim.toInt() != 3) c.enabled = false;
    if (h1.isValid() && h1.toDouble() > 0.0) c.firstHeight = h1.toDouble();
    if (ratio.isValid() && ratio.toDouble() >= 1.0) c.growthRate = ratio.toDouble();
    if (layers.isValid() && layers.toInt() >= 1) c.layers = layers.toInt();
    if (sampling.isValid() && sampling.toInt() >= 2) c.sampling = sampling.toInt();
    if (extrusionMethod.isValid() && extrusionMethod.toInt() >= -1 && extrusionMethod.toInt() <= 2)
        c.extrusionMethod = extrusionMethod.toInt();
    if (wallIds.isValid()) c.wallIds = wallIds.toString().trimmed();
    if (partitionWallRefs.isValid()) c.partitionWallRefs = partitionWallRefs.toString().trimmed();
    c.automaticWall = automaticWall.isValid() ? automaticWall.toBool()
        : (c.wallIds.isEmpty() && c.partitionWallRefs.isEmpty());
    return c;
}

inline void save(const Config& c)
{
    PublicVariables::instance().set(QStringLiteral("mesh.boundaryLayer.targetVolumeIds"),c.targetVolumeIds.trimmed(),"mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.boundaryLayer.limitToTargetVolumes"),c.limitToTargetVolumes,"mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.boundaryLayer.planUuid"), c.planUuid.trimmed(), "mesh");
    PublicVariables::instance().set(PublicConstants::kMeshBoundaryLayerEnabled, c.enabled, "mesh");
    PublicVariables::instance().set(PublicConstants::kMeshBoundaryLayerDimension, 3, "mesh");
    PublicVariables::instance().set(PublicConstants::kMeshBoundaryLayerFirstHeight, c.firstHeight, "mesh");
    PublicVariables::instance().set(PublicConstants::kMeshBoundaryLayerGrowthRate, c.growthRate, "mesh");
    PublicVariables::instance().set(PublicConstants::kMeshBoundaryLayerLayers, c.layers, "mesh");
    PublicVariables::instance().set(PublicConstants::kMeshBoundaryLayerSampling, c.sampling, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.boundaryLayer.extrusionMethod"), c.extrusionMethod, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.boundaryLayer.automaticWall"), c.automaticWall, "mesh");
    PublicVariables::instance().set(PublicConstants::kMeshBoundaryLayerWallIds, c.wallIds.trimmed(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.boundaryLayer.partitionWallRefs"), c.partitionWallRefs.trimmed(), "mesh");
}

inline void reset()
{
    save(Config{});
}

inline bool applyToParams(Params& p, QString* error = nullptr)
{
    if (error) error->clear();
    p.blTargetVolumeUiIds.clear();
    const Config c = load();
    if (!c.planUuid.isEmpty() && !p.meshPlanUuid.isEmpty() && c.planUuid != p.meshPlanUuid)
    {
        p.useBoundaryLayer = false;
        p.blBoundaryUiIds.clear();
        return false;
    }
    if (!c.enabled || p.dimension != 3)
    {
        p.useBoundaryLayer = false;
        p.blBoundaryUiIds.clear();
        return false;
    }

    QString validationError;
    if (!validate(c, &validationError))
    {
        p.useBoundaryLayer = false;
        if (error) *error = validationError;
        return false;
    }

    p.useBoundaryLayer = true;
    p.blSize = c.firstHeight;
    p.blRatio = c.growthRate;
    p.blLayers = c.layers;
    p.blExtrusionMethod = c.extrusionMethod;
    p.blAutomaticWall = c.automaticWall;
    p.blBoundaryUiIds.clear();

    if(c.limitToTargetVolumes) {
        QSet<int> ids;QString reason;
        if(!MeshWorkerBase::parseEntityIds(c.targetVolumeIds,ids,reason)) {
            p.useBoundaryLayer=false;
            if(error)*error=QStringLiteral("边界层目标域无效：%1").arg(reason);
            return false;
        }
        for(int id:ids)p.blTargetVolumeUiIds.append(id);
        std::sort(p.blTargetVolumeUiIds.begin(),p.blTargetVolumeUiIds.end());
    }

    if (!c.automaticWall && c.wallIds.trimmed().isEmpty() && c.partitionWallRefs.trimmed().isEmpty())
    {
        p.useBoundaryLayer = false;
        if (error) *error = QStringLiteral("请在图形区至少选择一个壁面。");
        return false;
    }
    // Legacy/global Params only carry original CAD face ids. Partition wall refs are
    // consumed by the SMESH mixed Sweep path directly and must not be guessed back
    // to original CAD ids here.
    if (!c.partitionWallRefs.trimmed().isEmpty() && c.wallIds.trimmed().isEmpty())
    {
        p.useBoundaryLayer = false;
        if (error) *error = QStringLiteral("分块壁面边界层需要与扫掠混合网格一起生成。");
        return false;
    }

    if (!c.wallIds.trimmed().isEmpty())
    {
        QSet<int> ids;
        QString parseError;
        if (!MeshWorkerBase::parseEntityIds(c.wallIds, ids, parseError))
        {
            p.useBoundaryLayer = false;
            if (error) *error = QStringLiteral("边界层对象 ID 无效：%1").arg(parseError);
            return false;
        }
        QList<int> sorted = ids.values();
        std::sort(sorted.begin(), sorted.end());
        for (int id : sorted) p.blBoundaryUiIds.push_back(id);
    }
    return true;
}
} // namespace MeshBoundaryLayerSettings
