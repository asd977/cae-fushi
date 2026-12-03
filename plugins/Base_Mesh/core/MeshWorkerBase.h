#pragma once
#include <gmsh.h>
#include <QMap>
#include <QSet>
#include <QString>
#include <QThread>
#include <QVector>
#include <QVector3D>
#include <QObject>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <map>
#include <services/MeshModuleControllerService.h>
#include "GmshRuntime.h"
#include <NativeCadSnapshot.h>


// 剖分模式枚举
enum class MeshMode
{
	GlobalMesh,      // 整体剖分
	SingleEntity     // 单体剖分
};

// 总参数结构体：包含通用参数 + 三种剖分各自扩展参数
struct Params
{
	// ========================================== 通用基础参数 ==========================================
	QString inputStepPath = "./tmp/geom.step"; // CAD交换文件路径：优先 BREP，兼容 STEP；字段名保留以兼容现有代码
	std::shared_ptr<const NativeCadSnapshot> nativeCad;
	QString meshPlanUuid; // 当前网格方案 UUID，用于隔离方案级控制（边界层/局部尺寸等）
    bool smeshIsolatedTetPreview = false; // No parent sizing: independent, stateless local trial.
    bool smeshResetParentMesh = false; // Root Generate rebuilds all configured SubMeshes.
    int smeshParentSolidCount = 0; // Main Shape coverage, not merely current batch.
    bool smeshAutoPartition = false; // Explicit per-Mesh geometry preparation (off by default).

	// 当前网格剖分模式：整体剖分 / 单体剖分
	MeshMode meshMode = MeshMode::GlobalMesh;
	// 整体 3D 网格后端：0=SMESH/NETGEN（默认正式主后端），1=Gmsh。
	// 2D 仍固定使用 Gmsh。
	int globalMeshingBackend = 0;

	// SMESH / NETGEN 原生参数。Fineness 与 NETGENPlugin_Hypothesis::Fineness 对齐：
	// 0=VeryCoarse, 1=Coarse, 2=Moderate, 3=Fine, 4=VeryFine, 5=UserDefined。
    bool netgenParentSizingExplicit = false; // false: no inherited global size; local trial must be stateless.
	int netgenFineness = 2;
	// Explicit UI mode; false preserves existing callers' numeric lower bound.
	bool netgenAutomaticMinSize = false;
	// Gmsh zero means no explicit lower clamp, not NETGEN's geometry-derived minimum.
	bool gmshAutomaticMinSize = false;
	int gmshCurvatureElements = 0; // native segments per full 2*pi turn; zero disables
    int gmshSurfaceAlgorithm = 6; // 3D boundary mesher; legacy Frontal-Delaunay
    int gmshExtendFromBoundary = 1; // native 1/-2/0; mode 3 adds native bounded Extend field
    double gmshTransitionDistanceFactor = 1.0; // mode 3: native Extend distance / global maximum
	bool netgenSurfaceCurvature = true;
	bool netgenChordalErrorEnabled = false;
	double netgenChordalError = 1.0;
    qint64 netgenSurfaceElementLimit = 0;
	bool netgenOptimize = true;
	double netgenGrowthRate = 0.3;
	double netgenNbSegPerEdge = 1.0;
	double netgenNbSegPerRadius = 2.0;

	// 网格维度：2=二维面网格，3=三维体网格
	int dimension = 3;

	// 单元类型编码
	// 2D: 1=三角形Tri，2=四边形Quad(自动重组生成)
	// 3D: 3=四面体 Tet；4=Gmsh R-tree Recombine Hex-dominant；
	// 3D other engines are selected explicitly through globalMeshingBackend.
	int elemType = 4;

	// 最小允许尺寸：对应 Gmsh Mesh.MeshSizeMin，是目标尺寸场的下限。
	// 它不是对最终每条单元边长度的硬几何约束。
	double lenMin = 0.5;

	// 目标网格尺寸：普通整体网格会把该值设置到几何点，并由 Gmsh 向面/体内插值。
	// 同时作为 Mesh.MeshSizeMax 的保护上限；字段名 lenMax 为兼容现有工程/接口保留。
	double lenMax = 5.0;

	// 尺寸倍率：对应 Gmsh Mesh.MeshSizeFactor，对目标尺寸场统一缩放。
	// 有效目标尺寸 = lenMax * sizeFactor。
	// 局部尺寸控制和边界层第一层高度不受该倍率的隐式改写。
	double sizeFactor = 1.0;

	// 单元阶次：1=一阶线性单元，2=二阶二次单元
	// 二阶精度更高，节点更多，求解耗时更大
	int elementOrder = 1;

	// 网格剖分算法编号
	// 二维对应 Mesh.Algorithm 选项，三维对应 Mesh.Algorithm3D 选项
	// Mesh.Algorithm   2-Automatic 5-Delaunay 6-Frontal-Delaunay 8-DelQuad
	// Mesh.Algorithm3D   1-Delaunay 4-Frontal 10-HXT
	int algorithm = 1;// 2D/3D算法号（gmsh option）

	// 网格光顺迭代次数
	// 生成网格后自动迭代优化单元形态，改善雅克比、降低畸变
	int smoothing = 5;

	// 是否开启OCC几何自动修复
	// 修复退化边、极小边、极小面等导入STEP产生的破损几何
	bool fixShape = true;

	// 几何容差（OCC导入、重合实体判断阈值）
	// 距离小于该值判定为重合点/边/面，用于去重缝合
	double tolerance = 1e-6;

