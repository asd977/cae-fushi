#include "MeshSingleWorker.h"
#include <QFileInfo>
#include <gmsh.h>
#include <set>
#include <map>
#include <algorithm>
#include <stdexcept>


MeshSingleWorker::MeshSingleWorker(Params p, QObject* parent)
    : MeshWorkerBase(std::move(p), parent)
{
}

void MeshSingleWorker::run()
{
    try
    {
        GmshRuntime::Exclusive runtime(false);
        if (!runtime.acquired())
        {
            emit finishedFail(QStringLiteral("已有 Gmsh 网格任务正在执行，请等待当前任务结束后再试。"));
            return;
        }

        emit log("开始生成局部网格预览...");
        ensureGmshInitialized();

        if (m_p.singleUiIdList.isEmpty())
        {
            emit finishedFail(QStringLiteral("未指定需要生成网格的几何体。"));
            return;
        }

        gmsh::clear();
        gmsh::model::add("single_mesh");
        // GmshRuntime 在任务之间保持初始化状态；clear() 清模型但不重置 Option。
        // 单体任务先恢复可见性开关，避免前一网格任务的状态影响当前任务。
        gmsh::option::setNumber("Mesh.MeshOnlyVisible", 0);

        gmsh::option::setNumber("Geometry.Tolerance", m_p.tolerance);
        processGeometryAndTopology();

        buildUiMappings();
        createPhysicalGroupsAllDims();

        setupMeshOptions();
        emit log(QString("自适应网格尺寸：下限=%1，上限=%2，尺寸倍率=%3")
            .arg(m_p.lenMin, 0, 'g', 12)
            .arg(m_p.lenMax, 0, 'g', 12)
            .arg(m_p.sizeFactor, 0, 'g', 12));
        applyLocalControls();
        generateMesh();

        // No historical mesh is re-injected. The cumulative selected volumes
        // are regenerated together in the same conformal model, so shared
        // interface nodes stay identical.
        cacheAndMergeEntityMeshes();
        exportResults();

        emit log("单体累计剖分完成，共节点拓扑保持有效。");
        runtime.release();
        emit finishedOKWithCache(m_tempMshPath, m_tempVtkPath, m_tempNasPath, m_historyMeshCache);
    }
    catch (const std::exception& e)
    {
        emit finishedFail(QString("异常：%1").arg(e.what()));
    }
    catch (...)
    {
        emit finishedFail("未知异常。");
    }
}

void MeshSingleWorker::processGeometryAndTopology()
{
    std::set<int> selected(m_p.singleUiIdList.begin(), m_p.singleUiIdList.end());
    for (const auto& item : m_historyMeshCache) selected.insert(item.first);
    importNativeGeometry(m_p.enableConformalMesh, selected);
    for (int id : selected)
        if (m_volumeUiToTags.value(id).isEmpty())
            throw std::runtime_error("Selected CAD body has no native topology descendants");
}

