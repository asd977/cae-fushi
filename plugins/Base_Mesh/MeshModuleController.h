#pragma once
#include <services/MeshModuleControllerService.h>
#include <services/OutputService.h>
#include <GeometryBindingStateCache.h>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>
#include <vtkActor.h>
#include <vtkPolyData.h>
#include <vtkWeakPointer.h>
#include <vtkMapper.h>

#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantMap>
#include <QtGlobal>
#include <QtConcurrent/QtConcurrent>
#include <QFutureWatcher>
#include <functional>
#include <vtkCallbackCommand.h>
#include <vtkRenderWindowInteractor.h>
#include <QPointer>
#include <QDateTime>
#include <memory>

#include "MeshGridIO.h"
#include "MeshGlobalMeshingWidget.h"
#include "MeshSingleMeshingWidget.h"
#include "MeshSmeshPartitionWidget.h"
#include "MeshSmeshSweepWidget.h"
#include "MeshQualityCheckWidget.h"
#include "core/MeshPlanModel.h"
#include "core/MeshSnapshotState.h"

namespace MeshCadBoundary { struct OriginalFaceRecovery; }
class ProjectNode;
class VisualWidgetService;
class vtkDataSet;
class GridEditingWidget;

class MeshModuleController : public QObject, public MeshModuleControllerService
{
	Q_OBJECT
public:
    // Backend UI controls the existing hidden worker, not a duplicate mesher.
    bool selectBaseMeshEngine(int engine); // 0 SMESH, 1 Gmsh

	explicit MeshModuleController(QObject* parent = nullptr);
	~MeshModuleController() override;

	// .msh文件所属网格类型
	enum MeshType {
		Unknown = 0,
		Gmsh,
		Fluent
	};

	void newProject() override;
	bool saveProject() override;
	bool loadProject() override;
	void closeProject() override;

	QVector<MeshTagSet> domainTagSets() const override;
	QVector<MeshTagSet> boundaryTagSets(int dimFilter = -1) const override;
    QJsonObject geometryBindingState() const override;
    bool openEngineeringMeshFilter() override;
    QObject* engineeringMeshFilterNotifier() const override;
    void setGeneratedGeometryBindings(const QJsonObject& bindings);
	QVector<MeshIdType> cellIdsOfTag(const MeshTagKey& key) const override;
	QVector<MeshIdType> pointIdsOfTag(const MeshTagKey& key) const override;
	QString displayTextOfTag(const MeshTagKey& key) const override;

	QSet<int> getAvailableMatypes() const override; // 旧 Service ABI：新项目返回空
	void highlightDomainMatypes(const QSet<int>& matypes, int selectedMatype, int previewMatype, int preDeleteMatype) override;
	QVector<DomainKey> availableDomains(const QString& category) const override;
	QSet<MeshIdType> domainCells(const DomainKey& key) const override;
	QString domainDisplayText(const DomainKey& key) const override;

	vtkSmartPointer<vtkUnstructuredGrid> getVtkUnstructuredGrid();
    vtkSmartPointer<vtkPolyData> boundarySurfaceData() const override;
	vtkSmartPointer<vtkUnstructuredGrid> getVtkUnstructuredGridSolid();
	vtkSmartPointer<vtkUnstructuredGrid> getVtkUnstructuredGridLine();
	QString sourceMeshFilePath() const override;
	bool exportCurrentOpenFoamMesh(const QString& polyMeshDir, QString* errMsg = nullptr) override;
	bool exportCurrentThorSwanMesh(const QString& thorMeshDir, QString* errMsg = nullptr) override;
	bool exportCurrentGmshMesh(const QString& filePath, QString* errMsg = nullptr) override;
	void highlightBoundaryTag(int dim, int physId) override;
	void highlightBoundaryTags(int dim, const QVector<int>& physIds) override;
	void beginInteractiveTagPick(int dim, std::function<void(int physId)> onPicked, bool internalInterfacesOnly = false) override;
	void endInteractiveTagPick() override;
	bool isInteractiveTagPickActive() const override { return m_tagPickActive; }
	QVector<int> adjacentDomainIdsForBoundaryTag(int bdrPhysId) const override;
	// 外部 Service 的兼容接口；IIIN 实现已删除，调用时明确返回 false。
	bool exportIiinDatFile(const QString& filePath, QString* errMsg = nullptr) override;