	// 单体剖分可选择是否对累计选中体执行 OCC Fragment，以保持共享界面共节点。
	bool enableConformalMesh = true;	// 是否开启共节点网格（装配体接触面节点连续，有限元接触计算必备）

	bool exportMsh = true;	// 是否输出 .msh（Gmsh原生网格文件）    
	bool exportVtk = true;	// 是否输出 .vtk（Paraview通用可视化格式）    
	bool exportNas = true;	// 是否输出 .nas（Nastran求解器网格格式）

	// ---------------- 局部精细化控制规则集合 ----------------    
	QVector<EdgeControlRule> edgeRules;		// 多条边目标分段数（换算为局部目标尺寸）    
	QVector<FaceControlRule> faceRules;		// 多个面局部尺寸比例/曲率细化规则    
	QVector<VolumeControlRule> volumeRules;	// 多个体局部尺寸比例控制规则

	// ---------------- UI选中几何映射缓存：UI编号 <=> Gmsh内部Tag匹配用 ----------------    
	QMap<int, QVector3D> edgeCenters;	// 边：UI选中ID -> 中心点坐标，用于几何匹配    
	QMap<int, QVector3D> faceCenters;	// 面：UI选中ID -> 中心点坐标    
	QMap<int, QVector3D> volumeCenters;	// 体：UI选中ID -> 中心点坐标
	QMap<int, double> edgeMeasures;		// 边：UI选中ID -> 几何长度（辅助匹配防重名、重合几何区分）
	QMap<int, double> faceMeasures;		// 面：UI选中ID -> 面积
	QMap<int, double> volumeMeasures;	// 体：UI选中ID -> 体积

    // SMESH Tet-region mode: selected solids are BREP topology indices, not UI ordinals.
    // Empty means the original full-model path. Results can be preview-only.
    QVector<int> smeshSelectedSolidIndices;
    QVector<int> smeshMainSolidIndices; // parent Mesh Main Shape CAD indices, empty = all
    struct SmeshTetNativeOptions
    {
        int sizingScope = 0;
        int fineness = -1;
        int surfaceCurvature = -1;
        int optimize = -1;
        int automaticMinSize = -1;
        double manualMinSize = 0.0;
        double growthRate = -1.0;
        double nbSegPerEdge = -1.0;
        double nbSegPerRadius = -1.0;
        int chordalErrorEnabled = -1;
        double chordalError = 1.0;
    };
    QMap<int, double> smeshTetSizeByUiId;
    QMap<int, SmeshTetNativeOptions> smeshTetOptionsByUiId;
    QVector<int> smeshTetPriorityUiIds; // Explicit SubMeshes first, catch-all last.

	QVector<int> singleUiIdList;			// 单体剖分UI界面选中的单个几何体编号ID列表

	// ========================================== 边界层/近壁参数 ==========================================
	// 仅保留 3D SMESH/NETGEN ViscousLayers。
	bool useBoundaryLayer = false;
	double blSize = 0.1;
	double blRatio = 1.2;
	int blLayers = 10;
	int blExtrusionMethod = -1; // -1=自动，0=Surface Offset+Smooth，1=Face Offset，2=Node Offset
	bool blAutomaticWall = true;
	QVector<int> blBoundaryUiIds; // 自动模式=排除面；手动模式=Wall 面
	QVector<int> blTargetVolumeUiIds; // Empty preserves legacy all-domain exterior mode.
};

class MeshWorkerBase : public QObject
{
	Q_OBJECT

public:
	explicit MeshWorkerBase(Params p, QObject* parent = nullptr);
	virtual ~MeshWorkerBase() = default;

	// 公共接口
	static QString tempDirPath();
	static QString tempStepPath();
	static QString tempMshPath();
	static QString tempVtkPath();
	static QString tempNasPath();
	static bool parseEntityIds(const QString& text, QSet<int>& ids, QString& err);
	static std::set<int> parseIdSet(const QString& text);
	virtual void run() = 0;

public:
	// 临时文件路径
	QString m_tempDirPath;
	QString m_tempStepPath;
	QString m_tempMshPath;
	QString m_tempVtkPath;
	QString m_tempNasPath;

signals:
	void log(const QString& s);
    void meshSizeMeasured(qint64 volumeCells, qint64 surfaceCells);
    void nativeTetCoverageMeasured(qint64 completedSolids, qint64 mainShapeSolids);
	void finishedOK(const QString& msh, const QString& vtk, const QString& nas);
	void finishedFail(const QString& err);

protected:
	// 工具方法
	void applyLocalControls();
	void exportResults();
	double boundaryLayerTotalThickness() const;
	void addEntityTargetSize(int dim, int tag, double size, bool includeBoundary = true);
	double estimateFaceCurvatureSize(int faceTag, int elementsPer2Pi) const;

	std::vector<int> resolveEntityTagsByPhysicalUiId(int dim, int uiId) const;	
	void buildUiMappings();
	void importNativeGeometry(bool conformal, const std::set<int>& selectedSolids = {});
	void createPhysicalGroupsAllDims();
	void ensureGmshInitialized();

	// 几何工具
	static double gmshMeasure(int dim, int tag);
	static QString physicalTagName(int dim, int tag);
	void doMeshElementCheck();
	void validateHexDominantMesh(const QString& modeName);
	void setupMeshOptions();

	// 成员变量
	Params m_p;
	QMap<int, QVector<int>> m_edgeUiToTags;
	QMap<int, QVector<int>> m_faceUiToTags;
	QMap<int, QVector<int>> m_volumeUiToTags;
	std::map<std::pair<int, int>, double> m_entityTargetSizes;
	TopoDS_Shape m_importedNativeShape;


};
