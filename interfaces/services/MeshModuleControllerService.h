#ifndef MESH_MODULE_CONTROLLER_SERVICE_H
#define MESH_MODULE_CONTROLLER_SERVICE_H

#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>
#include <QtGlobal>
#include <QJsonObject>
#include <functional>
#include <struct/MeshMap.h>

struct DomainKey
{
    QString category;
    int dim = -1;
    int id = 0;

    bool isValid() const
    {
        return !category.trimmed().isEmpty() && dim >= 0 && id != 0;
    }

    bool operator==(const DomainKey& other) const
    {
        return category == other.category && dim == other.dim && id == other.id;
    }

    bool operator!=(const DomainKey& other) const
    {
        return !(*this == other);
    }
};

inline uint qHash(const DomainKey& key, uint seed = 0)
{
    seed = qHash(key.category, seed);
    seed = qHash(key.dim, seed);
    seed = qHash(key.id, seed);
    return seed;
}

struct MshPickMap;
template <typename T> class vtkSmartPointer;
class vtkUnstructuredGrid;
class vtkPolyData;
class QObject;

struct EdgeControlRule
{
    QString planUuid;      // V8.8 authoritative owner: mesh plan UUID
    QString methodUuid;    // optional method owner inside a plan; empty = plan-level control
    QString ownerTaskKind; // legacy compatibility field; do not use as primary ownership
    QString ownerTaskUuid; // legacy compatibility field; mirrors planUuid when possible
    QString edgeIds;    // 原始 CAD 边 UI 编号字符串，支持逗号分隔、区间格式
    QString partitionEdgeRefs; // 手动分块后的边引用："Region:Edge"，多个用逗号分隔
    int divisions = 10; // 目标分段数：SMESH 路径使用 Regular_1D + NumberOfSegments
    double bias = 1.0;  // 1=均匀分段；非 1 时沿用 NumberOfSegments 的 Scale 分布
};

struct FaceControlRule
{
    QString planUuid;
    QString methodUuid;
    QString ownerTaskKind; // legacy compatibility
    QString ownerTaskUuid; // legacy compatibility
    QString faceIds;                    // 原始 CAD 面 UI 编号字符串，支持逗号、区间写法
    QString partitionFaceRefs;          // 手动分块后的面引用："Region:Face"，多个用逗号分隔
    double localSizeFactor = 1.0;       // 该面网格相对全局基准尺寸缩放系数
    bool curvatureRefine = true;        // 是否开启该面曲率自适应加密
    int curvatureElementsPer2Pi = 20;   // 每2π弧度圆弧分段数量
    int minimumSizeMode = -1;          // -1=inherit, 0=native automatic, 1=manual (this Face only)
    double manualMinimumSize = 0.0;
};

struct VolumeControlRule
{
    QString planUuid;
    QString methodUuid;
    QString ownerTaskKind; // legacy compatibility
    QString ownerTaskUuid; // legacy compatibility
    QString volumeIds;              // 体UI编号字符串，支持逗号、区间写法
    double localSizeFactor = 1.0;   // 该体内部所有网格相对全局基准尺寸缩放系数
};

struct MeshModuleControllerService
{
    virtual ~MeshModuleControllerService()
    {
    }
    virtual void newProject() = 0;
    virtual bool saveProject() = 0;
    virtual bool loadProject() = 0;
    virtual void closeProject() = 0;

    virtual QVector<MeshTagSet> domainTagSets() const = 0;
    virtual QVector<MeshTagSet> boundaryTagSets(int dimFilter = -1) const = 0;
    virtual QVector<MeshIdType> cellIdsOfTag(const MeshTagKey& key) const = 0;
    virtual QVector<MeshIdType> pointIdsOfTag(const MeshTagKey& key) const = 0;
    virtual QString displayTextOfTag(const MeshTagKey& key) const = 0;

           // legacy domain highlight API (kept while UI migration is in progress)
    virtual QSet<int> getAvailableMatypes() const = 0;
    virtual void highlightDomainMatypes(const QSet<int>& matypes, int selectedMatype,
                                        int previewMatype, int preDeleteMatype) = 0;
    virtual QVector<DomainKey> availableDomains(const QString& category) const = 0;
    virtual QSet<MeshIdType> domainCells(const DomainKey& key) const = 0;
    virtual QString domainDisplayText(const DomainKey& key) const = 0;