	void importMshGrid(QString path);
	bool importCurrentGmshMesh(QString* errMsg = nullptr) override;
	// Base_Mesh 内部 VTK 网格回读；不扩展公共 Service ABI。
	bool importGeneratedVtkMesh(const QString& vtkPath, QString* errMsg = nullptr) override;
    // Pure data preparation on a meshing worker: no QObject, VTK actor,
    // ProjectManager or global MeshGridIO singleton access is permitted.
    struct PreparedGeneratedMesh {
        vtkSmartPointer<vtkUnstructuredGrid> grid;
        vtkSmartPointer<vtkPolyData> exteriorSurface;
        vtkSmartPointer<vtkPolyData> displaySurface;
        std::shared_ptr<const MeshCadBoundary::OriginalFaceRecovery> originalExterior;
        MshPickMap pickMap;
        QString error;
    };
    static PreparedGeneratedMesh prepareGeneratedVtkMesh(const QString& vtkPath);
    // Commit prepared data + visual scene only on the main GUI thread.
    bool importPreparedGeneratedVtkMesh(const QString& vtkPath,
                                        const PreparedGeneratedMesh& prepared,
                                        QString* errMsg = nullptr);

	MshPickMap mshPickMapSolid();
	QString matypePhysicalName(int matype, int dim = 3) const override; // 旧 Service ABI
	void setMshPickMapSolid(const MshPickMap& pickMap) override;
	bool autoGroupingBySpatialBins(int binCount, const QString& targetArrayName, int startValue, const QString& groupPrefix, QString* errMsg = nullptr) override;
	bool groupByCoordinateRange(double xmin, double xmax, double ymin, double ymax, double zmin, double zmax, const QString& targetArrayName, int value, const QString& groupName, QString* errMsg = nullptr) override;

	void setEdgeControlRules(const QVector<EdgeControlRule>& rules) override;
	void setFaceControlRules(const QVector<FaceControlRule>& rules) override;
	void setVolumeControlRules(const QVector<VolumeControlRule>& rules) override;
	QVector<EdgeControlRule> edgeControlRules() const override;
	QVector<FaceControlRule> faceControlRules() const override;
	QVector<VolumeControlRule> volumeControlRules() const override;
	void onClearGrid(bool isClearGridDirect = false) override;

	// Mesh controls can be edited after a mesh is generated. The previous mesh
	// result is preserved but hidden during CAD-control editing by default; once
	// controls change it becomes stale so result tools/export cannot accidentally
	// use topology that no longer matches the current controls.
	Q_INVOKABLE void markMeshControlsChanged(const QString& reason = QString());
	Q_INVOKABLE void markMeshControlsChangedForPlan(const QString& planUuid, const QString& reason = QString());
	Q_INVOKABLE void prepareMeshResultForPlan(const QString& planUuid);
	Q_INVOKABLE void refreshMeshUiState();
    Q_INVOKABLE bool isMeshOperationBusy() const;
	Q_INVOKABLE void generateCurrentMeshConfiguration();
    Q_INVOKABLE void requestStopCurrentMesh();
    Q_INVOKABLE bool renameMeshNode(const QString& uuid, const QString& name);
    Q_INVOKABLE bool clearMeshNodeSettings(const QString& uuid);
    // Authoritative ownership from live Mesh project-tree nodes, not stale tasks.
    Q_INVOKABLE QVariantMap subMeshOccupancyForPlan(const QString& planUuid,
                                                   const QString& excludedTaskUuid) const;
    Q_INVOKABLE void generateSmeshTetPreview(const QString& planUuid, const QString& taskUuid);
    Q_INVOKABLE void generateSmeshTetCurrent(const QString& planUuid, const QString& taskUuid);
    Q_INVOKABLE void openDomainMeshSettings() { onCtrlVolume(); }
    Q_INVOKABLE void addSmeshTetOperation() { onSmeshTet(); }
    Q_INVOKABLE void openFaceMeshSettings() { onCtrlSurface(); }
    Q_INVOKABLE void openEdgeMeshSettings() { onCtrlEdge(); }
	Q_INVOKABLE void quickCheckBoundaryLayerForPlan(const QString& planUuid);
	Q_INVOKABLE void showLocalTrialMesh(const QString& vtkPath);
	Q_INVOKABLE void restoreOfficialMeshDisplay();
    Q_INVOKABLE bool meshResultStale() const { return m_meshResultStale; }
    // Optional CAD comparison from the successful native mixed-mesh audit.
    // UI queries this on demand; no unsolicited percentage warning.
    Q_INVOKABLE QVariantMap cadVolumeAudit() const;
    Q_INVOKABLE bool ensureGeometryDomainBindings();

	// 加载动画显示与隐藏
	void startLoadingTip(const QString& text);
	void stopLoadingTip(bool success, const QString& text);

private:
	void initAction();
	void markMeshResultStale(const QString& reason);
	void markMeshSettingsPending(const QString& reason);
	bool meshGeometryMatchesCurrentModel() const;
	void markMeshResultFresh();
	void applyMeshResultStalePresentation();
	void onMeshMixed(); // 旧事件兼容：现在只打开当前网格配置
	void onGenerateActivePlan();
	void setActiveMeshPlan(ProjectNode* planNode);
	ProjectNode* activeMeshPlanNode() const;
	MeshPlanDescriptor meshPlanDescriptor(ProjectNode* planNode) const;
	MeshPlanDescriptor activeMeshPlanDescriptor() const;
	bool planOwnsCurrentResult(const QString& planUuid) const;

