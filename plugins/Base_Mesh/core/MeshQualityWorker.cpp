#include "MeshQualityWorker.h"
#include "GmshRuntime.h"
#include "../MeshElementTypes.h"

#include <vtkCell.h>
#include <vtkPoints.h>
#include <vtkUnstructuredGrid.h>

#include <cmath>
#include <limits>
#include <utility>
#include <unordered_map>
#include <vector>
#include <map>
#include <set>
#include <algorithm>

MeshQualityWorker::MeshQualityWorker(vtkSmartPointer<vtkUnstructuredGrid> grid, QObject* parent)
    : QObject(parent), m_grid(std::move(grid)) {}

void MeshQualityWorker::runCheck()
{
    GmshRuntime::Exclusive runtime(false);
    if (!runtime.acquired())
    {
        emit checkFinished(false, "已有 Gmsh 网格任务正在执行，暂不能进行质量检查。", m_metricResults);
        return;
    }

    // Quality must describe the grid currently shown to the user, not whichever
    // process-global Gmsh model happens to be current. Preserve that model, build
    // a temporary discrete snapshot from the VTK grid, and restore it afterwards.
    std::string previousModel;
    std::vector<std::string> modelNames;
    try
    {
        gmsh::model::list(modelNames);
        if (!modelNames.empty()) gmsh::model::getCurrent(previousModel);
    }
    catch (...) {}

    std::string qualityModel;
    auto restoreModel = [&]()
    {
        if (!qualityModel.empty())
        {
            try { gmsh::model::setCurrent(qualityModel); gmsh::model::remove(); } catch (...) {}
        }
        if (!previousModel.empty())
        {
            try
            {
                std::vector<std::string> remaining;
                gmsh::model::list(remaining);
                if (std::find(remaining.begin(), remaining.end(), previousModel) != remaining.end())
                    gmsh::model::setCurrent(previousModel);
            }
            catch (...) {}
        }
    };

    try
    {
        if (m_grid && m_grid->GetNumberOfCells() > 0)
        {
            std::set<std::string> existing(modelNames.begin(), modelNames.end());
            int suffix = 1;
            do { qualityModel = "BaseMesh_QualitySnapshot_" + std::to_string(suffix++); }
            while (existing.count(qualityModel));
            gmsh::model::add(qualityModel);

            QString importError;
            if (!buildTemporaryGmshSnapshot(importError))
            {
                restoreModel();
                emit checkFinished(false, importError.isEmpty()
                    ? QStringLiteral("当前显示网格无法转换为质量检查模型。") : importError, m_metricResults);
                return;
            }
            emit log(QString("[质量检查] 开始检查，共 %1 个单元。")
                .arg(static_cast<qulonglong>(m_grid->GetNumberOfCells())));
        }
        else
        {
            emit log("未取得当前 VTK 网格，回退检查当前 Gmsh 模型。");
        }


        if (!m_meshCore.buildFromGmsh())
        {
            const QString msg = m_inputUnsupported3D > 0
                ? QString("当前网格包含 %1 个暂不支持质量评估的 3D 单元，且没有可检查的四面体、六面体、三棱柱或金字塔单元。")
                    .arg(static_cast<qulonglong>(m_inputUnsupported3D))
                : QStringLiteral("网格拓扑建立失败：没有可检查的受支持 3D 单元。");
            restoreModel();
            emit checkFinished(false, msg, m_metricResults);
            return;
        }

        m_metricResults.clear();
        m_metricResults.reserve(8);
        runQualityChecks();
        if (m_grid) {
            const auto& cells = m_meshCore.cells();
            const auto& faces = m_meshCore.faces();
            const std::set<int> faceMetrics{7,8,16,23};
            for (auto& metric : m_metricResults) {
                std::set<std::size_t> ids(metric.failedCellIds.begin(), metric.failedCellIds.end());
                for (auto tag : metric.failedTags) {
                    if (faceMetrics.count(metric.id)) {
                        if (tag == 0 || tag > faces.size()) continue;
                        const auto& face = faces[tag - 1];
                        for (int index : {face.ownerCell, face.neighborCell})
                            if (index >= 0 && std::size_t(index) < cells.size() && cells[index].tag > 0)
                                ids.insert(cells[index].tag - 1);
                    } else if (tag > 0 && tag <= std::size_t(m_grid->GetNumberOfCells())) ids.insert(tag - 1);
                }
                metric.failedCellIds.assign(ids.begin(), ids.end());
                if (metric.id == 21 && metric.failedCount) {
                    std::vector<bool> used(std::size_t(m_grid->GetNumberOfPoints()), false);
                    for (vtkIdType cid=0; cid<m_grid->GetNumberOfCells(); ++cid) {
                        auto* cell=m_grid->GetCell(cid);
                        if (!cell || cell->GetCellDimension()!=3) continue;
                        for (vtkIdType j=0;j<cell->GetNumberOfPoints();++j) used[std::size_t(cell->GetPointId(j))]=true;
                    }
                    for (std::size_t i=0;i<used.size();++i) if(!used[i]) metric.failedPointIds.push_back(i);
                }
            }
        }

        const std::size_t unsupported = m_meshCore.unsupportedCellCount() + m_inputUnsupported3D;
        restoreModel();
        if (unsupported > 0)
        {
            const QString summary = QString("质量检查已完成，但有 %1 个暂不支持的体单元未纳入评估。")
                                        .arg(static_cast<qulonglong>(unsupported));
            emit log("[WARN] " + summary);
            emit checkFinished(false, summary, m_metricResults);
            return;
        }

        const QString summary = QStringLiteral("[质量检查] 已完成，共 %1 项。").arg(m_metricResults.size());
        emit log(summary);
        emit checkFinished(true, summary, m_metricResults);
    }
    catch (const std::exception& e)
    {
        restoreModel();
        emit checkFinished(false, QString("质量检查异常：%1").arg(QString::fromLocal8Bit(e.what())), m_metricResults);
    }
    catch (...)
    {
        restoreModel();
        emit checkFinished(false, QStringLiteral("质量检查发生未知异常。"), m_metricResults);
    }
}

