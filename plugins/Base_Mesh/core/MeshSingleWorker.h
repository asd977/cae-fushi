#pragma once
#include "MeshWorkerBase.h"
#include <map>
#include <vector>
#include <array>
#include <QMetaType>


struct MeshCache {
    std::vector<size_t> nodeTags;
    std::vector<double> coord;
    std::vector<double> parametricCoord;
    std::vector<int> elementTypes;
    std::vector<std::vector<size_t>> elementTags;
    std::vector<std::vector<size_t>> nodeTagsByElement;
};


using MeshCacheMap = std::map<int, MeshCache>;
Q_DECLARE_METATYPE(MeshCacheMap)

class MeshSingleWorker : public MeshWorkerBase
{
    Q_OBJECT
public:
    explicit MeshSingleWorker(Params p, QObject* parent = nullptr);
    virtual ~MeshSingleWorker() = default;

    // 构造函数传入当前的历史缓存副本，或提供设置接口
    void setHistoryCache(const MeshCacheMap& cache) {
        m_historyMeshCache = cache;
    }

signals:
    void finishedOKWithCache(const QString& msh, const QString& vtk, const QString& nas, MeshCacheMap updatedCache);

public slots:
    void run() override;

private:
    void processGeometryAndTopology();
    void generateMesh();
    void cacheAndMergeEntityMeshes();

    // 存储累计单体选择缓存（Key: 稳定的 UI 体 ID，不再使用易变化的 Gmsh Tag）
    MeshCacheMap m_historyMeshCache;
    QSet<int> m_cumulativeUiIds;
    QVector<int> m_targetVolumeTags;
};