	void onImportGrid();
	void onExportGrid();

	void onMeshGlobal();
	void onMeshGlobalBindCon(MeshGlobalMeshingWidget* w);
	void onMeshSingle();
	void onMeshSingleBindCon(MeshSingleMeshingWidget* w);
	void onSmeshPartition();
	void onSmeshPartitionBindCon(MeshSmeshPartitionWidget* w);
	void onSmeshSweep();
    void onSmeshTet();
	void onSmeshSweepBindCon(MeshSmeshSweepWidget* w);
	void onMeshQualityBindCon(MeshQualityCheckWidget* w);

	void onCtrlVolume();
	void onCtrlSurface();
	void onCtrlEdge();
	void onBoundaryLayer();
	void onQualityStd();
	void onMeshEdit();

	void onShowLogMsg(const QString& msg); // 显示日志
	static MeshType onCheckMshFileType(const QString& path);
	void displayCurrentGrid(bool restoreSnapshotDisplay = false); // 只显示 m_importedGrid
	void updateBoundaryLayerResultOverlay();
    void clearLocalTrialPreview();
    void generateSmeshTetTask(const QString& planUuid, const QString& taskUuid, bool isolatedTrial);

	void splitGridByDim(vtkUnstructuredGrid* src, vtkSmartPointer<vtkUnstructuredGrid>& outLine, vtkSmartPointer<vtkUnstructuredGrid>& outNonLine);

	vtkSmartPointer<vtkActor> createSurfaceActor(vtkPolyData* surface) const;
	vtkSmartPointer<vtkActor> createLineActor(vtkUnstructuredGrid* grid) const;

private:
    MeshGlobalMeshingWidget* baseMeshingPage() const;
    void attachBaseMeshingPage(MeshGlobalMeshingWidget* page, bool newProject = false);
	ProjectNode* m_gridNode = nullptr;

	// 网格运行时只保存 VTK 数据；旧 IIIN 数据模型已移除
	vtkSmartPointer<vtkUnstructuredGrid> m_importedGrid;
	bool m_hasGrid = false;
    // Cached fingerprint for optional solver MSH copy; separate from the VTK
    // snapshot state (which includes VTK topology/data revisions).
    QString m_savedMshSourcePath, m_savedMshTargetPath;
    qint64 m_savedMshSourceBytes = -1, m_savedMshTargetBytes = -1;
    QDateTime m_savedMshSourceTime, m_savedMshTargetTime;
	bool m_meshResultStale = false;
	QString m_meshResultStaleReason;
    QString m_pendingMeshSettingsReason;
    double m_cadVolumeDeviationPercent = -1.0;
    int m_cadVolumeDeviationSolid = 0;
	QString m_sourceFileName;
    GeometryBindingStateCache m_geometryBindingStateCache;
	// importGeneratedVtkMesh() is followed immediately by the mixed-mesh project
	// save.  For that one save the source VTK is already the exact authoritative
	// grid, so it can be copied atomically instead of serializing millions of
	// cells again on the GUI thread.
	bool m_useImportedVtkForNextProjectSave = false;
	MeshSnapshotState m_savedSnapshot;
    // mesh_map.json is derived from the mesh and its named groups. Reuse only
    // after a successful save and while both the VTK grid and PickMap remain
    // unchanged. External file replacement also invalidates this cache.
    MeshSnapshotState m_savedMapGridSnapshot;
    quint64 m_savedMapRevision = 0;
    QString m_savedMapPath;
    qint64 m_savedMapBytes = -1;
    QDateTime m_savedMapModified;
    vtkWeakPointer<vtkUnstructuredGrid> m_preparedGrid;
    vtkSmartPointer<vtkPolyData> m_preparedExteriorSurface;
    vtkSmartPointer<vtkPolyData> m_preparedDisplaySurface;
    vtkSmartPointer<vtkPolyData> m_boundarySurface;
    vtkWeakPointer<vtkUnstructuredGrid> m_boundarySurfaceGrid;
    std::shared_ptr<const MeshCadBoundary::OriginalFaceRecovery> m_preparedOriginalExterior;
	OutputService* m_outputService;