bool MeshQualityWorker::buildTemporaryGmshSnapshot(QString& error)
{
    error.clear();
    m_inputUnsupported3D = 0;
    if (!m_grid || m_grid->GetNumberOfPoints() <= 0 || m_grid->GetNumberOfCells() <= 0)
    {
        error = QStringLiteral("当前显示网格为空。");
        return false;
    }

    struct CellRecord
    {
        vtkIdType cellId{-1};
        int gmshType{0};
        std::vector<std::size_t> gmshNodes;
    };
    std::vector<CellRecord> records;
    records.reserve(static_cast<std::size_t>(m_grid->GetNumberOfCells()));
    std::set<vtkIdType> supportedPointIds;

    for (vtkIdType cid = 0; cid < m_grid->GetNumberOfCells(); ++cid)
    {
        vtkCell* cell = m_grid->GetCell(cid);
        if (!cell || cell->GetCellDimension() != 3) continue;

        int gmshType = 0;
        if (!MeshElementTypes::gmshTypeFromVtk(cell->GetCellType(),
            static_cast<int>(cell->GetNumberOfPoints()), gmshType))
        {
            ++m_inputUnsupported3D;
            continue;
        }

        MeshElementTypes::Info info;
        if (!MeshElementTypes::fromGmsh(gmshType, info) || info.dim != 3 ||
            info.gmshNodeCount != cell->GetNumberOfPoints())
        {
            ++m_inputUnsupported3D;
            continue;
        }

        CellRecord rec;
        rec.cellId = cid;
        rec.gmshType = gmshType;
        rec.gmshNodes.reserve(static_cast<std::size_t>(info.gmshNodeCount));
        bool valid = true;
        for (int gi = 0; gi < info.gmshNodeCount; ++gi)
        {
            const int vi = MeshElementTypes::vtkNodeIndexForGmsh(gmshType, gi);
            if (vi < 0 || vi >= cell->GetNumberOfPoints()) { valid = false; break; }
            const vtkIdType pid = cell->GetPointId(vi);
            if (pid < 0 || pid >= m_grid->GetNumberOfPoints()) { valid = false; break; }
            rec.gmshNodes.push_back(static_cast<std::size_t>(pid) + 1);
            supportedPointIds.insert(pid);
        }
        if (!valid)
        {
            ++m_inputUnsupported3D;
            continue;
        }
        records.push_back(std::move(rec));
    }

    if (records.empty())
    {
        error = m_inputUnsupported3D > 0
            ? QString("当前网格的 3D 单元类型暂不支持质量检查（数量 %1）。")
                .arg(static_cast<qulonglong>(m_inputUnsupported3D))
            : QStringLiteral("当前网格没有三维体单元，无法进行体网格质量检查。");
        return false;
    }

    for (vtkIdType pid = 0; pid < m_grid->GetNumberOfPoints(); ++pid) {
        double point[3]; m_grid->GetPoint(pid, point);
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2])) {
            error = QStringLiteral("节点 %1 的坐标无效，请检查网格数据。").arg(pid);
            return false;
        }
    }
    const int volumeTag = gmsh::model::addDiscreteEntity(3);
    std::vector<std::size_t> nodeTags;
    std::vector<double> coords;
    // When every 3D cell is supported, include every VTK point so Unused Node is
    // meaningful. With unsupported cells, include only supported-cell points to
    // avoid falsely reporting their valid nodes as unused in the partial report.
    if (m_inputUnsupported3D == 0)
    {
        nodeTags.reserve(static_cast<std::size_t>(m_grid->GetNumberOfPoints()));
        coords.reserve(static_cast<std::size_t>(m_grid->GetNumberOfPoints()) * 3);
        for (vtkIdType pid = 0; pid < m_grid->GetNumberOfPoints(); ++pid)
        {
            double p[3]{}; m_grid->GetPoint(pid, p);
            nodeTags.push_back(static_cast<std::size_t>(pid) + 1);
            coords.insert(coords.end(), {p[0], p[1], p[2]});
        }
    }
    else
    {
        nodeTags.reserve(supportedPointIds.size());
        coords.reserve(supportedPointIds.size() * 3);
        for (vtkIdType pid : supportedPointIds)
        {
            double p[3]{}; m_grid->GetPoint(pid, p);
            nodeTags.push_back(static_cast<std::size_t>(pid) + 1);
            coords.insert(coords.end(), {p[0], p[1], p[2]});
        }
    }
    gmsh::model::mesh::addNodes(3, volumeTag, nodeTags, coords);

    std::map<int, std::vector<std::size_t>> elemTagsByType;
    std::map<int, std::vector<std::size_t>> elemNodesByType;
    for (const CellRecord& rec : records)
    {
        elemTagsByType[rec.gmshType].push_back(static_cast<std::size_t>(rec.cellId) + 1);
        auto& dst = elemNodesByType[rec.gmshType];
        dst.insert(dst.end(), rec.gmshNodes.begin(), rec.gmshNodes.end());
    }
    for (const auto& item : elemTagsByType)
        gmsh::model::mesh::addElementsByType(volumeTag, item.first, item.second, elemNodesByType[item.first]);

    return true;
}