    virtual vtkSmartPointer<vtkUnstructuredGrid> getVtkUnstructuredGrid() = 0;
    virtual vtkSmartPointer<vtkUnstructuredGrid> getVtkUnstructuredGridSolid() = 0;
    virtual vtkSmartPointer<vtkUnstructuredGrid> getVtkUnstructuredGridLine() = 0;
    virtual QString sourceMeshFilePath() const = 0;
    // Direct solver exports from the authoritative in-memory mesh. These keep
    // SMESH topology and the current boundary/domain groups; no Gmsh round-trip.
    virtual bool exportCurrentOpenFoamMesh(const QString& polyMeshDir, QString* errMsg = nullptr) = 0;
    virtual bool exportCurrentThorSwanMesh(const QString& thorMeshDir, QString* errMsg = nullptr) = 0;
    virtual bool exportCurrentGmshMesh(const QString& filePath, QString* errMsg = nullptr) = 0;
    virtual void highlightBoundaryTag(int dim, int physId) { Q_UNUSED(dim); Q_UNUSED(physId); }
    virtual void highlightBoundaryTags(int dim, const QVector<int>& physIds) { highlightBoundaryTag(dim, physIds.isEmpty() ? -1 : physIds.first()); }
    virtual void beginInteractiveTagPick(int dim, std::function<void(int physId)> onPicked, bool internalInterfacesOnly = false)
    {
        Q_UNUSED(dim);
        Q_UNUSED(onPicked);
        Q_UNUSED(internalInterfacesOnly);
    }
    virtual void endInteractiveTagPick() {}
    virtual bool isInteractiveTagPickActive() const { return false; }
    virtual QVector<int> adjacentDomainIdsForBoundaryTag(int bdrPhysId) const { Q_UNUSED(bdrPhysId); return {}; }
    virtual bool exportIiinDatFile(const QString& filePath, QString* errMsg = nullptr) = 0;
    virtual void importMshGrid(QString path) = 0;
    virtual bool importCurrentGmshMesh(QString* errMsg = nullptr) = 0;
    virtual MshPickMap mshPickMapSolid() = 0;
    virtual QString matypePhysicalName(int matype, int dim = 3) const = 0;
    virtual void setMshPickMapSolid(const MshPickMap& pickMap) = 0;
    virtual bool autoGroupingBySpatialBins(int binCount, const QString& targetArrayName,
                                           int startValue, const QString& groupPrefix,
                                           QString* errMsg = nullptr) = 0;
    virtual bool groupByCoordinateRange(double xmin, double xmax, double ymin, double ymax,
                                        double zmin, double zmax, const QString& targetArrayName,
                                        int value, const QString& groupName,
                                        QString* errMsg = nullptr) = 0;

    virtual void setEdgeControlRules(const QVector<EdgeControlRule>& rules) = 0;
    virtual void setFaceControlRules(const QVector<FaceControlRule>& rules) = 0;
    virtual void setVolumeControlRules(const QVector<VolumeControlRule>& rules) = 0;
    virtual QVector<EdgeControlRule> edgeControlRules() const = 0;
    virtual QVector<FaceControlRule> faceControlRules() const = 0;
    virtual QVector<VolumeControlRule> volumeControlRules() const = 0;
    virtual void onClearGrid(bool isClearGridDirect = false) = 0;
    // Non-Gmsh backends publish their generated mesh through the same view.
    virtual bool importGeneratedVtkMesh(const QString&, QString* errMsg = nullptr)
    {
        if (errMsg) *errMsg = QStringLiteral("当前网格服务不支持 VTK 结果导入");
        return false;
    }
    virtual QJsonObject geometryBindingState() const { return {}; }
    // Open Base_Mesh's existing engineering-grid filter; do not construct a
    // second (solver-region-based) visibility panel in the analysis plugin.
    // Returns false if the current engineering mesh is unavailable/stale.
    virtual bool openEngineeringMeshFilter() { return false; }
    // Optional notifier owned by Base_Mesh. Ext_CaseSetup connects to its
    // meshFilterApplied() signal; the callback is never stored across DLLs.
    virtual QObject* engineeringMeshFilterNotifier() const { return nullptr; }
    // Immutable full-domain surface of the current mesh generation, including
    // interfaces and exact owner/neighbour cell IDs. Independent of view filters.
    virtual vtkSmartPointer<vtkPolyData> boundarySurfaceData() const = 0;
};

#endif // MESH_MODULE_CONTROLLER_SERVICE_H