	VisualWidgetService* m_visualWidgetService = nullptr;
	QPointer<GridEditingWidget> m_gridEditingWidget;
	QPointer<MeshGlobalMeshingWidget> m_globalMeshingWidget;
	QPointer<MeshSingleMeshingWidget> m_singleMeshingWidget;
	QPointer<MeshSmeshPartitionWidget> m_smeshPartitionWidget;
	QPointer<MeshSmeshSweepWidget> m_smeshSweepWidget;
	QString m_activePlanUuid;
	QString m_activePlanKind;
	QString m_resultPlanUuid;
	QString m_pendingResultPlanUuid;

	vtkSmartPointer<vtkMapper> m_previewSurfaceMapper;
	vtkSmartPointer<vtkActor> m_previewSurfaceActor;
	vtkSmartPointer<vtkUnstructuredGrid> m_previewSurfaceGrid;

	vtkSmartPointer<vtkMapper> m_previewLineMapper;
	vtkSmartPointer<vtkActor> m_previewLineActor;
	vtkSmartPointer<vtkUnstructuredGrid> m_previewLineGrid;

	vtkSmartPointer<vtkMapper> m_previewMapper;
	vtkSmartPointer<vtkUnstructuredGrid> m_splitCacheSource;
	vtkSmartPointer<vtkUnstructuredGrid> m_splitCacheLine;
	vtkSmartPointer<vtkUnstructuredGrid> m_splitCacheNonLine;
	QVector<EdgeControlRule> m_edgeRules;
	QVector<FaceControlRule> m_faceRules;
	QVector<VolumeControlRule> m_volumeRules;
	vtkSmartPointer<vtkActor> m_previewActor;
	vtkSmartPointer<vtkUnstructuredGrid> m_previewGrid;

private:
	// 异步IO任务结构体：子线程返回纯数据，不含VTK对象
	struct GridIoResult
	{
		QString filePath;
		QString errMsg;
		vtkSmartPointer<vtkUnstructuredGrid> grid;
		MshPickMap pickMap;
	};

	// 子线程执行纯IO读取（无任何UI操作！禁止调用QMessageBox/日志/界面接口）
	static GridIoResult asyncLoadGrid(const QString& dirOrFile, bool isPolyMesh);

private slots:
	// 异步加载完成回调（主线程执行，操作UI、VTK渲染）
	void onGridLoadFinished();

private:
    // Local Tet previews are deliberately display-only. Read VTK and extract
    // the exterior surface on a worker thread; never render a full volume mesh
    // or run an expensive VTK filter on the Qt GUI thread.
    struct LocalTrialPreviewResult
    {
        QString filePath;
        QString errMsg;
        quint64 requestSerial = 0;
        quint64 projectGeneration = 0;
        vtkSmartPointer<vtkPolyData> surface;
        vtkIdType volumeCells = 0;
        vtkIdType surfaceFaces = 0;
        qint64 readMilliseconds = 0;
        qint64 extractMilliseconds = 0;
    };
    static LocalTrialPreviewResult prepareLocalTrialPreview(const QString& vtkPath,
        quint64 requestSerial, quint64 projectGeneration);
    void onLocalTrialPreviewReady();
    QFutureWatcher<LocalTrialPreviewResult> m_localTrialPreviewWatcher;
    quint64 m_localTrialPreviewSerial = 0;
    // A trial is an alternative view, never an overlay on top of official mesh.
    // Restore only the same living actors to avoid resurrecting older projects.
    struct TrialHiddenActor { vtkSmartPointer<vtkActor> actor; int wasVisible = 0; };
    TrialHiddenActor m_trialHiddenSurface;
    TrialHiddenActor m_trialHiddenLine;
    TrialHiddenActor m_trialHiddenBoundary;
    void restoreMeshActorsAfterTrial();
    void hideMeshActorsForTrial();

	QFutureWatcher<GridIoResult> m_gridLoadWatcher;
	bool m_isGridLoading = false; // 防重复导入
	quint64 m_projectGeneration = 0;
	quint64 m_gridLoadGeneration = 0;

    static void onTagPickMouseEvent(vtkObject* caller, unsigned long eid, void* clientData, void* callData);
    bool m_tagPickActive = false;
    int m_tagPickDim = 2;
    std::function<void(int)> m_tagPickCallback;
    vtkSmartPointer<vtkCallbackCommand> m_tagPickPressCb;
    vtkSmartPointer<vtkCallbackCommand> m_tagPickReleaseCb;
    vtkWeakPointer<vtkRenderWindowInteractor> m_tagPickInteractor;
    vtkSmartPointer<vtkActor> m_tagPickOverlayActor;
    QVector<int> m_tagPickCellPhysIds;
    vtkWeakPointer<vtkActor> m_savedMeshSurfActor;
    double m_savedMeshSurfOpacity = 1.0;
    bool m_savedMeshSurfPickable = true;
    bool m_tagPickMouseDown = false;
    int m_tagPickDownPos[2] = {0, 0};
};