void MeshQualityWorker::runQualityChecks()
{
    const auto& faces = m_meshCore.faces();
    const auto& cells = m_meshCore.cells();
    std::vector<std::size_t> qualityTags;
    for (const auto& cell : cells) qualityTags.push_back(cell.tag);
    auto qualityValues = [&](const std::string& name) {
        std::unordered_map<std::size_t, double> result;
        try {
            std::vector<double> values;
            gmsh::model::mesh::getElementQualities(qualityTags, values, name);
            for (std::size_t i = 0; i < std::min(values.size(), qualityTags.size()); ++i)
                result.emplace(qualityTags[i], values[i]);
        } catch (...) {
            emit log(QStringLiteral("[WARN][质量检查] 部分质量值无法直接读取，已改用几何计算。"));
        }
        return result;
    };
    const auto volumes = qualityValues("volume");
    // gmsh minSJ can be 1 for linear simplex elements despite visible
    // corner distortions; use one consistent per-cell corner metric instead.
    // The volume check still uses the native Gmsh result.
    auto addMetric = [&](int id) -> MetricResult& {
        const auto& meta = s_metricMetaMap.at(id);
        MetricResult result;
        result.id = id;
        result.name = meta.name;
        result.standard = meta.standard;
        result.description = meta.description;
        m_metricResults.push_back(std::move(result));
        return m_metricResults.back();
    };
    auto sample = [](MetricResult& result, double value, bool failed, std::size_t tag,
                     double& sum, std::size_t& count) {
        // Keep malformed samples out of aggregate values, but never pass them.
        if (std::isfinite(value)) {
            result.minVal = std::min(result.minVal, value);
            result.maxVal = std::max(result.maxVal, value);
            sum += value;
            ++count;
        }
        if (failed || !std::isfinite(value)) {
            ++result.failedCount;
            result.failedTags.push_back(tag);
        }
    };
    auto finish = [](MetricResult& result, double sum, std::size_t count) {
        result.avgVal = count && std::isfinite(sum) ? sum / double(count) : 0.0;
        result.isPassed = result.failedCount == 0;
    };
    {
        auto& result = addMetric(1); double sum = 0; std::size_t count = 0;
        for (const auto& cell : cells) {
            const auto found = volumes.find(cell.tag);
            const double value = found != volumes.end() && std::isfinite(found->second)
                ? found->second : m_meshCore.calcCellVolume(cell);
            sample(result, value, value <= 0, cell.tag, sum, count);
        }
        finish(result, sum, count);
    }
    {
        auto& result = addMetric(6); double sum = 0; std::size_t count = 0;
        for (const auto& cell : cells) {
            const double value = m_meshCore.calcAspectRatio(cell);
            sample(result, value, value > 10, cell.tag, sum, count);
        }
        finish(result, sum, count);
    }
    const bool hasInternalFaces = std::any_of(faces.begin(), faces.end(),
        [](const Face& face) { return face.neighborCell >= 0 && face.incidenceCount == 2; });
    if (hasInternalFaces) for (int id : {7, 8}) {
        auto& result = addMetric(id); double sum = 0; std::size_t count = 0;
        for (const auto& face : faces) {
            if (face.neighborCell < 0 || face.incidenceCount != 2) continue;
            const double value = id == 7 ? m_meshCore.calcSkewness(face) : m_meshCore.calcNonOrthogonality(face);
            sample(result, value, value > (id == 7 ? 0.85 : 70.0), face.tag, sum, count);
        }
        finish(result, sum, count);
    }
    {
        auto& result = addMetric(12); double sum = 0; std::size_t count = 0;
        for (const auto& cell : cells) {
            const double value = m_meshCore.calcMinJacobian(cell);
            sample(result, value, value <= 0, cell.tag, sum, count);
        }
        finish(result, sum, count);
    }
    const bool hasQuadFaces = std::any_of(faces.begin(), faces.end(),
        [](const Face& face) { return face.nodeTags.size() == 4; });
    if (hasQuadFaces) {
        auto& result = addMetric(16); double sum = 0; std::size_t count = 0;
        for (const auto& face : faces) {
            if (face.nodeTags.size() != 4) continue;
            const double value = m_meshCore.calcWarpage(face);
            sample(result, value, value > 15, face.tag, sum, count);
        }
        finish(result, sum, count);
    }
    {
        auto& result = addMetric(21);
        result.failedCount = m_meshCore.checkUnusedNodes();
        result.isPassed = result.failedCount == 0;
    }
    {
        auto& result = addMetric(23);
        result.isPassed = m_meshCore.checkBoundaryIntegrity();
        for (const auto& cell : cells) if (!m_meshCore.isCellClosed(cell)) {
            result.isPassed = false;
            result.failedCellIds.push_back(cell.tag - 1);
        }
        if (!result.isPassed) {
            using Edge = std::pair<std::size_t, std::size_t>;
            std::map<Edge, std::vector<std::size_t>> edgeFaces;
            std::set<std::size_t> badFaces;
            for (const auto& face : faces) {
                if (face.incidenceCount > 2 || face.nodeTags.size() < 3) badFaces.insert(face.tag);
                if (face.incidenceCount != 1) continue;
                for (std::size_t i = 0; i < face.nodeTags.size(); ++i) {
                    auto a = face.nodeTags[i], b = face.nodeTags[(i + 1) % face.nodeTags.size()];
                    if (a > b) std::swap(a, b);
                    edgeFaces[{a, b}].push_back(face.tag);
                }
            }
            for (const auto& edge : edgeFaces)
                if (edge.second.size() != 2) badFaces.insert(edge.second.begin(), edge.second.end());
            result.failedTags.assign(badFaces.begin(), badFaces.end());
            result.failedCount = 1;
        }
    }
}
