#pragma once

#include "MeshWorkerBase.h"

#include <QString>

enum class MeshingBackendKind
{
    Gmsh,
    SmeshNetgen
};

enum class MeshingMethodKind
{
    Global2D,
    Global3D,
    Global3DWithViscousLayers
};

enum class MeshingGeometryInput
{
    Step,
    Brep,
    PreferBrep
};

struct MeshingPlan
{
    bool valid = false;
    QString error;

    MeshingBackendKind backend = MeshingBackendKind::Gmsh;
    MeshingMethodKind method = MeshingMethodKind::Global3D;
    MeshingGeometryInput geometryInput = MeshingGeometryInput::Step;

    bool boundaryLayerEnabled = false;
    bool usesGmshSpecificOptions = true;
    bool supportsLocalControls = true;
    bool importGeneratedVtkDirectly = false;

    QString methodName;
    QString backendName;
    QString workflowHint;
    QString loadingText;
};

class MeshingRouter
{
public:
    static MeshingPlan resolveGlobal(const Params& p)
    {
        MeshingPlan plan;
        plan.boundaryLayerEnabled = p.useBoundaryLayer;

        if (p.meshMode != MeshMode::GlobalMesh)
        {
            plan.error = QStringLiteral("当前网格设置无效，请重新选择基础网格方法。");
            return plan;
        }

        if (p.dimension == 2)
        {
            if (p.useBoundaryLayer)
            {
                plan.error = QStringLiteral(
                    "二维面网格暂不支持边界层，请关闭边界层后生成。");
                return plan;
            }

            plan.valid = true;
            plan.backend = MeshingBackendKind::Gmsh;
            plan.method = MeshingMethodKind::Global2D;
            plan.geometryInput = MeshingGeometryInput::Step;
            plan.usesGmshSpecificOptions = true;
            plan.importGeneratedVtkDirectly = false;
            plan.methodName = QStringLiteral("2D 面网格");
            plan.backendName = QStringLiteral("Gmsh");
            plan.workflowHint = QStringLiteral("生成二维表面网格。");
            plan.loadingText = QStringLiteral("正在生成二维网格...");
            return plan;
        }

        if (p.dimension != 3)
        {
            plan.error = QStringLiteral("不支持的网格维度：%1").arg(p.dimension);
            return plan;
        }

        const bool wantsSmesh = (p.globalMeshingBackend == 0);
        if (wantsSmesh)
        {
            if (p.elemType != 3)
            {
                plan.error = QStringLiteral(
                    "当前 SMESH/NETGEN 自动体网格仅支持四面体。");
                return plan;
            }

            plan.valid = true;
            plan.backend = MeshingBackendKind::SmeshNetgen;
            plan.method = p.useBoundaryLayer
                ? MeshingMethodKind::Global3DWithViscousLayers
                : MeshingMethodKind::Global3D;
            plan.geometryInput = MeshingGeometryInput::Brep;
            plan.usesGmshSpecificOptions = false;
            plan.supportsLocalControls = true;
            plan.importGeneratedVtkDirectly = true;
            plan.methodName = p.useBoundaryLayer
                ? QStringLiteral("四面体 + 边界层")
                : QStringLiteral("自动四面体");
            plan.backendName = QStringLiteral("自动体网格");
            plan.workflowHint = p.useBoundaryLayer
                ? QStringLiteral("生成三维体网格，并在所选壁面附近生成边界层。")
                : QStringLiteral("生成稳健的三维四面体网格，并应用当前局部细化设置。");
            plan.loadingText = p.useBoundaryLayer
                ? QStringLiteral("正在生成带边界层的体网格...")
                : QStringLiteral("正在生成三维体网格...");
            return plan;
        }

        if (p.useBoundaryLayer)
        {
            plan.error = QStringLiteral(
                "当前所选网格方法不支持边界层。请改用支持边界层的三维体网格方法，或关闭边界层。");
            return plan;
        }

        plan.valid = true;
        plan.backend = MeshingBackendKind::Gmsh;
        plan.method = MeshingMethodKind::Global3D;
        plan.geometryInput = MeshingGeometryInput::Step;
        plan.usesGmshSpecificOptions = true;
        plan.supportsLocalControls = true;
        plan.importGeneratedVtkDirectly = false;
        plan.methodName = QStringLiteral("三维四面体");
        plan.backendName = QStringLiteral("Gmsh");
        plan.workflowHint = QStringLiteral("生成三维四面体网格，可在高级设置中选择算法，并应用当前局部细化设置。");
        plan.loadingText = QStringLiteral("正在生成三维体网格...");
        return plan;
    }
};
