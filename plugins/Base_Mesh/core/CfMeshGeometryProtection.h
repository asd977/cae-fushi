#pragma once

#include "CfMeshSettings.h"

#include <QTextStream>

#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Pnt.hxx>

#include <vtkDataSet.h>
#include <vtkSmartPointer.h>
#include <vtkStaticPointLocator.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace CfMeshGeometryProtection
{
struct Corner
{
    gp_Pnt point;
    double tolerance = 0.0;
};

inline std::vector<Corner> collectCorners(const TopoDS_Shape& shape, double targetSize)
{
    TopTools_IndexedDataMapOfShapeListOfShape vertexEdges;
    TopExp::MapShapesAndUniqueAncestors(shape, TopAbs_VERTEX, TopAbs_EDGE, vertexEdges);
    std::vector<Corner> corners;
    for (int i = 1; i <= vertexEdges.Extent(); ++i)
    {
        // 三条及以上独立 CAD 边相交才作为拐角，避免把光滑边上的分段点全部细化。
        if (vertexEdges.FindFromIndex(i).Extent() < 3)
            continue;
        const TopoDS_Vertex vertex = TopoDS::Vertex(vertexEdges.FindKey(i));
        const gp_Pnt point = BRep_Tool::Pnt(vertex);
        const double tolerance = std::max(10.0 * BRep_Tool::Tolerance(vertex), targetSize * 1e-4);
        corners.push_back({point, tolerance});
    }
    return corners;
}

inline double cornerCellSize(double targetSize, const CfMeshSettings& settings)
{
    return targetSize * settings.cornerSizeRatio;
}

inline void writeSettings(QTextStream& stream, const std::vector<Corner>& corners, double targetSize,
                          const CfMeshSettings& settings)
{
    if (!settings.isValid() || !(targetSize > 0.0) || !std::isfinite(targetSize))
        throw std::runtime_error("cfMesh 几何保护参数无效");
    // 原版与 OpenFOAM 集成版使用的约束键均写入，回读后还独立核对 CAD 角点。
    stream << "enforceGeometryConstraints " << (settings.enforceGeometry ? 1 : 0) << ";\n"
           << "enforceConstraints " << (settings.enforceGeometry ? 1 : 0) << ";\n";
    if (!settings.refineCorners || corners.empty())
        return;

    // 小范围球形细化覆盖拐角，不对整个壁面/流道施加更细的全局尺寸。
    stream << "\nobjectRefinements\n{\n";
    for (std::size_t i = 0; i < corners.size(); ++i)
    {
        const gp_Pnt& point = corners[i].point;
        stream << "    cadCorner_" << static_cast<qulonglong>(i + 1) << "\n    {\n"
               << "        type sphere;\n"
               << "        cellSize " << cornerCellSize(targetSize, settings) << ";\n"
               << "        centre (" << point.X() << ' ' << point.Y() << ' ' << point.Z() << ");\n"
               << "        radius " << targetSize * settings.cornerRadiusFactor << ";\n"
               << "    }\n";
    }
    stream << "}\n";
}

struct CornerCheck
{
    std::size_t mismatches = 0;
    double maxDeviation = 0.0;
    double worstDeviation = 0.0;
    double worstTolerance = 0.0;
    gp_Pnt worstCorner;
};

inline CornerCheck checkCorners(vtkDataSet* grid, const std::vector<Corner>& corners)
{
    CornerCheck result;
    if (corners.empty())
        return result;
    if (!grid || grid->GetNumberOfPoints() <= 0)
        throw std::runtime_error("cfMesh 网格没有可供拐角检查的节点");

    auto locator = vtkSmartPointer<vtkStaticPointLocator>::New();
    locator->SetDataSet(grid);
    locator->BuildLocator();
    for (const Corner& corner : corners)
    {
        const double position[] = {corner.point.X(), corner.point.Y(), corner.point.Z()};
        const vtkIdType pointId = locator->FindClosestPoint(position);
        if (pointId < 0)
            throw std::runtime_error("cfMesh 拐角检查无法定位网格节点");
        double nearest[3];
        grid->GetPoint(pointId, nearest);
        const double distance = std::sqrt(
            (position[0] - nearest[0]) * (position[0] - nearest[0]) +
            (position[1] - nearest[1]) * (position[1] - nearest[1]) +
            (position[2] - nearest[2]) * (position[2] - nearest[2]));
        result.maxDeviation = std::max(result.maxDeviation, distance);
        if (distance > corner.tolerance)
        {
            ++result.mismatches;
            if (distance > result.worstDeviation)
            {
                result.worstCorner = corner.point;
                result.worstTolerance = corner.tolerance;
                result.worstDeviation = distance;
            }
        }
    }
    return result;
}
}