void MeshSingleWorker::generateMesh()
{
    gmsh::option::setNumber("Mesh.RecombineAll", 0);
    gmsh::option::setNumber("Mesh.Recombine3DAll", 0);
    gmsh::option::setNumber("Mesh.Recombine3DLevel", 0);
    gmsh::option::setNumber("Mesh.Recombine3DConformity", 0);
    gmsh::option::setNumber("Mesh.SubdivisionAlgorithm", 0);

    // generate(3) 会先生成边界面网格；与整体剖分保持一致，
    // 显式使用 Gmsh 的 Frontal-Delaunay(6) 生成 2D 边界面。
    gmsh::option::setNumber("Mesh.Algorithm", 6);

    const bool gmsh3DRecombine = (m_p.elemType == 4);
    if (gmsh3DRecombine)
    {
        // 与整体剖分保持同一语义：真正的 Gmsh experimental 3D recombination
        // 由 R-tree(Algorithm3D=9) 驱动，不再用 SubdivisionAlgorithm=2 假装全 Hex。
        gmsh::option::setNumber("Mesh.Algorithm3D", 9);
        gmsh::option::setNumber("Mesh.Recombine3DAll", 1);
        gmsh::option::setNumber("Mesh.Recombine3DLevel", 2);
        gmsh::option::setNumber("Mesh.Recombine3DConformity", 2);
        emit log(QStringLiteral("[Gmsh 3D Recombine] 单体模式固定使用 R-tree(9)，Level=2，Conformity=2。"));
    }
    else
    {
        gmsh::option::setNumber("Mesh.Algorithm3D", m_p.algorithm);
        emit log(QString("单体 3D 网格：表面 Frontal-Delaunay(6)，体算法=%1").arg(m_p.algorithm));
    }

    m_cumulativeUiIds.clear();
    for (const auto& it : m_historyMeshCache)
        m_cumulativeUiIds.insert(it.first);
    for (int uiId : m_p.singleUiIdList)
        m_cumulativeUiIds.insert(uiId);

    QSet<int> uniqueVolumeTags;
    QStringList missing;
    for (int uiId : m_cumulativeUiIds)
    {
        const auto tags = resolveEntityTagsByPhysicalUiId(3, uiId);
        if (tags.empty())
        {
            missing << QString::number(uiId);
            continue;
        }
        for (int tag : tags) uniqueVolumeTags.insert(tag);
    }
    if (!missing.isEmpty())
        throw std::runtime_error(QString("以下 UI 体无法映射到当前 Gmsh 拓扑：%1")
            .arg(missing.join(", ")).toStdString());
    if (uniqueVolumeTags.isEmpty())
        throw std::runtime_error("没有可剖分的目标体。");

    m_targetVolumeTags = QVector<int>(uniqueVolumeTags.begin(), uniqueVolumeTags.end());
    std::sort(m_targetVolumeTags.begin(), m_targetVolumeTags.end());

    std::set<std::pair<int, int>> targetEntities;
    std::vector<std::pair<int, int>> inputVolumes;
    for (int tag : m_targetVolumeTags)
    {
        targetEntities.insert({3, tag});
        inputVolumes.push_back({3, tag});
    }

    std::vector<std::pair<int, int>> boundaryEntities;
    gmsh::model::getBoundary(inputVolumes, boundaryEntities, false, true, true);
    for (const auto& ent : boundaryEntities)
        targetEntities.insert({ent.first, std::abs(ent.second)});

    gmsh::option::setNumber("Mesh.MeshOnlyVisible", 1);
    std::vector<std::pair<int, int>> allEntities;
    gmsh::model::getEntities(allEntities);
    gmsh::model::setVisibility(allEntities, 0, true);

    std::vector<std::pair<int, int>> targetsVec(targetEntities.begin(), targetEntities.end());
    gmsh::model::setVisibility(targetsVec, 1, true);
    gmsh::model::mesh::clear();

    emit log(QString("所选区域预览：已选择 %1 个几何体，将统一重新生成以保持共享界面共节点。（内部体数量：%2）")
        .arg(m_cumulativeUiIds.size()).arg(m_targetVolumeTags.size()));

    try
    {
        // generate(3) 会自动生成所需的 1D/2D 边界；无需重复调用 generate(1/2)。
        gmsh::model::mesh::generate(3);
    }
    catch (...)
    {
        gmsh::option::setNumber("Mesh.MeshOnlyVisible", 0);
        gmsh::model::setVisibility(allEntities, 1, true);
        throw;
    }

    gmsh::option::setNumber("Mesh.MeshOnlyVisible", 0);
    gmsh::model::setVisibility(allEntities, 1, true);

    if (gmsh3DRecombine) validateHexDominantMesh(QStringLiteral("单体 Gmsh R-tree 3D Recombine"));
    doMeshElementCheck();
    emit log("累计目标体网格生成结束。");
}

void MeshSingleWorker::cacheAndMergeEntityMeshes()
{
    emit log("正在更新累计单体选择缓存（不再重编号/回灌历史节点）...");

    std::map<int, MeshCache> updated;
    for (int uiId : m_cumulativeUiIds)
    {
        MeshCache cache;
        const auto volumeTags = resolveEntityTagsByPhysicalUiId(3, uiId);
        if (volumeTags.empty())
            continue;

        std::map<std::size_t, std::array<double, 3>> nodeMap;
        std::map<int, std::pair<std::vector<std::size_t>, std::vector<std::size_t>>> elemByType;

        for (int volumeTag : volumeTags)
        {
            std::vector<std::size_t> nodeTags;
            std::vector<double> coords;
            std::vector<double> parametric;
            gmsh::model::mesh::getNodes(nodeTags, coords, parametric, 3, volumeTag, true, false);
            for (std::size_t i = 0; i < nodeTags.size(); ++i)
            {
                if (3 * i + 2 < coords.size())
                    nodeMap[nodeTags[i]] = {coords[3 * i], coords[3 * i + 1], coords[3 * i + 2]};
            }

            std::vector<int> types;
            std::vector<std::vector<std::size_t>> elemTags;
            std::vector<std::vector<std::size_t>> elemNodes;
            gmsh::model::mesh::getElements(types, elemTags, elemNodes, 3, volumeTag);
            for (std::size_t i = 0; i < types.size(); ++i)
            {
                auto& bucket = elemByType[types[i]];
                if (i < elemTags.size())
                    bucket.first.insert(bucket.first.end(), elemTags[i].begin(), elemTags[i].end());
                if (i < elemNodes.size())
                    bucket.second.insert(bucket.second.end(), elemNodes[i].begin(), elemNodes[i].end());
            }
        }

        cache.nodeTags.reserve(nodeMap.size());
        cache.coord.reserve(nodeMap.size() * 3);
        for (const auto& item : nodeMap)
        {
            cache.nodeTags.push_back(item.first);
            cache.coord.push_back(item.second[0]);
            cache.coord.push_back(item.second[1]);
            cache.coord.push_back(item.second[2]);
        }

        for (const auto& item : elemByType)
        {
            cache.elementTypes.push_back(item.first);
            cache.elementTags.push_back(item.second.first);
            cache.nodeTagsByElement.push_back(item.second.second);
        }

        updated[uiId] = std::move(cache);
    }

    m_historyMeshCache = std::move(updated);
    emit log(QString("累计选择缓存已更新：%1 个 UI 体。历史网格未重新编号，共节点不会被拆开。")
        .arg(m_historyMeshCache.size()));
}
