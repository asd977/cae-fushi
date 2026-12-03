#include "MeshCompactDoubleSpinBox.h"
#include "MeshModuleController.h"
#include <GeometryDomainSelectionGroups.h>
#include "core/MeshFaceSizePolicy.h"
#include "MeshSubEntityKey.h"
#include "MeshDisplayStyle.h"
#include "core/NetgenSizing.h"
#include "core/MeshAutoSizing.h"
#include "core/MeshLengthUnit.h"
#include "core/MeshSettingsUi.h"
#include "core/MeshLogPresentation.h"
#include <exception>
#include <QLoggingCategory>
#include <QDebug>
#include <services/PreProcessingService.h>
#include "core/GmshSizing.h"
#include "core/MeshCellIdsJson.h"
#include "core/MeshTetSurface.h"
#include "core/MeshCadBoundary.h"
#include "core/MeshBoundaryGroupPolicy.h"
#include "core/MeshCadBoundaryMapping.h"
#include "core/MeshDomainDisplay.h"
#include "core/MeshDomainSurface.h"
#include <GeometryEntityBinding.h>
#include <ProjectOpenState.h>
#include <FlowRegionNames.h>

#include <EventManager.h>
#include <ContextMenuHub.h>
#include <QMenu>
#include <GridEditingWidget.h>
#include <MeshEdgeControlWidget.h>
#include <MeshFaceControlWidget.h>
#include <MeshGlobalMeshingWidget.h>
#include "MeshBoundaryLayerConfig.h"
#include "MeshBoundaryLayerWidget.h"
#include "MeshElementTypes.h"
#include "core/GmshRuntime.h"
#include "core/MeshWorkerBase.h"
#include <mesh/MeshWorkingPaths.h>
#include <MeshSingleMeshingWidget.h>
#include "MeshSmeshPartitionWidget.h"
#include "MeshSmeshSweepWidget.h"
#include "MeshSmeshTetWidget.h"
#include "core/MeshSmeshWorkflowState.h"
#include "core/MeshPlanModel.h"
#include <MeshVolumeControlWidget.h>
#include <PickManager.h>
#include <ProjectNode.h>
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <ServiceRegistry.h>
#include <qfiledialog.h>
#include <services/ProjectManagerService.h>
#include <services/VisualWidgetService.h>
#include <services/UiFrameService.h>
#include <vtkActor.h>
#include <vtkAppendFilter.h>
#include <core/ProjectLoadTiming.h>
#include "core/MeshDisplaySnapshot.h"
#include <vtkCallbackCommand.h>
#include <vtkCell.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkCellPicker.h>
#include <vtkCellType.h>
#include <vtkCommand.h>
#include <vtkDataSetMapper.h>
#include <vtkDataArray.h>
#include <vtkDataSet.h>
#include <vtkDataSetSurfaceFilter.h>
#include <vtkUnstructuredGridReader.h>
#include <vtkExtractCells.h>
#include <vtkExtractEdges.h>
#include <vtkIdList.h>
#include <vtkIdTypeArray.h>
#include <vtkIntArray.h>
#include <vtkLookupTable.h>
#include <vtkMapper.h>
#include <vtkMath.h>
#include <vtkPointLocator.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkProperty.h>
#include <vtkRenderWindow.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkStringArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkWeakPointer.h>
#include <vtkUnstructuredGridWriter.h>
#include <vtkXMLUnstructuredGridWriter.h>

#include <QByteArray>
#include <QCryptographicHash>
#include <QColor>
#include <QCoreApplication>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QDialog>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaType>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPalette>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QSet>
#include <QStringList>
#include <QVector>
#include <QVBoxLayout>
#include <QLabel>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QFormLayout>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QCheckBox>
#include <QListWidget>
#include <QLineEdit>
#include <QComboBox>
#include <QPushButton>
#include <QTimer>
#include <QThread>
#include <QInputDialog>
#include <QDir>
#include <memory>
#include <QPointer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <vtkFeatureEdges.h>


#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace
{
    // One Mesh root; every visible volume operation is a SubMesh of the same kind.
    // The private NETGEN worker page is not a user-facing "default" SubMesh.
    class MeshOverviewPage final : public BasePage
    {
    public:
        MeshOverviewPage(MeshModuleController* controller, const QString& meshUuid)
            : BasePage(QStringLiteral("MeshOverviewPage")), m_controller(controller), m_meshUuid(meshUuid)
        {
            auto* rootLayout = new QVBoxLayout(this);
            rootLayout->setContentsMargins(0, 0, 0, 0);
            auto* scroll = new QScrollArea(this);
            scroll->setObjectName(QStringLiteral("meshRootScroll"));
            scroll->setWidgetResizable(true);
            scroll->setFrameShape(QFrame::NoFrame);
            // The settings dock uses the theme's content/base surface, not
            // the application Window role (gray on the light theme).
            // All three layers must agree or a gray border remains around
            // the scrolled content, especially after resizing the panel.
            scroll->setBackgroundRole(QPalette::Base);
            scroll->setAutoFillBackground(true);
            scroll->viewport()->setBackgroundRole(QPalette::Base);
            scroll->viewport()->setAutoFillBackground(true);
            scroll->setStyleSheet(QStringLiteral(
                "QScrollArea#meshRootScroll { border: none; background: palette(base); }"));
            auto* content = new QWidget(scroll);
            content->setObjectName(QStringLiteral("meshRootSettingsContent"));
            content->setBackgroundRole(QPalette::Base);
            content->setAutoFillBackground(true);
            content->setStyleSheet(QStringLiteral(
                "QWidget#meshRootSettingsContent { background: palette(base); }"));
            auto* layout = new QVBoxLayout(content);
            layout->setContentsMargins(10, 10, 10, 10);
            layout->setSpacing(8);
            scroll->setWidget(content);
            rootLayout->addWidget(scroll);
            auto* caption = new QLabel(QStringLiteral("总网格设置"), content);
            caption->setStyleSheet(QStringLiteral("font-weight: 600; font-size: 14px;"));
            layout->addWidget(caption);
            layout->addWidget(m_selectionPresentation.createViewSelector(this));

            // The legacy meshing worker retains Gmsh for loading existing projects,
            // but only SMESH / NETGEN is offered by the public Mesh root selector.
            auto* engineGroup = new QGroupBox(QStringLiteral("网格算法"), content);
            auto* engineLayout = new QVBoxLayout(engineGroup);
            m_engine = new QComboBox(engineGroup);
            m_engine->setObjectName(QStringLiteral("meshRootBackendSelector"));
            m_engine->addItem(QStringLiteral("SMESH / NETGEN（自动体网格）"), 0);
            m_engine->setToolTip(QStringLiteral("当前可选的网格算法：SMESH / NETGEN。"));
            engineLayout->addWidget(m_engine);
            layout->addWidget(engineGroup);
            QObject::connect(m_engine, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
                if (m_reloading || !m_controller) return;
                if (!m_controller->selectBaseMeshEngine(m_engine->currentData().toInt()))
                    reloadEngine();
                else
                    updateEngineControls();
            });

            m_lengthUnitHint = new QLabel(content);
            m_lengthUnitHint->setWordWrap(true);
            m_lengthUnitHint->setObjectName(QStringLiteral("meshProjectUnitReadOnly"));
            layout->addWidget(m_lengthUnitHint);

            auto* group = new QGroupBox(QStringLiteral("作用范围"), this);
            auto* scopeLayout = new QVBoxLayout(group);
            m_scopeMode = new QComboBox(group);
            m_scopeMode->setObjectName(QStringLiteral("meshRootScopeMode"));
            m_scopeMode->addItem(QStringLiteral("全部最终几何"), true);
            m_scopeMode->addItem(QStringLiteral("指定几何对象"), false);
            scopeLayout->addWidget(m_scopeMode);
            auto* domainGroups = new QPushButton(QStringLiteral("域分组…"), group);
            domainGroups->setObjectName(QStringLiteral("meshRootDomainGroups"));
            scopeLayout->addWidget(domainGroups);
            QObject::connect(domainGroups, &QPushButton::clicked, this, [this] {
                if (!commitScope()) return;
                auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
                if (auto* bridge = dynamic_cast<QObject*>(geo)) {
                    QMetaObject::invokeMethod(bridge, "editDomainSelectionGroups", Qt::DirectConnection);
                }
            });
            m_status = new QLabel(group);
            m_status->setObjectName(QStringLiteral("meshRootScopeSummary"));
            m_status->setWordWrap(true);
            scopeLayout->addWidget(m_status);
            m_filter = new QLineEdit(group);
            m_filter->setPlaceholderText(QStringLiteral("搜索几何名称或实体编号"));
            scopeLayout->addWidget(m_filter);
            m_list = new QTreeWidget(group);
            m_list->setObjectName(QStringLiteral("meshRootGeometryScope"));
            m_list->setHeaderHidden(true);
            m_list->setMinimumHeight(180);
            m_list->setMaximumHeight(320);
            m_list->setSelectionMode(QAbstractItemView::SingleSelection);
            scopeLayout->addWidget(m_list);
            auto* buttons = new QHBoxLayout();
            auto* selectAll = new QPushButton(QStringLiteral("全选"), group);
            auto* clear = new QPushButton(QStringLiteral("清除"), group);
            buttons->addWidget(selectAll);
            buttons->addWidget(clear);
            scopeLayout->addLayout(buttons);
            auto* pick = new QPushButton(QStringLiteral("在视图中选择"), group);
            pick->setObjectName(QStringLiteral("meshRootPickGeometry"));
            pick->setCheckable(true);
            scopeLayout->addWidget(pick);
            QObject::connect(pick, &QPushButton::toggled, this, [this, pick](bool enabled) {
                auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
                auto* bridge = dynamic_cast<QObject*>(geo);
                if (!enabled) { stopPick(); return; }
                bool ok = false;
                if (bridge)
                    QMetaObject::invokeMethod(bridge, "beginExternalEntityPick", Qt::DirectConnection,
                        Q_RETURN_ARG(bool, ok), Q_ARG(QObject*, this), Q_ARG(int, 3));
                m_picking = ok;
                if (!ok) {
                    const QSignalBlocker blocker(pick);
                    pick->setChecked(false);
                    m_status->setText(QStringLiteral("当前无法选择几何实体。"));
                }
            });
            m_pick = pick;
            // Coalesce large-assembly checkbox edits into one VTK update.
            m_scopeViewTimer = new QTimer(this);
            m_scopeViewTimer->setSingleShot(true);
            m_scopeViewTimer->setInterval(100);
            QObject::connect(m_scopeViewTimer, &QTimer::timeout, this,
                [this] { syncScopeViewport(); });
            if (auto* selector = findChild<QComboBox*>(QStringLiteral("meshSettingsViewSelector")))
                QObject::connect(selector, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                    [this](int) { queueScopeViewport(); });
            // A single deliberate handoff from CAD selection to the mesh plan.
            // The OCC Partition itself is computed by SMESH during Generate, not
            // here on the GUI thread. Do not expose another topology checkbox.
            m_applyGeometry = new QPushButton(QStringLiteral("应用所选几何到网格"), group);
            m_applyGeometry->setObjectName(QStringLiteral("meshRootApplyGeometry"));
            scopeLayout->addWidget(m_applyGeometry);
            m_prepareStatus = new QLabel(QStringLiteral("选择实体后点击“应用所选几何到网格”。"), group);
            m_prepareStatus->setObjectName(QStringLiteral("meshRootGeometryPrepareStatus"));
            m_prepareStatus->setWordWrap(true);
            scopeLayout->addWidget(m_prepareStatus);
            QObject::connect(m_applyGeometry, &QPushButton::clicked, this, [this] {
                prepareGeometry(true);
            });
            layout->insertWidget(2, group);

            m_parentSizing = new QGroupBox(QStringLiteral("全局网格尺寸"), this);
            m_parentSizing->setObjectName(QStringLiteral("meshRootExplicitSizing"));
            m_parentSizing->setToolTip(QStringLiteral(
                "提供区域网格的默认尺寸；具体区域可设置自己的尺寸参数。"));
            auto* parentForm = new QFormLayout(m_parentSizing);
            m_parentMax = new MeshCompactDoubleSpinBox(m_parentSizing);
            m_parentMax->setObjectName(QStringLiteral("meshRootMaxSize"));
            m_parentMax->setDecimals(6);
            m_parentMax->setRange(0.000001, 1.0e12);
            m_parentMax->setValue(5.0);
            m_parentDensity = new QComboBox(this);
            m_parentDensity->setObjectName(QStringLiteral("meshRootGeometryDensity"));
            m_parentDensity->addItem(QStringLiteral("自定义"), QStringLiteral("custom"));
            m_parentDensity->addItem(QStringLiteral("较少（按模型）"), QStringLiteral("few"));
            m_parentDensity->addItem(QStringLiteral("标准（按模型）"), QStringLiteral("normal"));
            m_parentDensity->addItem(QStringLiteral("精细（按模型）"), QStringLiteral("fine"));
            m_parentDensity->setToolTip(QStringLiteral("根据主几何中的 CAD 实体包围盒及典型短边推算尺寸；不使用上一次的 Max 倍率。"));
            m_quickSizingWidget = new QWidget(this);
            auto* quickSizingRow = new QHBoxLayout(m_quickSizingWidget);
            quickSizingRow->setContentsMargins(0, 0, 0, 0);
            quickSizingRow->addWidget(new QLabel(QStringLiteral("网格密度"), m_quickSizingWidget));
            quickSizingRow->addWidget(m_parentDensity, 1);
            layout->addWidget(m_quickSizingWidget);
            parentForm->addRow(QStringLiteral("最大尺寸"), m_parentMax);
            m_parentAutoMax = new QCheckBox(QStringLiteral("按模型自动确定最大尺寸"), m_parentSizing);
            m_parentAutoMax->setObjectName(QStringLiteral("meshRootAutomaticMax"));
            m_parentAutoMax->setChecked(true);
            parentForm->addRow(QString(), m_parentAutoMax);
            m_parentAutoMin = new QCheckBox(QStringLiteral("最小尺寸自动"), m_parentSizing);
            m_parentAutoMin->setObjectName(QStringLiteral("meshRootAutomaticMin"));
            m_parentAutoMin->setChecked(true);
            parentForm->addRow(QString(), m_parentAutoMin);
            m_parentMin = new MeshCompactDoubleSpinBox(m_parentSizing);
            m_parentMin->setObjectName(QStringLiteral("meshRootMinSize"));
            m_parentMin->setDecimals(6);
            m_parentMin->setRange(0.0, 1.0e12);
            m_parentMin->setValue(0.5);
            parentForm->addRow(QStringLiteral("手动最小尺寸"), m_parentMin);
            m_parentFineness = new QComboBox(m_parentSizing);
            m_parentFineness->setObjectName(QStringLiteral("meshRootFineness"));
            m_parentFineness->addItem(QStringLiteral("很粗"), 0);
            m_parentFineness->addItem(QStringLiteral("粗"), 1);
            m_parentFineness->addItem(QStringLiteral("标准"), 2);
            m_parentFineness->addItem(QStringLiteral("细"), 3);
            m_parentFineness->addItem(QStringLiteral("很细"), 4);
            m_parentFineness->addItem(QStringLiteral("自定义"), 5);
            parentForm->addRow(QStringLiteral("NETGEN 精细度"), m_parentFineness);
            m_parentCurvature = new QCheckBox(QStringLiteral("曲率自适应加密"), m_parentSizing);
            m_parentCurvature->setObjectName(QStringLiteral("meshRootSurfaceCurvature"));
            m_parentCurvature->setChecked(true);
            parentForm->addRow(QString(), m_parentCurvature);
            m_chordalGroup = new QGroupBox(QStringLiteral("曲面精度"), this);
            auto* chordalGroup = m_chordalGroup;
            auto* chordalForm = new QFormLayout(chordalGroup);
            m_parentChordalEnabled = new QCheckBox(QStringLiteral("限制曲面弦高误差"), chordalGroup);
            m_parentChordalEnabled->setObjectName(QStringLiteral("meshRootChordalErrorEnabled"));
            chordalForm->addRow(m_parentChordalEnabled);
            m_parentChordal = new MeshCompactDoubleSpinBox(chordalGroup);
            m_parentChordal->setObjectName(QStringLiteral("meshRootChordalError"));
            m_parentChordal->setDecimals(6);
            m_parentChordal->setRange(0.000001, 1.0e12);
            m_parentChordal->setValue(1.0);
            m_parentChordal->setEnabled(false);
            m_parentChordal->setToolTip(QStringLiteral("使用工程长度单位。值越小通常越密；不自动换算单位。最小尺寸仍可能限制曲面细化。"));
            chordalForm->addRow(QStringLiteral("弦高误差"), m_parentChordal);
            m_parentChordal->setToolTip(QStringLiteral("工程长度单位；值越小，对曲面的逼近通常越精细。"));
            m_parentOptimize = new QCheckBox(QStringLiteral("生成后优化网格"), m_parentSizing);
            m_parentOptimize->setObjectName(QStringLiteral("meshRootOptimize"));
            m_parentOptimize->setChecked(true);
            parentForm->addRow(QString(), m_parentOptimize);
            auto nativeSpin = [this](const QString& objectName, double minimum, double maximum, double value) {
                auto* spin = new MeshCompactDoubleSpinBox(m_parentSizing);
                spin->setObjectName(objectName);
                spin->setDecimals(3);
                spin->setRange(minimum, maximum);
                spin->setValue(value);
                return spin;
            };
            m_parentGrowth = nativeSpin(QStringLiteral("meshRootGrowthRate"), 0.01, 1.0, 0.3);
            m_parentSegEdge = nativeSpin(QStringLiteral("meshRootSegmentsPerEdge"), 0.05, 20.0, 1.0);
            m_parentSegRadius = nativeSpin(QStringLiteral("meshRootSegmentsPerRadius"), 0.1, 50.0, 2.0);
            parentForm->addRow(QStringLiteral("尺寸增长率"), m_parentGrowth);
            parentForm->addRow(QStringLiteral("每边分段密度"), m_parentSegEdge);
            parentForm->addRow(QStringLiteral("每曲率半径分段"), m_parentSegRadius);
            m_parentHint = new QLabel(m_parentSizing);
            m_parentHint->setWordWrap(true);
            parentForm->addRow(m_parentHint);
            layout->addWidget(m_parentSizing);
            layout->addWidget(chordalGroup);
            QObject::connect(m_parentDensity, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { applyParentDensityPreset(); });
            auto paramsChanged = [this]() { queueParentCommit(); };
            QObject::connect(m_parentAutoMax, &QCheckBox::toggled, this,
                [this, paramsChanged](bool) {
                    markParentDensityCustom(); updateAutomaticParentSize();
                    updateParentInputs(); paramsChanged();
                });
            QObject::connect(m_parentMax, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this, paramsChanged](double) { markParentDensityCustom(); paramsChanged(); });
            QObject::connect(m_parentMin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this, paramsChanged](double) { markParentDensityCustom(); paramsChanged(); });
            QObject::connect(m_parentAutoMin, &QCheckBox::toggled, this,
                [this, paramsChanged](bool) { markParentDensityCustom(); updateAutomaticParentSize(); updateParentInputs(); paramsChanged(); });
            QObject::connect(m_parentFineness, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, paramsChanged](int) { markParentDensityCustom(); updateAutomaticParentSize(); updateParentInputs(); paramsChanged(); });
            QObject::connect(m_parentCurvature, &QCheckBox::toggled, this, paramsChanged);
            QObject::connect(m_parentChordalEnabled, &QCheckBox::toggled, this, [this, paramsChanged](bool enabled) {
                m_parentChordal->setEnabled(enabled); paramsChanged();
            });
            QObject::connect(m_parentChordal, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [paramsChanged](double) { paramsChanged(); });
            QObject::connect(m_parentOptimize, &QCheckBox::toggled, this, paramsChanged);
            for (auto* control : {m_parentGrowth, m_parentSegEdge, m_parentSegRadius})
                QObject::connect(control, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                    [this, paramsChanged](double) { markParentDensityCustom(); paramsChanged(); });
            reloadParentSettings();
            QObject::connect(m_scopeMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) {
                    if (m_reloading) return;
                    if (m_scopeMode->currentData().toBool()) setAllChecks(Qt::Checked);
                    updateScopeSummary();
                    queueCommit();
                    queueScopeViewport();
                });
            QObject::connect(m_list, &QTreeWidget::itemChanged, this,
                [this](QTreeWidgetItem* item, int) {
                    if (m_reloading) return;
                    {
                        const QSignalBlocker blocker(m_list);
                        for (int i = 0; i < item->childCount(); ++i)
                            item->child(i)->setCheckState(0, item->checkState(0));
                        updateGroupChecks();
                    }
                    // An explicit edit freezes the current set of final solids.
                    const QSignalBlocker blocker(m_scopeMode);
                    m_scopeMode->setCurrentIndex(1);
                    updateScopeSummary();
                    queueCommit();
                    queueScopeViewport();
                });
            QObject::connect(m_list, &QTreeWidget::currentItemChanged, this,
                [this](QTreeWidgetItem* item, QTreeWidgetItem*) {
                    if (!item || m_reloading) return;
                    QList<int> ids;
                    if (item->childCount()) {
                        for (int i = 0; i < item->childCount(); ++i)
                            if (item->child(i)->checkState(0) == Qt::Checked)
                                ids.append(item->child(i)->data(0, Qt::UserRole).toInt());
                    } else if (item->checkState(0) == Qt::Checked) {
                        ids.append(item->data(0, Qt::UserRole).toInt());
                    }
                    m_selectionPresentation.setSelectedEntities(3, ids);
                });
            QObject::connect(m_filter, &QLineEdit::textChanged, this, [this] {
                filterScope();
            });
            QObject::connect(selectAll, &QPushButton::clicked, this, [this] {
                setAllChecks(Qt::Checked);
                updateScopeSummary();
                queueCommit();
                queueScopeViewport();
            });
            QObject::connect(clear, &QPushButton::clicked, this, [this] {
                setAllChecks(Qt::Unchecked);
                const QSignalBlocker blocker(m_scopeMode);
                m_scopeMode->setCurrentIndex(1);
                updateScopeSummary();
                queueCommit();
                queueScopeViewport();
            });

            m_addSubMesh = new QPushButton(QStringLiteral("添加区域网格…"), this);
            auto* add = m_addSubMesh;
            add->setToolTip(QStringLiteral("添加指定区域网格，不会自动计算未分配实体。"));
            layout->addWidget(add);
            QObject::connect(add, &QPushButton::clicked, this,
                [this]() { if (commitScope() && m_controller) m_controller->addSmeshTetOperation(); });
            auto* generate = new QPushButton(QStringLiteral("生成网格"), this);
            layout->addWidget(generate);
            QObject::connect(generate, &QPushButton::clicked, this, [this] {
                if (commitScope() && m_controller) m_controller->generateCurrentMeshConfiguration();
            });
            auto* cancel = new QPushButton(QStringLiteral("终止当前生成"), this);
            layout->addWidget(cancel);
            QObject::connect(cancel, &QPushButton::clicked, this,
                [controller]() { if (controller) controller->requestStopCurrentMesh(); });
            layout->addStretch();
            reloadLengthUnit();
            reloadScope();
            reloadEngine();
            EventManager::instance().registerHandler(GeometryDomainSelectionGroups::ChangedEvent,
                this, [this](const QVariantMap&) {
                    saveScope(false);
                    reloadScope();
                });
            MeshSettingsUi::hideExplanation(m_lengthUnitHint);
            MeshSettingsUi::hideExplanation(m_parentHint);
            MeshSettingsUi::simplify(this);
        }
        void beforeLoad() override {
            m_selectionPresentation.enter();
            restoreSettings();
            // Checked solids describe the mesh scope, not a permanent visual
            // selection. Never recolor the entire CAD model on page entry.
            m_selectionPresentation.setSelectedEntities(3, QList<int>{});
            queueScopeViewport();
            MeshSettingsUi::simplify(this);
        }
        void restoreSettings() { reloadLengthUnit(); reloadScope(); reloadParentSettings(); reloadEngine(); }
        void reloadEngine()
        {
            if (!m_engine) return;
            const auto& pv = PublicVariables::instance();
            const int backend = pv.get(QStringLiteral("mesh.global.backend")).toInt();
            const QSignalBlocker block(m_engine);
            // An old Gmsh project may still be opened and calculated. Do not
            // silently change its backend, or show SMESH as though it were active.
            // Selecting the sole visible option switches to SMESH explicitly.
            m_engine->setCurrentIndex(backend == 1 ? -1 : 0);
            m_engine->setToolTip(backend == 1
                ? QStringLiteral("该工程仍使用历史 Gmsh 配置；请选择 SMESH / NETGEN 切换算法。")
                : QStringLiteral("当前可选的网格算法：SMESH / NETGEN。"));
            updateEngineControls();
        }
        void updateEngineControls()
        {
            const bool smesh = PublicVariables::instance().get(QStringLiteral("mesh.global.backend")).toInt() != 1;
            if (m_parentSizing) m_parentSizing->setVisible(smesh);
            if (m_chordalGroup) m_chordalGroup->setVisible(smesh);
            if (m_quickSizingWidget) m_quickSizingWidget->setVisible(smesh);
            if (m_addSubMesh) m_addSubMesh->setVisible(smesh);
        }
        void beforeUnload() override {
            if (m_scopeViewTimer) m_scopeViewTimer->stop();
            stopPick();
            clearScopeViewport();
            saveScope(false);
            saveParentSettings(false);
            m_selectionPresentation.leave();
        }
        // Persist the draft mesh configuration without treating project save as
        // a request to prepare/validate CAD for meshing. Fresh projects may
        // legitimately contain no solids yet. Explicit mesh actions keep
        // using commitScope() and still validate geometry before computing.
        bool saveForProject() { return saveScope(false) && saveParentSettings(false); }
        bool commitScope() {
            if (!prepareGeometry(true)) return false;
            if (PublicVariables::instance().get(QStringLiteral("mesh.global.backend")).toInt() != 1) {
                if (!updateAutomaticParentSize()) {
                    QMessageBox::warning(this, QStringLiteral("全局网格尺寸"),
                        QStringLiteral("无法从当前作用范围计算最大尺寸，请检查几何或输入手动最大尺寸。"));
                    return false;
                }
                m_parentDirty = true;
            }
            return saveParentSettings(true);
        }

    protected:
        bool event(QEvent* ev) override
        {
            if (ev->type() == static_cast<QEvent::Type>(QEvent::User + 421) && m_picking) {
                const int id = property("_geometryExternalPickId").toInt();
                if (property("_geometryExternalPickDim").toInt() == 3)
                    for (auto* item : m_entities)
                        if (item->data(0, Qt::UserRole).toInt() == id) {
                            if (m_scopeMode->currentData().toBool()) {
                                setAllChecks(Qt::Unchecked);
                                const QSignalBlocker blocker(m_scopeMode);
                                m_scopeMode->setCurrentIndex(1);
                            }
                            item->setCheckState(0, Qt::Checked);
                            m_list->setCurrentItem(item);
                            m_list->scrollToItem(item);
                            break;
                        }
                return true;
            }
            return BasePage::event(ev);
        }

    private:
        void reloadLengthUnit()
        {
            if (m_lengthUnitHint)
            {
                m_lengthUnitHint->setText(QStringLiteral("长度单位：%1").arg(MeshLengthUnit::symbol()));
                m_lengthUnitHint->setToolTip(MeshLengthUnit::interpretation());
            }
        }
        void markParentDensityCustom()
        {
            if (m_reloading || !m_parentDensity) return;
            const QSignalBlocker block(m_parentDensity);
            m_parentDensity->setCurrentIndex(m_parentDensity->findData(QStringLiteral("custom")));
        }
        QVector<int> selectedMainSolids() const
        {
            QVector<int> ids;
            if (m_scopeMode->currentData().toBool()) return ids; // Empty => all solids
            for (const auto* item : m_entities)
                if (item->checkState(0) == Qt::Checked)
                    ids.push_back(item->data(0, Qt::UserRole).toInt());
            return ids;
        }
        void applyParentDensityPreset()
        {
            if (m_reloading || !m_parentDensity) return;
            const QString level = m_parentDensity->currentData().toString();
            if (level == QStringLiteral("custom")) return;
            if (!m_scopeMode->currentData().toBool() && selectedMainSolids().isEmpty()) {
                m_parentHint->setText(QStringLiteral("请先在主几何中选择实体，再应用自动预设。"));
                markParentDensityCustom();
                return;
            }
            auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
            const auto cad = geo ? geo->nativeCadSnapshot() : nullptr;
            const auto scale = cad ? MeshAutoSizing::measure(*cad, selectedMainSolids()) : MeshAutoSizing::Scale{};
            if (!scale.valid) {
                m_parentHint->setText(QStringLiteral("暂无法读取 CAD 尺寸；原参数未改变，请检查几何是否加载。"));
                markParentDensityCustom();
                return;
            }
            const auto preset = MeshAutoSizing::infer(scale, level);
            const bool previous = m_reloading;
            m_reloading = true;
            m_parentAutoMax->setChecked(false); // A density preset supplies its own numerical size.
            m_parentMax->setValue(preset.maxSize);
            m_parentAutoMin->setChecked(false);
            m_parentMin->setValue(preset.minSize);
            m_parentFineness->setCurrentIndex(m_parentFineness->findData(preset.fineness));
            m_reloading = previous;
            updateParentInputs();
            m_parentHint->setText(QStringLiteral("建议尺寸：最大 %1，最小 %2。")
                .arg(preset.maxSize,0,'g',6).arg(preset.minSize,0,'g',6));
            queueParentCommit();
        }
        void updateParentInputs()
        {
            const QString unitSuffix = QStringLiteral(" ") + MeshLengthUnit::symbol();
            m_parentMax->setSuffix(unitSuffix);
            m_parentMin->setSuffix(unitSuffix);
            m_parentChordal->setSuffix(unitSuffix);
            m_parentSizing->setTitle(QStringLiteral("全局网格尺寸"));
            m_parentMax->setEnabled(!m_parentAutoMax->isChecked());
            m_parentMin->setEnabled(!m_parentAutoMin->isChecked());
            const bool custom = m_parentFineness->currentData().toInt() == 5;
            m_parentGrowth->setEnabled(custom);
            m_parentSegEdge->setEnabled(custom);
            m_parentSegRadius->setEnabled(custom);
        }
        bool updateAutomaticParentSize()
        {
            if (!m_parentAutoMax || !m_parentAutoMax->isChecked()) return true;
            const QVector<int> ids = selectedMainSolids();
            if (!m_scopeMode->currentData().toBool() && ids.isEmpty()) return false;
            auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
            const auto cad = geo ? geo->nativeCadSnapshot() : nullptr;
            const auto scale = cad ? MeshAutoSizing::measure(*cad, ids) : MeshAutoSizing::Scale{};
            if (!scale.valid) return false;
            // Same model-extent/fineness rule as base_cae's automatic maximum.
            constexpr double divisions[] = {12.0, 18.0, 25.0, 35.0, 50.0, 25.0};
            const int level = std::clamp(m_parentFineness->currentData().toInt(), 0, 5);
            const double minimum = m_parentAutoMin->isChecked() ? 0.0 : m_parentMin->value();
            const QSignalBlocker blockMax(m_parentMax), blockMin(m_parentMin);
            m_parentMax->setValue(std::max({scale.extent / divisions[level], minimum, 1.0e-6}));
            if (m_parentAutoMin->isChecked()) {
                const auto density = level <= 1 ? QStringLiteral("few")
                    : level >= 3 ? QStringLiteral("fine") : QStringLiteral("normal");
                m_parentMin->setValue(MeshAutoSizing::infer(scale, density).minSize);
            }
            return true;
        }
        void reloadParentSettings()
        {
            auto value = [](const QString& key, const QVariant& fallback) {
                const auto current = PublicVariables::instance().get(key);
                return current.isValid() ? current : fallback;
            };
            const bool previous = m_reloading;
            m_reloading = true;
            const QSignalBlocker bDensity(m_parentDensity), bChordal(m_parentChordal), bChordalEnabled(m_parentChordalEnabled);
            const QSignalBlocker b0(m_parentAutoMax), b1(m_parentMax), b2(m_parentMin),
                b3(m_parentAutoMin), b4(m_parentFineness), b5(m_parentCurvature),
                b6(m_parentOptimize), b7(m_parentGrowth), b8(m_parentSegEdge), b9(m_parentSegRadius);
            m_parentAutoMax->setChecked(value(QStringLiteral("mesh.smesh.netgen.automaticMaxSize"), false).toBool());
            const QString storedPreset = value(QStringLiteral("mesh.global.densityPreset"), QStringLiteral("custom")).toString();
            const int presetIdx = m_parentDensity->findData(storedPreset);
            m_parentDensity->setCurrentIndex(presetIdx >= 0 ? presetIdx : 0);
            m_parentMax->setValue(value(QStringLiteral("mesh.global.lenMax"), 5.0).toDouble());
            m_parentMin->setValue(value(QStringLiteral("mesh.global.lenMin"), 0.5).toDouble());
            m_parentAutoMin->setChecked(value(QStringLiteral("mesh.smesh.netgen.automaticMinSize"), true).toBool());
            const int fineness = value(QStringLiteral("mesh.smesh.netgen.fineness"), 2).toInt();
            const int idx = m_parentFineness->findData(fineness);
            m_parentFineness->setCurrentIndex(idx >= 0 ? idx : 2);
            m_parentCurvature->setChecked(value(QStringLiteral("mesh.smesh.netgen.surfaceCurvature"), true).toBool());
            m_parentChordalEnabled->setChecked(value(QStringLiteral("mesh.smesh.netgen.chordalErrorEnabled"), false).toBool());
            m_parentChordal->setValue(value(QStringLiteral("mesh.smesh.netgen.chordalError"), 1.0).toDouble());
            m_parentChordal->setEnabled(m_parentChordalEnabled->isChecked());
            m_parentOptimize->setChecked(value(QStringLiteral("mesh.smesh.netgen.optimize"), true).toBool());
            m_parentGrowth->setValue(value(QStringLiteral("mesh.smesh.netgen.growthRate"), 0.3).toDouble());
            m_parentSegEdge->setValue(value(QStringLiteral("mesh.smesh.netgen.nbSegPerEdge"), 1.0).toDouble());
            m_parentSegRadius->setValue(value(QStringLiteral("mesh.smesh.netgen.nbSegPerRadius"), 2.0).toDouble());
            updateAutomaticParentSize();
            updateParentInputs();
            m_reloading = previous;
            m_parentDirty = false;
        }
        void queueParentCommit()
        {
            if (m_reloading) return;
            m_parentDirty = true;
            QTimer::singleShot(0, this, [this]() {
                if (!m_reloading) saveParentSettings(false);
            });
        }
        bool saveParentSettings(bool interactive)
        {
            if (!m_parentDirty) return true;
            const double maxSize = m_parentMax->value();
            const double minSize = m_parentMin->value();
            if (!m_parentAutoMin->isChecked() && minSize > maxSize) {
                m_parentHint->setText(QStringLiteral("最小尺寸不能大于最大尺寸；本次设置尚未应用。"));
                m_parentHint->setProperty("mesh.explanation", false);
                m_parentHint->show();
                if (interactive)
                    QMessageBox::warning(this, QStringLiteral("全局网格尺寸"),
                        QStringLiteral("手动最小尺寸不能大于最大尺寸。"));
                return false;
            }
            auto& pv = PublicVariables::instance();
            bool changed = false;
            const auto set = [&pv, &changed](const QString& key, const QVariant& value,
                                            const QVariant& fallback, bool affectsMesh = true) {
                const auto saved = pv.get(key);
                const auto old = saved.isValid() ? saved : fallback;
                bool same;
                if (value.metaType().id() == QMetaType::Double)
                    same = std::abs(old.toDouble() - value.toDouble()) <=
                        std::max(5.0e-7, 1.0e-12 * std::max(std::abs(old.toDouble()), std::abs(value.toDouble())));
                else
                    same = old == value;
                if (!same) {
                    pv.set(key, value, "mesh");
                    changed = changed || affectsMesh;
                } else if (!saved.isValid()) {
                    pv.set(key, value, "mesh");
                }
            };
            // UI refreshes, unchanged presets and edits to inactive inputs must
            // not invalidate a completed mesh. Automatic sizing mode is metadata;
            // its resulting numerical maximum is the actual meshing input.
            set(QStringLiteral("mesh.smesh.parentSizingEnabled"), true, false);
            set(QStringLiteral("mesh.global.lenMax"), maxSize, 5.0);
            set(QStringLiteral("mesh.global.lenMin"), minSize, 0.5, !m_parentAutoMin->isChecked());
            set(QStringLiteral("mesh.global.sizeFactor"), 1.0, 1.0);
            set(QStringLiteral("mesh.smesh.netgen.automaticMinSize"), m_parentAutoMin->isChecked(), true);
            set(QStringLiteral("mesh.smesh.netgen.fineness"), m_parentFineness->currentData().toInt(), 2);
            set(QStringLiteral("mesh.smesh.netgen.surfaceCurvature"), m_parentCurvature->isChecked(), true);
            set(QStringLiteral("mesh.smesh.netgen.chordalErrorEnabled"), m_parentChordalEnabled->isChecked(), false);
            set(QStringLiteral("mesh.smesh.netgen.chordalError"), m_parentChordal->value(), 1.0, m_parentChordalEnabled->isChecked());
            set(QStringLiteral("mesh.smesh.netgen.optimize"), m_parentOptimize->isChecked(), true);
            const bool custom = m_parentFineness->currentData().toInt() == 5;
            set(QStringLiteral("mesh.smesh.netgen.growthRate"), m_parentGrowth->value(), 0.3, custom);
            set(QStringLiteral("mesh.smesh.netgen.nbSegPerEdge"), m_parentSegEdge->value(), 1.0, custom);
            set(QStringLiteral("mesh.smesh.netgen.nbSegPerRadius"), m_parentSegRadius->value(), 2.0, custom);
            pv.set(QStringLiteral("mesh.smesh.netgen.automaticMaxSize"), m_parentAutoMax->isChecked(), "mesh");
            pv.set(QStringLiteral("mesh.global.densityPreset"), m_parentDensity->currentData().toString(), "mesh");
            m_parentDirty = false;
            MeshSettingsUi::hideExplanation(m_parentHint);
            if (changed && m_controller) {
                m_controller->markMeshControlsChangedForPlan(m_meshUuid, QStringLiteral("全局网格尺寸已修改"));
            }
            return true;
        }

        void queueCommit()
        {
            if (m_reloading) return;
            m_geometryPrepared = false;
            if (m_prepareStatus)
                m_prepareStatus->setText(QStringLiteral("选择已改变，请点击“应用所选几何到网格”。"));
            m_dirty = true;
            if (m_commitQueued) return;
            m_commitQueued = true;
            QTimer::singleShot(0, this, [this]() {
                m_commitQueued = false;
                if (!m_reloading) { saveScope(false); syncSelectionHighlight(); }
            });
        }
        void stopPick()
        {
            if (m_picking) {
                auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
                if (auto* bridge = dynamic_cast<QObject*>(geo))
                    QMetaObject::invokeMethod(bridge, "stopExternalEntityPick", Qt::DirectConnection,
                        Q_ARG(QObject*, this));
            }
            m_picking = false;
            if (m_pick) {
                const QSignalBlocker blocker(m_pick);
                m_pick->setChecked(false);
            }
        }
        void updateGroupChecks()
        {
            for (int g = 0; g < m_list->topLevelItemCount(); ++g) {
                auto* group = m_list->topLevelItem(g);
                int checked = 0;
                for (int i = 0; i < group->childCount(); ++i)
                    if (group->child(i)->checkState(0) == Qt::Checked) ++checked;
                group->setCheckState(0, checked == group->childCount() ? Qt::Checked :
                    checked == 0 ? Qt::Unchecked : Qt::PartiallyChecked);
            }
        }
        void setAllChecks(Qt::CheckState state)
        {
            const QSignalBlocker blocker(m_list);
            for (auto* item : m_entities) item->setCheckState(0, state);
            updateGroupChecks();
        }
        void updateScopeSummary()
        {
            QSet<QString> objects;
            int solids = 0;
            for (auto* item : m_entities)
                if (item->checkState(0) == Qt::Checked) {
                    ++solids;
                    objects.insert(item->data(0, Qt::UserRole + 2).toString());
                }
            m_status->setText(QStringLiteral("参与划分：%1 个几何对象，%2 / %3 个实体")
                .arg(objects.size()).arg(solids).arg(m_entities.size()));
        }
        void filterScope()
        {
            const QString text = m_filter->text().trimmed();
            for (int g = 0; g < m_list->topLevelItemCount(); ++g) {
                auto* group = m_list->topLevelItem(g);
                const bool groupMatches = group->text(0).contains(text, Qt::CaseInsensitive);
                bool matches = false;
                for (int i = 0; i < group->childCount(); ++i) {
                    auto* item = group->child(i);
                    const bool match = groupMatches || item->text(0).contains(text, Qt::CaseInsensitive);
                    item->setHidden(!match);
                    matches = matches || match;
                }
                group->setHidden(!matches);
                if (!text.isEmpty()) group->setExpanded(true);
            }
        }
        void syncSelectionHighlight()
        {
            // Highlight only the row being inspected, not every checked solid.
            // A check is mesh-scope membership and should not replace the CAD
            // presentation with a permanently orange selected model.
            QList<int> ids;
            const auto* item = m_list ? m_list->currentItem() : nullptr;
            if (item) {
                if (item->childCount()) {
                    for (int i = 0; i < item->childCount(); ++i)
                        if (item->child(i)->checkState(0) == Qt::Checked)
                            ids.append(item->child(i)->data(0, Qt::UserRole).toInt());
                } else if (item->checkState(0) == Qt::Checked) {
                    const int id = item->data(0, Qt::UserRole).toInt();
                    if (id > 0) ids.append(id);
                }
            }
            m_selectionPresentation.setSelectedEntities(3, ids);
        }
        void clearScopeViewport()
        {
            auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
            if (auto* bridge = dynamic_cast<QObject*>(geo))
                QMetaObject::invokeMethod(bridge, "clearExternalMeshScopeSolids", Qt::DirectConnection);
        }
        void queueScopeViewport()
        {
            if (m_scopeViewTimer && !m_reloading && m_selectionPresentation.active())
                m_scopeViewTimer->start();
        }
        void syncScopeViewport()
        {
            if (!m_selectionPresentation.active() || !m_selectionPresentation.showingGeometry()) {
                clearScopeViewport();
                return;
            }
            int checked = 0;
            QVariantList ids;
            ids.reserve(m_entities.size());
            for (const auto* item : m_entities)
                if (item->checkState(0) == Qt::Checked) {
                    ++checked;
                    ids.push_back(item->data(0, Qt::UserRole).toInt());
                }
            // The all-mode or every checked solid uses the unmodified CAD
            // display, including the renderer's optimized edge batch.
            if (checked == m_entities.size()) {
                clearScopeViewport();
                return;
            }
            auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
            auto* bridge = dynamic_cast<QObject*>(geo);
            bool ok = false;
            if (!bridge || !QMetaObject::invokeMethod(bridge, "showExternalMeshScopeSolids",
                Qt::DirectConnection, Q_RETURN_ARG(bool, ok), Q_ARG(QVariantList, ids)) || !ok) {
                // Do not silently show unchecked solids if the project has a
                // legacy CAD actor without per-face topology identifiers.
                clearScopeViewport();
                if (m_status) m_status->setText(QStringLiteral("当前几何不支持逐实体隐藏。"));
            }
            syncSelectionHighlight();
        }
        void reloadScope()
        {
            m_reloading = true;
            m_entities.clear();
            m_list->clear();
            const auto scope = MeshSmeshWorkflowState::mainGeometryScopeForPlan(m_meshUuid);
            m_scopeMode->setCurrentIndex(scope.all ? 0 : 1);
            QSet<int> selected;
            for (int id : scope.volumeUiIds) selected.insert(id);
            auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
            if (!geo) {
                m_status->setText(QStringLiteral("未找到几何服务，请先加载 CAD。"));
                m_reloading = false;
                m_dirty = false;
                return;
            }
            QHash<QString, QTreeWidgetItem*> groups;
            const auto selections = GeometryDomainSelectionGroups::byMember(geo->domainSelectionGroups());
            for (const auto& value : geo->entityBindings(3)) {
                const auto obj = value.toObject();
                const int id = obj.value(QStringLiteral("id")).toInt();
                if (id <= 0) continue;
                QString name = obj.value(QStringLiteral("name")).toString().trimmed();
                if (name.isEmpty()) name = QStringLiteral("几何对象");
                QString key = obj.value(QStringLiteral("geometry_uuid")).toString();
                const auto selection = selections.value(key);
                const QString objectName = name;
                if (!selection.isEmpty()) {
                    key = "selection:" + selection.value("uuid").toString();
                    name = selection.value("name").toString();
                }
                if (key.isEmpty()) key = QStringLiteral("entity-%1").arg(id);
                auto* group = groups.value(key);
                if (!group) {
                    group = new QTreeWidgetItem(m_list);
                    group->setData(0, Qt::UserRole + 1, name);
                    group->setFlags(group->flags() | Qt::ItemIsUserCheckable);
                    groups.insert(key, group);
                }
                auto* item = new QTreeWidgetItem(group);
                item->setText(0, selection.isEmpty() ? QStringLiteral("实体 %1").arg(id)
                    : QStringLiteral("%1 · 实体 %2").arg(objectName).arg(id));
                item->setData(0, Qt::UserRole, id);
                item->setData(0, Qt::UserRole + 2, obj.value("geometry_uuid").toString());
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                item->setCheckState(0, scope.all || selected.contains(id) ? Qt::Checked : Qt::Unchecked);
                m_entities.append(item);
            }
            for (int g = 0; g < m_list->topLevelItemCount(); ++g) {
                auto* group = m_list->topLevelItem(g);
                group->setText(0, QStringLiteral("%1 · %2 个实体")
                    .arg(group->data(0, Qt::UserRole + 1).toString()).arg(group->childCount()));
            }
            updateGroupChecks();
            updateScopeSummary();
            filterScope();
            m_reloading = false;
            m_dirty = false;
            m_geometryPrepared = false;
            if (m_prepareStatus)
                m_prepareStatus->setText(QStringLiteral("选择实体后点击“应用所选几何到网格”。"));
            queueScopeViewport();
        }
        bool prepareGeometry(bool interactive)
        {
            auto reject = [this, interactive](const QString& message) {
                m_geometryPrepared = false;
                if (m_prepareStatus) m_prepareStatus->setText(message);
                if (interactive)
                    QMessageBox::warning(this, QStringLiteral("网格几何准备"), message);
                return false;
            };
            auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
            if (!geo)
                return reject(QStringLiteral("几何服务尚未就绪，请先打开或完成几何建模。"));
            const auto bindings = geo->entityBindings(3);
            QSet<int> available;
            for (const auto& item : bindings) {
                const int id = item.toObject().value(QStringLiteral("id")).toInt();
                if (id > 0) available.insert(id);
            }
            if (available.isEmpty())
                return reject(QStringLiteral("没有可供三维剖分的实体，请先生成封闭的 CAD 实体。"));
            const bool all = m_scopeMode->currentData().toBool();
            const QVector<int> chosen = selectedMainSolids();
            if (!all && chosen.isEmpty())
                return reject(QStringLiteral("还没有选中实体，请在列表或视图中选择要剖分的几何。"));
            if (!all && PublicVariables::instance().get(QStringLiteral("mesh.global.backend")).toInt() == 1)
                return reject(QStringLiteral("当前 Gmsh 整体流程暂不支持仅剖分部分 CAD 实体。请切换 SMESH/NETGEN，或改用“全部最终几何”。"));
            for (int id : chosen)
                if (!available.contains(id))
                    return reject(QStringLiteral("实体 %1 已失效，请刷新几何并重新选择。")
                                  .arg(id));
            const auto cad = geo->nativeCadSnapshot();
            if (!cad || cad->shape.IsNull())
                return reject(QStringLiteral("已找到几何列表，但原生 CAD 拓扑未加载；请检查几何模型是否生成成功。"));

            // Commit the stable CAD UI IDs and recompute automatic topology
            // policy even when the user did not change an old saved scope.
            // Export/Partition runs in the meshing worker during Generate.
            m_dirty = true;
            if (!saveScope(interactive)) return false;
            m_geometryPrepared = true;
            stopPick();
            m_selectionPresentation.setSelectedEntities(3, QList<int>{});
            queueScopeViewport();
            const int total = all ? available.size() : chosen.size();
            const bool autoPartition = MeshSmeshWorkflowState::mainGeometryScopeForPlan(m_meshUuid).autoPartition;
            if (m_prepareStatus)
                m_prepareStatus->setText(autoPartition
                    ? QStringLiteral("已应用 %1 个实体；生成网格时将自动统一共享拓扑。").arg(total)
                    : QStringLiteral("已应用 %1 个实体；可以继续设置尺寸并生成网格。").arg(total));
            return true;
        }
        bool saveScope(bool interactive = true)
        {
            // A project may be saved before CAD is loaded; do not silently
            // overwrite a restored Main Shape while the root page is unopened.
            if (!m_dirty) return true;
            auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
            if (!geo || geo->entityBindings(3).isEmpty()) {
                if (interactive)
                    QMessageBox::warning(this, QStringLiteral("主几何"), QStringLiteral("请先创建或导入实体几何。"));
                else m_status->setText(QStringLiteral("请先创建或导入实体几何。"));
                return false;
            }
            MeshSmeshWorkflowState::MainGeometryScope scope;
            scope.all = m_scopeMode->currentData().toBool();
            for (const auto* item : m_entities)
                if (item->checkState(0) == Qt::Checked)
                    scope.volumeUiIds.push_back(item->data(0, Qt::UserRole).toInt());
            std::sort(scope.volumeUiIds.begin(), scope.volumeUiIds.end());
            // Count the *actual* selected solids, not the still-empty array.
            // Otherwise a custom multi-solid scope silently skips shared-topology
            // preparation even though the same set in "all" mode enables it.
            scope.autoPartition = PublicVariables::instance().get(QStringLiteral("mesh.global.backend")).toInt() != 1 &&
                (scope.all ? m_entities.size() : scope.volumeUiIds.size()) > 1;
            if (!scope.all && scope.volumeUiIds.isEmpty()) {
                if (interactive)
                    QMessageBox::warning(this, QStringLiteral("主几何"), QStringLiteral("请至少选择一个实体。"));
                else m_status->setText(QStringLiteral("请选择至少一个主几何实体（当前修改尚未应用）。"));
                return false;
            }
            const auto old = MeshSmeshWorkflowState::mainGeometryScopeForPlan(m_meshUuid);
            const bool changed = scope.all != old.all || scope.autoPartition != old.autoPartition ||
                (!scope.all && scope.volumeUiIds != old.volumeUiIds);
            QSet<int> allSolids;
            for (const auto* item : m_entities)
                allSolids.insert(item->data(0, Qt::UserRole).toInt());
            const QSet<int> previousSolids = old.all ? allSolids
                : QSet<int>(old.volumeUiIds.cbegin(), old.volumeUiIds.cend());
            const QSet<int> nextSolids = scope.all ? allSolids
                : QSet<int>(scope.volumeUiIds.cbegin(), scope.volumeUiIds.cend());
            const bool domainChanged = previousSolids != nextSolids;
            MeshSmeshWorkflowState::setMainGeometryScopeForPlan(m_meshUuid, scope);
            m_dirty = false;
            updateScopeSummary();
            if (changed && m_parentDensity &&
                m_parentDensity->currentData().toString() != QStringLiteral("custom"))
                applyParentDensityPreset();
            else if (changed && m_parentAutoMax->isChecked() && updateAutomaticParentSize())
                queueParentCommit();
            if (changed && m_controller)
                m_controller->markMeshControlsChangedForPlan(m_meshUuid,
                    domainChanged ? QStringLiteral("网格作用范围已修改")
                                  : QStringLiteral("主几何共享拓扑设置已修改"));
            return true;
        }
        QComboBox* m_engine = nullptr;
        QWidget* m_quickSizingWidget = nullptr;
        QGroupBox* m_chordalGroup = nullptr;
        QPushButton* m_addSubMesh = nullptr;
        MeshModuleController* m_controller = nullptr;
        QString m_meshUuid;
        MeshControlSelectionPresentation m_selectionPresentation;
        QLabel* m_lengthUnitHint = nullptr;
        QComboBox* m_scopeMode = nullptr;
        QPushButton* m_applyGeometry = nullptr;
        QLabel* m_prepareStatus = nullptr;
        bool m_geometryPrepared = false;
        QLineEdit* m_filter = nullptr;
        QTreeWidget* m_list = nullptr;
        QTimer* m_scopeViewTimer = nullptr;
        QList<QTreeWidgetItem*> m_entities;
        QPushButton* m_pick = nullptr;
        bool m_picking = false;
        QLabel* m_status = nullptr;
        QGroupBox* m_parentSizing = nullptr;
        QComboBox* m_parentDensity = nullptr;
        QDoubleSpinBox* m_parentMax = nullptr;
        QDoubleSpinBox* m_parentMin = nullptr;
        QDoubleSpinBox* m_parentGrowth = nullptr;
        QDoubleSpinBox* m_parentSegEdge = nullptr;
        QDoubleSpinBox* m_parentSegRadius = nullptr;
        QComboBox* m_parentFineness = nullptr;
        QCheckBox* m_parentAutoMax = nullptr;
        QCheckBox* m_parentAutoMin = nullptr;
        QCheckBox* m_parentCurvature = nullptr;
        QCheckBox* m_parentChordalEnabled = nullptr;
        QDoubleSpinBox* m_parentChordal = nullptr;
        QCheckBox* m_parentOptimize = nullptr;
        QLabel* m_parentHint = nullptr;
        bool m_parentDirty = false;
        bool m_reloading = false;
        bool m_dirty = false;
        bool m_commitQueued = false;
    };

	// Forward declaration: this helper is used by boundary/tag utilities
	// declared before its implementation below.
	static QString legacyPhysicalNameForDim(const MshPickMap& pick, int dim, int physId);

	static bool meshDomainKeyIsValid(const DomainKey& key)
	{
		return !key.category.trimmed().isEmpty() && key.dim >= 0 && key.id != 0;
	}

	static const char* kMeshMapFileName = "mesh_map.json";
	static const char* kMeshMshSnapshotFileName = "mesh_snapshot.msh"; // 兼容旧工程
	static const char* kMeshVtkSnapshotFileName = "mesh_snapshot.vtk"; // 工程显示恢复的权威快照
	static const char* kMeshSolverMshSnapshotFileName = "mesh_solver_snapshot.msh"; // 可选：保留求解/导出用 Gmsh MSH

	static bool copyFileOverwrite(const QString& sourcePath, const QString& targetPath)
	{
		if (sourcePath.trimmed().isEmpty() || targetPath.trimmed().isEmpty())
			return false;
		if (!QFileInfo::exists(sourcePath))
			return false;

		if (QFileInfo::exists(targetPath) && !QFile::remove(targetPath))
			return false;

		return QFile::copy(sourcePath, targetPath);
	}

	static bool copyFileAtomically(const QString& sourcePath, const QString& targetPath)
	{
		QFile source(sourcePath);
		if (!source.open(QIODevice::ReadOnly))
			return false;

		QSaveFile target(targetPath);
		if (!target.open(QIODevice::WriteOnly))
			return false;

		QByteArray buffer;
		buffer.resize(4 * 1024 * 1024);
		while (!source.atEnd())
		{
			const qint64 read = source.read(buffer.data(), buffer.size());
			if (read < 0 || (read > 0 && target.write(buffer.constData(), read) != read))
			{
				target.cancelWriting();
				return false;
			}
		}
		return target.commit();
	}


	static QString currentGeneratedMshPath()
	{
		const QStringList candidates = {
			QDir(MeshWorkerBase::tempDirPath()).filePath(QStringLiteral("mesh.msh"))
		};

		for (const QString& candidate : candidates)
		{
			if (QFileInfo::exists(candidate))
				return QFileInfo(candidate).absoluteFilePath();
		}

		return QString();
	}

	static QString chooseMshSnapshotSource(const QString& sourceFileName)
	{
		const QFileInfo srcInfo(sourceFileName);
		if (srcInfo.exists() && srcInfo.suffix().compare(QStringLiteral("msh"), Qt::CaseInsensitive) == 0)
			return srcInfo.absoluteFilePath();

		// 新版工程的权威显示快照是 VTK；同目录可能另外保存了一份仅供求解/
		// Gmsh 导出的 MSH。这样 m_sourceFileName 始终能和当前 m_importedGrid 对齐，
		// 又不丢失“导出原始 MSH”的能力。
		if (srcInfo.exists())
		{
			const QString solverSnapshot = srcInfo.dir().filePath(QString::fromLatin1(kMeshSolverMshSnapshotFileName));
			if (QFileInfo::exists(solverSnapshot))
				return QFileInfo(solverSnapshot).absoluteFilePath();
		}

		// m_sourceFileName 为空通常表示来自当前 Gmsh 内存模型划分，结果统一写入 tempGrid/mesh.msh。
		if (sourceFileName.trimmed().isEmpty())
		{
			const QString generated = currentGeneratedMshPath();
			if (QFileInfo::exists(generated))
				return generated;
		}

		return QString();
	}

	static QString physicalUiNameByDim(int dim, int id)
	{
		QString prefix;
		switch (dim)
		{
		case 0: prefix = QStringLiteral("点边界"); break;
		case 1: prefix = QStringLiteral("线边界"); break;
		case 2: prefix = QStringLiteral("面边界"); break;
		case 3: prefix = QStringLiteral("体域"); break;
		default: prefix = QStringLiteral("分组"); break;
		}
		return QStringLiteral("%1%2").arg(prefix).arg(id);
	}

	static QString normalizePhysicalUiName(int dim, int id, const QString& rawName)
	{
		const QString name = rawName.trimmed();
		if (name.isEmpty())
			return physicalUiNameByDim(dim, id);

		static const QRegularExpression generatedNameRe(
			QStringLiteral("^(dim\\d+(_|-)?.*|phys_\\d+|point_\\d+|edge_\\d+|face_\\d+|volume_\\d+|MeshPoint_\\d+|MeshEdge_\\d+|MeshFace_\\d+|MeshVolume_\\d+)$"),
			QRegularExpression::CaseInsensitiveOption);
		if (generatedNameRe.match(name).hasMatch())
			return physicalUiNameByDim(dim, id);

		return name;
	}

	static QVector<MeshIdType> meshIdsFromIntVector(const QVector<int>& values)
	{
		QVector<MeshIdType> out;
		out.reserve(values.size());
		for (int v : values)
			out.push_back(static_cast<MeshIdType>(v));

		std::sort(out.begin(), out.end());
		out.erase(std::unique(out.begin(), out.end()), out.end());
		return out;
	}

	static QVector<MeshIdType> meshIdsFromInt64Vector(const QVector<qint64>& values)
	{
		QVector<MeshIdType> out;
		out.reserve(values.size());
		for (qint64 v : values)
			out.push_back(static_cast<MeshIdType>(v));

		std::sort(out.begin(), out.end());
		out.erase(std::unique(out.begin(), out.end()), out.end());
		return out;
	}

	static void normalizeMeshTagSet(MeshTagSet& set)
	{
		set.name = normalizePhysicalUiName(set.key.dim, set.key.id, set.name);

		std::sort(set.pointIds.begin(), set.pointIds.end());
		set.pointIds.erase(std::unique(set.pointIds.begin(), set.pointIds.end()), set.pointIds.end());

		std::sort(set.cellIds.begin(), set.cellIds.end());
		set.cellIds.erase(std::unique(set.cellIds.begin(), set.cellIds.end()), set.cellIds.end());

		std::sort(set.edgeKeys.begin(), set.edgeKeys.end());
		set.edgeKeys.erase(std::unique(set.edgeKeys.begin(), set.edgeKeys.end()), set.edgeKeys.end());

		std::sort(set.faceKeys.begin(), set.faceKeys.end());
		set.faceKeys.erase(std::unique(set.faceKeys.begin(), set.faceKeys.end()), set.faceKeys.end());
	}

	static void upsertPhysicalBoundarySet(QHash<MeshTagKey, MeshTagSet>& sets,
		const MshPickMap& map,
		int physId,
		int dim,
		const QVector<int>& pointIds,
		const QVector<qint64>& edgeKeys,
		const QVector<qint64>& faceKeys)
	{
		if (physId <= 0 || dim < 0 || dim >= map.meshDim)
			return;
		if (pointIds.isEmpty() && edgeKeys.isEmpty() && faceKeys.isEmpty())
			return;

		MeshTagKey key;
		key.category = QStringLiteral("Physical");
		key.dim = dim;
		key.id = physId;

		MeshTagSet set = sets.value(key);
		set.key = key;
		if (set.source.trimmed().isEmpty())
			set.source = QStringLiteral("BoundaryIndex");

		if (set.name.trimmed().isEmpty())
		{
			const auto existing = map.tagSets.constFind(key);
			if (existing != map.tagSets.constEnd()) set.name = existing.value().name;
			if (set.name.trimmed().isEmpty()) set.name = legacyPhysicalNameForDim(map, dim, physId);
		}

		set.pointIds += meshIdsFromIntVector(pointIds);
		set.edgeKeys += meshIdsFromInt64Vector(edgeKeys);
		set.faceKeys += meshIdsFromInt64Vector(faceKeys);

		normalizeMeshTagSet(set);
		sets.insert(key, set);
	}

	static QVector<MeshTagSet> sortedMeshTagSets(QHash<MeshTagKey, MeshTagSet> sets)
	{
		QVector<MeshTagSet> out = sets.values().toVector();

		std::sort(out.begin(), out.end(), [](const MeshTagSet& a, const MeshTagSet& b)
			{
				if (a.key.dim != b.key.dim)
					return a.key.dim < b.key.dim;
				if (a.key.category != b.key.category)
					return a.key.category < b.key.category;
				return a.key.id < b.key.id;
			});

		return out;
	}


	static QJsonArray meshIdVectorToJson(const QVector<MeshIdType>& ids)
	{
		QJsonArray arr;
		for (MeshIdType id : ids)
			arr.append(QString::number(static_cast<qint64>(id)));
		return arr;
	}

	static QVector<MeshIdType> jsonToMeshIdVector(const QJsonArray& arr)
	{
		QVector<MeshIdType> ids;
		ids.reserve(arr.size());
		for (const auto& v : arr)
			ids.push_back(static_cast<MeshIdType>(v.toString().toLongLong()));
		return ids;
	}

	static QJsonArray intVectorToJson(const QVector<int>& ids)
	{
		QJsonArray arr;
		for (int id : ids)
			arr.append(id);
		return arr;
	}

	static QVector<int> jsonToIntVector(const QJsonArray& arr)
	{
		QVector<int> ids;
		ids.reserve(arr.size());
		for (const auto& v : arr)
			ids.push_back(v.toInt());
		return ids;
	}

	static QJsonArray int64VectorToJson(const QVector<qint64>& ids)
	{
		QJsonArray arr;
		for (qint64 id : ids)
			arr.append(QString::number(id));
		return arr;
	}

	static QVector<qint64> jsonToInt64Vector(const QJsonArray& arr)
	{
		QVector<qint64> ids;
		ids.reserve(arr.size());
		for (const auto& v : arr)
			ids.push_back(v.toString().toLongLong());
		return ids;
	}

	static QJsonArray nestedIntVectorToJson(const QVector<QVector<int>>& values)
	{
		QJsonArray arr;

		for (const QVector<int>& one : values)
		{
			QJsonArray item;
			for (int v : one)
				item.append(v);
			arr.append(item);
		}

		return arr;
	}

	static QVector<QVector<int>> jsonToNestedIntVector(const QJsonArray& arr)
	{
		QVector<QVector<int>> values;
		values.reserve(arr.size());

		for (const auto& v : arr)
		{
			QVector<int> one;
			const QJsonArray item = v.toArray();
			one.reserve(item.size());

			for (const auto& x : item)
				one.push_back(x.toInt());

			values.push_back(one);
		}

		return values;
	}

	static QJsonObject intStringHashToJson(const QHash<int, QString>& map)
	{
		QJsonObject obj;
		for (auto it = map.constBegin(); it != map.constEnd(); ++it)
			obj[QString::number(it.key())] = it.value();
		return obj;
	}

	static QHash<int, QString> jsonToIntStringHash(const QJsonObject& obj)
	{
		QHash<int, QString> map;
		for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
			map.insert(it.key().toInt(), it.value().toString());
		return map;
	}

	static QJsonObject intIntHashToJson(const QHash<int, int>& map)
	{
		QJsonObject obj;
		for (auto it = map.constBegin(); it != map.constEnd(); ++it)
			obj[QString::number(it.key())] = it.value();
		return obj;
	}

	static QHash<int, int> jsonToIntIntHash(const QJsonObject& obj)
	{
		QHash<int, int> map;
		for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
			map.insert(it.key().toInt(), it.value().toInt());
		return map;
	}

	static QJsonObject intVectorHashToJson(const QHash<int, QVector<int>>& map)
	{
		QJsonObject obj;
		for (auto it = map.constBegin(); it != map.constEnd(); ++it)
			obj[QString::number(it.key())] = intVectorToJson(it.value());
		return obj;
	}

	static QHash<int, QVector<int>> jsonToIntVectorHash(const QJsonObject& obj)
	{
		QHash<int, QVector<int>> map;
		for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
			map.insert(it.key().toInt(), jsonToIntVector(it.value().toArray()));
		return map;
	}

	static QJsonObject intInt64VectorHashToJson(const QHash<int, QVector<qint64>>& map)
	{
		QJsonObject obj;
		for (auto it = map.constBegin(); it != map.constEnd(); ++it)
			obj[QString::number(it.key())] = int64VectorToJson(it.value());
		return obj;
	}

	static QHash<int, QVector<qint64>> jsonToIntInt64VectorHash(const QJsonObject& obj)
	{
		QHash<int, QVector<qint64>> map;
		for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
			map.insert(it.key().toInt(), jsonToInt64Vector(it.value().toArray()));
		return map;
	}

	static QJsonObject nestedIntVectorHashToJson(const QHash<int, QVector<QVector<int>>>& map)
	{
		QJsonObject obj;
		for (auto it = map.constBegin(); it != map.constEnd(); ++it)
			obj[QString::number(it.key())] = nestedIntVectorToJson(it.value());
		return obj;
	}

	static QHash<int, QVector<QVector<int>>> jsonToNestedIntVectorHash(const QJsonObject& obj)
	{
		QHash<int, QVector<QVector<int>>> map;
		for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
			map.insert(it.key().toInt(), jsonToNestedIntVector(it.value().toArray()));
		return map;
	}

	static QJsonObject meshTagKeyToJson(const MeshTagKey& key)
	{
		QJsonObject obj;
		obj["category"] = key.category;
		obj["dim"] = key.dim;
		obj["id"] = key.id;
		return obj;
	}

	static MeshTagKey jsonToMeshTagKey(const QJsonObject& obj)
	{
		MeshTagKey key;
		key.category = obj.value("category").toString();
		key.dim = obj.value("dim").toInt();
		key.id = obj.value("id").toInt();
		return key;
	}

	static QJsonArray meshTagKeyVectorToJson(const QVector<MeshTagKey>& keys)
	{
		QJsonArray arr;
		for (const MeshTagKey& key : keys)
			arr.append(meshTagKeyToJson(key));
		return arr;
	}

	static QVector<MeshTagKey> jsonToMeshTagKeyVector(const QJsonArray& arr)
	{
		QVector<MeshTagKey> keys;
		keys.reserve(arr.size());

		for (const auto& v : arr)
			keys.push_back(jsonToMeshTagKey(v.toObject()));

		return keys;
	}

	static QJsonObject meshIdTagKeyVectorHashToJson(const QHash<MeshIdType, QVector<MeshTagKey>>& map)
	{
		QJsonObject obj;

		for (auto it = map.constBegin(); it != map.constEnd(); ++it)
		{
			obj[QString::number(static_cast<qint64>(it.key()))] =
				meshTagKeyVectorToJson(it.value());
		}

		return obj;
	}

	static QHash<MeshIdType, QVector<MeshTagKey>> jsonToMeshIdTagKeyVectorHash(
		const QJsonObject& obj)
	{
		QHash<MeshIdType, QVector<MeshTagKey>> map;

		for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
		{
			const MeshIdType id = static_cast<MeshIdType>(it.key().toLongLong());
			map.insert(id, jsonToMeshTagKeyVector(it.value().toArray()));
		}

		return map;
	}

	static QJsonObject meshTagSetToJson(const MeshTagSet& set)
	{
		QJsonObject obj;

		obj["key"] = meshTagKeyToJson(set.key);
		obj["name"] = set.name;
		obj["source"] = set.source;
		obj["point_ids"] = meshIdVectorToJson(set.pointIds);
		MeshCellIdsJson::write(obj, set.cellIds);
		obj["edge_keys"] = meshIdVectorToJson(set.edgeKeys);
		obj["face_keys"] = meshIdVectorToJson(set.faceKeys);

		return obj;
	}

	static bool jsonToMeshTagSet(const QJsonObject& obj, qint64 cellCount, MeshTagSet& set)
	{

		set.key = jsonToMeshTagKey(obj.value("key").toObject());
		set.name = obj.value("name").toString();
		set.source = obj.value("source").toString();
		set.pointIds = jsonToMeshIdVector(obj.value("point_ids").toArray());
		if (!MeshCellIdsJson::read(obj, cellCount, set.cellIds)) return false;
		set.edgeKeys = jsonToMeshIdVector(obj.value("edge_keys").toArray());
		set.faceKeys = jsonToMeshIdVector(obj.value("face_keys").toArray());

		return true;
	}

	static QHash<int, int> buildPointIdToNodeId(vtkUnstructuredGrid* grid)
	{
		QHash<int, int> pointToNode;

		auto* nodeIdArr = grid && grid->GetPointData()
			? vtkIntArray::SafeDownCast(grid->GetPointData()->GetArray("node_id"))
			: nullptr;

		if (!grid || !nodeIdArr)
			return pointToNode;

		const vtkIdType nPts = grid->GetNumberOfPoints();
		for (vtkIdType pid = 0; pid < nPts; ++pid)
			pointToNode.insert(static_cast<int>(pid), nodeIdArr->GetValue(pid));

		return pointToNode;
	}

	static QHash<int, int> buildNodeIdToPointId(vtkUnstructuredGrid* grid)
	{
		QHash<int, int> nodeToPoint;

		auto* nodeIdArr = grid && grid->GetPointData()
			? vtkIntArray::SafeDownCast(grid->GetPointData()->GetArray("node_id"))
			: nullptr;

		if (!grid || !nodeIdArr)
			return nodeToPoint;

		const vtkIdType nPts = grid->GetNumberOfPoints();
		for (vtkIdType pid = 0; pid < nPts; ++pid)
			nodeToPoint.insert(nodeIdArr->GetValue(pid), static_cast<int>(pid));

		return nodeToPoint;
	}

	static QVector<int> pointIdsToNodeIds(const QVector<int>& pointIds,
		const QHash<int, int>& pointToNode)
	{
		QVector<int> nodeIds;
		nodeIds.reserve(pointIds.size());

		for (int pid : pointIds)
		{
			if (pointToNode.contains(pid))
				nodeIds.push_back(pointToNode.value(pid));
		}

		std::sort(nodeIds.begin(), nodeIds.end());
		nodeIds.erase(std::unique(nodeIds.begin(), nodeIds.end()), nodeIds.end());

		return nodeIds;
	}

	static QHash<int, QVector<int>> pointPhysToNodePhys(
		const QHash<int, QVector<int>>& physToPointIds,
		const QHash<int, int>& pointToNode)
	{
		QHash<int, QVector<int>> out;

		for (auto it = physToPointIds.constBegin(); it != physToPointIds.constEnd(); ++it)
			out.insert(it.key(), pointIdsToNodeIds(it.value(), pointToNode));

		return out;
	}

	static QVector<int> nodeIdsToPointIds(const QVector<int>& nodeIds,
		const QHash<int, int>& nodeToPoint)
	{
		QVector<int> pointIds;
		pointIds.reserve(nodeIds.size());

		for (int nodeId : nodeIds)
		{
			if (nodeToPoint.contains(nodeId))
				pointIds.push_back(nodeToPoint.value(nodeId));
		}

		std::sort(pointIds.begin(), pointIds.end());
		pointIds.erase(std::unique(pointIds.begin(), pointIds.end()), pointIds.end());

		return pointIds;
	}

	static QHash<int, QVector<int>> nodePhysToPointPhys(
		const QHash<int, QVector<int>>& physToNodeIds,
		const QHash<int, int>& nodeToPoint)
	{
		QHash<int, QVector<int>> out;

		for (auto it = physToNodeIds.constBegin(); it != physToNodeIds.constEnd(); ++it)
			out.insert(it.key(), nodeIdsToPointIds(it.value(), nodeToPoint));

		return out;
	}


	static QString legacyPhysicalNameForDim(const MshPickMap& pick, int dim, int physId)
	{
		if (physId <= 0) return QString();
		if (pick.physIdToDim.contains(physId) && pick.physIdToDim.value(physId) != dim)
			return QString();
		return pick.physIdToName.value(physId);
	}

	static void updateLegacyPhysicalCompat(MshPickMap& pick, int dim, int physId, const QString& name)
	{
		if (physId <= 0 || dim < 0 || dim > 3) return;
		if (!pick.physIdToDim.contains(physId))
		{
			pick.physIdToDim.insert(physId, dim);
			pick.physIdToName.insert(physId, name);
			return;
		}
		const int storedDim = pick.physIdToDim.value(physId);
		if (storedDim == dim)
		{
			pick.physIdToName.insert(physId, name);
			return;
		}
		pick.physIdToDim.insert(physId, -1);
		pick.physIdToName.remove(physId);
	}

	static MeshTagSet& ensurePhysicalTagSet(MshPickMap& pick,
		int physId,
		int dim,
		const QString& source)
	{
		static MeshTagSet invalid;
		if (physId <= 0 || dim < 0 || dim > 3)
			return invalid;

		MeshTagKey key{ QStringLiteral("Physical"), dim, physId };
		if (!pick.tagSets.contains(key))
		{
			MeshTagSet set;
			set.key = key;
			set.name = legacyPhysicalNameForDim(pick, dim, physId);
			if (set.name.trimmed().isEmpty()) set.name = QStringLiteral("Physical=%1").arg(physId);
			set.source = source;
			pick.tagSets.insert(key, set);
		}

		MeshTagSet& set = pick.tagSets[key];
		if (set.name.trimmed().isEmpty())
			set.name = legacyPhysicalNameForDim(pick, dim, physId);
		if (set.name.trimmed().isEmpty()) set.name = QStringLiteral("Physical=%1").arg(physId);
		if (set.source.trimmed().isEmpty())
			set.source = source;
		updateLegacyPhysicalCompat(pick, dim, physId, set.name);
		return set;
	}

	static void setPhysicalBoundaryPointIds(MshPickMap& pick,
		int physId,
		int dim,
		const QVector<int>& pointIds,
		const QString& source)
	{
		MeshTagSet& set = ensurePhysicalTagSet(pick, physId, dim, source);
		if (!set.key.isValid())
			return;
		set.pointIds.clear();
		set.pointIds.reserve(pointIds.size());
		for (int pid : pointIds)
		{
			if (pid >= 0)
				set.pointIds.push_back(static_cast<MeshIdType>(pid));
		}
	}

	static void appendPhysicalBoundaryEdgeKey(MshPickMap& pick, int physId, qint64 edgeKey, const QString& source)
	{
		MeshTagSet& set = ensurePhysicalTagSet(pick, physId, 1, source);
		if (set.key.isValid())
			set.edgeKeys.push_back(static_cast<MeshIdType>(edgeKey));
	}

	static void appendPhysicalBoundaryFaceKey(MshPickMap& pick, int physId, qint64 faceKey, const QString& source)
	{
		MeshTagSet& set = ensurePhysicalTagSet(pick, physId, 2, source);
		if (set.key.isValid())
			set.faceKeys.push_back(static_cast<MeshIdType>(faceKey));
	}

	static void normalizeMeshTagSets(MshPickMap& pick)
	{
		pick.pointIdToBoundaryTags.clear();
		pick.cellIdToDomainTags.clear();

		auto dedupMeshIds = [](QVector<MeshIdType>& values)
			{
				std::sort(values.begin(), values.end());
				values.erase(std::unique(values.begin(), values.end()), values.end());
			};

		for (auto it = pick.tagSets.begin(); it != pick.tagSets.end(); ++it)
		{
			MeshTagSet& set = it.value();
			dedupMeshIds(set.pointIds);
			dedupMeshIds(set.cellIds);
			dedupMeshIds(set.edgeKeys);
			dedupMeshIds(set.faceKeys);

			if (set.key.category == QStringLiteral("Physical"))
			{
				if (set.name.trimmed().isEmpty()) set.name = legacyPhysicalNameForDim(pick, set.key.dim, set.key.id);
				if (set.name.trimmed().isEmpty()) set.name = QStringLiteral("Physical=%1").arg(set.key.id);
				updateLegacyPhysicalCompat(pick, set.key.dim, set.key.id, set.name);
			}


			const bool boundaryCategory = set.key.category == QStringLiteral("Physical") ||
				set.key.category == QStringLiteral("BoundaryPatch") || set.key.category == QStringLiteral("FaceZone") ||
				set.key.category == QStringLiteral("PointZone");
			if (boundaryCategory && set.key.dim >= 0 && set.key.dim < pick.meshDim)
			{
				for (MeshIdType pid : set.pointIds) pick.pointIdToBoundaryTags[pid].push_back(set.key);
			}
		}

		for (auto it = pick.pointIdToBoundaryTags.begin(); it != pick.pointIdToBoundaryTags.end(); ++it)
		{
			auto& keys = it.value();
			std::sort(keys.begin(), keys.end(), [](const MeshTagKey& a, const MeshTagKey& b)
				{
					if (a.category != b.category)
						return a.category < b.category;
					if (a.dim != b.dim)
						return a.dim < b.dim;
					return a.id < b.id;
				});
			keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
		}
	}

	static QHash<int, QVector<QVector<int>>> edgeNodeElemsFromKeys(
		vtkUnstructuredGrid* grid,
		const MshPickMap& pick,
		const QHash<int, int>& pointToNode)
	{
		QHash<int, QVector<QVector<int>>> out;

		if (!grid)
			return out;

		for (const MeshTagSet& set : pick.physicalTagSets(1))
		{
			const int physId = set.key.id;

			for (qint64 edgeKey : set.edgeKeys)
			{
				const vtkIdType cid = MeshSubEntityKey::cellId(edgeKey);
				const int localEdgeId = MeshSubEntityKey::localId(edgeKey);

				vtkCell* cell = grid->GetCell(cid);
				vtkCell* edge = cell ? cell->GetEdge(localEdgeId) : nullptr;

				if (!edge || edge->GetNumberOfPoints() < 2)
					continue;

				const int p0 = static_cast<int>(edge->GetPointId(0));
				const int p1 = static_cast<int>(edge->GetPointId(1));

				if (!pointToNode.contains(p0) || !pointToNode.contains(p1))
					continue;

				QVector<int> nodePair;
				nodePair.push_back(pointToNode.value(p0));
				nodePair.push_back(pointToNode.value(p1));
				out[physId].push_back(nodePair);
			}
		}

		return out;
	}

	static QHash<int, QVector<QVector<int>>> faceNodeElemsFromKeys(
		vtkUnstructuredGrid* grid,
		const MshPickMap& pick,
		const QHash<int, int>& pointToNode)
	{
		QHash<int, QVector<QVector<int>>> out;

		if (!grid)
			return out;

		for (const MeshTagSet& set : pick.physicalTagSets(2))
		{
			const int physId = set.key.id;

			for (qint64 faceKey : set.faceKeys)
			{
				const vtkIdType cid = MeshSubEntityKey::cellId(faceKey);
				const int localFaceId = MeshSubEntityKey::localId(faceKey);

				vtkCell* cell = grid->GetCell(cid);
				vtkCell* face = cell ? cell->GetFace(localFaceId) : nullptr;

				if (!face || face->GetNumberOfPoints() < 3)
					continue;

				QVector<int> nodeIds;
				nodeIds.reserve(face->GetNumberOfPoints());

				for (vtkIdType i = 0; i < face->GetNumberOfPoints(); ++i)
				{
					const int pid = static_cast<int>(face->GetPointId(i));
					if (pointToNode.contains(pid))
						nodeIds.push_back(pointToNode.value(pid));
				}

				if (nodeIds.size() >= 3)
					out[physId].push_back(nodeIds);
			}
		}

		return out;
	}

	static quint64 packEdgePointIds(int a, int b)
	{
		const quint32 x = static_cast<quint32>(qMin(a, b));
		const quint32 y = static_cast<quint32>(qMax(a, b));
		return (quint64(x) << 32) | quint64(y);
	}

	static QByteArray packFacePointIds(QVector<int> ids)
	{
		std::sort(ids.begin(), ids.end());

		QByteArray key;
		key.reserve(ids.size() * int(sizeof(qint32)));

		for (int id : ids)
		{
			const qint32 v = qint32(id);
			key.append(reinterpret_cast<const char*>(&v), int(sizeof(qint32)));
		}

		return key;
	}

	static void rebuildCurrentNodeMaps(MshPickMap& pick, vtkUnstructuredGrid* grid)
	{
		pick.nodeIdToPointId.clear();
		pick.pointIdToNodeId.clear();

		auto* nodeIdArr = grid && grid->GetPointData()
			? vtkIntArray::SafeDownCast(grid->GetPointData()->GetArray("node_id"))
			: nullptr;

		if (!grid || !nodeIdArr)
			return;

		const vtkIdType nPts = grid->GetNumberOfPoints();
		for (vtkIdType pid = 0; pid < nPts; ++pid)
		{
			const int nodeId = nodeIdArr->GetValue(pid);
			const int pointId = static_cast<int>(pid);
			pick.nodeIdToPointId.insert(nodeId, pointId);
			pick.pointIdToNodeId.insert(pointId, nodeId);
		}
	}

	static void rebuildBoundaryRuntimeIndexFromNodeData(
		MshPickMap& pick,
		vtkUnstructuredGrid* grid,
		const QHash<int, QVector<int>>& pointPhysToNodeIds,
		const QHash<int, QVector<int>>& edgePhysToNodeIds,
		const QHash<int, QVector<int>>& facePhysToNodeIds,
		const QHash<int, QVector<QVector<int>>>& edgeNodeElems,
		const QHash<int, QVector<QVector<int>>>& faceNodeElems)
	{
		if (!grid)
			return;

		// Modern maps already store boundary point ids and local face/edge keys.
		// Scanning every volume cell is needed only for legacy node-based elements.
		if (pointPhysToNodeIds.isEmpty() && edgePhysToNodeIds.isEmpty() &&
			facePhysToNodeIds.isEmpty() && edgeNodeElems.isEmpty() && faceNodeElems.isEmpty())
		{
			normalizeMeshTagSets(pick);
			return;
		}

		const QHash<int, int> nodeToPoint = buildNodeIdToPointId(grid);

		for (auto it = pointPhysToNodeIds.constBegin(); it != pointPhysToNodeIds.constEnd(); ++it)
			setPhysicalBoundaryPointIds(pick, it.key(), 0, nodeIdsToPointIds(it.value(), nodeToPoint), QStringLiteral("ProjectRestoreLegacy"));

		for (auto it = edgePhysToNodeIds.constBegin(); it != edgePhysToNodeIds.constEnd(); ++it)
			setPhysicalBoundaryPointIds(pick, it.key(), 1, nodeIdsToPointIds(it.value(), nodeToPoint), QStringLiteral("ProjectRestoreLegacy"));

		for (auto it = facePhysToNodeIds.constBegin(); it != facePhysToNodeIds.constEnd(); ++it)
			setPhysicalBoundaryPointIds(pick, it.key(), 2, nodeIdsToPointIds(it.value(), nodeToPoint), QStringLiteral("ProjectRestoreLegacy"));

		QHash<quint64, qint64> edgeIndex;
		QHash<QByteArray, qint64> faceIndex;

		const vtkIdType nCells = grid->GetNumberOfCells();
		for (vtkIdType cid = 0; cid < nCells; ++cid)
		{
			vtkCell* cell = grid->GetCell(cid);
			if (!cell)
				continue;

			const int nEdges = cell->GetNumberOfEdges();
			for (int ei = 0; ei < nEdges; ++ei)
			{
				vtkCell* edge = cell->GetEdge(ei);
				if (!edge || edge->GetNumberOfPoints() < 2)
					continue;
				const int p0 = static_cast<int>(edge->GetPointId(0));
				const int p1 = static_cast<int>(edge->GetPointId(1));
				const quint64 key = packEdgePointIds(p0, p1);
				const qint64 edgeKey = MeshSubEntityKey::encode(cid, ei);
				if (!edgeIndex.contains(key))
					edgeIndex.insert(key, edgeKey);
			}

			const int nFaces = cell->GetNumberOfFaces();
			for (int fi = 0; fi < nFaces; ++fi)
			{
				vtkCell* face = cell->GetFace(fi);
				if (!face || face->GetNumberOfPoints() < 3)
					continue;
				QVector<int> pids;
				pids.reserve(face->GetNumberOfPoints());
				for (vtkIdType i = 0; i < face->GetNumberOfPoints(); ++i)
					pids.push_back(static_cast<int>(face->GetPointId(i)));
				const QByteArray key = packFacePointIds(pids);
				const qint64 faceKey = MeshSubEntityKey::encode(cid, fi);
				if (!faceIndex.contains(key))
					faceIndex.insert(key, faceKey);
			}
		}

		for (auto it = edgeNodeElems.constBegin(); it != edgeNodeElems.constEnd(); ++it)
		{
			const int physId = it.key();
			for (const QVector<int>& nodePair : it.value())
			{
				if (nodePair.size() < 2)
					continue;
				const int p0 = nodeToPoint.value(nodePair[0], -1);
				const int p1 = nodeToPoint.value(nodePair[1], -1);
				if (p0 < 0 || p1 < 0)
					continue;
				const quint64 key = packEdgePointIds(p0, p1);
				if (edgeIndex.contains(key))
					appendPhysicalBoundaryEdgeKey(pick, physId, edgeIndex.value(key), QStringLiteral("ProjectRestoreLegacy"));
			}
		}

		for (auto it = faceNodeElems.constBegin(); it != faceNodeElems.constEnd(); ++it)
		{
			const int physId = it.key();
			for (const QVector<int>& faceNodes : it.value())
			{
				QVector<int> pids;
				pids.reserve(faceNodes.size());
				for (int nodeId : faceNodes)
				{
					const int pid = nodeToPoint.value(nodeId, -1);
					if (pid >= 0)
						pids.push_back(pid);
				}
				if (pids.size() < 3)
					continue;
				const QByteArray key = packFacePointIds(pids);
				if (faceIndex.contains(key))
					appendPhysicalBoundaryFaceKey(pick, physId, faceIndex.value(key), QStringLiteral("ProjectRestoreLegacy"));
			}
		}

		normalizeMeshTagSets(pick);
	}

	static bool saveMeshMapJson(const QString& filePath,
		const MshPickMap& pick,
		vtkUnstructuredGrid* grid,
		QString* errMsg)
	{
		QJsonObject root;
		// SMESH mixed VTK files store the original CAD solid id once per cell in
		// the `matype` array.  Persisting the same membership again in every
		// domain tag set *and* in cell_id_to_domain_tags makes mesh_map.json grow
		// to hundreds of MB for multi-million-cell meshes and blocks the GUI for
		// minutes.  Keep only the group metadata in JSON; loadVTKMshFile()
		// reconstructs the memberships from the authoritative VTK array.
		auto* embeddedDomainArray = grid && grid->GetCellData()
			? vtkDataArray::SafeDownCast(grid->GetCellData()->GetArray("matype"))
			: nullptr;
		const bool compactDomainMembership = embeddedDomainArray &&
			embeddedDomainArray->GetNumberOfComponents() > 0 &&
			embeddedDomainArray->GetNumberOfTuples() >= grid->GetNumberOfCells();

		root["schema_version"] = 3;
		root["mesh_dim"] = pick.meshDim;
		root["phys_id_to_name"] = intStringHashToJson(pick.physIdToName);
		root["phys_id_to_dim"] = intIntHashToJson(pick.physIdToDim);
		root["compact_domain_membership"] = compactDomainMembership;
		if (compactDomainMembership)
			root["domain_membership_array"] = QStringLiteral("matype");

		QJsonArray tagSets;
		for (auto it = pick.tagSets.constBegin(); it != pick.tagSets.constEnd(); ++it)
		{
			MeshTagSet persisted = it.value();
			const QString category = persisted.key.category;
			const bool embeddedDomainCategory =
				category.compare(QStringLiteral("Physical"), Qt::CaseInsensitive) == 0 ||
				category.compare(QStringLiteral("CellZone"), Qt::CaseInsensitive) == 0;
			if (compactDomainMembership && (embeddedDomainCategory || category == QStringLiteral("SolverRegion"))
                && persisted.key.dim == pick.meshDim)
				persisted.cellIds.clear();
			tagSets.append(meshTagSetToJson(persisted));
		}

		root["tag_sets"] = tagSets;
		// This reverse index is derived from tag_sets on load. Persisting both
		// repeats every domain membership, regardless of the meshing backend.
		root["domain_index_from_tag_sets"] = true;
		root["cell_id_to_domain_tags"] = QJsonObject();

		QSaveFile file(filePath);

		if (!file.open(QIODevice::WriteOnly))
		{
			if (errMsg)
				*errMsg = QString("无法写入网格映射文件：%1").arg(filePath);
			return false;
		}

		const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
		if (file.write(bytes) != bytes.size() || !file.commit())
		{
			if (errMsg)
				*errMsg = QString("无法提交网格映射文件：%1").arg(filePath);
			return false;
		}

		return true;
	}

	static bool loadMeshMapJson(const QString& filePath,
		vtkUnstructuredGrid* grid,
		QString* errMsg)
	{
		QFile file(filePath);

		if (!file.open(QIODevice::ReadOnly))
		{
			if (errMsg)
				*errMsg = QString("无法读取网格映射文件：%1").arg(filePath);
			return false;
		}

		const QByteArray bytes = file.readAll();
		file.close();

		QJsonParseError parseError;
		const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
		if (parseError.error != QJsonParseError::NoError || !document.isObject())
		{
			if (errMsg) *errMsg = QStringLiteral("网格分组映射文件格式错误：%1").arg(filePath);
			return false;
		}
		const QJsonObject root = document.object();

		// loadVTKMshFile() has already reconstructed SMESH domain memberships
		// from the embedded `matype` array.  Compact project maps intentionally
		// omit their multi-million cell id lists, so retain those memberships and
		// merge the saved names/source metadata below.
		const MshPickMap embeddedPick = MeshGridIO::instance().getMeshMap();
		const bool compactDomainMembership =
			root.value("compact_domain_membership").toBool(false);
		auto* embeddedDomainArray = grid && grid->GetCellData()
			? vtkDataArray::SafeDownCast(grid->GetCellData()->GetArray("matype"))
			: nullptr;
		const bool restoreEmbeddedDomainMembership = compactDomainMembership ||
			(embeddedDomainArray && embeddedDomainArray->GetNumberOfComponents() > 0 &&
			 embeddedDomainArray->GetNumberOfTuples() >= grid->GetNumberOfCells());

		MshPickMap pick;

		pick.meshDim = root.value("mesh_dim").toInt();
		pick.physIdToName =
			jsonToIntStringHash(root.value("phys_id_to_name").toObject());
		pick.physIdToDim =
			jsonToIntIntHash(root.value("phys_id_to_dim").toObject());

		const QJsonArray tagSets = root.value("tag_sets").toArray();

		for (const auto& v : tagSets)
		{
			MeshTagSet set;
			if (!jsonToMeshTagSet(v.toObject(), grid ? grid->GetNumberOfCells() : 0, set))
			{
				if (errMsg) *errMsg = QStringLiteral("网格分组的单元编号范围无效：%1").arg(filePath);
				return false;
			}
			pick.tagSets.insert(set.key, set);
		}

		// normalizeMeshTagSets() reconstructs the reverse index from tag_sets,
		// including legacy files. Do not allocate the redundant per-cell JSON map.

		if (restoreEmbeddedDomainMembership)
		{
			// Preserve user-visible metadata from mesh_map.json, but never let an
			// older/stale preview map override the final SMESH `matype` membership.
			// Region/custom domain sets are independent user groupings and remain
			// fully persisted; only the base Physical/CellZone sets are replaced.
			const QHash<MeshTagKey, MeshTagSet> savedTagSets = pick.tagSets;
			QVector<MeshTagKey> replaceKeys;
			for (auto it = pick.tagSets.constBegin(); it != pick.tagSets.constEnd(); ++it)
			{
				const QString category = it.key().category;
				const bool embeddedDomainCategory =
					category.compare(QStringLiteral("Physical"), Qt::CaseInsensitive) == 0 ||
					category.compare(QStringLiteral("CellZone"), Qt::CaseInsensitive) == 0;
				if (embeddedDomainCategory && it.key().dim == pick.meshDim)
					replaceKeys.push_back(it.key());
			}
			for (const MeshTagKey& key : replaceKeys)
				pick.tagSets.remove(key);

			for (auto it = embeddedPick.tagSets.constBegin(); it != embeddedPick.tagSets.constEnd(); ++it)
			{
				const MeshTagSet& embeddedSet = it.value();
				const QString category = embeddedSet.key.category;
				const bool embeddedDomainCategory =
					category.compare(QStringLiteral("Physical"), Qt::CaseInsensitive) == 0 ||
					category.compare(QStringLiteral("CellZone"), Qt::CaseInsensitive) == 0;
				if (!embeddedDomainCategory || embeddedSet.key.dim != pick.meshDim)
					continue;

				MeshTagSet restored = embeddedSet;
				if (savedTagSets.contains(embeddedSet.key))
				{
					const MeshTagSet& metadata = savedTagSets.value(embeddedSet.key);
					if (!metadata.name.trimmed().isEmpty()) restored.name = metadata.name;
					if (!metadata.source.trimmed().isEmpty()) restored.source = metadata.source;
				}
				pick.tagSets.insert(restored.key, restored);
			}

			for (auto it = embeddedPick.physIdToName.constBegin(); it != embeddedPick.physIdToName.constEnd(); ++it)
			{
				if (!pick.physIdToName.contains(it.key()))
					pick.physIdToName.insert(it.key(), it.value());
			}
			for (auto it = embeddedPick.physIdToDim.constBegin(); it != embeddedPick.physIdToDim.constEnd(); ++it)
			{
				if (!pick.physIdToDim.contains(it.key()))
					pick.physIdToDim.insert(it.key(), it.value());
			}
		}

        if (!FlowRegionNames::restoreMergedZones(pick))
        {
            if (errMsg) *errMsg = QStringLiteral("无法恢复求解区域分组：原网格体组已变化。");
            return false;
        }

		const QHash<int, QVector<int>> pointPhysToNodeIds =
			jsonToIntVectorHash(root.value("bnd_point_phys_to_node_ids").toObject());

		const QHash<int, QVector<int>> edgePhysToNodeIds =
			jsonToIntVectorHash(root.value("bnd_edge_phys_to_node_ids").toObject());

		const QHash<int, QVector<int>> facePhysToNodeIds =
			jsonToIntVectorHash(root.value("bnd_face_phys_to_node_ids").toObject());

		const QHash<int, QVector<QVector<int>>> edgeNodeElems =
			jsonToNestedIntVectorHash(root.value("bnd_edge_phys_to_node_elems").toObject());

		const QHash<int, QVector<QVector<int>>> faceNodeElems =
			jsonToNestedIntVectorHash(root.value("bnd_face_phys_to_node_elems").toObject());

        if (!pointPhysToNodeIds.isEmpty() || !edgePhysToNodeIds.isEmpty() ||
            !facePhysToNodeIds.isEmpty() || !edgeNodeElems.isEmpty() || !faceNodeElems.isEmpty())
            rebuildCurrentNodeMaps(pick, grid);
		rebuildBoundaryRuntimeIndexFromNodeData(pick,
			grid,
			pointPhysToNodeIds,
			edgePhysToNodeIds,
			facePhysToNodeIds,
			edgeNodeElems,
			faceNodeElems);

		MeshGridIO::instance().setMeshMap(pick);

		return true;
	}

	ProjectNode* findDirectChildByKind(ProjectNode* parent, const QString& kind)
	{
		if (!parent)
			return nullptr;
		for (int i = 0; i < parent->childCount(); ++i)
		{
			auto* child = dynamic_cast<ProjectNode*>(parent->child(i));
			if (!child)
				continue;
			if (child->data(0, ProjectNode::RoleKind).toString() == kind)
				return child;
		}
		return nullptr;
	}

	ProjectNode* findMeshNodeByKind(ProjectNode* parent, const QString& kind)
	{
		if (!parent)
			return nullptr;
		for (int i = 0; i < parent->childCount(); ++i)
		{
			auto* child = dynamic_cast<ProjectNode*>(parent->child(i));
			if (!child)
				continue;
			if (child->data(0, ProjectNode::RoleKind).toString() == kind)
				return child;
			if (auto* nested = findMeshNodeByKind(child, kind))
				return nested;
		}
		return nullptr;
	}

	ProjectNode* findMeshNodeByUuid(ProjectNode* parent, const QString& uuid)
	{
		if (!parent || uuid.trimmed().isEmpty()) return nullptr;
		if (parent->data(0, ProjectNode::RoleUuid).toString() == uuid) return parent;
		for (int i = 0; i < parent->childCount(); ++i)
		{
			auto* child = dynamic_cast<ProjectNode*>(parent->child(i));
			if (!child) continue;
			if (auto* found = findMeshNodeByUuid(child, uuid)) return found;
		}
		return nullptr;
	}

	// V8.9: the project owns one formal Mesh configuration.  The tree is only a
	// view of methods / controls / results.  Old Global/Mixed/Single nodes are
	// accepted during load and migrated into the Mesh root.
	static const QString kLegacyMeshControlsGroupKind = QStringLiteral("MeshControlsGroup");
	static const QString kLegacyMeshMethodsGroupKind = QStringLiteral("MeshMethodsGroup");
	static const QString kLegacyMeshGenerationGroupKind = QStringLiteral("MeshGenerationGroup");
	static const QString kLegacyMeshControlGroupKind = QStringLiteral("MeshControlGroup");
	static const QString kLegacySweepWorkflowGroupKind = QStringLiteral("SweepWorkflowGroup");
	// Aliases are kept only so the legacy project loader can recognize V8.8 files.
	static const QString kMeshGenerationGroupKind = kLegacyMeshGenerationGroupKind;
	static const QString kMeshControlGroupKind = kLegacyMeshControlGroupKind;
	static const QString kSweepWorkflowGroupKind = kLegacySweepWorkflowGroupKind;

	struct MeshTreeNodePolicy
	{
		QString title;
		int order = 1000;
		bool requiresMeshResult = false;
		QString toolTip;
	};

	const MeshTreeNodePolicy* meshTreePolicy(const QString& kind)
	{
		static const QHash<QString, MeshTreeNodePolicy> policies = {
            {QStringLiteral("MeshBase"),
             {QStringLiteral("网格 1"), 1, false,
              QStringLiteral("旧工程兼容标记；加载后会转换为普通 SubMesh。")}},
			{QStringLiteral("SmeshSweep"),
			 {QStringLiteral("扫掠"), 10, false,
			  QStringLiteral("为指定区域设置扫掠方向、起始面、目标面和层数。未指定区域自动使用基础体网格。")}},
            {QStringLiteral("SmeshTet"),
             {QStringLiteral("网格"), 1, false,
              QStringLiteral("设置区域网格的尺寸、曲率和实体范围。")}},
			{QStringLiteral("SmeshPartition"),
			 {QStringLiteral("扫掠分块"), 5, false,
			  QStringLiteral("仅在复杂区域不能直接扫掠时使用。分块只服务于扫掠网格，不修改原始几何。")}},
			{QStringLiteral("VolumeControl"),
			 {QStringLiteral("体尺寸"), 30, false,
			  QStringLiteral("对选中的几何体设置局部目标尺寸；扫掠体由扫掠页中的尺寸和层数优先控制。")}},
			{QStringLiteral("FaceControl"),
			 {QStringLiteral("面尺寸"), 40, false,
			  QStringLiteral("选择 CAD 面设置目标尺寸：Tet 面直接应用；扫掠起始/目标面合并到源面尺寸，扫掠侧面需调整扫掠参数。")}},
			{QStringLiteral("EdgeControl"),
			 {QStringLiteral("边尺寸"), 50, false,
			  QStringLiteral("按边设置分段数：Tet 区直接应用；扫掠竖边必须与扫掠层数一致，源面边可独立控制。")}},
			{QStringLiteral("BoundaryLayer"),
			 {QStringLiteral("边界层"), 60, false,
			  QStringLiteral("在选定壁面附近设置近壁层网格参数。")}},
			{QStringLiteral("MeshEdit"),
			 {QStringLiteral("网格显示"), 10, true,
			  QStringLiteral("查看、筛选和调整当前网格的显示方式。")}},
			{QStringLiteral("MeshQuality"),
			 {QStringLiteral("质量检查"), 20, true,
			  QStringLiteral("检查当前网格的质量指标和异常单元。")}}
		};
		const auto it = policies.constFind(kind);
		return it == policies.constEnd() ? nullptr : &it.value();
	}

	int meshRootOrder(const QString& kind)
	{
		if (const auto* policy = meshTreePolicy(kind)) return policy->order;
		return 1000;
	}

	using MeshNodeOrderFn = int (*)(const QString&);
	void insertMeshNodeOrdered(ProjectNode* parent, ProjectNode* node, MeshNodeOrderFn orderFn)
	{
		if (!parent || !node) return;
		const QString kind = node->data(0, ProjectNode::RoleKind).toString();
		const int rank = orderFn ? orderFn(kind) : 1000;
		for (int i = 0; i < parent->childCount(); ++i)
		{
			auto* child = dynamic_cast<ProjectNode*>(parent->child(i));
			if (!child) continue;
			const int childRank = orderFn ? orderFn(child->data(0, ProjectNode::RoleKind).toString()) : 1000;
			if (rank < childRank)
			{
				parent->insertChild(i, node);
				return;
			}
		}
		parent->addChild(node);
	}

    QString normalizedMeshNodeTitle(const QString& kind, const QString& fallback)
    {
        if (kind == QStringLiteral("SmeshTet"))
        {
            const QString name = fallback.trimmed();
            // Legacy operation numbers follow the first migrated SubMesh.
            if (name.startsWith(QStringLiteral("四面体")))
            {
                bool ok = false;
                const int number = name.mid(3).trimmed().toInt(&ok);
                return ok && number >= 1 ? QStringLiteral("网格 %1").arg(number + 1)
                                         : QStringLiteral("网格操作");
            }
            if (name.isEmpty() || name == QStringLiteral("SmeshTet"))
                return QStringLiteral("网格操作");
            return name; // Preserve any user-supplied name.
        }
        if (const auto* policy = meshTreePolicy(kind)) return policy->title;
        return fallback;
    }

    // Do not show old generic "网格操作" nodes in the project tree. This is a
    // display-only migration: UUIDs and TetTask assignments remain unchanged.
    void normalizeTetOperationNames(ProjectNode* meshRoot)
    {
        if (!meshRoot) return;
        static const QRegularExpression numbered(QStringLiteral("^网格\\s*([1-9]\\d*)$"));
        QSet<int> used; // Number 1 is now a normal SmeshTet, not a special MeshBase.
        QVector<ProjectNode*> needsNumber;
        for (int i = 0; i < meshRoot->childCount(); ++i)
        {
            auto* node = dynamic_cast<ProjectNode*>(meshRoot->child(i));
            if (!node || node->data(0, ProjectNode::RoleKind).toString() != QStringLiteral("SmeshTet"))
                continue;
            const QString title = node->text(0).trimmed();
            if (node->data(0, ProjectNode::RoleCustomTitle).toBool()) continue;
            const auto match = numbered.match(title);
            if (match.hasMatch())
            {
                const int number = match.captured(1).toInt();
                if (number >= 1 && !used.contains(number))
                {
                    used.insert(number);
                    continue;
                }
            }
            // Custom titles are allowed; only migrate generic or conflicting numbered titles.
            if (title != QStringLiteral("网格操作") && title != QStringLiteral("网格") &&
                title != QStringLiteral("SmeshTet") && !title.isEmpty() && !match.hasMatch())
                continue;
            needsNumber.push_back(node);
        }
        int candidate = 1;
        for (auto* node : needsNumber)
        {
            while (used.contains(candidate)) ++candidate;
            node->setText(0, QStringLiteral("网格 %1").arg(candidate));
            used.insert(candidate++);
        }
        // Preserve task UUIDs and per-volume settings while migrating titles.
        const QString planId = meshRoot->data(0, ProjectNode::RoleUuid).toString();
        for (int i = 0; i < meshRoot->childCount(); ++i)
            if (auto* node = dynamic_cast<ProjectNode*>(meshRoot->child(i)))
                if (node->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshTet"))
                    for (auto task : MeshSmeshWorkflowState::tetTasksForPlan(planId))
                        if (task.taskUuid == node->data(0, ProjectNode::RoleUuid).toString() &&
                            task.title != node->text(0)) {
                            task.title = node->text(0);
                            MeshSmeshWorkflowState::upsertTetTask(task);
                            break;
                        }
    }

    int nextTetOperationNumber(ProjectNode* meshRoot)
    {
        if (!meshRoot) return 1;
        static const QRegularExpression numbered(QStringLiteral("^网格\\s*([1-9]\\d*)$"));
        QSet<int> used;
        for (int i = 0; i < meshRoot->childCount(); ++i)
        {
            auto* node = dynamic_cast<ProjectNode*>(meshRoot->child(i));
            if (!node) continue;
            const QString kind = node->data(0, ProjectNode::RoleKind).toString();
            if (kind != QStringLiteral("SmeshTet")) continue;
            const auto match = numbered.match(node->text(0).trimmed());
            if (match.hasMatch()) used.insert(match.captured(1).toInt());
        }
        int next = 1;
        while (used.contains(next)) ++next;
        return next;
    }

	bool isMeshControlOwnerKind(const QString& kind)
	{
		return kind == QStringLiteral("MeshRoot");
	}

	ProjectNode* nearestMeshControlOwner(QTreeWidgetItem* item)
	{
		for (QTreeWidgetItem* cur = item; cur; cur = cur->parent())
		{
			auto* node = dynamic_cast<ProjectNode*>(cur);
			if (!node) continue;
			if (isMeshControlOwnerKind(node->data(0, ProjectNode::RoleKind).toString())) return node;
		}
		return nullptr;
	}

	QString meshOwnerDisplayName(ProjectNode* owner)
	{
		return owner ? owner->text(0) : QStringLiteral("网格");
	}

	template <typename T>
	void bindOwnedControlWidget(T* widget, ProjectNode* owner)
	{
		if (!widget || !owner) return;
		widget->setOwnerTask(QStringLiteral("MeshRoot"),
		                     owner->data(0, ProjectNode::RoleUuid).toString(),
		                     QStringLiteral("网格"));
	}

	void applyMeshTreeNodePolicy(ProjectNode* node, const QString& kind)
	{
		if (!node) return;
		node->setData(0, ProjectNode::RoleModule, QStringLiteral("Mesh"));
		node->setData(0, ProjectNode::RoleKind, kind);
		if (node->data(0, ProjectNode::RoleUuid).toString().isEmpty())
            // ProjectNode already binds this UUID to its settings page. Minting
            // another one here makes a fresh SubMesh invisible to task lookup;
            // reopening used to mask the mismatch by rebinding setOperation().
			node->setData(0, ProjectNode::RoleUuid, node->getUuid());
		if (const auto* policy = meshTreePolicy(kind))
		{
			if (!node->data(0, ProjectNode::RoleCustomTitle).toBool())
                node->setText(0, policy->title);
			node->setToolTip(0, policy->toolTip);
		}
	}

	void setMeshResultNodesEnabled(ProjectNode* meshRoot, bool enabled)
	{
		if (!meshRoot)
			return;
		const QStringList resultKinds = {
			QStringLiteral("MeshQuality"),
			QStringLiteral("MeshEdit")
		};
		for (const QString& kind : resultKinds)
		{
			if (auto* node = findMeshNodeByKind(meshRoot, kind))
				node->setDisabled(!enabled);
		}
	}

	void rebuildOriginalIdArrays(vtkUnstructuredGrid* sourceGrid, vtkPolyData* poly)
	{
		if (!poly)
			return;

		auto pointIds = vtkSmartPointer<vtkIdTypeArray>::New();
		pointIds->SetName("vtkOriginalPointIds");
		pointIds->SetNumberOfComponents(1);
		pointIds->SetNumberOfTuples(poly->GetNumberOfPoints());

		auto cellIds = vtkSmartPointer<vtkIdTypeArray>::New();
		cellIds->SetName("vtkOriginalCellIds");
		cellIds->SetNumberOfComponents(1);
		cellIds->SetNumberOfTuples(poly->GetNumberOfCells());

		for (vtkIdType pid = 0; pid < poly->GetNumberOfPoints(); ++pid)
			pointIds->SetValue(pid, -1);
		for (vtkIdType cid = 0; cid < poly->GetNumberOfCells(); ++cid)
			cellIds->SetValue(cid, -1);

		if (sourceGrid)
		{
			auto pointLocator = vtkSmartPointer<vtkPointLocator>::New();
			pointLocator->SetDataSet(sourceGrid);
			pointLocator->BuildLocator();

			const vtkIdType nSourceCells = sourceGrid->GetNumberOfCells();
			vtkDataArray* sourceOrigCellIds =
				sourceGrid->GetCellData() ? sourceGrid->GetCellData()->GetArray("vtkOriginalCellIds") : nullptr;
			QVector<QSet<vtkIdType>> sourceCellPointSets((int)nSourceCells);
			QVector<char> sourceCellPointSetBuilt((int)nSourceCells, 0);
			auto containsAllMappedPoints = [&](vtkIdType sourceCellId,
				const QVector<vtkIdType>& mappedPointIds) -> bool
				{
					if (sourceCellId < 0 || sourceCellId >= nSourceCells || mappedPointIds.isEmpty())
						return false;

					if (!sourceCellPointSetBuilt[(int)sourceCellId])
					{
						vtkCell* sourceCell = sourceGrid->GetCell(sourceCellId);
						if (!sourceCell)
							return false;
						vtkIdList* sourceIds = sourceCell->GetPointIds();
						if (!sourceIds || sourceIds->GetNumberOfIds() <= 0)
							return false;
						auto& pointSet = sourceCellPointSets[(int)sourceCellId];
						for (vtkIdType i = 0; i < sourceIds->GetNumberOfIds(); ++i)
							pointSet.insert(sourceIds->GetId(i));
						sourceCellPointSetBuilt[(int)sourceCellId] = 1;
					}

					const auto& pointSet = sourceCellPointSets[(int)sourceCellId];
					for (vtkIdType pid : mappedPointIds)
					{
						if (!pointSet.contains(pid))
							return false;
					}
					return true;
				};

			// 通过几何位置回映射到 sourceGrid 点 id。
			for (vtkIdType pid = 0; pid < poly->GetNumberOfPoints(); ++pid)
			{
				double p[3] = { 0.0, 0.0, 0.0 };
				poly->GetPoint(pid, p);
				const vtkIdType sid = pointLocator->FindClosestPoint(p);
				if (sid >= 0)
					pointIds->SetValue(pid, sid);
			}

			auto candidateCells = vtkSmartPointer<vtkIdList>::New();
			for (vtkIdType cid = 0; cid < poly->GetNumberOfCells(); ++cid)
			{
				vtkCell* surfCell = poly->GetCell(cid);
				if (!surfCell)
					continue;

				vtkIdList* surfPids = surfCell->GetPointIds();
				if (!surfPids || surfPids->GetNumberOfIds() <= 0)
					continue;

				QVector<vtkIdType> mappedPointIds;
				mappedPointIds.reserve((int)surfPids->GetNumberOfIds());
				QSet<vtkIdType> mappedPointSet;
				bool hasInvalidPid = false;
				for (vtkIdType i = 0; i < surfPids->GetNumberOfIds(); ++i)
				{
					const vtkIdType spid = surfPids->GetId(i);
					if (spid < 0 || spid >= pointIds->GetNumberOfValues())
					{
						hasInvalidPid = true;
						break;
					}
					const vtkIdType mappedPid = pointIds->GetValue(spid);
					if (mappedPid < 0)
					{
						hasInvalidPid = true;
						break;
					}
					if (!mappedPointSet.contains(mappedPid))
					{
						mappedPointSet.insert(mappedPid);
						mappedPointIds.push_back(mappedPid);
					}
				}
				if (hasInvalidPid || mappedPointIds.isEmpty())
					continue;

				sourceGrid->GetPointCells(mappedPointIds.front(), candidateCells);
				vtkIdType bestSourceCellId = -1;
				int bestDim = -1;

				for (vtkIdType i = 0; i < candidateCells->GetNumberOfIds(); ++i)
				{
					const vtkIdType sourceCellId = candidateCells->GetId(i);
					vtkCell* sourceCell = sourceGrid->GetCell(sourceCellId);
					if (!sourceCell)
						continue;
					if (!containsAllMappedPoints(sourceCellId, mappedPointIds))
						continue;

					const int dim = sourceCell->GetCellDimension();
					// 优先匹配体单元，其次面单元。
					if (dim > bestDim)
					{
						bestDim = dim;
						bestSourceCellId = sourceCellId;
					}
				}

				if (bestSourceCellId >= 0)
				{
					vtkIdType finalCellId = bestSourceCellId;
					if (sourceOrigCellIds && bestSourceCellId < sourceOrigCellIds->GetNumberOfTuples())
						finalCellId = static_cast<vtkIdType>(sourceOrigCellIds->GetTuple1(bestSourceCellId));
					cellIds->SetValue(cid, finalCellId);
				}
			}
		}

		if (auto* pd = poly->GetPointData())
		{
			pd->RemoveArray("vtkOriginalPointIds");
			pd->AddArray(pointIds);
		}
		if (auto* cd = poly->GetCellData())
		{
			cd->RemoveArray("vtkOriginalCellIds");
			cd->AddArray(cellIds);
		}
	}



	static const QString kMeshDisplayFilterCustomKey = QStringLiteral("mesh.display.filter.custom");
	static const QString kMeshDisplayFilterCellTypeKey = QStringLiteral("mesh.display.filter.celltype.checked");
	static const QString kMeshDisplayFilterDomainKey = QStringLiteral("mesh.display.filter.domain.checked");

	static QSet<int> meshDisplayIntSetFromString(const QString& text)
	{
		QSet<int> values;
		const QStringList parts = text.split(',', Qt::SkipEmptyParts);
		for (const QString& part : parts)
		{
			bool ok = false;
			const int value = part.trimmed().toInt(&ok);
			if (ok)
				values.insert(value);
		}
		return values;
	}

	static int meshDisplayTuple1i(vtkDataArray* array, vtkIdType tupleId, int defaultValue = 0)
	{
		if (!array || tupleId < 0 || tupleId >= array->GetNumberOfTuples())
			return defaultValue;
		return static_cast<int>(array->GetTuple1(tupleId));
	}

	static int meshDisplayCellDimensionFast(vtkUnstructuredGrid* grid, vtkIdType cellId)
	{
		if (!grid || cellId < 0 || cellId >= grid->GetNumberOfCells())
			return 0;

		auto* cd = grid->GetCellData();
		if (cd)
		{
			if (auto* dimArr = cd->GetArray("CELL_DIM"))
			{
				const int dim = meshDisplayTuple1i(dimArr, cellId, 0);
				if (dim > 0)
					return dim;
			}

		}

		vtkCell* cell = grid->GetCell(cellId);
		return cell ? cell->GetCellDimension() : 0;
	}

	static QColor meshDisplayCategoricalColor(int value)
	{
		if (value == 0)
			return QColor::fromRgbF(0.78, 0.78, 0.78);

		const int hue = ((value * 47) % 360 + 360) % 360;
		return QColor::fromHsv(hue, 170, 220);
	}

	static vtkSmartPointer<vtkUnstructuredGrid> meshDisplayCopyWithFullCellIds(vtkUnstructuredGrid* grid)
	{
		auto out = vtkSmartPointer<vtkUnstructuredGrid>::New();
		if (!grid)
			return out;

		out->ShallowCopy(grid);

		auto fullIds = vtkSmartPointer<vtkIdTypeArray>::New();
		fullIds->SetName("vtkOriginalCellIds");
		fullIds->SetNumberOfComponents(1);
		fullIds->SetNumberOfTuples(grid->GetNumberOfCells());

		auto* oldCellIds = grid->GetCellData() ? grid->GetCellData()->GetArray("vtkOriginalCellIds") : nullptr;
		for (vtkIdType cid = 0; cid < grid->GetNumberOfCells(); ++cid)
		{
			vtkIdType oid = cid;
			if (oldCellIds && cid < oldCellIds->GetNumberOfTuples())
				oid = static_cast<vtkIdType>(oldCellIds->GetTuple1(cid));
			fullIds->SetValue(cid, oid);
		}

		if (auto* cd = out->GetCellData())
		{
			cd->RemoveArray("vtkOriginalCellIds");
			cd->AddArray(fullIds);
		}

		auto fullPointIds = vtkSmartPointer<vtkIdTypeArray>::New();
		fullPointIds->SetName("vtkOriginalPointIds");
		fullPointIds->SetNumberOfComponents(1);
		fullPointIds->SetNumberOfTuples(grid->GetNumberOfPoints());

		auto* oldPointIds = grid->GetPointData() ? grid->GetPointData()->GetArray("vtkOriginalPointIds") : nullptr;
		for (vtkIdType pid = 0; pid < grid->GetNumberOfPoints(); ++pid)
		{
			vtkIdType oid = pid;
			if (oldPointIds && pid < oldPointIds->GetNumberOfTuples())
				oid = static_cast<vtkIdType>(oldPointIds->GetTuple1(pid));
			fullPointIds->SetValue(pid, oid);
		}

		if (auto* pd = out->GetPointData())
		{
			pd->RemoveArray("vtkOriginalPointIds");
			pd->AddArray(fullPointIds);
		}

		return out;
	}

	static vtkSmartPointer<vtkUnstructuredGrid> meshDisplayExtractCells(
		vtkUnstructuredGrid* fullGrid, const vtkSmartPointer<vtkIdList>& ids)
	{
		auto out = vtkSmartPointer<vtkUnstructuredGrid>::New();
		if (!fullGrid || !ids || ids->GetNumberOfIds() <= 0)
			return out;

		auto source = meshDisplayCopyWithFullCellIds(fullGrid);

		auto ex = vtkSmartPointer<vtkExtractCells>::New();
		ex->SetInputData(source);
		ex->SetCellList(ids);
		ex->Update();

		out->ShallowCopy(ex->GetOutput());
		return out;
	}


	static QByteArray meshDisplayFaceKey(vtkIdList* pointIds)
	{
		QVector<vtkIdType> ids;
		if (pointIds)
		{
			ids.reserve(static_cast<int>(pointIds->GetNumberOfIds()));
			for (vtkIdType i = 0; i < pointIds->GetNumberOfIds(); ++i)
				ids.push_back(pointIds->GetId(i));
		}

		std::sort(ids.begin(), ids.end());

		QByteArray key;
		key.reserve(ids.size() * int(sizeof(vtkIdType)));
		for (vtkIdType id : ids)
			key.append(reinterpret_cast<const char*>(&id), int(sizeof(vtkIdType)));
		return key;
	}

	static vtkIdType meshDisplayOriginalCellId(vtkDataSet* grid, vtkIdType cellId)
	{
		if (!grid || cellId < 0 || cellId >= grid->GetNumberOfCells())
			return cellId;

		auto* arr = grid->GetCellData() ? grid->GetCellData()->GetArray("vtkOriginalCellIds") : nullptr;
		if (arr && cellId < arr->GetNumberOfTuples())
			return static_cast<vtkIdType>(arr->GetTuple1(cellId));
		return cellId;
	}

	static int meshDisplayDomainValue(vtkDataSet* grid, vtkIdType cellId, const char* arrayName)
	{
		auto* arr = (grid && grid->GetCellData()) ? grid->GetCellData()->GetArray(arrayName) : nullptr;
		if (!arr || cellId < 0 || cellId >= arr->GetNumberOfTuples())
			return 0;
		return static_cast<int>(arr->GetTuple1(cellId));
	}

	struct MeshDisplayFaceRef
	{
		vtkIdType cellId = -1;          // cell id in current display source grid
		vtkIdType originalCellId = -1;  // cell id in m_importedGrid
		int originalFaceId = 15;        // 15 表示 2D 单元整体面
		QVector<vtkIdType> pointIds;
	};


	static void meshDisplayAddSurfaceFace(vtkPolyData* out,
		vtkCellArray* polys,
		vtkIdTypeArray* originalCellIds,
		vtkIdTypeArray* originalFaceIds,
		vtkIdTypeArray* originalFaceKeys,
		vtkCellData* sourceCellData,
		const MeshDisplayFaceRef& face)
	{
		if (!out || !polys || !originalCellIds || !originalFaceIds || !originalFaceKeys || face.pointIds.size() < 3)
			return;

		const vtkIdType newCellId = polys->GetNumberOfCells();

		// 不创建临时 vtkIdList，避免导入大网格时每个面一次堆分配。
		polys->InsertNextCell(static_cast<vtkIdType>(face.pointIds.size()));
		for (vtkIdType pid : face.pointIds)
			polys->InsertCellPoint(pid);

		if (sourceCellData && out->GetCellData())
			out->GetCellData()->CopyData(sourceCellData, face.cellId, newCellId);

		originalCellIds->InsertNextValue(face.originalCellId);
		originalFaceIds->InsertNextValue(face.originalFaceId);
		originalFaceKeys->InsertNextValue(static_cast<vtkIdType>(MeshSubEntityKey::encode(face.originalCellId, face.originalFaceId)));
	}

	static int meshDisplayLogicalCellType(vtkUnstructuredGrid* grid, vtkIdType cellId)
	{
		if (!grid || cellId < 0 || cellId >= grid->GetNumberOfCells())
			return VTK_EMPTY_CELL;

		const int storedType = meshDisplayDomainValue(grid, cellId, "CELL_TYPE");
		if (storedType != 0)
			return storedType;

		auto* family = grid->GetCellData()
			? grid->GetCellData()->GetArray("OpenFOAMCellFamily") : nullptr;
		if (family && cellId < family->GetNumberOfTuples())
		{
			switch (static_cast<int>(family->GetTuple1(cellId)))
			{
			case 1: return VTK_TETRA;
			case 2: return VTK_PYRAMID;
			case 3: return VTK_WEDGE;
			case 4: return VTK_HEXAHEDRON;
			case 5: return VTK_POLYHEDRON;
			default: return VTK_POLYHEDRON;
			}
		}
		return grid->GetCellType(cellId);
	}

	static bool meshDisplayCellPassesDisplayFilter(vtkUnstructuredGrid* grid,
        vtkIdType cellId,
        bool customFilter,
        const QSet<int>& cellTypes,
        const QSet<int>& domains)
    {
        if (!customFilter) return true;
        if (!grid || cellId < 0 || cellId >= grid->GetNumberOfCells()) return false;

		auto* cellData = grid->GetCellData();
		auto matchesArray = [&](const char* name, const QSet<int>& selected)
		{
			auto* array = cellData ? cellData->GetArray(name) : nullptr;
			if (!array || cellId >= array->GetNumberOfTuples())
				return true;
			return selected.contains(static_cast<int>(array->GetTuple1(cellId)));
		};

		return cellTypes.contains(meshDisplayLogicalCellType(grid, cellId)) &&
			matchesArray("RegionId", domains);
    }

	static vtkSmartPointer<vtkPolyData> meshDisplayBuildMappedSurface(vtkUnstructuredGrid* grid,
		bool customFilter = false,
		const QSet<int>& cellTypes = QSet<int>(),
		const QSet<int>& domains = QSet<int>(),
		bool includeDomainInterfaces = false)
	{
		if (!customFilter && includeDomainInterfaces)
			if (auto surface = MeshDomainSurface::build(grid)) return surface;
		if (!customFilter)
			if (auto surface = MeshTetSurface::build(grid)) return surface;
		auto out = vtkSmartPointer<vtkPolyData>::New();
		if (!grid || grid->GetNumberOfCells() <= 0 || !grid->GetPoints())
			return out;

		// 关键：直接复用显示源网格的点表。这样 PickManager 看到的 surface pid 与原网格 pid 一致，
		// 不再通过 vtkDataSetSurfaceFilter + 最近点回猜，避免点选/框选“乱窜”。
		out->SetPoints(grid->GetPoints());

		auto polys = vtkSmartPointer<vtkCellArray>::New();
		out->SetPolys(polys);

		vtkCellData* srcCellData = grid->GetCellData();
		if (srcCellData)
			out->GetCellData()->CopyAllocate(srcCellData, grid->GetNumberOfCells());

		auto originalPointIds = vtkSmartPointer<vtkIdTypeArray>::New();
		originalPointIds->SetName("vtkOriginalPointIds");
		originalPointIds->SetNumberOfComponents(1);
		originalPointIds->SetNumberOfTuples(grid->GetNumberOfPoints());

		auto* sourceOriginalPointIds = grid->GetPointData()
			? grid->GetPointData()->GetArray("vtkOriginalPointIds")
			: nullptr;
		for (vtkIdType pid = 0; pid < grid->GetNumberOfPoints(); ++pid)
		{
			vtkIdType oid = pid;
			if (sourceOriginalPointIds && pid < sourceOriginalPointIds->GetNumberOfTuples())
				oid = static_cast<vtkIdType>(sourceOriginalPointIds->GetTuple1(pid));
			originalPointIds->SetValue(pid, oid);
		}

		auto originalCellIds = vtkSmartPointer<vtkIdTypeArray>::New();
		originalCellIds->SetName("vtkOriginalCellIds");
		originalCellIds->SetNumberOfComponents(1);

		auto originalFaceIds = vtkSmartPointer<vtkIdTypeArray>::New();
		originalFaceIds->SetName("vtkOriginalFaceIds");
		originalFaceIds->SetNumberOfComponents(1);

		auto originalFaceKeys = vtkSmartPointer<vtkIdTypeArray>::New();
		originalFaceKeys->SetName("vtkOriginalFaceKeys");
		originalFaceKeys->SetNumberOfComponents(1);

		auto neighbourCellIds=vtkSmartPointer<vtkIdTypeArray>::New();
        neighbourCellIds->SetName("vtkNeighbourCellIds");

        QHash<QByteArray, QVector<MeshDisplayFaceRef>> faceMap;
		faceMap.reserve(static_cast<int>(grid->GetNumberOfCells() * 3));

		const vtkIdType nCells = grid->GetNumberOfCells();
		for (vtkIdType cid = 0; cid < nCells; ++cid)
		{
			if (!meshDisplayCellPassesDisplayFilter(grid, cid, customFilter, cellTypes, domains))
				continue;

			const int dim = meshDisplayCellDimensionFast(grid, cid);
			vtkCell* cell = grid->GetCell(cid);
			if (!cell)
				continue;

			MeshDisplayFaceRef ref;
			ref.cellId = cid;
			ref.originalCellId = meshDisplayOriginalCellId(grid, cid);

			if (dim == 2)
			{
				ref.originalFaceId = 15;
				vtkIdList* pids = cell->GetPointIds();
				if (!pids || pids->GetNumberOfIds() < 3)
					continue;

				ref.pointIds.reserve(static_cast<int>(pids->GetNumberOfIds()));
				for (vtkIdType i = 0; i < pids->GetNumberOfIds(); ++i)
					ref.pointIds.push_back(pids->GetId(i));

				meshDisplayAddSurfaceFace(out, polys, originalCellIds, originalFaceIds, originalFaceKeys, srcCellData, ref);
                neighbourCellIds->InsertNextValue(-1);
				continue;
			}

			if (dim != 3)
				continue;

			const int nFaces = cell->GetNumberOfFaces();
			for (int fi = 0; fi < nFaces; ++fi)
			{
				vtkCell* face = cell->GetFace(fi);
				if (!face)
					continue;

				vtkIdList* pids = face->GetPointIds();
				if (!pids || pids->GetNumberOfIds() < 3)
					continue;

				MeshDisplayFaceRef one = ref;
				one.originalFaceId = fi;
				one.pointIds.reserve(static_cast<int>(pids->GetNumberOfIds()));
				for (vtkIdType i = 0; i < pids->GetNumberOfIds(); ++i)
					one.pointIds.push_back(pids->GetId(i));

				faceMap[meshDisplayFaceKey(pids)].push_back(one);
			}
		}

		// Retain material/domain interfaces once for transparent viewing.
		for (auto it = faceMap.constBegin(); it != faceMap.constEnd(); ++it)
		{
			const QVector<MeshDisplayFaceRef>& owners = it.value();
			bool domainInterface = false;
			auto* regions = grid->GetCellData()->GetArray("RegionId");
			if (includeDomainInterfaces && regions && owners.size() > 1)
				for (int i=1;i<owners.size();++i)
					domainInterface |= regions->GetTuple1(owners[i].cellId) != regions->GetTuple1(owners[0].cellId);
			if (owners.size() == 1 || domainInterface) {
                meshDisplayAddSurfaceFace(out, polys, originalCellIds, originalFaceIds, originalFaceKeys, srcCellData, owners[0]);
                neighbourCellIds->InsertNextValue(owners.size()>1 ? owners[1].originalCellId : -1);
            }
		}

		if (out->GetPointData())
		{
			out->GetPointData()->RemoveArray("vtkOriginalPointIds");
			out->GetPointData()->AddArray(originalPointIds);
		}

		if (out->GetCellData())
		{
			out->GetCellData()->RemoveArray("vtkOriginalCellIds");
			out->GetCellData()->RemoveArray("vtkOriginalFaceIds");
			out->GetCellData()->RemoveArray("vtkOriginalFaceKeys");
			out->GetCellData()->AddArray(originalCellIds);
			out->GetCellData()->AddArray(originalFaceIds);
			out->GetCellData()->AddArray(originalFaceKeys);
            out->GetCellData()->AddArray(neighbourCellIds);
		}

		out->Modified();
		return out;
	}

    // Physical boundary identity belongs to the ORIGINAL CAD surface, not to
    // the temporary faces created by mesh-only OCC Partition. Recover it from
    // SMESH's shape -> original BREP map, and keep imported/user groups intact.
    static int ensureAutomaticBoundaryPatchesFromGrid(
        vtkUnstructuredGrid* grid, vtkPolyData* preparedExterior = nullptr,
        const MeshCadBoundary::OriginalFaceRecovery* preparedRecovery = nullptr)
    {
        if (!grid || grid->GetNumberOfCells() <= 0) return 0;
        MshPickMap pick = MeshGridIO::instance().getMeshMap();
        bool changed = MeshBoundaryGroupPolicy::removeTemporaryPatches(pick);
        // Building a surface adjacency index for a million-cell mesh is
        // expensive. This method is invoked by display/navigation, not only
        // generation: reuse the result only for the exact VTK grid revision.
        // An imported/re-generated grid has a new object/MTime and is always
        // rebuilt from its own provenance (never stale face keys).
        static vtkWeakPointer<vtkUnstructuredGrid> cachedAutoGrid;
        static unsigned long cachedAutoMTime = 0;
        const bool alreadyHasAuto = std::any_of(pick.tagSets.cbegin(),
            pick.tagSets.cend(), [](const MeshTagSet& set) {
                return set.key.dim == 2 && !set.faceKeys.isEmpty() &&
                    (set.source == QStringLiteral("CAE:OriginalCADFace") ||
                     set.source == QStringLiteral("CAE:UnassignedExterior"));
            });
        if (cachedAutoGrid.GetPointer() == grid &&
            cachedAutoMTime == grid->GetMTime() && alreadyHasAuto) {
            if (changed) MeshGridIO::instance().setMeshMap(pick);
            return 0;
        }
        const bool hasStoredBoundary = std::any_of(
            pick.tagSets.cbegin(), pick.tagSets.cend(), [](const MeshTagSet& set) {
                return set.key.dim == 2 && !set.faceKeys.isEmpty() &&
                    (set.key.category == QStringLiteral("BoundaryPatch") ||
                     set.key.category == QStringLiteral("SolverPatch") ||
                     set.key.category == QStringLiteral("Physical"));
            });
        const auto isAutomatic = [](const MeshTagSet& set) {
            return (set.source == QStringLiteral("CAE:UnassignedExterior") &&
                    set.name == QStringLiteral("unassignedExterior")) ||
                   (set.source == QStringLiteral("CAE:OriginalCADFace") &&
                    set.name.startsWith(QStringLiteral("CAD_FACE_")));
        };
        if (hasStoredBoundary) {
            for (const MeshTagSet& set : std::as_const(pick.tagSets))
                if (MeshBoundaryGroupPolicy::isExplicitBoundary(set) && !isAutomatic(set)) {
                    if (changed) MeshGridIO::instance().setMeshMap(pick);
                    return 0;
                }
        }
        vtkSmartPointer<vtkPolyData> surface = preparedExterior
            ? vtkSmartPointer<vtkPolyData>(preparedExterior)
            : meshDisplayBuildMappedSurface(grid);
        if (!surface || surface->GetNumberOfCells() <= 0) {
            if (changed) MeshGridIO::instance().setMeshMap(pick);
            return 0;
        }
        auto* keys = surface->GetCellData()
            ? vtkIdTypeArray::SafeDownCast(surface->GetCellData()->GetArray("vtkOriginalFaceKeys"))
            : nullptr;
        if (!keys || keys->GetNumberOfTuples() != surface->GetNumberOfCells()) {
            if (changed) MeshGridIO::instance().setMeshMap(pick);
            return 0;
        }

        // Saved explicit physical groups have priority, including OpenFOAM
        // and Gmsh imports, solver patches and user-renamed groups.
        // The project mesh-map is authoritative when it already contains
        // boundary groups. Restoring old VTK field-data unconditionally can
        // reintroduce a full unassignedExterior over recovered CAD groups.
        if (!hasStoredBoundary) {
            const int beforeRestore = pick.tagSets.size();
            MeshCadBoundary::attach(grid, surface, pick, false);
            changed |= pick.tagSets.size() != beforeRestore;
        }
        changed |= MeshBoundaryGroupPolicy::removeTemporaryPatches(pick);
        for (const MeshTagSet& set : std::as_const(pick.tagSets))
            if (MeshBoundaryGroupPolicy::isExplicitBoundary(set) && !isAutomatic(set)) {
                if (changed) MeshGridIO::instance().setMeshMap(pick);
                return 0;
            }

        // Always rebuild automatic groups against this actual imported grid.
        // Their previous face keys may refer to another mesh revision.  This
        // routine runs when a new grid is installed, not on every BC click.

        int meshDim = pick.meshDim;
        if (meshDim < 0)
            for (vtkIdType cid = 0; cid < grid->GetNumberOfCells(); ++cid)
            {
                meshDim = qMax(meshDim, meshDisplayCellDimensionFast(grid, cid));
                if (meshDim >= 3) break;
            }
        if (meshDim != 3) {
            if (changed) MeshGridIO::instance().setMeshMap(pick);
            return 0;
        }
        pick.meshDim = meshDim;

        MeshCadBoundary::OriginalFaceRecovery freshlyRecovered;
        if (!preparedRecovery)
            freshlyRecovered = MeshCadBoundary::recoverOriginalExteriorFaces(grid, surface);
        const auto& recovered = preparedRecovery ? *preparedRecovery : freshlyRecovered;
        // Cached auto-generated groups from an earlier mesh must not suppress
        // provenance rebuilding (nor keep a huge unassignedExterior alive).
        QVector<MeshTagKey> oldAutomatic;
        for (const MeshTagSet& set : std::as_const(pick.tagSets))
            if (isAutomatic(set)) oldAutomatic.push_back(set.key);
        QSet<MeshTagKey> deletedKeys;
        for (const MeshTagKey& key : oldAutomatic) {
            deletedKeys.insert(key);
            pick.tagSets.remove(key);
        }
        for (auto it = pick.pointIdToBoundaryTags.begin();
             it != pick.pointIdToBoundaryTags.end();) {
            QVector<MeshTagKey>& refs = it.value();
            refs.erase(std::remove_if(refs.begin(), refs.end(),
                [&deletedKeys](const MeshTagKey& key) { return deletedKeys.contains(key); }),
                refs.end());
            if (refs.isEmpty()) it = pick.pointIdToBoundaryTags.erase(it);
            else ++it;
        }
        changed |= !oldAutomatic.isEmpty();

        const bool hasOriginalMapping = !recovered.faceKeys.isEmpty();
        const bool hasUiIdentity = grid->GetFieldData() &&
            grid->GetFieldData()->GetArray("CadFaceUiMap");
        int autoGroups = 0;
        if (hasOriginalMapping)
        {
            for (auto it = recovered.faceKeys.cbegin(); it != recovered.faceKeys.cend(); ++it)
            {
                MeshTagSet set;
                int id = it.key() <= std::numeric_limits<int>::max() - 1000000
                    ? 1000000 + it.key() : 1000000;
                while (pick.tagSets.contains({QStringLiteral("BoundaryPatch"), 2, id})) ++id;
                set.key = {QStringLiteral("BoundaryPatch"), 2, id};
                set.name = QStringLiteral("CAD_FACE_%1").arg(it.key());
                set.source = QStringLiteral("CAE:OriginalCADFace");
                // CadFaceUiMap refers to stable Base_Geometry IDs.  An old
                // BREP-only grid remains viewable, but is not UI-linked.
                set.faceKeys = it.value();
                set.pointIds = recovered.pointIds.value(it.key()).values().toVector();
                pick.tagSets.insert(set.key, set);
                ++autoGroups;
            }
        }

        // Only the genuinely unmapped remainder is unassigned. A split face
        // that maps to a single original CAD face never enters this set.
        QSet<MeshIdType> assigned;
        for (auto it = recovered.faceKeys.cbegin(); it != recovered.faceKeys.cend(); ++it)
            for (MeshIdType key : it.value()) assigned.insert(key);
        MeshTagSet unassigned;
        unassigned.key = {QStringLiteral("BoundaryPatch"), 2, 910001};
        while (pick.tagSets.contains(unassigned.key)) ++unassigned.key.id;
        unassigned.name = QStringLiteral("unassignedExterior");
        unassigned.source = QStringLiteral("CAE:UnassignedExterior");
        QSet<MeshIdType> points;
        for (vtkIdType i = 0; i < keys->GetNumberOfTuples(); ++i) {
            const MeshIdType key = MeshIdType(keys->GetValue(i));
            if (assigned.contains(key)) continue;
            unassigned.faceKeys.push_back(key);
            auto* face = surface->GetCell(i);
            if (!face) continue;
            for (vtkIdType n = 0; n < face->GetNumberOfPoints(); ++n)
                points.insert(MeshIdType(face->GetPointId(n)));
        }
        if (!unassigned.faceKeys.isEmpty()) {
            unassigned.pointIds = points.values().toVector();
            pick.tagSets.insert(unassigned.key, unassigned);
            ++autoGroups;
        }
        for (auto it = pick.tagSets.cbegin(); it != pick.tagSets.cend(); ++it)
            if (isAutomatic(it.value()))
                for (MeshIdType point : it.value().pointIds)
                    pick.pointIdToBoundaryTags[point].append(it.key());
        MeshGridIO::instance().setMeshMap(pick);
        cachedAutoGrid = grid;
        cachedAutoMTime = grid->GetMTime();
        if (!hasUiIdentity && hasOriginalMapping)
            qWarning() << "[网格边界] 本次网格只记录了 BREP 面编号，无法证明它对应原始 UI 面；"
                          "请重新使用带首轮分块面沿袭的 SMESH 网格生成流程。";
        return autoGroups;
    }

	static void meshDisplaySetMapperInput(vtkMapper* mapper, vtkDataSet* dataSet)
	{
		if (!mapper || !dataSet)
			return;

		if (auto* polyMapper = vtkPolyDataMapper::SafeDownCast(mapper))
		{
			if (auto* poly = vtkPolyData::SafeDownCast(dataSet))
				polyMapper->SetInputData(poly);
			return;
		}

		if (auto* dataSetMapper = vtkDataSetMapper::SafeDownCast(mapper))
			dataSetMapper->SetInputData(dataSet);
	}

	static bool meshDisplayCellMatchesFilter(vtkUnstructuredGrid* grid,
        vtkIdType cellId,
        bool customFilter,
        const QSet<int>& cellTypes,
        const QSet<int>& domains)
    {
        return meshDisplayCellPassesDisplayFilter(grid, cellId, customFilter, cellTypes, domains);
    }

	static QSet<int> meshDisplayCollectCellInts(vtkDataSet* dataSet, const char* arrayName)
	{
		QSet<int> values;
		auto* array = dataSet && dataSet->GetCellData() ? dataSet->GetCellData()->GetArray(arrayName) : nullptr;
		if (!array)
			return values;

		for (vtkIdType i = 0; i < array->GetNumberOfTuples(); ++i)
			values.insert(static_cast<int>(array->GetTuple1(i)));
		return values;
	}

	static vtkSmartPointer<vtkLookupTable> meshDisplayBuildLookupTable(const QSet<int>& values)
	{
		if (values.isEmpty())
			return nullptr;

		int minValue = std::numeric_limits<int>::max();
		int maxValue = std::numeric_limits<int>::min();
		for (int value : values)
		{
			minValue = qMin(minValue, value);
			maxValue = qMax(maxValue, value);
		}
		if (minValue > maxValue)
			return nullptr;

		const int tableSize = maxValue - minValue + 1;
		auto lut = vtkSmartPointer<vtkLookupTable>::New();
		lut->SetNumberOfTableValues(tableSize);
		lut->SetTableRange(static_cast<double>(minValue), static_cast<double>(maxValue));
		lut->Build();

		for (int i = 0; i < tableSize; ++i)
		{
			const int value = minValue + i;
			const QColor color = values.contains(value) ? meshDisplayCategoricalColor(value)
				: QColor::fromRgbF(0.78, 0.78, 0.78);
			lut->SetTableValue(i, color.redF(), color.greenF(), color.blueF(), 1.0);
		}

		return lut;
	}

	static void meshDisplayApplyScalarColor(vtkMapper* mapper,
		vtkDataSet* dataSet,
		const char* arrayName,
		vtkLookupTable* lut)
	{
		if (!mapper || !dataSet || !arrayName || !lut)
			return;

		auto* cd = dataSet->GetCellData();
		if (!cd || !cd->GetArray(arrayName))
		{
			mapper->ScalarVisibilityOff();
			return;
		}

		mapper->SetScalarModeToUseCellFieldData();
		mapper->SelectColorArray(arrayName);
		mapper->SetLookupTable(lut);
		mapper->UseLookupTableScalarRangeOn();
		mapper->ScalarVisibilityOn();
	}

	static vtkSmartPointer<vtkUnstructuredGrid> meshDisplayBuildLineGrid(vtkUnstructuredGrid* fullGrid,
		bool customFilter,
		const QSet<int>& cellTypes,
		const QSet<int>& domains)
	{
		auto lineIds = vtkSmartPointer<vtkIdList>::New();
		if (!fullGrid)
			return vtkSmartPointer<vtkUnstructuredGrid>::New();

		const vtkIdType nCells = fullGrid->GetNumberOfCells();
		for (vtkIdType cid = 0; cid < nCells; ++cid)
		{
			if (!meshDisplayCellPassesDisplayFilter(fullGrid, cid, customFilter, cellTypes, domains))
				continue;
			if (meshDisplayCellDimensionFast(fullGrid, cid) == 1)
				lineIds->InsertNextId(cid);
		}

		if (lineIds->GetNumberOfIds() <= 0)
			return vtkSmartPointer<vtkUnstructuredGrid>::New();

		return meshDisplayExtractCells(fullGrid, lineIds);
	}

	static void meshDisplayApplyGlobalState(vtkUnstructuredGrid* fullGrid,
		vtkActor* surfaceActor,
		vtkMapper* surfaceMapper,
		vtkActor* lineActor,
		vtkMapper* lineMapper,
        vtkPolyData* savedSurface = nullptr)
	{
		if (!fullGrid || (!surfaceMapper && !lineMapper))
			return;

		const bool customFilter = PublicVariables::instance().get(kMeshDisplayFilterCustomKey).toBool();

		const QVariant cellTypeState = PublicVariables::instance().get(kMeshDisplayFilterCellTypeKey);
		const QVariant domainState = PublicVariables::instance().get(kMeshDisplayFilterDomainKey);
		QSet<int> cellTypes = meshDisplayIntSetFromString(cellTypeState.toString());
		QSet<int> domains = meshDisplayIntSetFromString(domainState.toString());
		if (customFilter && !cellTypeState.isValid())
		{
			for (vtkIdType cid = 0; cid < fullGrid->GetNumberOfCells(); ++cid)
				cellTypes.insert(meshDisplayLogicalCellType(fullGrid, cid));
		}
		if (customFilter && !domainState.isValid())
			domains = meshDisplayCollectCellInts(fullGrid, "RegionId");
		vtkSmartPointer<vtkPolyData> viewSurface =
			!customFilter && savedSurface ? vtkSmartPointer<vtkPolyData>(savedSurface)
            : meshDisplayBuildMappedSurface(fullGrid, customFilter, cellTypes, domains, true);

		vtkSmartPointer<vtkUnstructuredGrid> viewLineGrid =
			meshDisplayBuildLineGrid(fullGrid, customFilter, cellTypes, domains);

		if (surfaceMapper)
			meshDisplaySetMapperInput(surfaceMapper, viewSurface);
		if (lineMapper)
			meshDisplaySetMapperInput(lineMapper, viewLineGrid);

		if (surfaceActor)
		{
			surfaceActor->SetVisibility(viewSurface->GetNumberOfCells() > 0 ? 1 : 0);

			// 默认显示单元边，由网格显示页面显式控制，避免大网格看起来像未剖分。
			if (auto* prop = surfaceActor->GetProperty())
				prop->SetEdgeVisibility(MeshDisplayStyle::edgesVisible());
		}
		if (lineActor)
			lineActor->SetVisibility(viewLineGrid->GetNumberOfCells() > 0 ? 1 : 0);

		if (surfaceMapper)
			surfaceMapper->ScalarVisibilityOff();
		if (lineMapper)
			lineMapper->ScalarVisibilityOff();

	}

} // namespace

MeshModuleController::PreparedGeneratedMesh
MeshModuleController::prepareGeneratedVtkMesh(const QString& path)
{
    PreparedGeneratedMesh result;
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        result.error = QStringLiteral("生成的网格文件不存在。");
        return result;
    }
    try {
        MeshGridIO reader; // worker-owned; never mutate MeshGridIO::instance().
        result.grid = reader.loadVTKMshFile(path, &result.error);
        if (!result.grid || result.grid->GetNumberOfCells() <= 0) {
            if (result.error.isEmpty()) result.error = QStringLiteral("网格文件为空或无法读取。");
            return result;
        }
        result.pickMap = reader.getMeshMap();
        // Surface extraction and CAD face-key mapping can take seconds on a
        // million-cell mesh. They use VTK data only, so do them in the worker;
        // the GUI thread will only attach the ready data to actors.
        result.exteriorSurface = meshDisplayBuildMappedSurface(result.grid);
        result.displaySurface = meshDisplayBuildMappedSurface(result.grid,
            false, QSet<int>(), QSet<int>(), true);
        if (result.exteriorSurface)
            result.originalExterior = std::make_shared<MeshCadBoundary::OriginalFaceRecovery>(
                MeshCadBoundary::recoverOriginalExteriorFaces(result.grid, result.exteriorSurface));
    } catch (const std::exception& error) {
        result.grid = nullptr;
        result.error = QStringLiteral("读取或整理网格失败：%1")
            .arg(QString::fromLocal8Bit(error.what()));
    } catch (...) {
        result.grid = nullptr;
        result.error = QStringLiteral("读取或整理网格时发生未知错误。");
    }
    return result;
}

static void syncPickMapGroupingFromGrid(vtkUnstructuredGrid* grid)
{
    if (!grid) return;

    MshPickMap pick = MeshGridIO::instance().getMeshMap();
    int meshDim = -1;
    for (vtkIdType cid = 0; cid < grid->GetNumberOfCells(); ++cid)
    {
        meshDim = qMax(meshDim, meshDisplayCellDimensionFast(grid, cid));
        if (meshDim >= 3) break;
    }
    if (meshDim < 0) return;
    pick.meshDim = meshDim;

    // 删除旧项目残留的 MATYPE/LAYER 标签；新项目的域只来自 Physical。
    QVector<MeshTagKey> removeKeys;
    for (auto it = pick.tagSets.constBegin(); it != pick.tagSets.constEnd(); ++it)
    {
        if (it.key().category.compare(QStringLiteral("MATYPE"), Qt::CaseInsensitive) == 0 ||
            it.key().category.compare(QStringLiteral("LAYER"), Qt::CaseInsensitive) == 0)
            removeKeys.push_back(it.key());
    }
    for (const MeshTagKey& key : removeKeys)
        pick.tagSets.remove(key);

    if (auto* cd = grid->GetCellData())
    {
        cd->RemoveArray("MATYPE");
        cd->RemoveArray("LAYER");
    }

    pick.cellIdToDomainTags.clear(); // Legacy ABI field; domain queries use tagSets.
    MeshDomainDisplay::synchronize(grid, pick);
    MeshGridIO::instance().setMeshMap(pick);
}

MeshModuleController::MeshModuleController(QObject* parent)
    : QObject(parent)
{
    ServiceRegistry::instance().registerService<MeshModuleControllerService>(this);
    m_visualWidgetService = ServiceRegistry::instance().getService<VisualWidgetService>();
    m_outputService = ServiceRegistry::instance().getService<OutputService>();
    initAction();
    connect(&m_gridLoadWatcher, &QFutureWatcher<GridIoResult>::finished,
            this, &MeshModuleController::onGridLoadFinished);
    connect(&m_localTrialPreviewWatcher, &QFutureWatcher<LocalTrialPreviewResult>::finished,
            this, &MeshModuleController::onLocalTrialPreviewReady);
    EventManager::instance().registerHandler(QStringLiteral("geometry.material.domains.changed"), this,
        [this](const QVariantMap& event) {
            if (ProjectOpenState::active() ||
                event.value(QStringLiteral("project_dir")).toString() !=
                    PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString()) return;
            if (m_importedGrid && !meshGeometryMatchesCurrentModel())
                markMeshResultStale(QStringLiteral("几何或边界拓扑已改变"));
        });
}

MeshModuleController::~MeshModuleController()
{
    endInteractiveTagPick();
}

ProjectNode* MeshModuleController::activeMeshPlanNode() const
{
    return m_gridNode;
}

MeshPlanDescriptor MeshModuleController::meshPlanDescriptor(ProjectNode* planNode) const
{
    if (!m_gridNode || !planNode) return {};
    ProjectNode* owner = nearestMeshControlOwner(planNode);
    if (!owner) owner = m_gridNode;
    if (owner != m_gridNode) return {};

    const QVariant dimValue = PublicVariables::instance().get(QStringLiteral("mesh.global.dimension"));
    const QVariant backendValue = PublicVariables::instance().get(QStringLiteral("mesh.global.backend"));
    const QVariant elemValue = PublicVariables::instance().get(QStringLiteral("mesh.global.elemType"));
    const int dimension = dimValue.isValid() ? dimValue.toInt() : 3;
    const int backend = backendValue.isValid() ? backendValue.toInt() : 0;
    const int elementType = elemValue.isValid() ? elemValue.toInt() : 3;
    return MeshConfigurationFactory::current(
        m_gridNode->data(0, ProjectNode::RoleUuid).toString(), dimension, backend, elementType);
}

MeshPlanDescriptor MeshModuleController::activeMeshPlanDescriptor() const
{
    return meshPlanDescriptor(m_gridNode);
}

void MeshModuleController::setActiveMeshPlan(ProjectNode* planNode)
{
    Q_UNUSED(planNode);
    if (!m_gridNode) return;
    m_activePlanUuid = m_gridNode->data(0, ProjectNode::RoleUuid).toString();
    m_activePlanKind = QStringLiteral("MeshRoot");
    PublicVariables::instance().set(QStringLiteral("mesh.activePlanUuid"), m_activePlanUuid, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.activePlanKind"), m_activePlanKind, "mesh");
    refreshMeshUiState();
}

bool MeshModuleController::planOwnsCurrentResult(const QString& planUuid) const
{
    if (!m_gridNode) return false;
    const QString rootUuid = m_gridNode->data(0, ProjectNode::RoleUuid).toString().trimmed();
    return !rootUuid.isEmpty() && planUuid.trimmed() == rootUuid &&
           !m_resultPlanUuid.trimmed().isEmpty() && m_resultPlanUuid.trimmed() == rootUuid;
}

void MeshModuleController::prepareMeshResultForPlan(const QString& planUuid)
{
    // The next result must not inherit a CAD comparison from a prior grid.
    m_cadVolumeDeviationPercent = -1.0;
    m_cadVolumeDeviationSolid = 0;
    // V8.9 has one formal Mesh configuration. Old callers may still pass a
    // migrated child UUID; normalize generated results to the Mesh root.
    Q_UNUSED(planUuid);
    m_pendingResultPlanUuid = m_gridNode
        ? m_gridNode->data(0, ProjectNode::RoleUuid).toString().trimmed()
        : QString();
}

bool MeshModuleController::isMeshOperationBusy() const
{
    return m_isGridLoading || GmshRuntime::isBusy();
}

void MeshModuleController::refreshMeshUiState()
{
    const MeshPlanDescriptor cfg = activeMeshPlanDescriptor();
    const bool busy = m_isGridLoading || GmshRuntime::isBusy();
    const bool hasGrid = m_importedGrid && m_importedGrid->GetNumberOfCells() > 0;
    const bool hasValidResult = hasGrid && !m_meshResultStale;

    QVariantMap state;
    state[QStringLiteral("activePlanUuid")] = cfg.uuid; // legacy event key
    state[QStringLiteral("activePlanName")] = QStringLiteral("网格");
    state[QStringLiteral("activeEngineName")] = MeshConfigurationFactory::engineDisplayName(cfg.engine);
    state[QStringLiteral("configurationEnabled")] = (m_gridNode != nullptr) && !busy;
    state[QStringLiteral("configurationReason")] = !m_gridNode
        ? QStringLiteral("请先新建或打开工程。")
        : (busy ? QStringLiteral("当前正在生成或处理网格，请稍候。") : QString());
    state[QStringLiteral("planEnabled")] = state.value(QStringLiteral("configurationEnabled")); // legacy UI key
    state[QStringLiteral("planReason")] = state.value(QStringLiteral("configurationReason"));
    state[QStringLiteral("activePlanType")] = QStringLiteral("mesh");

    state[QStringLiteral("generateEnabled")] = cfg.isValid() && !busy;
    state[QStringLiteral("partitionEnabled")] = cfg.supports(MeshCapability::Partition) && !busy;
    state[QStringLiteral("sweepEnabled")] = cfg.supports(MeshCapability::Sweep) && !busy;
    state[QStringLiteral("regionEnabled")] = cfg.isValid() && cfg.engine == MeshEngine::Smesh && !busy;
    state[QStringLiteral("volumeEnabled")] = cfg.supports(MeshCapability::VolumeSize) && !busy;
    state[QStringLiteral("surfaceEnabled")] = cfg.supports(MeshCapability::SurfaceSize) && !busy;
    state[QStringLiteral("edgeEnabled")] = cfg.supports(MeshCapability::EdgeSize) && !busy;
    state[QStringLiteral("boundaryLayerEnabled")] = cfg.supports(MeshCapability::BoundaryLayer) && !busy;
    // 同一正式网格在保存/重开工程后保留同一个 mesh_id；新生成则变更。
    // 扩展求解器据此判断工程网格与已接入案例是否仍是同一版本。
    state[QStringLiteral("meshRevision")] = geometryBindingState().value("mesh_id").toString();
    state[QStringLiteral("resultStale")] = m_meshResultStale;
    state[QStringLiteral("resultEnabled")] = hasValidResult && !busy;
    state[QStringLiteral("qualityPageEnabled")] = hasGrid && !busy;
    state[QStringLiteral("qualityPageReason")] = !hasGrid ? QStringLiteral("请先生成或导入网格。")
        : busy ? QStringLiteral("当前正在生成或处理网格。") : QString();
    state[QStringLiteral("exportEnabled")] = hasValidResult && !busy;
    state[QStringLiteral("clearEnabled")] = hasGrid && !busy;
    state[QStringLiteral("resultOwnerName")] = hasGrid ? QStringLiteral("当前网格") : QString();

    const QString busyReason = QStringLiteral("当前正在生成或处理网格，请稍候。");
    if (!cfg.isValid())
    {
        const QString reason = QStringLiteral("请先打开网格设置并选择基础网格方法。");
        state[QStringLiteral("generateReason")] = reason;
        state[QStringLiteral("partitionReason")] = reason;
        state[QStringLiteral("sweepReason")] = reason;
        state[QStringLiteral("regionReason")] = reason;
        state[QStringLiteral("volumeReason")] = reason;
        state[QStringLiteral("surfaceReason")] = reason;
        state[QStringLiteral("edgeReason")] = reason;
        state[QStringLiteral("boundaryLayerReason")] = reason;
    }
    else if (busy)
    {
        for (const QString& key : {QStringLiteral("generateReason"), QStringLiteral("partitionReason"),
                                   QStringLiteral("sweepReason"), QStringLiteral("regionReason"),
                                   QStringLiteral("volumeReason"), QStringLiteral("surfaceReason"),
                                   QStringLiteral("edgeReason"), QStringLiteral("boundaryLayerReason")})
            state[key] = busyReason;
    }
    else
    {
        if (!cfg.supports(MeshCapability::Partition))
            state[QStringLiteral("partitionReason")] = QStringLiteral("当前基础方法不支持扫掠分块，请改用“自动体网格”。");
        if (!cfg.supports(MeshCapability::Sweep))
            state[QStringLiteral("sweepReason")] = QStringLiteral("当前基础方法不支持扫掠，请改用“自动体网格”。");
        if (cfg.engine != MeshEngine::Smesh)
            state[QStringLiteral("regionReason")] = QStringLiteral("区域网格使用 SMESH/NETGEN，请在总网格设置中选择该算法。");

        const QString localReason = QStringLiteral("当前基础方法不支持此尺寸控制。");
        if (!cfg.supports(MeshCapability::VolumeSize)) state[QStringLiteral("volumeReason")] = localReason;
        if (!cfg.supports(MeshCapability::SurfaceSize)) state[QStringLiteral("surfaceReason")] = localReason;
        if (!cfg.supports(MeshCapability::EdgeSize)) state[QStringLiteral("edgeReason")] = localReason;
        if (!cfg.supports(MeshCapability::BoundaryLayer))
            state[QStringLiteral("boundaryLayerReason")] = QStringLiteral("当前基础方法不支持边界层。");
    }

    if (!hasGrid)
    {
        state[QStringLiteral("resultReason")] = QStringLiteral("请先生成或导入网格。");
        state[QStringLiteral("exportReason")] = QStringLiteral("请先生成或导入网格。");
        state[QStringLiteral("clearReason")] = QStringLiteral("当前没有可清除的网格结果。");
    }
    else if (m_meshResultStale)
    {
        const QString reason = QStringLiteral("网格设置已修改，请重新生成后再使用结果功能。");
        state[QStringLiteral("resultReason")] = reason;
        state[QStringLiteral("exportReason")] = reason;
    }

    auto updateChildState = [busy](ProjectNode* owner, const QString& kind, bool supported, const QString& unsupportedReason)
    {
        if (!owner) return;
        ProjectNode* child = findDirectChildByKind(owner, kind);
        if (!child) return;
        const bool enabled = supported && !busy;
        child->setDisabled(!enabled);
        QString tip;
        if (const auto* policy = meshTreePolicy(kind)) tip = policy->toolTip;
        if (!enabled)
        {
            const QString reason = busy ? QStringLiteral("当前正在生成或处理网格，请稍候。") : unsupportedReason;
            if (!reason.isEmpty()) tip += QStringLiteral("\n暂不可用：") + reason;
        }
        child->setToolTip(0, tip);
    };

    if (m_gridNode)
    {
        const QString localReason = QStringLiteral("当前基础方法不支持这项尺寸控制。");
        updateChildState(m_gridNode, QStringLiteral("VolumeControl"), cfg.supports(MeshCapability::VolumeSize), localReason);
        updateChildState(m_gridNode, QStringLiteral("FaceControl"), cfg.supports(MeshCapability::SurfaceSize), localReason);
        updateChildState(m_gridNode, QStringLiteral("EdgeControl"), cfg.supports(MeshCapability::EdgeSize), localReason);
        updateChildState(m_gridNode, QStringLiteral("BoundaryLayer"), cfg.supports(MeshCapability::BoundaryLayer),
                         QStringLiteral("当前基础方法不支持边界层。"));
        updateChildState(m_gridNode, QStringLiteral("SmeshPartition"), cfg.supports(MeshCapability::Partition),
                         QStringLiteral("当前基础方法不支持扫掠分块，请改用“自动体网格”。"));
        updateChildState(m_gridNode, QStringLiteral("SmeshSweep"), cfg.supports(MeshCapability::Sweep),
                         QStringLiteral("当前基础方法不支持扫掠。"));

        QString rootTip = QStringLiteral("当前工程的正式网格配置。基础方法作用于整个模型，扫掠等特殊方法只覆盖指定区域。");
        const QString method = MeshConfigurationFactory::engineDisplayName(cfg.engine);
        if (!method.isEmpty()) rootTip += QStringLiteral("\n当前基础网格：") + method;
        m_gridNode->setToolTip(0, rootTip);
    }

    setMeshResultNodesEnabled(m_gridNode, hasValidResult && !busy);
    if (auto* quality = findMeshNodeByKind(m_gridNode, QStringLiteral("MeshQuality")))
        quality->setDisabled(!hasGrid || busy); // Counting the retained mesh remains available.
    EventManager::instance().sendEvent(PublicConstants::kEventMeshUiStateChanged, state);
}

void MeshModuleController::newProject()
{
	closeProject();
    // New mesh configurations always provide global sizing, automatic by default.
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.parentSizingEnabled"), true, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.automaticMaxSize"), true, "mesh");
	auto* projectManagerService = ServiceRegistry::instance().getService<ProjectManagerService>();
	const QString meshUuid = QUuid::createUuid().toString();
	auto* meshPage = new MeshGlobalMeshingWidget();
	meshPage->setMeshTaskIdentity(QStringLiteral("MeshRoot"), meshUuid, QStringLiteral("网格"));
	onMeshGlobalBindCon(meshPage);
	m_gridNode = new ProjectNode(QStringLiteral("网格"), meshUuid,
        static_cast<BasePage*>(new MeshOverviewPage(this, meshUuid)));
	m_gridNode->setData(0, ProjectNode::RoleModule, QStringLiteral("Mesh"));
	m_gridNode->setData(0, ProjectNode::RoleKind, QStringLiteral("MeshRoot"));
	m_gridNode->setData(0, ProjectNode::RoleUuid, meshUuid);
	m_gridNode->setToolTip(0, QStringLiteral("设置基础网格方法，并从这里生成当前模型的完整网格。"));
	projectManagerService->addTreeItem(m_gridNode);
    MeshSmeshWorkflowState::reset();
    MeshSmeshWorkflowState::setMainGeometryScopeForPlan(meshUuid, {});
    // Every new project starts with a real, editable Mesh 1 task. Its catch-all
    // scope will include geometry created/imported later, without inventing CAD.
    attachBaseMeshingPage(meshPage, true);
    if (auto* owner = dynamic_cast<QWidget*>(m_gridNode->getPage())) {
        meshPage->setParent(owner);
        meshPage->hide();
    }
	// V8.9: one formal Mesh configuration. All methods and controls belong to this root.
	m_edgeRules.clear();
	m_faceRules.clear();
	m_volumeRules.clear();
	MeshBoundaryLayerSettings::reset();
	m_importedGrid = nullptr;
	m_hasGrid = false;
	m_resultPlanUuid.clear();
	m_pendingResultPlanUuid.clear();
	m_meshResultStale = false;
	m_meshResultStaleReason.clear();
    m_cadVolumeDeviationPercent = -1.0;
    m_cadVolumeDeviationSolid = 0;
	PublicVariables::instance().set(QStringLiteral("mesh.result.stale"), false, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.result.stale.reason"), QString(), "mesh");
	m_sourceFileName.clear();
	m_useImportedVtkForNextProjectSave = false;
	m_activePlanUuid = meshUuid;
	m_activePlanKind = QStringLiteral("MeshRoot");
	refreshMeshUiState();
}

bool MeshModuleController::saveProject()
{
    // Saving a project must be legal before the user has created any CAD solid.
    // Preparing geometry belongs to explicit mesh generation, not to Save or
    // the initial auto-save performed right after creating a new project.
    if (m_gridNode)
        if (auto* overview = dynamic_cast<MeshOverviewPage*>(m_gridNode->getPage()))
            if (!overview->saveForProject()) return false;
    if (m_gridNode)
        for (int i = 0; i < m_gridNode->childCount(); ++i)
            if (auto* node = dynamic_cast<ProjectNode*>(m_gridNode->child(i)))
                if (node->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshTet"))
                    if (auto* page = dynamic_cast<MeshSmeshTetWidget*>(node->getPage()))
                        if (!page->commitSettings()) return false;
	QString projectDir =
		PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();

	if (projectDir.isEmpty())
		return false;

	QJsonObject root;
	root["module"] = "Mesh";
	root["root_title"] = m_gridNode ? m_gridNode->text(0) : QStringLiteral("网格");
    root["root_custom_title"] = m_gridNode && m_gridNode->data(0, ProjectNode::RoleCustomTitle).toBool();

	const QString meshMapPath = QDir(projectDir).filePath(kMeshMapFileName);
	const bool hasGrid = (m_importedGrid && m_importedGrid->GetNumberOfCells() > 0);

	root["has_grid"] = hasGrid;
    root["mesh_submesh_schema"] = 2; // explicit operations; root itself has no mesh algorithm
    root["main_geometry_scope"] = MeshSmeshWorkflowState::mainGeometryScopeToJson(
        MeshSmeshWorkflowState::mainGeometryScopeForPlan(
            m_gridNode->data(0, ProjectNode::RoleUuid).toString()));
	root["geometry_bindings"] = geometryBindingState();
    root["mesh_result_stale"] = hasGrid && m_meshResultStale;
    root["mesh_settings_pending"] = hasGrid && !m_pendingMeshSettingsReason.isEmpty();
    root["mesh_settings_pending_reason"] = m_pendingMeshSettingsReason;
    if (hasGrid && m_cadVolumeDeviationPercent >= 0.0) {
        root["cad_volume_audit"] = QJsonObject{
            {QStringLiteral("worst_percent"), m_cadVolumeDeviationPercent},
            {QStringLiteral("worst_partition_solid"), m_cadVolumeDeviationSolid}
        };
    }
	root["mesh_result_stale_reason"] = m_meshResultStaleReason;
	root["mesh_map_file"] = kMeshMapFileName;
	root["active_mesh_plan_uuid"] = m_activePlanUuid;
	root["active_mesh_plan_kind"] = m_activePlanKind;
	root["mesh_result_plan_uuid"] = m_resultPlanUuid;

	if (hasGrid)
	{
		QString err;

		// 工程恢复必须以“当前界面实际正在显示的网格”为准。
		// 不能再优先复制 tempGrid/mesh.msh：外部/混合网格流程中，求解 MSH 可能
		// 故意排除了失败对象，而 m_importedGrid 仍保留完整预览。若拿求解 MSH
		// 当工程快照，保存后重开就会表现为“网格缺了一部分”。
		const QString snapshotName = QString::fromLatin1(kMeshVtkSnapshotFileName);
		const QString vtkPath = QDir(projectDir).filePath(snapshotName);
		const QFileInfo sourceInfo(m_sourceFileName);
		auto isBinaryVtk = [](const QString& path) {
			QFile f(path);
			if (!f.open(QIODevice::ReadOnly)) return false;
			for (int line = 0; line < 4 && !f.atEnd(); ++line) {
				const QByteArray text = f.readLine(256).trimmed();
				if (line == 2) return text.compare("BINARY", Qt::CaseInsensitive) == 0;
			}
			return false;
		};
		const bool canReuseImportedVtk = m_useImportedVtkForNextProjectSave &&
			sourceInfo.exists() && sourceInfo.isFile() &&
			sourceInfo.suffix().compare(QStringLiteral("vtk"), Qt::CaseInsensitive) == 0 &&
			sourceInfo.absoluteFilePath().compare(QFileInfo(vtkPath).absoluteFilePath(), Qt::CaseInsensitive) != 0 &&
			isBinaryVtk(sourceInfo.absoluteFilePath());
		// Settings and groups are always saved below. Reuse a complete snapshot
		// only when both the in-memory grid and its saved file are unchanged.
		if (!m_savedSnapshot.matches(m_importedGrid, vtkPath))
		{
			if (canReuseImportedVtk)
			{
				if (!copyFileAtomically(sourceInfo.absoluteFilePath(), vtkPath)) return false;
			}
			else
			{
				auto writer = vtkSmartPointer<vtkUnstructuredGridWriter>::New();
				writer->SetFileName(vtkPath.toUtf8().constData());
				writer->SetInputData(m_importedGrid);
				writer->SetFileTypeToBinary();
				if (writer->Write() == 0) return false;
			}
			m_savedSnapshot.remember(m_importedGrid, vtkPath);
		}

		root["snapshot_file"] = snapshotName;
		root["mesh_restore_mode"] = QStringLiteral("vtk");

		// MSH 只作为可选的求解/再次导出源保存，绝不再承担工程显示恢复。
		// 这样“完整预览”和“质量过滤后的求解网格”职责彻底分开。
		const QString sourceMsh = chooseMshSnapshotSource(m_sourceFileName);
        if (!sourceMsh.isEmpty() && QFileInfo::exists(sourceMsh))
        {
            const QString solverName = QString::fromLatin1(kMeshSolverMshSnapshotFileName);
            const QString destination = QDir(projectDir).filePath(solverName);
            const QFileInfo sourceInfo(sourceMsh);
            const QFileInfo targetInfo(destination);
            // Avoid deleting/copying the same large solver MSH for every Ctrl+S.
            // Only a successful in-session copy may be reused, and only when
            // both source and target still match their stored fingerprints.
            const bool samePath = sourceInfo.absoluteFilePath().compare(
                targetInfo.absoluteFilePath(), Qt::CaseInsensitive) == 0;
            const bool unchanged = samePath ||
                (m_savedMshSourcePath == sourceInfo.absoluteFilePath() &&
                 m_savedMshSourceBytes == sourceInfo.size() &&
                 m_savedMshSourceTime == sourceInfo.lastModified() &&
                 m_savedMshTargetPath == targetInfo.absoluteFilePath() &&
                 targetInfo.isFile() &&
                 m_savedMshTargetBytes == targetInfo.size() &&
                 m_savedMshTargetTime == targetInfo.lastModified());
            if (!unchanged && !copyFileAtomically(sourceMsh, destination)) return false;
            const QFileInfo finalTarget(destination);
            m_savedMshSourcePath = sourceInfo.absoluteFilePath();
            m_savedMshSourceBytes = sourceInfo.size();
            m_savedMshSourceTime = sourceInfo.lastModified();
            m_savedMshTargetPath = finalTarget.absoluteFilePath();
            m_savedMshTargetBytes = finalTarget.size();
            m_savedMshTargetTime = finalTarget.lastModified();
            root["source_msh_snapshot_file"] = solverName;
        }

        // mesh_map.json is frequently much more expensive to serialize than
        // mesh.json. Avoid rebuilding its tag arrays on every timer/Ctrl+S.
        // Using a module revision (not just a file timestamp) is essential:
        // boundary groups can change without replacing the VTK grid.
        const QFileInfo mapOnDisk(meshMapPath);
        const quint64 mapRevision = MeshGridIO::instance().meshMapRevision();
        const bool sameMap = m_savedMapGridSnapshot.matches(m_importedGrid, vtkPath) &&
            m_savedMapRevision == mapRevision &&
            mapOnDisk.isFile() && mapOnDisk.absoluteFilePath() == m_savedMapPath &&
            mapOnDisk.size() == m_savedMapBytes &&
            mapOnDisk.lastModified() == m_savedMapModified;
        if (!sameMap) {
            if (!saveMeshMapJson(meshMapPath, MeshGridIO::instance().getMeshMapRef(),
                                 m_importedGrid, &err)) return false;
            const QFileInfo committed(meshMapPath);
            m_savedMapGridSnapshot.remember(m_importedGrid, vtkPath);
            m_savedMapRevision = mapRevision;
            m_savedMapPath = committed.absoluteFilePath();
            m_savedMapBytes = committed.size();
            m_savedMapModified = committed.lastModified();
        }
	}
	else
	{
		root["snapshot_file"] = QString::fromLatin1(kMeshMshSnapshotFileName);
		root["mesh_restore_mode"] = QStringLiteral("msh");
	}

	auto edgeRulesToJson = [this]()
		{
			QJsonArray arr;

			for (const auto& rule : m_edgeRules)
			{
				QJsonObject obj;
				obj["plan_uuid"] = rule.planUuid;
				obj["method_uuid"] = rule.methodUuid;
				obj["owner_task_kind"] = rule.ownerTaskKind;
				obj["owner_task_uuid"] = rule.ownerTaskUuid;
				obj["edge_ids"] = rule.edgeIds;
				obj["partition_edge_refs"] = rule.partitionEdgeRefs;
				obj["divisions"] = rule.divisions;
				obj["bias"] = rule.bias;
				arr.append(obj);
			}

			return arr;
		};

	auto faceRulesToJson = [this]()
		{
			QJsonArray arr;

			for (const auto& rule : m_faceRules)
			{
				QJsonObject obj;
				obj["plan_uuid"] = rule.planUuid;
				obj["method_uuid"] = rule.methodUuid;
				obj["owner_task_kind"] = rule.ownerTaskKind;
				obj["owner_task_uuid"] = rule.ownerTaskUuid;
				obj["face_ids"] = rule.faceIds;
				obj["partition_face_refs"] = rule.partitionFaceRefs;
				obj["local_size_factor"] = rule.localSizeFactor; // legacy field, keep for old project readers
                if (MeshFaceSizePolicy::absolute(rule.localSizeFactor)) {
                    obj["size_mode"] = QStringLiteral("absolute");
                    obj["target_size"] = -rule.localSizeFactor;
                } else {
                    obj["size_mode"] = QStringLiteral("relative");
                }
				obj["curvature_refine"] = rule.curvatureRefine;
				obj["curvature_per_2pi"] = rule.curvatureElementsPer2Pi;
				obj["minimum_size_mode"] = rule.minimumSizeMode;
				obj["manual_minimum_size"] = rule.manualMinimumSize;
				arr.append(obj);
			}

			return arr;
		};

	auto volumeRulesToJson = [this]()
		{
			QJsonArray arr;

			for (const auto& rule : m_volumeRules)
			{
				QJsonObject obj;
				obj["plan_uuid"] = rule.planUuid;
				obj["method_uuid"] = rule.methodUuid;
				obj["owner_task_kind"] = rule.ownerTaskKind;
				obj["owner_task_uuid"] = rule.ownerTaskUuid;
				obj["volume_ids"] = rule.volumeIds;
				obj["local_size_factor"] = rule.localSizeFactor;
				arr.append(obj);
			}

			return arr;
		};

	root["edge_rules"] = edgeRulesToJson();
	root["face_rules"] = faceRulesToJson();
	root["volume_rules"] = volumeRulesToJson();

	root["boundary_layer"] =
		MeshBoundaryLayerSettings::toJson(MeshBoundaryLayerSettings::load());

	QJsonObject smeshNetgen;
	auto pvOr = [](const QString& key, const QVariant& fallback)
	{
		const QVariant value = PublicVariables::instance().get(key);
		return value.isValid() ? value : fallback;
	};
	smeshNetgen["fineness"] = pvOr(QStringLiteral("mesh.smesh.netgen.fineness"), 2).toInt();
	smeshNetgen["surface_curvature"] = pvOr(QStringLiteral("mesh.smesh.netgen.surfaceCurvature"), true).toBool();
    smeshNetgen["chordal_error_enabled"] = pvOr(QStringLiteral("mesh.smesh.netgen.chordalErrorEnabled"),false).toBool();
    smeshNetgen["chordal_error"] = pvOr(QStringLiteral("mesh.smesh.netgen.chordalError"),1.0).toDouble();
    smeshNetgen["parent_sizing_enabled"] = pvOr(QStringLiteral("mesh.smesh.parentSizingEnabled"), false).toBool();
    smeshNetgen["automatic_max_size"] = pvOr(QStringLiteral("mesh.smesh.netgen.automaticMaxSize"), false).toBool();
    smeshNetgen["surface_element_limit"] = pvOr(QStringLiteral("mesh.smesh.surfaceElementLimit"),0).toInt();
	smeshNetgen["optimize"] = pvOr(QStringLiteral("mesh.smesh.netgen.optimize"), true).toBool();
	smeshNetgen["growth_rate"] = pvOr(QStringLiteral("mesh.smesh.netgen.growthRate"), 0.3).toDouble();
	smeshNetgen["segments_per_edge"] = pvOr(QStringLiteral("mesh.smesh.netgen.nbSegPerEdge"), 1.0).toDouble();
	smeshNetgen["segments_per_radius"] = pvOr(QStringLiteral("mesh.smesh.netgen.nbSegPerRadius"), 2.0).toDouble();
    const QVariant automaticMin = PublicVariables::instance().get(QStringLiteral("mesh.smesh.netgen.automaticMinSize"));
    const QVariant manualMin = PublicVariables::instance().get(QStringLiteral("mesh.global.lenMin"));
    smeshNetgen["automatic_min_size"] = automaticMin.isValid() ? automaticMin.toBool()
        : (!manualMin.isValid() || manualMin.toDouble() == 0.0);
	root["smesh_netgen"] = smeshNetgen;

	root["smesh_partition_rules"] = MeshSmeshWorkflowState::partitionRulesToJson(MeshSmeshWorkflowState::partitionRules());
	root["smesh_sweep_tasks"] = MeshSmeshWorkflowState::sweepTasksToJson(MeshSmeshWorkflowState::sweepTasks());
    {
        QSet<QString> liveTetNodes;
        if (m_gridNode)
            for (int i = 0; i < m_gridNode->childCount(); ++i)
                if (auto* node = dynamic_cast<ProjectNode*>(m_gridNode->child(i)))
                    if (node->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshTet"))
                        liveTetNodes.insert(node->data(0, ProjectNode::RoleUuid).toString());
        QVector<MeshSmeshWorkflowState::TetTask> validTasks;
        for (const auto& task : MeshSmeshWorkflowState::tetTasks())
            if (liveTetNodes.contains(task.taskUuid)) validTasks.push_back(task);
        MeshSmeshWorkflowState::setTetTasks(validTasks);
        root["smesh_tet_tasks"] = MeshSmeshWorkflowState::tetTasksToJson(validTasks);
    }
    if (m_gridNode)
        root["smesh_default_tet_scope"] = MeshSmeshWorkflowState::defaultTetScopeToJson(
            MeshSmeshWorkflowState::defaultTetScopeForPlan(
                m_gridNode->data(0, ProjectNode::RoleUuid).toString()));
    if (m_gridNode)
        root["smesh_explicit_regions"] = MeshSmeshWorkflowState::explicitRegionSelection(
            m_gridNode->data(0, ProjectNode::RoleUuid).toString());
	root["smesh_mixed_settings"] = MeshSmeshWorkflowState::mixedSettingsToJson(MeshSmeshWorkflowState::mixedSettings());

	QJsonObject globalMeshing;
    globalMeshing["cad_length_unit"] = MeshLengthUnit::current();
	globalMeshing["dimension"] = pvOr(QStringLiteral("mesh.global.dimension"), 3).toInt();
	globalMeshing["backend"] = pvOr(QStringLiteral("mesh.global.backend"), 0).toInt();
	globalMeshing["element_type"] = pvOr(QStringLiteral("mesh.global.elemType"), 3).toInt();
	globalMeshing["algorithm"] = pvOr(QStringLiteral("mesh.global.algorithm"), -1).toInt();
	globalMeshing["min_size"] = pvOr(QStringLiteral("mesh.global.lenMin"), 0.5).toDouble();
	globalMeshing["max_size"] = pvOr(QStringLiteral("mesh.global.lenMax"), 5.0).toDouble();
    globalMeshing["density_preset"] = pvOr(QStringLiteral("mesh.global.densityPreset"),
        QStringLiteral("custom")).toString();
    globalMeshing["density_preset_base"] = pvOr(QStringLiteral("mesh.global.densityPresetBase"),
        globalMeshing.value("max_size").toDouble()).toDouble();
	globalMeshing["size_factor"] = pvOr(QStringLiteral("mesh.global.sizeFactor"), 1.0).toDouble();
	globalMeshing["smoothing"] = pvOr(QStringLiteral("mesh.global.smoothing"), 5).toInt();
	globalMeshing["fix_shape"] = pvOr(QStringLiteral("mesh.global.fixShape"), true).toBool();
	globalMeshing["tolerance"] = pvOr(QStringLiteral("mesh.global.tolerance"), 1.0e-4).toDouble();
	root["global_meshing"] = globalMeshing;
    const QVariant gmshAuto = PublicVariables::instance().get("mesh.gmsh.automaticMinSize");
    root["gmsh_sizing"] = QJsonObject{
        {"automatic_min_size", gmshAuto.isValid() ? gmshAuto.toBool() : !manualMin.isValid() || manualMin.toDouble() == 0},
        {"curvature_elements", pvOr("mesh.gmsh.curvatureElements", manualMin.isValid() ? 0 : GmshSizing::balancedCurvatureElements).toInt()},
        {"surface_algorithm",pvOr("mesh.gmsh.surfaceAlgorithm",manualMin.isValid()?6:2).toInt()},
        {"extend_from_boundary",pvOr("mesh.gmsh.extendFromBoundary",manualMin.isValid()?1:3).toInt()},
        {"transition_distance_factor",pvOr("mesh.gmsh.transitionDistanceFactor",1.0).toDouble()}};

	QJsonArray nodeItems;

	std::function<QJsonObject(ProjectNode*)> saveNode = [&](ProjectNode* node) -> QJsonObject
		{
			QJsonObject obj;

			if (!node)
				return obj;

			obj["uuid"] = node->data(0, ProjectNode::RoleUuid).toString();
			obj["title"] = node->text(0);
            obj["custom_title"] = node->data(0, ProjectNode::RoleCustomTitle).toBool();
			obj["module"] = node->data(0, ProjectNode::RoleModule).toString();
			const QString nodeKind = node->data(0, ProjectNode::RoleKind).toString();
			obj["kind"] = nodeKind;

			QJsonArray children;

			for (int i = 0; i < node->childCount(); ++i)
			{
				auto* child = dynamic_cast<ProjectNode*>(node->child(i));

				if (!child)
					continue;

                const QString module = child->data(0, ProjectNode::RoleModule).toString();
                if (!module.isEmpty() && module != QStringLiteral("Mesh")) continue;
				children.append(saveNode(child));
			}

			obj["children"] = children;
			return obj;
		};

	if (m_gridNode)
	{
		for (int i = 0; i < m_gridNode->childCount(); ++i)
		{
			auto* child = dynamic_cast<ProjectNode*>(m_gridNode->child(i));

			if (!child)
				continue;

            // Shared navigation can host an analysis mesh-link page. Its
            // configuration belongs to case.yaml, never to mesh.json.
            const QString module = child->data(0, ProjectNode::RoleModule).toString();
            if (!module.isEmpty() && module != QStringLiteral("Mesh")) continue;
			nodeItems.append(saveNode(child));
		}
	}

	root["nodes"] = nodeItems;

	QFile file(QDir(projectDir).filePath(PublicConstants::kMeshProjectFileName));

	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return false;

	file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	file.close();
	m_useImportedVtkForNextProjectSave = false;

	return true;
}

bool MeshModuleController::loadProject()
{
    ProjectLoadTiming timing("mesh.load");
	closeProject();
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.parentSizingEnabled"), false, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.automaticMaxSize"), false, "mesh");
	auto* projectManagerService = ServiceRegistry::instance().getService<ProjectManagerService>();

	const QString meshUuid = QUuid::createUuid().toString();
	m_gridNode = new ProjectNode(QStringLiteral("网格"), meshUuid,
        static_cast<BasePage*>(new MeshOverviewPage(this, meshUuid)));
	m_gridNode->setData(0, ProjectNode::RoleModule, QStringLiteral("Mesh"));
	m_gridNode->setData(0, ProjectNode::RoleKind, QStringLiteral("MeshRoot"));
	m_gridNode->setData(0, ProjectNode::RoleUuid, meshUuid);
	projectManagerService->addTreeItem(m_gridNode);
	// V8.9: old Global/Mixed/Single trees are migrated into this one Mesh root.

	QString projectDir =
		PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();

	if (projectDir.isEmpty())
		return false;

	QFile file(QDir(projectDir).filePath(PublicConstants::kMeshProjectFileName));

	if (!file.open(QIODevice::ReadOnly))
	{
		auto* meshPage = new MeshGlobalMeshingWidget();
		meshPage->setMeshTaskIdentity(QStringLiteral("MeshRoot"), meshUuid, QStringLiteral("网格"));
		onMeshGlobalBindCon(meshPage);
        MeshSmeshWorkflowState::setMainGeometryScopeForPlan(meshUuid, {});
        // Even a project with no mesh.json needs a real default Tet task.
        attachBaseMeshingPage(meshPage, true);
        if (auto* owner = dynamic_cast<QWidget*>(m_gridNode->getPage())) {
            meshPage->setParent(owner);
            meshPage->hide();
        }
		m_activePlanUuid = meshUuid;
		m_activePlanKind = QStringLiteral("MeshRoot");
		refreshMeshUiState();
		return true;
	}

	const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
	file.close();
    if (root.value("root_custom_title").toBool() && !root.value("root_title").toString().trimmed().isEmpty()) {
        m_gridNode->setText(0, root.value("root_title").toString());
        m_gridNode->setName(m_gridNode->text(0));
        m_gridNode->setData(0, ProjectNode::RoleCustomTitle, true);
    }
    MeshSmeshWorkflowState::setMainGeometryScopeForPlan(meshUuid,
        MeshSmeshWorkflowState::mainGeometryScopeFromJson(
            root.value(QStringLiteral("main_geometry_scope")).toObject()));
    // Delay reloading root widgets until saved global sizing is restored.

	MeshBoundaryLayerSettings::save(
		MeshBoundaryLayerSettings::fromJson(root.value("boundary_layer").toObject()));

	const QJsonObject smeshNetgen = root.value("smesh_netgen").toObject();
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.surfaceElementLimit"),
        smeshNetgen.value("surface_element_limit").toInt(0),"mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.parentSizingEnabled"),
        smeshNetgen.value("parent_sizing_enabled").toBool(false), "mesh");
    // Missing mode means an existing project's numerical maximum is manual.
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.automaticMaxSize"),
        smeshNetgen.value("automatic_max_size").toBool(false), "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.fineness"),
		smeshNetgen.contains("fineness") ? smeshNetgen.value("fineness").toInt(2) : 2, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.surfaceCurvature"),
        smeshNetgen.value("surface_curvature").toBool(true), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.chordalErrorEnabled"),
        smeshNetgen.value("chordal_error_enabled").toBool(false),"mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.chordalError"),
        smeshNetgen.value("chordal_error").toDouble(1.0),"mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.optimize"),
		smeshNetgen.contains("optimize") ? smeshNetgen.value("optimize").toBool(true) : true, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.growthRate"),
		smeshNetgen.contains("growth_rate") ? smeshNetgen.value("growth_rate").toDouble(0.3) : 0.3, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.nbSegPerEdge"),
		smeshNetgen.contains("segments_per_edge") ? smeshNetgen.value("segments_per_edge").toDouble(1.0) : 1.0, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.nbSegPerRadius"),
		smeshNetgen.contains("segments_per_radius") ? smeshNetgen.value("segments_per_radius").toDouble(2.0) : 2.0, "mesh");

	const QJsonObject globalMeshing = root.value("global_meshing").toObject();
    const QJsonObject gmshSizing = root.value("gmsh_sizing").toObject();
    PublicVariables::instance().set("mesh.gmsh.automaticMinSize",
        GmshSizing::automaticFromProject(gmshSizing, globalMeshing), "mesh");
    PublicVariables::instance().set("mesh.gmsh.curvatureElements", gmshSizing.value("curvature_elements").toInt(0), "mesh");
    PublicVariables::instance().set("mesh.gmsh.surfaceAlgorithm", gmshSizing.value("surface_algorithm").toInt(6), "mesh");
    PublicVariables::instance().set("mesh.gmsh.extendFromBoundary", GmshSizing::extensionFromProject(gmshSizing), "mesh");
    PublicVariables::instance().set("mesh.gmsh.transitionDistanceFactor",gmshSizing.value("transition_distance_factor").toDouble(1.0),"mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.automaticMinSize"),
        NetgenSizing::automaticFromProject(smeshNetgen, globalMeshing), "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.dimension"),
		globalMeshing.contains("dimension") ? globalMeshing.value("dimension").toInt(3) : 3, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.backend"),
		globalMeshing.contains("backend") ? globalMeshing.value("backend").toInt(0) : 0, "mesh");
    // Migration for projects saved with the removed cfMesh backend.  Keep
    // the original mesh result available; only future generation defaults to SMESH.
    const int savedElementType = globalMeshing.value("element_type").toInt(3);
    if (savedElementType == 5)
    {
        qWarning().noquote() << QStringLiteral(
            "[网格] 此工程原使用 cfMesh，当前版本已移除；新计算默认使用 SMESH/NETGEN，请检查尺寸参数后重新生成。");
        PublicVariables::instance().set(QStringLiteral("mesh.global.backend"), 0, "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.global.baseMethod3D"), 0, "mesh");
    }
    PublicVariables::instance().set(QStringLiteral("mesh.global.elemType"),
        savedElementType == 5 ? 3 : savedElementType, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.algorithm"),
		globalMeshing.value("algorithm").toInt(-1), "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.lenMin"),
		globalMeshing.contains("min_size") ? globalMeshing.value("min_size").toDouble(0.5) : 0.5, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.lenMax"),
		globalMeshing.contains("max_size") ? globalMeshing.value("max_size").toDouble(5.0) : 5.0, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.densityPreset"),
        globalMeshing.value("density_preset").toString(QStringLiteral("custom")), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.densityPresetBase"),
        globalMeshing.value("density_preset_base").toDouble(globalMeshing.value("max_size").toDouble(5.0)), "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.sizeFactor"),
		globalMeshing.contains("size_factor") ? globalMeshing.value("size_factor").toDouble(1.0) : 1.0, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.smoothing"),
		globalMeshing.contains("smoothing") ? globalMeshing.value("smoothing").toInt(5) : 5, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.fixShape"),
		globalMeshing.contains("fix_shape") ? globalMeshing.value("fix_shape").toBool(true) : true, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.global.tolerance"),
		globalMeshing.contains("tolerance") ? globalMeshing.value("tolerance").toDouble(1.0e-4) : 1.0e-4, "mesh");

    if (auto* overview = dynamic_cast<MeshOverviewPage*>(m_gridNode->getPage()))
        overview->restoreSettings();

	// The Mesh root is the formal configuration page. It owns the base method;
	// scoped methods and controls are restored as children below it.
	auto* meshPage = new MeshGlobalMeshingWidget();
	meshPage->setMeshTaskIdentity(QStringLiteral("MeshRoot"), meshUuid, QStringLiteral("网格"));
	onMeshGlobalBindCon(meshPage);
    if (auto* owner = dynamic_cast<QWidget*>(m_gridNode->getPage())) {
        meshPage->setParent(owner);
        meshPage->hide();
    }

	const bool hasGrid = root.value("has_grid").toBool(false);
	m_meshResultStale = hasGrid && root.value("mesh_result_stale").toBool(false);
    const auto audit = root.value("cad_volume_audit").toObject();
    const double auditPercent = audit.value("worst_percent").toDouble(-1.0);
    m_cadVolumeDeviationPercent = hasGrid && std::isfinite(auditPercent) &&
        auditPercent >= 0.0 && auditPercent <= 100.0 ? auditPercent : -1.0;
    m_cadVolumeDeviationSolid = audit.value("worst_partition_solid").toInt();
	m_meshResultStaleReason = root.value("mesh_result_stale_reason").toString();
    PublicVariables::instance().set(QStringLiteral("mesh.geometry.bindings"),
        [&root, &projectDir] {
            auto state = root.value("geometry_bindings").toObject();
            if (state.value("mesh_id").toString().isEmpty()) {
                const QFileInfo snapshot(QDir(projectDir).filePath(root.value("snapshot_file").toString(QString::fromLatin1(kMeshMshSnapshotFileName))));
                const QByteArray identity = root.value("mesh_result_plan_uuid").toString().toUtf8()
                    + snapshot.fileName().toUtf8() + QByteArray::number(snapshot.size())
                    + snapshot.lastModified().toUTC().toString(Qt::ISODateWithMs).toUtf8();
                state["mesh_id"] = QStringLiteral("legacy-") + QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
            }
            return state.toVariantMap(); }(), "mesh");
    m_pendingMeshSettingsReason = hasGrid
        ? root.value("mesh_settings_pending_reason").toString() : QString();
    if (hasGrid && root.value("mesh_settings_pending").toBool() && m_pendingMeshSettingsReason.isEmpty())
        m_pendingMeshSettingsReason = QStringLiteral("网格参数已修改");
    // Older versions marked a completed mesh invalid for meshing-parameter
    // edits alone. Migrate only known setting changes, with CAD bindings intact.
    const QStringList settingPrefixes = {
        QStringLiteral("全局网格尺寸"), QStringLiteral("边尺寸"), QStringLiteral("面尺寸"),
        QStringLiteral("体尺寸"), QStringLiteral("网格设置"), QStringLiteral("网格密度"),
        QStringLiteral("网格控制"), QStringLiteral("SubMesh 参数"), QStringLiteral("边界层"),
        QStringLiteral("扫掠设置"), QStringLiteral("扫掠分块设置"), QStringLiteral("已删除网格设置"),
        QStringLiteral("NETGEN"), QStringLiteral("Gmsh"), QStringLiteral("主几何共享拓扑设置")};
    const bool onlySettings = std::any_of(settingPrefixes.cbegin(), settingPrefixes.cend(),
        [this](const QString& prefix) { return m_meshResultStaleReason.startsWith(prefix); });
    if (m_meshResultStale && onlySettings && meshGeometryMatchesCurrentModel()) {
        m_pendingMeshSettingsReason = m_meshResultStaleReason;
        m_meshResultStale = false;
        m_meshResultStaleReason.clear();
    }
    PublicVariables::instance().set(QStringLiteral("mesh.settings.pending"),
        !m_pendingMeshSettingsReason.isEmpty(), "mesh");
	m_resultPlanUuid = root.value("mesh_result_plan_uuid").toString().trimmed();
	m_pendingResultPlanUuid.clear();
	const QString savedActivePlanUuid = root.value("active_mesh_plan_uuid").toString().trimmed();
	const QString savedActivePlanKind = root.value("active_mesh_plan_kind").toString().trimmed();
	PublicVariables::instance().set(QStringLiteral("mesh.result.stale"), m_meshResultStale, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.result.stale.reason"), m_meshResultStaleReason, "mesh");

    timing.mark("settingsAndPages");
    bool restoredReusableVtk = false;
	if (hasGrid)
	{
		const QString snapshotName =
			root.value("snapshot_file").toString(QString::fromLatin1(kMeshMshSnapshotFileName));

		const QString meshMapName =
			root.value("mesh_map_file").toString(kMeshMapFileName);

		const QString snapshotPath = QDir(projectDir).filePath(snapshotName);
		const QString meshMapPath = QDir(projectDir).filePath(meshMapName);

		QString err;
		const QString restoreMode = root.value("mesh_restore_mode").toString(QStringLiteral("msh"));
		vtkSmartPointer<vtkUnstructuredGrid> grid;
		if (restoreMode.compare(QStringLiteral("vtk"), Qt::CaseInsensitive) == 0)
			grid = MeshGridIO::instance().loadVTKMshFile(snapshotPath, &err);
		else
			grid = MeshGridIO::instance().loadMshFile(snapshotPath, &err);

		if (!grid || grid->GetNumberOfCells() <= 0)
		{
			QMessageBox::warning(nullptr,
				QStringLiteral("工程网格读取失败"),
				err.isEmpty()
				? QStringLiteral("工程网格快照读取失败。")
				: err);
			return false;
		}

        timing.mark("snapshot");
        auto isBinaryVtk = [](const QString& path) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return false;
            for (int line = 0; line < 4 && !f.atEnd(); ++line) {
                const QByteArray text = f.readLine(256).trimmed();
                if (line == 2) return text.compare("BINARY", Qt::CaseInsensitive) == 0;
            }
            return false;
        };
        auto* savedCellData = grid->GetCellData();
        restoredReusableVtk = restoreMode.compare(QStringLiteral("vtk"), Qt::CaseInsensitive) == 0 &&
            savedCellData && !savedCellData->GetArray("MATYPE") &&
            !savedCellData->GetArray("LAYER") &&
            isBinaryVtk(snapshotPath);
		m_importedGrid = grid;
		m_hasGrid = true;

		// m_sourceFileName 始终指向与当前 m_importedGrid 完全一致的工程显示快照。
		// 若工程还保存了 mesh_solver_snapshot.msh，chooseMshSnapshotSource() 会在
		// 需要导出 MSH 时自动找到它，不再让“显示网格路径”和“求解网格路径”混用。
		m_sourceFileName = snapshotPath;
		m_useImportedVtkForNextProjectSave = false;

		m_splitCacheSource = nullptr;
		m_splitCacheLine = nullptr;
		m_splitCacheNonLine = nullptr;

		/*
		 * 有 mesh_map.json，则恢复 Physical 边界、node_id 边界映射等。
		 * 没有 mesh_map.json 时，直接从 MSH 网格里的 Physical 分组重建域/边界。
		 */
		if (QFileInfo::exists(meshMapPath))
		{
			if (!loadMeshMapJson(meshMapPath, m_importedGrid, &err))
			{
				QMessageBox::warning(nullptr, QStringLiteral("工程网格分组读取失败"), err);
				return false;
			}
		}

		// 无论工程文件来自新旧版本，都统一清理旧 MATYPE/LAYER 域并重建 Physical 反查。
        timing.mark("savedMap");
		syncPickMapGroupingFromGrid(m_importedGrid);
        timing.mark("synchronizeGroups");

		// Build the mesh presentation once, after all pages and groups restore.
	}

	m_edgeRules.clear();

	for (const auto& v : root.value("edge_rules").toArray())
	{
		const QJsonObject obj = v.toObject();

		EdgeControlRule rule;
		rule.planUuid = obj.value("plan_uuid").toString().trimmed();
		rule.methodUuid = obj.value("method_uuid").toString().trimmed();
		rule.ownerTaskKind = obj.value("owner_task_kind").toString();
		rule.ownerTaskUuid = obj.value("owner_task_uuid").toString();
		if (rule.planUuid.isEmpty()) rule.planUuid = rule.ownerTaskUuid;
		rule.edgeIds = obj.value("edge_ids").toString();
		rule.partitionEdgeRefs = obj.value("partition_edge_refs").toString().trimmed();
		rule.divisions = obj.value("divisions").toInt(10);
		rule.bias = obj.value("bias").toDouble(1.0);

		m_edgeRules.push_back(rule);
	}

	m_faceRules.clear();

	for (const auto& v : root.value("face_rules").toArray())
	{
		const QJsonObject obj = v.toObject();

		FaceControlRule rule;
		rule.planUuid = obj.value("plan_uuid").toString().trimmed();
		rule.methodUuid = obj.value("method_uuid").toString().trimmed();
		rule.ownerTaskKind = obj.value("owner_task_kind").toString();
		rule.ownerTaskUuid = obj.value("owner_task_uuid").toString();
		if (rule.planUuid.isEmpty()) rule.planUuid = rule.ownerTaskUuid;
		rule.faceIds = obj.value("face_ids").toString();
		rule.partitionFaceRefs = obj.value("partition_face_refs").toString().trimmed();
        // New projects preserve an absolute CAD face target independent of the
        // parent sizing. Old files with only local_size_factor stay relative.
        rule.localSizeFactor = obj.value("local_size_factor").toDouble(1.0);
        if (obj.value("size_mode").toString() == QStringLiteral("absolute"))
            rule.localSizeFactor = MeshFaceSizePolicy::encodeAbsolute(
                obj.value("target_size").toDouble(0.0));
        rule.curvatureRefine = obj.value("curvature_refine").toBool(false);
		rule.curvatureElementsPer2Pi = obj.value("curvature_per_2pi").toInt(20);
		rule.minimumSizeMode = obj.value("minimum_size_mode").toInt(-1);
		rule.manualMinimumSize = obj.value("manual_minimum_size").toDouble(0.0);

		m_faceRules.push_back(rule);
	}

	m_volumeRules.clear();

	for (const auto& v : root.value("volume_rules").toArray())
	{
		const QJsonObject obj = v.toObject();

		VolumeControlRule rule;
		rule.planUuid = obj.value("plan_uuid").toString().trimmed();
		rule.methodUuid = obj.value("method_uuid").toString().trimmed();
		rule.ownerTaskKind = obj.value("owner_task_kind").toString();
		rule.ownerTaskUuid = obj.value("owner_task_uuid").toString();
		if (rule.planUuid.isEmpty()) rule.planUuid = rule.ownerTaskUuid;
		rule.volumeIds = obj.value("volume_ids").toString();
		rule.localSizeFactor = obj.value("local_size_factor").toDouble(1.0);

		m_volumeRules.push_back(rule);
	}

	MeshSmeshWorkflowState::setPartitionRules(
		MeshSmeshWorkflowState::partitionRulesFromJson(root.value("smesh_partition_rules").toArray()));
	MeshSmeshWorkflowState::setSweepTasks(
		MeshSmeshWorkflowState::sweepTasksFromJson(root.value("smesh_sweep_tasks").toArray()));
    MeshSmeshWorkflowState::setTetTasks(
        MeshSmeshWorkflowState::tetTasksFromJson(root.value("smesh_tet_tasks").toArray()));
	MeshSmeshWorkflowState::setMixedSettings(
		MeshSmeshWorkflowState::mixedSettingsFromJson(root.value("smesh_mixed_settings").toArray()));

	auto createPageByKind = [this](const QString& kind) -> BasePage*
		{
            ProjectLoadTiming pageTiming(qPrintable(QStringLiteral("mesh.page.") + kind));
			if (kind == QStringLiteral("SmeshPartition"))
			{
				auto* w = new MeshSmeshPartitionWidget();
				onSmeshPartitionBindCon(w);
				return w;
			}
			if (kind == QStringLiteral("SmeshSweep"))
			{
				auto* w = new MeshSmeshSweepWidget();
				onSmeshSweepBindCon(w);
				return w;
			}
            if (kind == QStringLiteral("SmeshTet")) return new MeshSmeshTetWidget();
			if (kind == QStringLiteral("VolumeControl")) return new MeshVolumeControlWidget();
			if (kind == QStringLiteral("FaceControl")) return new MeshFaceControlWidget();
			if (kind == QStringLiteral("EdgeControl")) return new MeshEdgeControlWidget();
			if (kind == QStringLiteral("BoundaryLayer")) return new MeshBoundaryLayerWidget();
			if (kind == QStringLiteral("MeshQuality"))
			{
				auto* w = new MeshQualityCheckWidget();
				onMeshQualityBindCon(w);
				return w;
			}
			return nullptr;
		};

	// V8.9 migration: old "整体网格 / 混合网格 / 单体网格" nodes are not
	// recreated. Their useful child controls are flattened into the one Mesh root.
	std::function<void(const QJsonObject&)> loadNode;
	loadNode = [&](const QJsonObject& obj)
		{
			const QString kind = obj.value(QStringLiteral("kind")).toString();
			const QJsonArray children = obj.value(QStringLiteral("children")).toArray();

			const bool wrapperOnly =
				kind == QStringLiteral("GlobalMeshing") ||
				kind == QStringLiteral("SingleMeshing") ||
				kind == kLegacySweepWorkflowGroupKind ||
				kind == kLegacyMeshControlsGroupKind ||
				kind == kLegacyMeshMethodsGroupKind ||
				kind == kLegacyMeshGenerationGroupKind ||
				kind == kLegacyMeshControlGroupKind;
			if (wrapperOnly)
			{
				for (const QJsonValue& child : children) loadNode(child.toObject());
				return;
			}

            // Flatten the removed results container in legacy projects while
            // preserving useful child tools directly under the Mesh root.
            if (kind == QStringLiteral("MeshToolsGroup")) {
                for (const QJsonValue& child : children) loadNode(child.toObject());
                return;
            }

            // Mesh display is a persistent right-side panel, not a tree page.
            // Skip removed UI pages without touching the saved mesh tag sets.
            if (kind == QStringLiteral("MeshEdit") || kind == QStringLiteral("MeshGrouping")) {
                for (const QJsonValue& child : children) loadNode(child.toObject());
                return;
            }
			const auto* policy = meshTreePolicy(kind);
			if (!policy)
			{
				for (const QJsonValue& child : children) loadNode(child.toObject());
				return;
			}
			if (policy->requiresMeshResult && !m_hasGrid) return;

			ProjectNode* parent = m_gridNode;
            // Unlike singleton control pages, every Tet operation is a separate node.
            ProjectNode* node = kind == QStringLiteral("SmeshTet")
                ? nullptr : findDirectChildByKind(parent, kind);
			if (!node)
			{
				BasePage* page = createPageByKind(kind);
				if (!page) return;
				const QString uuid = obj.value(QStringLiteral("uuid")).toString(QUuid::createUuid().toString());
				node = new ProjectNode(normalizedMeshNodeTitle(kind, obj.value(QStringLiteral("title")).toString(kind)), uuid, page);
				node->setData(0, ProjectNode::RoleUuid, uuid);
				applyMeshTreeNodePolicy(node, kind);
                if (obj.value("custom_title").toBool() && !obj.value("title").toString().trimmed().isEmpty()) {
                    node->setData(0, ProjectNode::RoleCustomTitle, true);
                    node->setText(0, obj.value("title").toString());
                    node->setName(node->text(0));
                    page->setDisplayName(node->text(0));
                }
                // Tree policy sets a generic title; restore the saved operation name.
                if (kind == QStringLiteral("SmeshTet") && !node->data(0, ProjectNode::RoleCustomTitle).toBool())
                    node->setText(0, normalizedMeshNodeTitle(kind,
                        obj.value(QStringLiteral("title")).toString()));

                // Scoped task identities are rebound once below, after saved
                // task ownership has been migrated to the new Mesh root UUID.
                if (kind == QStringLiteral("VolumeControl"))
					bindOwnedControlWidget(dynamic_cast<MeshVolumeControlWidget*>(page), m_gridNode);
				else if (kind == QStringLiteral("FaceControl"))
					bindOwnedControlWidget(dynamic_cast<MeshFaceControlWidget*>(page), m_gridNode);
				else if (kind == QStringLiteral("EdgeControl"))
					bindOwnedControlWidget(dynamic_cast<MeshEdgeControlWidget*>(page), m_gridNode);
				else if (kind == QStringLiteral("BoundaryLayer"))
				{
					if (auto* w = dynamic_cast<MeshBoundaryLayerWidget*>(page))
						w->setOwnerPlan(meshUuid, QStringLiteral("网格"));
				}
				else if (kind == QStringLiteral("SmeshPartition"))
				{
					if (auto* w = dynamic_cast<MeshSmeshPartitionWidget*>(page))
						w->setMeshPlanIdentity(meshUuid, QStringLiteral("网格"));
				}
				else if (kind == QStringLiteral("SmeshSweep"))
				{
					if (auto* w = dynamic_cast<MeshSmeshSweepWidget*>(page))
						w->setMeshPlanIdentity(meshUuid, QStringLiteral("网格"));
				}
				insertMeshNodeOrdered(parent, node, meshRootOrder);
			}

			for (const QJsonValue& child : children) loadNode(child.toObject());
		};

	for (const QJsonValue& n : root.value(QStringLiteral("nodes")).toArray())
		loadNode(n.toObject());
    // Some generated projects saved active layer controls without a tree entry.
    // Restore their editor from the saved configuration, without regenerating
    // the mesh or invoking an action that changes the current selection.
    if (MeshBoundaryLayerSettings::load().enabled &&
        !findMeshNodeByKind(m_gridNode, QStringLiteral("BoundaryLayer")))
        loadNode(QJsonObject{{QStringLiteral("kind"), QStringLiteral("BoundaryLayer")},
                             {QStringLiteral("title"), QStringLiteral("边界层")},
                             {QStringLiteral("uuid"), QUuid::createUuid().toString()}});
    timing.mark("restoreNodePages");

	// All configuration data now belongs to the Mesh root. Legacy owner fields
	// are rewritten as compatibility metadata only; runtime selection uses root UUID.
	auto normalizeRuleOwner = [&meshUuid](auto& rules)
	{
		for (auto& rule : rules)
		{
			rule.planUuid = meshUuid;
			rule.ownerTaskKind = QStringLiteral("MeshRoot");
			rule.ownerTaskUuid = meshUuid;
		}
	};
	normalizeRuleOwner(m_edgeRules);
	normalizeRuleOwner(m_faceRules);
	normalizeRuleOwner(m_volumeRules);

	{
		auto rules = MeshSmeshWorkflowState::partitionRules();
		for (auto& rule : rules) rule.planUuid = meshUuid;
		MeshSmeshWorkflowState::setPartitionRules(rules);
		auto tasks = MeshSmeshWorkflowState::sweepTasks();
		for (auto& task : tasks) task.planUuid = meshUuid;
		MeshSmeshWorkflowState::setSweepTasks(tasks);
        auto tetTasks = MeshSmeshWorkflowState::tetTasks();
        for (auto& task : tetTasks) task.planUuid = meshUuid;
        MeshSmeshWorkflowState::setTetTasks(tetTasks);
        MeshSmeshWorkflowState::setDefaultTetScopeForPlan(meshUuid,
            MeshSmeshWorkflowState::defaultTetScopeFromJson(
                root.value(QStringLiteral("smesh_default_tet_scope")).toObject()));
        MeshSmeshWorkflowState::setExplicitRegionSelection(meshUuid,
            root.value(QStringLiteral("smesh_explicit_regions")).toBool(false));
		auto settings = MeshSmeshWorkflowState::mixedSettings();
		for (auto& value : settings) value.planUuid = meshUuid;
		if (settings.isEmpty())
		{
			MeshSmeshWorkflowState::MixedSettings value;
			value.planUuid = meshUuid;
			settings.push_back(value);
		}
		MeshSmeshWorkflowState::setMixedSettings(settings);
	}

    // Only pre-schema projects receive a migrated legacy Mesh 1. New Mesh
    // roots may intentionally have zero SubMeshes and must stay empty.
    if (!root.contains(QStringLiteral("mesh_submesh_schema")))
        attachBaseMeshingPage(m_globalMeshingWidget);
    normalizeTetOperationNames(m_gridNode);

	{
		auto cfg = MeshBoundaryLayerSettings::load();
		cfg.planUuid = meshUuid;
		MeshBoundaryLayerSettings::save(cfg);
	}

	if (auto* node = findDirectChildByKind(m_gridNode, QStringLiteral("SmeshPartition")))
		if (auto* page = dynamic_cast<MeshSmeshPartitionWidget*>(node->getPage()))
			page->setMeshPlanIdentity(meshUuid, QStringLiteral("网格"));
	if (auto* node = findDirectChildByKind(m_gridNode, QStringLiteral("SmeshSweep")))
		if (auto* page = dynamic_cast<MeshSmeshSweepWidget*>(node->getPage()))
			page->setMeshPlanIdentity(meshUuid, QStringLiteral("网格"));
    for (int i = 0; i < m_gridNode->childCount(); ++i)
        if (auto* node = dynamic_cast<ProjectNode*>(m_gridNode->child(i)))
            if (node->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshTet"))
                if (auto* page = dynamic_cast<MeshSmeshTetWidget*>(node->getPage()))
                    page->setOperation(meshUuid, node->data(0, ProjectNode::RoleUuid).toString());

	m_activePlanUuid = meshUuid;
	m_activePlanKind = QStringLiteral("MeshRoot");
	if (m_hasGrid && !m_resultPlanUuid.isEmpty()) m_resultPlanUuid = meshUuid;

	// 页面/树节点恢复过程中可能创建临时预览或切换显示组。工程加载结束时
	// 此时以已恢复网格构建正式 Actor，避免加载中途重复提取整个外表面。
    timing.mark("remainingPages");
	if (m_hasGrid && m_importedGrid && m_importedGrid->GetNumberOfCells() > 0)
		displayCurrentGrid(true);
    timing.mark("presentation");
    if (restoredReusableVtk && m_importedGrid &&
        QFileInfo(m_sourceFileName).isFile()) {
        // Loading and normalization are complete. Subsequent modifications
        // invalidate this fingerprint via the grid/data MTime checks.
        m_savedSnapshot.remember(m_importedGrid, m_sourceFileName);
    }
	setMeshResultNodesEnabled(m_gridNode,
		m_hasGrid && m_importedGrid && m_importedGrid->GetNumberOfCells() > 0 && !m_meshResultStale);
	refreshMeshUiState();

	return true;
}

void MeshModuleController::closeProject()
{
    endInteractiveTagPick();
    if (m_visualWidgetService)
        m_visualWidgetService->removeProp(QStringLiteral("corrosion.tag.highlight"), false);
    ++m_localTrialPreviewSerial;
    // A new/failed project load must never inherit the previous CAD unit.
    PublicVariables::instance().set(QStringLiteral("mesh.geometry.bindings"), QVariantMap{}, "mesh");
	m_savedSnapshot.reset();
    m_savedMapGridSnapshot.reset();
    m_savedMapRevision = 0;
    m_savedMapPath.clear();
    m_savedMapBytes = -1;
    m_savedMapModified = QDateTime();
    m_preparedGrid = nullptr;
    m_preparedExteriorSurface = nullptr;
    m_preparedDisplaySurface = nullptr;
    m_boundarySurface=nullptr; m_boundarySurfaceGrid=nullptr;
    m_preparedOriginalExterior.reset();
    m_savedMshSourcePath.clear(); m_savedMshTargetPath.clear();
    m_savedMshSourceBytes = -1; m_savedMshTargetBytes = -1;
    m_savedMshSourceTime = QDateTime(); m_savedMshTargetTime = QDateTime();
	// A background result belongs to the project generation that launched it.
	// Project switching invalidates that result before any new tree/scene exists.
	const bool invalidatesActiveGridLoad =
		m_isGridLoading && m_gridLoadGeneration == m_projectGeneration;
	const bool ownsProjectRuntime = m_gridNode || m_importedGrid || m_hasGrid ||
		!m_edgeRules.isEmpty() || !m_faceRules.isEmpty() || !m_volumeRules.isEmpty();
	if (invalidatesActiveGridLoad || ownsProjectRuntime)
		++m_projectGeneration;
	if (invalidatesActiveGridLoad)
		stopLoadingTip(false, tr("工程已切换，旧网格加载结果将被忽略"));

	if (m_visualWidgetService)
	{
		m_visualWidgetService->removeProp(QStringLiteral("mesh.imported.surface"), false);
		m_visualWidgetService->removeProp(QStringLiteral("mesh.imported.line"), false);
		m_visualWidgetService->removeProp(QStringLiteral("mesh.boundarylayer.internalEdges"), false);
		m_visualWidgetService->removeProp(QStringLiteral("mesh.global.surf"), false);
		m_visualWidgetService->removeProp(QStringLiteral("mesh.global.wire"), false);
		m_visualWidgetService->removeProp(QStringLiteral("mesh.grouping.range.preview"), false);
		m_visualWidgetService->removeProp(QStringLiteral("mesh.localTrial.preview"), false);
		// displayCurrentGrid() owns this temporary group gate; release it together
		// with the mesh presentation so it cannot leak into the next project.
		m_visualWidgetService->setGroupVisible(QStringLiteral("Geometry"), true, false);
	}

	m_edgeRules.clear();
	m_faceRules.clear();
	m_volumeRules.clear();
	MeshBoundaryLayerSettings::reset();
	MeshSmeshWorkflowState::reset();
	m_pendingMeshSettingsReason.clear();
    PublicVariables::instance().set(QStringLiteral("mesh.settings.pending"), false, "mesh");
	m_importedGrid = nullptr;
	m_hasGrid = false;
	m_resultPlanUuid.clear();
	m_pendingResultPlanUuid.clear();
	m_meshResultStale = false;
	m_meshResultStaleReason.clear();
    m_cadVolumeDeviationPercent = -1.0;
    m_cadVolumeDeviationSolid = 0;
	PublicVariables::instance().set(QStringLiteral("mesh.result.stale"), false, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.result.stale.reason"), QString(), "mesh");
	m_sourceFileName.clear();
	m_useImportedVtkForNextProjectSave = false;
	m_gridNode = nullptr;
    if (m_gridEditingWidget)
    {
        m_gridEditingWidget->clearGrid();
    }
	m_singleMeshingWidget = nullptr;
	m_activePlanUuid.clear();
	m_activePlanKind.clear();
	m_resultPlanUuid.clear();
	m_pendingResultPlanUuid.clear();
	m_globalMeshingWidget = nullptr;
	m_smeshPartitionWidget = nullptr;
	m_smeshSweepWidget = nullptr;
	m_previewSurfaceMapper = nullptr;
	m_previewSurfaceActor = nullptr;
	m_previewSurfaceGrid = nullptr;
	m_previewLineMapper = nullptr;
	m_previewLineActor = nullptr;
	m_previewLineGrid = nullptr;
	m_previewMapper = nullptr;
	m_previewActor = nullptr;
	m_previewGrid = nullptr;
	m_splitCacheSource = nullptr;
	m_splitCacheLine = nullptr;
	m_splitCacheNonLine = nullptr;
	MeshGridIO::instance().setMeshMap(MshPickMap{});
	refreshMeshUiState();
}

QVector<MeshTagSet> MeshModuleController::domainTagSets() const
{
    QVector<MeshTagSet> out;
    const MshPickMap& map = MeshGridIO::instance().getMeshMapRef();

    bool hasCellZones = false;
    for (auto it = map.tagSets.constBegin(); it != map.tagSets.constEnd(); ++it)
    {
        const MeshTagSet& set = it.value();
        if (set.key.category == QStringLiteral("CellZone") &&
            set.key.dim == map.meshDim && !set.cellIds.isEmpty())
        {
            hasCellZones = true;
            break;
        }
    }

    for (auto it = map.tagSets.constBegin(); it != map.tagSets.constEnd(); ++it)
    {
        const MeshTagSet& set = it.value();
        const bool accepted =
            set.key.category == QStringLiteral("Region") ||
            set.key.category == QStringLiteral("SolverRegion") ||
            set.key.category == QStringLiteral("CellZone") ||
            (!hasCellZones && set.key.category == QStringLiteral("Physical"));
        if (!accepted) continue;
        if (set.key.dim == map.meshDim && !set.cellIds.isEmpty())
            out.push_back(set);
    }

    std::sort(out.begin(), out.end(), [](const MeshTagSet& a, const MeshTagSet& b)
    {
        if (a.key.category != b.key.category) return a.key.category < b.key.category;
        return a.key.id < b.key.id;
    });
    return out;
}

QJsonObject MeshModuleController::geometryBindingState() const
{
    return m_geometryBindingStateCache.read(PublicVariables::instance().get(
        QStringLiteral("mesh.geometry.bindings")));
}

bool MeshModuleController::ensureGeometryDomainBindings()
{
    auto state = geometryBindingState();
    if (!state.value("solid_regions").toObject().isEmpty()) return true;
    if (!m_importedGrid || m_meshResultStale || m_resultPlanUuid.isEmpty()
        || state.value("mesh_id") != state.value("bindings_mesh_id")) return false;
    const auto payload = MeshSmeshWorkflowState::planePayload(
        MeshSmeshWorkflowState::partitionRulesForPlan(m_resultPlanUuid));
    if (payload.isEmpty()) return false;
    auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
    auto* bridge = dynamic_cast<QObject*>(geo);
    if (!bridge) return false;
    const auto zones = FlowRegionNames::zones(mshPickMapSolid());
    if (std::any_of(zones.cbegin(), zones.cend(), [](const auto& zone) {
            return zone.key.category == QStringLiteral("SolverRegion"); })) return false;
    QMap<int, MeshTagKey> tags;
    for (const auto& zone : zones) tags.insert(zone.key.id, zone.key);
    int count = 0;
    if (!QMetaObject::invokeMethod(bridge, "externalPartitionRegionCount", Qt::DirectConnection,
            Q_RETURN_ARG(int, count), Q_ARG(QVariantList, payload)) || count != tags.size()) return false;
    QSet<int> owners;
    for (const auto& value : state.value("solids").toArray())
        owners.insert(value.toObject().value("id").toInt());
    QJsonObject mapped, raw;
    for (int region = 1; region <= count; ++region) {
        if (!tags.contains(region)) return false;
        QVariantMap info;
        if (!QMetaObject::invokeMethod(bridge, "externalPartitionRegionInfo", Qt::DirectConnection,
                Q_RETURN_ARG(QVariantMap, info), Q_ARG(QVariantList, payload), Q_ARG(int, region))) return false;
        const int owner = info.value("ownerVolumeId").toInt();
        if (!owners.contains(owner)) return false;
        const QString key = QString::number(owner);
        auto entries = mapped.value(key).toArray();
        entries.append(QJsonObject{{"category", tags.value(region).category}, {"id", region}});
        mapped[key] = entries;
        auto ids = raw.value(key).toArray(); ids.append(region); raw[key] = ids;
    }
    state["solid_regions"] = mapped;
    state["solid_region_ids"] = raw;
    PublicVariables::instance().set(QStringLiteral("mesh.geometry.bindings"), state.toVariantMap(), "mesh");
    return true;
}

void MeshModuleController::setGeneratedGeometryBindings(const QJsonObject& bindings)
{
    const QJsonObject current = geometryBindingState();
    QJsonObject state = bindings;
    QJsonObject solidRegions;
    const auto numbering=bindings.value("solid_region_numbering").toString();
    if(numbering=="ui"||numbering=="brep"){
        const auto zones=FlowRegionNames::zones(mshPickMapSolid());
        for(const auto& value:bindings.value("solids").toArray()){
            const auto solid=value.toObject();const int ui=solid.value("id").toInt();
            const int region=numbering=="ui"?ui:solid.value("brep_index").toInt();
            QJsonArray matches;for(const auto& zone:zones)if(region>0&&zone.key.id==region)
                matches.append(QJsonObject{{"category",zone.key.category},{"id",zone.key.id}});
            if(!matches.isEmpty())solidRegions.insert(QString::number(ui),matches);
        }
    }
    const auto owned = bindings.value("solid_region_ids").toObject();
    if (!owned.isEmpty()) {
        const auto zones = FlowRegionNames::zones(mshPickMapSolid());
        for (auto it = owned.constBegin(); it != owned.constEnd(); ++it) {
            QSet<int> ids;
            for (const auto& value : it.value().toArray()) ids.insert(value.toInt());
            QJsonArray matches;
            for (const auto& zone : zones)
                if (ids.contains(zone.key.id))
                    matches.append(QJsonObject{{"category", zone.key.category}, {"id", zone.key.id}});
            if (!matches.isEmpty()) solidRegions[it.key()] = matches;
        }
    }
    state.insert("solid_regions",solidRegions);
    QJsonObject facePatches;
    if (m_sourceFileName.endsWith(QStringLiteral(".msh"), Qt::CaseInsensitive))
    {
        QFile file(QDir(MeshWorkerBase::tempDirPath()).filePath(QStringLiteral("mesh_geometry_binding.json")));
        if (file.open(QIODevice::ReadOnly)) facePatches = QJsonDocument::fromJson(file.readAll()).object();
    }
    facePatches = MeshCadBoundaryMapping::build(m_importedGrid, bindings.value("faces").toArray(),
        boundaryTagSets(2), facePatches);
    state["face_patches"] = facePatches;
    // Binding metadata does not create another mesh generation.
    state["mesh_id"] = current.value("mesh_id").toString().isEmpty()
        ? QUuid::createUuid().toString(QUuid::WithoutBraces) : current.value("mesh_id");
    state.insert("group_revision", current.value("group_revision"));
    // The CAD-to-cell-zone mapping is valid for this exact mesh revision.
    state["bindings_mesh_id"] = state.value("mesh_id");
    PublicVariables::instance().set(QStringLiteral("mesh.geometry.bindings"), state.toVariantMap(), "mesh");
    refreshMeshUiState();
}

QVector<MeshTagSet> MeshModuleController::boundaryTagSets(int dimFilter) const
{
	const MshPickMap& map = MeshGridIO::instance().getMeshMapRef();

	QHash<MeshTagKey, MeshTagSet> sets;
	bool hasBoundaryPatches = false;
    const bool hasSolverPatches = std::any_of(map.tagSets.cbegin(), map.tagSets.cend(), [](const MeshTagSet& set) {
        return set.key.category == QStringLiteral("SolverPatch") && !set.faceKeys.isEmpty();
    });
	for (auto it = map.tagSets.constBegin(); it != map.tagSets.constEnd(); ++it)
	{
		const MeshTagSet& set = it.value();
		if (set.key.category == QStringLiteral("BoundaryPatch") &&
			set.key.dim >= 0 && set.key.dim < map.meshDim &&
			(!set.pointIds.isEmpty() || !set.edgeKeys.isEmpty() || !set.faceKeys.isEmpty()))
		{
			hasBoundaryPatches = true;
			break;
		}
	}

	// 主入口：优先暴露 OpenFOAM BoundaryPatch；Physical Surface 仅在没有 Patch 时兼容兜底。
	for (auto it = map.tagSets.constBegin(); it != map.tagSets.constEnd(); ++it)
	{
		MeshTagSet set = it.value();
        if (hasSolverPatches && set.key.dim == 2 && set.key.category != QStringLiteral("SolverPatch"))
            continue;
		const bool boundaryCategory =
            set.key.category == QStringLiteral("SolverPatch") ||
			set.key.category == QStringLiteral("BoundaryPatch") ||
			(!hasBoundaryPatches && set.key.category == QStringLiteral("Physical"));
		if (!boundaryCategory) continue;
		if (set.key.dim < 0 || set.key.dim >= map.meshDim)
			continue;
		if (dimFilter >= 0 && set.key.dim != dimFilter)
			continue;

		if (set.pointIds.isEmpty() && set.edgeKeys.isEmpty() && set.faceKeys.isEmpty())
			continue;

		normalizeMeshTagSet(set);
		sets.insert(set.key, set);
	}

	// 不再从任何旧映射兜底；Controller 对外只返回 tagSets。
	return sortedMeshTagSets(sets);
}

QVector<MeshIdType> MeshModuleController::cellIdsOfTag(const MeshTagKey& key) const
{
	if (!key.isValid())
		return {};

	const MshPickMap& map = MeshGridIO::instance().getMeshMapRef();
	if (map.tagSets.contains(key))
	{
		QVector<MeshIdType> ids = map.tagSets.value(key).cellIds;
		std::sort(ids.begin(), ids.end());
		ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
		return ids;
	}
	return {};
}

QVector<MeshIdType> MeshModuleController::pointIdsOfTag(const MeshTagKey& key) const
{
	if (!key.isValid())
		return {};

	const MshPickMap& map = MeshGridIO::instance().getMeshMapRef();
	if (map.tagSets.contains(key))
	{
		QVector<MeshIdType> ids = map.tagSets.value(key).pointIds;
		std::sort(ids.begin(), ids.end());
		ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
		return ids;
	}

	return {};
}

QString MeshModuleController::displayTextOfTag(const MeshTagKey& key) const
{
	const MshPickMap& map = MeshGridIO::instance().getMeshMapRef();

	if (map.tagSets.contains(key))
	{
		const MeshTagSet& set = map.tagSets.value(key);
		const QString name = key.category == QStringLiteral("Physical")
			? normalizePhysicalUiName(key.dim, key.id, set.name)
			: (set.name.trimmed().isEmpty() ? QStringLiteral("%1_%2").arg(key.category).arg(key.id) : set.name.trimmed());
		if (key.category == QStringLiteral("Physical") || key.category == QStringLiteral("Region")) return name;
		if (key.category == QStringLiteral("CellZone")) return QStringLiteral("Cell Zone：%1").arg(name);
		if (key.category == QStringLiteral("BoundaryPatch")) return QStringLiteral("Patch：%1").arg(name);
		if (key.category == QStringLiteral("FaceZone")) return QStringLiteral("Face Zone：%1").arg(name);
		if (key.category == QStringLiteral("PointZone")) return QStringLiteral("Point Zone：%1").arg(name);
		return QStringLiteral("%1：%2").arg(key.category, name);
	}

	if (key.category == QStringLiteral("Physical"))
		return normalizePhysicalUiName(key.dim, key.id, map.physIdToName.value(key.id));

	return QStringLiteral("%1=%2").arg(key.category).arg(key.id);
}


QSet<int> MeshModuleController::getAvailableMatypes() const
{
    // 仅为旧 Service ABI 保留；新项目不再存在 MATYPE 材料分组。
    return {};
}

QVector<DomainKey> MeshModuleController::availableDomains(const QString& category) const
{
	QVector<DomainKey> out;
	const auto sets = domainTagSets();
	for (const MeshTagSet& set : sets)
	{
		if (!category.trimmed().isEmpty() &&
			set.key.category.compare(category, Qt::CaseInsensitive) != 0)
			continue;
		out.push_back(DomainKey{ set.key.category, set.key.dim, set.key.id });
	}
	return out;
}

QSet<MeshIdType> MeshModuleController::domainCells(const DomainKey& key) const
{
	QSet<MeshIdType> out;
	if (!meshDomainKeyIsValid(key))
		return out;

	const MeshTagKey tagKey{ key.category, key.dim, key.id };
	for (MeshIdType cid : cellIdsOfTag(tagKey))
		out.insert(cid);
	return out;
}

QString MeshModuleController::domainDisplayText(const DomainKey& key) const
{
	if (!meshDomainKeyIsValid(key))
		return QString();
	return displayTextOfTag(MeshTagKey{ key.category, key.dim, key.id });
}

void MeshModuleController::highlightDomainMatypes(const QSet<int>& matypes, int selectedMatype,
    int previewMatype, int preDeleteMatype)
{
    Q_UNUSED(matypes);
    Q_UNUSED(selectedMatype);
    Q_UNUSED(previewMatype);
    Q_UNUSED(preDeleteMatype);
    // 旧 Service ABI 兼容壳。新项目使用 Physical 域/边界，不再按 MATYPE 高亮。
}

bool MeshModuleController::clearMeshNodeSettings(const QString& uuid)
{
    if (isMeshOperationBusy()) return false;
    auto* node = findMeshNodeByUuid(m_gridNode, uuid);
    if (!node || node->childCount() != 0) return false;
    auto* owner = nearestMeshControlOwner(node->parent());
    if (!owner) return false;
    const QString plan = owner->getUuid();
    const QString kind = node->data(0, ProjectNode::RoleKind).toString();
    const auto belongs = [&plan](const auto& rule) {
        if (!rule.planUuid.isEmpty()) return rule.planUuid == plan;
        if (!rule.ownerTaskUuid.isEmpty()) return rule.ownerTaskUuid == plan;
        return rule.ownerTaskKind.isEmpty() || rule.ownerTaskKind == QStringLiteral("MeshRoot");
    };
    using namespace MeshSmeshWorkflowState;
    if (kind == QStringLiteral("SmeshTet")) {
        auto tasks = tetTasks();
        tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [&](const TetTask& task) {
            return task.planUuid == plan && task.taskUuid == uuid;
        }), tasks.end());
        setTetTasks(tasks);
    } else if (kind == QStringLiteral("SmeshSweep")) {
        replaceSweepTasksForPlan(plan, {});
    } else if (kind == QStringLiteral("SmeshPartition")) {
        replacePartitionRulesForPlan(plan, {});
        // Region-local IDs cease to exist with the partition. Keep CAD-based
        // settings, but discard references that could otherwise bind to a new cut.
        auto tasks = sweepTasksForPlan(plan);
        tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [](const SweepTask& task) {
            return task.partitionRegion;
        }), tasks.end());
        replaceSweepTasksForPlan(plan, tasks);
        for (auto& rule : m_edgeRules) if (belongs(rule)) rule.partitionEdgeRefs.clear();
        m_edgeRules.erase(std::remove_if(m_edgeRules.begin(), m_edgeRules.end(), [&](const EdgeControlRule& rule) {
            return belongs(rule) && rule.edgeIds.trimmed().isEmpty() && rule.partitionEdgeRefs.isEmpty();
        }), m_edgeRules.end());
        for (auto& rule : m_faceRules) if (belongs(rule)) rule.partitionFaceRefs.clear();
        m_faceRules.erase(std::remove_if(m_faceRules.begin(), m_faceRules.end(), [&](const FaceControlRule& rule) {
            return belongs(rule) && rule.faceIds.trimmed().isEmpty() && rule.partitionFaceRefs.isEmpty();
        }), m_faceRules.end());
        auto bl = MeshBoundaryLayerSettings::load();
        if (bl.planUuid.isEmpty() || bl.planUuid == plan) {
            if (!bl.partitionWallRefs.isEmpty() && !bl.automaticWall && bl.wallIds.trimmed().isEmpty())
                bl.enabled = false;
            bl.partitionWallRefs.clear();
            MeshBoundaryLayerSettings::save(bl);
        }
        onShowLogMsg(tr("[网格] 已删除扫掠分块及依赖该分块局部编号的设置，原始几何上的规则保留。"));
    } else if (kind == QStringLiteral("BoundaryLayer")) {
        const auto bl = MeshBoundaryLayerSettings::load();
        if (bl.planUuid.isEmpty() || bl.planUuid == plan) MeshBoundaryLayerSettings::reset();
    } else if (kind == QStringLiteral("VolumeControl")) {
        m_volumeRules.erase(std::remove_if(m_volumeRules.begin(), m_volumeRules.end(), belongs), m_volumeRules.end());
    } else if (kind == QStringLiteral("FaceControl")) {
        m_faceRules.erase(std::remove_if(m_faceRules.begin(), m_faceRules.end(), belongs), m_faceRules.end());
    } else if (kind == QStringLiteral("EdgeControl")) {
        m_edgeRules.erase(std::remove_if(m_edgeRules.begin(), m_edgeRules.end(), belongs), m_edgeRules.end());
    } else {
        return false;
    }
    markMeshControlsChangedForPlan(plan, tr("已删除网格设置：%1").arg(node->text(0)));
    return true;
}

bool MeshModuleController::renameMeshNode(const QString& uuid, const QString& name)
{
    auto* node = findMeshNodeByUuid(m_gridNode, uuid);
    const QString title = name.trimmed();
    if (!node || title.isEmpty()) return false;
    if (auto* parent = node->parent())
        for (int i=0; i<parent->childCount(); ++i)
            if (parent->child(i)!=node && parent->child(i)->text(0)==title) return false;
    if (node->text(0)==title && node->data(0, ProjectNode::RoleCustomTitle).toBool()) return true;
    node->setData(0, ProjectNode::RoleCustomTitle, true);
    node->setText(0, title);
    node->setName(title);
    if (auto* page = node->getPage()) page->setDisplayName(title);
    if (node->data(0, ProjectNode::RoleKind).toString()==QStringLiteral("SmeshTet")) {
        for (auto task : MeshSmeshWorkflowState::tetTasks())
            if (task.taskUuid==uuid) {
                task.title=title;
                MeshSmeshWorkflowState::upsertTetTask(task);
                break;
            }
    }
    // A display name does not change mesh controls, geometry or mesh revision.
    return true;
}

void MeshModuleController::initAction()
{
    if (!m_gridEditingWidget)
    {
        if (auto* frame = ServiceRegistry::instance().getService<UiFrameService>())
        {
            auto* panel = new GridEditingWidget();
            panel->setObjectName(QStringLiteral("meshDisplayRightPanel"));
            panel->setProperty("keepDocked", true);
            panel->setProperty("visualControlPanel", true);
            frame->addWidget(panel, QStringLiteral("网格显示"));
            m_gridEditingWidget = panel;
        }
    }
	auto& em = EventManager::instance();
    ContextMenuHub::instance().registerProvider(QStringLiteral("project_tree.node"), this,
        [this](QMenu* menu, const QVariantMap& context) {
            const QString uuid = context.value(QStringLiteral("uuid")).toString();
            auto* node = findMeshNodeByUuid(m_gridNode, uuid);
            if (!node || !menu) return;
            const QString kind = node->data(0, ProjectNode::RoleKind).toString();
            const bool busy = isMeshOperationBusy();
            const MeshPlanDescriptor cfg = activeMeshPlanDescriptor();
            const bool isRoot = kind == QStringLiteral("MeshRoot");
            const bool isControl = kind == QStringLiteral("SmeshTet") ||
                kind == QStringLiteral("SmeshSweep") || kind == QStringLiteral("SmeshPartition") ||
                kind == QStringLiteral("VolumeControl") || kind == QStringLiteral("FaceControl") ||
                kind == QStringLiteral("EdgeControl") || kind == QStringLiteral("BoundaryLayer");
            // Only mesh settings have creation actions. Result and display nodes
            // are deliberately kept free of unrelated meshing commands.
            if (isRoot || isControl) {
                auto add = [this, menu, busy](const QString& label, bool supported,
                                             const std::function<void()>& callback) {
                    auto* action = menu->addAction(label);
                    action->setEnabled(supported && !busy);
                    connect(action, &QAction::triggered, this, [callback]() { callback(); });
                };
                add(QStringLiteral("添加区域网格…"),
                    cfg.isValid() && cfg.engine == MeshEngine::Smesh,
                    [this]() { onSmeshTet(); });
                add(QStringLiteral("添加扫掠方法…"), cfg.supports(MeshCapability::Sweep),
                    [this]() { onSmeshSweep(); });
                auto* sizeMenu = menu->addMenu(QStringLiteral("局部加密"));
                auto addSize = [this, sizeMenu, busy](const QString& label, bool supported,
                                                     const std::function<void()>& callback) {
                    auto* action = sizeMenu->addAction(label);
                    action->setEnabled(supported && !busy);
                    connect(action, &QAction::triggered, this, [callback]() { callback(); });
                };
                addSize(QStringLiteral("体尺寸"), cfg.supports(MeshCapability::VolumeSize),
                    [this]() { onCtrlVolume(); });
                addSize(QStringLiteral("面尺寸"), cfg.supports(MeshCapability::SurfaceSize),
                    [this]() { onCtrlSurface(); });
                addSize(QStringLiteral("边尺寸"), cfg.supports(MeshCapability::EdgeSize),
                    [this]() { onCtrlEdge(); });
                addSize(QStringLiteral("边界层"), cfg.supports(MeshCapability::BoundaryLayer),
                    [this]() { onBoundaryLayer(); });
                menu->addSeparator();
                add(QStringLiteral("生成完整网格"), cfg.isValid(),
                    [this]() { generateCurrentMeshConfiguration(); });
                auto* settings = menu->addAction(QStringLiteral("总网格设置"));
                settings->setEnabled(!busy);
                connect(settings, &QAction::triggered, this, [this]() {
                    if (m_gridNode)
                        if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
                            pm->setCurrentItem(m_gridNode);
                });
                if (busy) {
                    auto* stop = menu->addAction(QStringLiteral("终止当前生成"));
                    connect(stop, &QAction::triggered, this,
                        [this]() { requestStopCurrentMesh(); });
                }
                if (isControl) {
                    menu->addSeparator();
                    auto* rename = menu->addAction(QStringLiteral("重命名"));
                    rename->setEnabled(!busy);
                    connect(rename, &QAction::triggered, this, [this, uuid] {
                        auto* current = findMeshNodeByUuid(m_gridNode, uuid);
                        if (!current || isMeshOperationBusy()) return;
                        bool accepted = false;
                        const QString name = QInputDialog::getText(nullptr, QStringLiteral("重命名网格节点"),
                            QStringLiteral("名称："), QLineEdit::Normal, current->text(0), &accepted);
                        if (accepted && !renameMeshNode(uuid, name))
                            QMessageBox::warning(nullptr, QStringLiteral("重命名"),
                                QStringLiteral("名称不能为空，且不能与同级节点重名。"));
                    });
                }
            }
        }, 0, [](const QVariantMap& context) {
            return context.value(QStringLiteral("module")).toString() == QStringLiteral("Mesh");
        });

	em.registerHandler(PublicConstants::kEventProjectTreeSelectionChanged, this,
		[this](const QVariantMap& data)
		{
			if (data.value(QStringLiteral("module")).toString() != QStringLiteral("Mesh") || !m_gridNode)
				return;
			ProjectNode* selected = findMeshNodeByUuid(m_gridNode, data.value(QStringLiteral("uuid")).toString());
			if (!selected) return;
			if (ProjectNode* owner = nearestMeshControlOwner(selected))
				setActiveMeshPlan(owner);
		});

	auto reg = [&](const char* actionId, std::function<void()> fn)
		{
			em.registerHandler(actionId,
				[this, fn](const QVariantMap&)
				{
					fn();
				});
		};

	// --- IO ---
	reg(PublicConstants::kActionPreprocessImportGrid,
		[this]
		{
			onImportGrid();
		});
	reg(PublicConstants::kActionPreprocessExportGrid,
		[this]
		{
			onExportGrid();
		});
	reg(PublicConstants::kActionPreprocessClearGrid,
		[this]
		{
			onClearGrid();
		});

	// --- Meshing ---
	reg(PublicConstants::kActionPreprocessMeshGlobal,
		[this]
		{
			onMeshGlobal();
		});
	reg(PublicConstants::kActionPreprocessMeshSingle,
		[this]
		{
			onMeshSingle();
		});

	reg(PublicConstants::kActionPreprocessMeshMixed,
		[this]
		{
			onMeshMixed();
		});
	reg(PublicConstants::kActionPreprocessMeshGenerate,
		[this]
		{
			onGenerateActivePlan();
		});

	reg(PublicConstants::kActionPreprocessMeshPartition,
		[this]
		{
			onSmeshPartition();
		});
	reg(PublicConstants::kActionPreprocessMeshSweep,
		[this]
		{
			onSmeshSweep();
		});
	reg(PublicConstants::kActionPreprocessMeshRegion,
		[this]
		{
			onSmeshTet();
		});

	reg(PublicConstants::kActionPreprocessMeshEdit,
		[this]
		{
			onMeshEdit();
		});

	// --- Control & Quality ---
	reg(PublicConstants::kActionPreprocessCtrlVolume,
		[this]
		{
			onCtrlVolume();
		});
	reg(PublicConstants::kActionPreprocessCtrlSurface,
		[this]
		{
			onCtrlSurface();
		});
	reg(PublicConstants::kActionPreprocessCtrlEdge,
		[this]
		{
			onCtrlEdge();
		});
	reg(PublicConstants::kActionPreprocessBoundaryLayer,
		[this]
		{
			onBoundaryLayer();
		});
	reg(PublicConstants::kActionPreprocessQualityStd,
		[this]
		{
			onQualityStd();
		});
}

// -------------------- handlers --------------------
void MeshModuleController::onImportGrid()
{
	// 网格生成/质量检查等 Gmsh 任务进行中时，不允许同时切换当前网格。
	// 否则 VTK/INP 等非 Gmsh 导入虽然自身不调用 Gmsh，也可能与当前生成结果竞争 UI 状态。
	if (GmshRuntime::isBusy())
	{
		QMessageBox::information(nullptr, "提示", "当前正在生成或处理网格，请完成后再导入新的网格。");
		return;
	}

	// 防重复加载。边界层由 3D SMESH/NETGEN 整体任务统一执行，不再单独启动第二次网格任务。
	if (m_isGridLoading)
	{
		QMessageBox::information(nullptr, "提示", QStringLiteral("正在导入网格，请稍候"));
		return;
	}

	if (!m_gridNode) return;
    // One file chooser replaces the intermediate "选择网格来源" question.
    // OpenFOAM users select the "points" file inside constant/polyMesh;
    // the reader still receives its parent polyMesh directory.
    const QString fileName = QFileDialog::getOpenFileName(
        nullptr, QStringLiteral("导入网格"), QDir::homePath(),
        QStringLiteral("支持的网格 (*.msh *.vtk *.vtu *.case *.inp points);;"
                       "Gmsh / Fluent MSH (*.msh);;"
                       "VTK 非结构化网格 (*.vtk *.vtu);;"
                       "EnSight Case (*.case);;"
                       "Abaqus INP (*.inp);;"
                       "OpenFOAM polyMesh (points);;"
                       "所有文件 (*)"));
    if (fileName.isEmpty())
        return;

    const QFileInfo fi(fileName);
    const QString ext = fi.suffix().toLower();
    const bool isPolyMeshMode = fi.fileName() == QLatin1String("points")
        && QFileInfo::exists(fi.dir().filePath(QStringLiteral("faces")))
        && QFileInfo::exists(fi.dir().filePath(QStringLiteral("owner")))
        && QFileInfo::exists(fi.dir().filePath(QStringLiteral("neighbour")));
    QString loadPath;
    if (isPolyMeshMode)
    {
        loadPath = fi.absolutePath();
    }
    else
    {
        const QSet<QString> supportedExts = {
            QStringLiteral("msh"), QStringLiteral("vtk"),
            QStringLiteral("vtu"), QStringLiteral("case"),
            QStringLiteral("inp")};
        if (!supportedExts.contains(ext))
        {
            QMessageBox::warning(nullptr, QStringLiteral("不支持的网格"),
                QStringLiteral("请选择 MSH、VTK、VTU、EnSight Case、INP 文件，"
                               "或 OpenFOAM polyMesh 目录中的 points 文件。"));
            return;
        }
        loadPath = fileName;
    }
    onShowLogMsg(QStringLiteral("[%1]开始后台加载网格...").arg(loadPath));

	// ========== 启动异步线程 ==========
	m_gridLoadGeneration = m_projectGeneration;
	m_isGridLoading = true;

    // Keep the currently valid mesh until the new file has been parsed.
    // A corrupt or unsupported mesh must not destroy an existing project grid.
    startLoadingTip("网格文件导入中...");

	// 提交后台任务
	QFuture<GridIoResult> future = QtConcurrent::run(MeshModuleController::asyncLoadGrid, loadPath, isPolyMeshMode);
	m_gridLoadWatcher.setFuture(future);
}

MeshModuleController::GridIoResult MeshModuleController::asyncLoadGrid(const QString& path, bool isPolyMesh)
{
	GridIoResult res;
	res.filePath = path;
	QString err;
	vtkSmartPointer<vtkUnstructuredGrid> grid;
	// MeshGridIO historically owns one mutable pick map. The worker uses a local
	// reader so an old project task cannot mutate the active project's map.
	MeshGridIO gridIo;

	try
	{
		if (isPolyMesh)
		{
			grid = gridIo.loadPolyMeshFile(path, &err);
		}
		else
		{
			QFileInfo fi(path);
			const QString ext = fi.suffix().toLower();
			if (ext == "inp")
			{
				grid = gridIo.importInp(path, &err);
			}
			else if (ext == "msh")
			{
				auto type = MeshModuleController::onCheckMshFileType(path);
				switch (type)
				{
				case Gmsh:
					grid = gridIo.loadMshFile(path, &err);
					break;
				case Fluent:
					grid = gridIo.loadFluentMshFile(path, &err);
					break;
				default:
					err = QString("[%1]Unknown Mesh Files").arg(path);
					break;
				}
			}
			else if (ext == "vtk" || ext == "vtu")
			{
				grid = gridIo.loadVTKMshFile(path, &err);
			}
			else if (ext == "case")
			{
				grid = gridIo.loadEnsightMshFile(path, &err);
			}
			else
			{
				err = QString("不支持的网格格式");
			}
		}
	}
	// 捕获标准C++异常
	catch (const std::exception& e)
	{
		err = QString("网格读取发生异常：%1").arg(QString::fromLocal8Bit(e.what()));
	}
	// 捕获所有未知异常兜底
	catch (...)
	{
		err = QString("网格读取发生未知致命异常，文件：%1").arg(path);
	}

	res.errMsg = err;
	res.grid = grid;
	res.pickMap = gridIo.getMeshMap();
	return res;
}

void MeshModuleController::onGridLoadFinished()
{
    m_isGridLoading = false;
    GridIoResult res = m_gridLoadWatcher.result();
    if (m_gridLoadGeneration != m_projectGeneration)
        return;

    const QString& err = res.errMsg;
    auto& grid = res.grid;
    const QString& filePath = res.filePath;
    const bool loadOk = (grid && grid->GetNumberOfCells() > 0);
    stopLoadingTip(loadOk, loadOk ? QStringLiteral("网格导入完成") : QStringLiteral("网格导入失败"));

    onShowLogMsg(loadOk
        ? (err.isEmpty() ? QString("[%1]网格文件导入成功").arg(filePath) : "[WARN]" + err)
        : "[ERROR]" + (err.isEmpty() ? QStringLiteral("网格导入失败") : err));

    if (!loadOk)
    {
        QMessageBox::warning(nullptr, QStringLiteral("导入失败"),
            err.isEmpty() ? QStringLiteral("网格导入失败") : err);
        return;
    }

    // MSH/VTK/INP/EnSight generally do not carry a trustworthy physical
    // length unit. Their coordinate numbers follow the project convention;
    // do not invent a millimetre-to-metre conversion from bounding-box size.
    onShowLogMsg(QStringLiteral("[网格单位] 导入网格坐标按工程长度单位 %1 处理；"
                                "若源文件并非该单位，请先在来源软件中换算。")
                     .arg(MeshLengthUnit::symbol()));

    m_importedGrid = grid;
    m_hasGrid = true;
    m_resultPlanUuid.clear();
    m_pendingResultPlanUuid.clear();
    markMeshResultFresh();
    m_sourceFileName = filePath;
	m_useImportedVtkForNextProjectSave = false;
    MeshGridIO::instance().setMeshMap(res.pickMap);

    // 预先建立一次按维度拆分缓存，并同步导入网格中的分组语义。
    // Avoid allocating two million-cell temporary grids that are thrown away.
    syncPickMapGroupingFromGrid(m_importedGrid);

    m_splitCacheSource = nullptr;
    m_splitCacheLine = nullptr;
    m_splitCacheNonLine = nullptr;

    displayCurrentGrid();
    // Successful imports are reported in the log/status UI; no modal completion dialog.
    // A modal here interrupted the subsequent mesh/boundary workflow.
}

void MeshModuleController::importMshGrid(QString path)
{
	QString err;
	auto grid = MeshGridIO::instance().loadMshFile(path, &err);

	if (!grid || grid->GetNumberOfCells() <= 0)
	{
		QMessageBox::warning(nullptr, QString("导入失败"),
			err.isEmpty() ? QString("MSH 网格导入失败") : err);
		return;
	}
	if (!err.isEmpty())
		onShowLogMsg(QStringLiteral("[WARN]") + err);

	// This imported grid has no native CAD volume comparison record.
    m_cadVolumeDeviationPercent = -1.0;
    m_cadVolumeDeviationSolid = 0;
    m_importedGrid = grid;
	m_hasGrid = true;
	m_resultPlanUuid.clear();
	m_pendingResultPlanUuid.clear();
	markMeshResultFresh();
	m_sourceFileName = path;
	m_useImportedVtkForNextProjectSave = false;

	syncPickMapGroupingFromGrid(m_importedGrid);

	m_splitCacheSource = nullptr;
	m_splitCacheLine = nullptr;
	m_splitCacheNonLine = nullptr;

	displayCurrentGrid();

	
}

bool MeshModuleController::importCurrentGmshMesh(QString* errMsg)
{
	QElapsedTimer importTimer;
	importTimer.start();
	QString err;
	auto grid = MeshGridIO::instance().loadCurrentGmshMesh(&err);
	if (!grid || grid->GetNumberOfCells() == 0)
	{
		if (errMsg)
		{
			*errMsg = err.isEmpty() ? QString("Gmsh 当前模型网格为空") : err;
		}
		return false;
	}
	onShowLogMsg(QStringLiteral("[网格耗时] Gmsh 数据转换与边界索引：%1 秒")
		.arg(importTimer.restart() / 1000.0, 0, 'f', 2));

	// This imported grid has no native CAD volume comparison record.
    m_cadVolumeDeviationPercent = -1.0;
    m_cadVolumeDeviationSolid = 0;
    m_importedGrid = grid;
	m_hasGrid = true;
	m_resultPlanUuid = !m_pendingResultPlanUuid.isEmpty() ? m_pendingResultPlanUuid : m_activePlanUuid;
	m_pendingResultPlanUuid.clear();
	markMeshResultFresh();
	// 当前模型来自 Gmsh 生成的原始 mesh.msh，保留路径供 OpenFOAM Solver 直接复制。
	m_sourceFileName = currentGeneratedMshPath();
	m_useImportedVtkForNextProjectSave = false;
	// The Gmsh importer already retains only the highest-dimensional cells.
	// Do not extract/copy the full volume grid into unused dimension caches.
	m_splitCacheSource = nullptr;
	m_splitCacheLine = nullptr;
	m_splitCacheNonLine = nullptr;
	syncPickMapGroupingFromGrid(m_importedGrid);
	onShowLogMsg(QStringLiteral("[网格耗时] 分组整理：%1 秒")
		.arg(importTimer.restart() / 1000.0, 0, 'f', 2));
	displayCurrentGrid();
	onShowLogMsg(QStringLiteral("[网格耗时] 外表面、拾取结构与首次显示：%1 秒")
		.arg(importTimer.elapsed() / 1000.0, 0, 'f', 2));
	onShowLogMsg(QStringLiteral("[网格] 生成完成：%1 个节点，%2 个单元。")
        .arg(m_importedGrid->GetNumberOfPoints()).arg(m_importedGrid->GetNumberOfCells()));
	
	return true;
}

bool MeshModuleController::importGeneratedVtkMesh(const QString& vtkPath, QString* errMsg)
{
    // Compatibility synchronous entry point for backends not yet using the
    // preloaded path. The mixed SMESH worker uses prepared data below.
    return importPreparedGeneratedVtkMesh(vtkPath, prepareGeneratedVtkMesh(vtkPath), errMsg);
}

bool MeshModuleController::importPreparedGeneratedVtkMesh(
    const QString& vtkPath, const PreparedGeneratedMesh& prepared, QString* errMsg)
{
    if (!prepared.grid || prepared.grid->GetNumberOfCells() == 0) {
        if (errMsg) *errMsg = prepared.error.isEmpty()
            ? QStringLiteral("网格读取失败。") : prepared.error;
        return false;
    }
    if (errMsg) *errMsg = prepared.error;
    clearLocalTrialPreview();
    // Only now may the singleton map and the visible scene be modified.
    MeshGridIO::instance().setMeshMap(prepared.pickMap);
    m_importedGrid = prepared.grid;
    m_hasGrid = true;
    m_resultPlanUuid = !m_pendingResultPlanUuid.isEmpty()
        ? m_pendingResultPlanUuid : m_activePlanUuid;
    m_pendingResultPlanUuid.clear();
    markMeshResultFresh();
    m_sourceFileName = vtkPath;
    m_useImportedVtkForNextProjectSave = true;

    m_splitCacheSource = nullptr;
    m_splitCacheLine = nullptr;
    m_splitCacheNonLine = nullptr;
    m_preparedGrid = prepared.grid;
    m_preparedExteriorSurface = prepared.exteriorSurface;
    m_preparedDisplaySurface = prepared.displaySurface;
    m_preparedOriginalExterior = prepared.originalExterior;
    displayCurrentGrid();
    m_preparedGrid = nullptr;
    m_preparedExteriorSurface = nullptr;
    m_preparedDisplaySurface = nullptr;
    m_preparedOriginalExterior.reset();

    if (!prepared.error.isEmpty()) onShowLogMsg(QStringLiteral("[WARN]") + prepared.error);
    onShowLogMsg(QStringLiteral("[网格] 生成完成：%1 个节点，%2 个单元。")
        .arg(m_importedGrid->GetNumberOfPoints()).arg(m_importedGrid->GetNumberOfCells()));
    return true;
}

void MeshModuleController::restoreMeshActorsAfterTrial()
{
    if (!m_visualWidgetService) return;
    const auto restore = [this](const QString& key, TrialHiddenActor& state) {
        auto* current = vtkActor::SafeDownCast(m_visualWidgetService->getProp(key));
        if (state.actor && current == state.actor.GetPointer())
            current->SetVisibility(state.wasVisible);
        state.actor = nullptr;
    };
    restore(QStringLiteral("mesh.imported.surface"), m_trialHiddenSurface);
    restore(QStringLiteral("mesh.imported.line"), m_trialHiddenLine);
    restore(QStringLiteral("mesh.boundarylayer.internalEdges"), m_trialHiddenBoundary);
}

void MeshModuleController::hideMeshActorsForTrial()
{
    if (!m_visualWidgetService) return;
    const auto hide = [this](const QString& key, TrialHiddenActor& state) {
        auto* actor = vtkActor::SafeDownCast(m_visualWidgetService->getProp(key));
        // Do not overwrite the state when a second preview replaces a first preview.
        if (actor && (!state.actor || state.actor.GetPointer() != actor)) {
            state.actor = actor;
            state.wasVisible = actor->GetVisibility();
        }
        if (actor) actor->SetVisibility(false);
    };
    hide(QStringLiteral("mesh.imported.surface"), m_trialHiddenSurface);
    hide(QStringLiteral("mesh.imported.line"), m_trialHiddenLine);
    hide(QStringLiteral("mesh.boundarylayer.internalEdges"), m_trialHiddenBoundary);
}

void MeshModuleController::clearLocalTrialPreview()
{
    // Invalidate even in-flight previews, and restore the previously visible
    // final mesh only if the original VTK actors still belong to this scene.
    ++m_localTrialPreviewSerial;
    if (!m_visualWidgetService) return;
    m_visualWidgetService->removeProp(QStringLiteral("mesh.localTrial.preview"), false);
    restoreMeshActorsAfterTrial();
}

void MeshModuleController::restoreOfficialMeshDisplay()
{
    clearLocalTrialPreview();
    if (m_visualWidgetService) m_visualWidgetService->render();
}

MeshModuleController::LocalTrialPreviewResult
MeshModuleController::prepareLocalTrialPreview(const QString& vtkPath,
    quint64 requestSerial, quint64 projectGeneration)
{
    LocalTrialPreviewResult result;
    result.filePath = vtkPath;
    result.requestSerial = requestSerial;
    result.projectGeneration = projectGeneration;
    if (vtkPath.trimmed().isEmpty() || !QFileInfo::exists(vtkPath))
    {
        result.errMsg = QStringLiteral("预览网格文件不存在：%1").arg(vtkPath);
        return result;
    }

    QElapsedTimer timer;
    timer.start();
    // The preview does not need mesh groups or material tags. Avoid the full
    // MeshGridIO importer (which builds O(cells) pick maps) for this preview.
    auto reader = vtkSmartPointer<vtkUnstructuredGridReader>::New();
    const QByteArray fileBytes = vtkPath.toUtf8();
    reader->SetFileName(fileBytes.constData());
    if (!reader->IsFileUnstructuredGrid())
    {
        result.errMsg = QStringLiteral("局部预览不是有效的 VTK UnstructuredGrid 文件");
        return result;
    }
    reader->Update();
    vtkUnstructuredGrid* grid = reader->GetOutput();
    if (!grid || !grid->GetPoints() || grid->GetNumberOfCells() <= 0)
    {
        result.errMsg = QStringLiteral("局部预览网格为空或读取失败");
        return result;
    }
    result.volumeCells = grid->GetNumberOfCells();
    result.readMilliseconds = timer.restart();

    // A DataSetMapper on a tetrahedral volume may triangulate/render internal
    // faces and stall the GUI. Extract only the exterior on this worker thread.
    auto extractor = vtkSmartPointer<vtkDataSetSurfaceFilter>::New();
    extractor->SetInputData(grid);
    extractor->Update();
    if (!extractor->GetOutput() || extractor->GetOutput()->GetNumberOfCells() <= 0)
    {
        result.errMsg = QStringLiteral("无法提取局部网格的外表面");
        return result;
    }
    result.surface = vtkSmartPointer<vtkPolyData>::New();
    result.surface->ShallowCopy(extractor->GetOutput());
    result.surfaceFaces = result.surface->GetNumberOfCells();
    result.extractMilliseconds = timer.elapsed();
    return result;
}

void MeshModuleController::showLocalTrialMesh(const QString& vtkPath)
{
    if (!m_visualWidgetService) return;
    // This method is invoked from the mesh-finished callback on the GUI thread.
    // Never read a large VTK file, extract faces or render it synchronously here.
    const quint64 serial = ++m_localTrialPreviewSerial;
    const quint64 generation = m_projectGeneration;
    onShowLogMsg(QStringLiteral("[区域网格预览] 正在后台读取并提取外表面…"));
    m_localTrialPreviewWatcher.setFuture(QtConcurrent::run(
        &MeshModuleController::prepareLocalTrialPreview, vtkPath, serial, generation));
}

void MeshModuleController::onLocalTrialPreviewReady()
{
    const LocalTrialPreviewResult result = m_localTrialPreviewWatcher.result();
    if (result.requestSerial != m_localTrialPreviewSerial ||
        result.projectGeneration != m_projectGeneration ||
        !m_gridNode || !m_visualWidgetService)
        return;

    if (!result.surface || result.surfaceFaces <= 0)
    {
        onShowLogMsg(QStringLiteral("[区域网格预览][错误] ") +
            (result.errMsg.isEmpty() ? QStringLiteral("预览网格为空") : result.errMsg));
        return;
    }

    onShowLogMsg(QStringLiteral("[区域网格预览][耗时] 后台读取 %1 秒，外表面提取 %2 秒，体单元 %3，外表面 %4")
        .arg(result.readMilliseconds / 1000.0, 0, 'f', 2)
        .arg(result.extractMilliseconds / 1000.0, 0, 'f', 2)
        .arg(result.volumeCells).arg(result.surfaceFaces));
    QElapsedTimer displayTimer;
    displayTimer.start();
    auto actor = createSurfaceActor(result.surface);
    if (!actor) return;
    // Wireframe on hundreds of thousands of faces is itself expensive.
    const vtkIdType kWireframeFaceLimit = 200000;
    if (result.surfaceFaces > kWireframeFaceLimit)
        actor->GetProperty()->EdgeVisibilityOff();

    m_visualWidgetService->removeProp(QStringLiteral("mesh.localTrial.preview"), false);
    m_visualWidgetService->setGroupVisible(QStringLiteral("网格"), true, false);
    hideMeshActorsForTrial();
    m_visualWidgetService->addProp(QStringLiteral("mesh.localTrial.preview"), actor,
        QStringLiteral("网格"), QStringLiteral("所选区域预览"), true, true);
    // Some visual backends reapply group visibility during addProp(). Enforce
    // exclusive preview visibility once more after insertion.
    hideMeshActorsForTrial();
    m_visualWidgetService->render();
    onShowLogMsg(QStringLiteral("[区域网格预览][耗时] GUI Actor/显示：%1 秒")
        .arg(displayTimer.elapsed() / 1000.0, 0, 'f', 2));
    onShowLogMsg(QStringLiteral("[区域网格预览] 已显示 %1 个体单元的外表面（%2 个面），正式网格结果未被替换。")
        .arg(result.volumeCells).arg(result.surfaceFaces));
}

MshPickMap MeshModuleController::mshPickMapSolid()
{
	// 仅保留兼容旧页面的出口；不再在这里生成/修正边界规则。
	// 规则统一在 MeshGridIO::normalizePhysicalTagSets() 中完成。
	return MeshGridIO::instance().getMeshMap();
}

QString MeshModuleController::matypePhysicalName(int matype, int dim) const
{
    return MeshGridIO::instance().getMeshMapRef().physicalName(matype, dim);
}

void MeshModuleController::setMshPickMapSolid(const MshPickMap& pickMap)
{
	// 统一入口交给 MeshGridIO::setMeshMap() 规整，Controller 不再维护第二套边界规则。
	MeshGridIO::instance().setMeshMap(pickMap);
    // Groups change solver export metadata, not mesh cell identity or CAD binding.
    if (m_importedGrid && m_importedGrid->GetNumberOfCells() > 0)
    {
        QJsonObject state = geometryBindingState();
        state[QStringLiteral("group_revision")] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        PublicVariables::instance().set(QStringLiteral("mesh.geometry.bindings"),
                                        state.toVariantMap(), "mesh");
    }
    refreshMeshUiState();
}

void MeshModuleController::onExportGrid()
{
    if (!m_importedGrid || m_importedGrid->GetNumberOfCells() <= 0)
    {
        QMessageBox::warning(nullptr, QStringLiteral("无可导出的网格"), QStringLiteral("请先生成或导入网格。"));
        return;
    }
    if (m_meshResultStale)
    {
        QMessageBox::warning(nullptr, QStringLiteral("网格需要重新生成"),
            m_meshResultStaleReason.isEmpty()
                ? QStringLiteral("局部控制或边界层参数已修改。当前显示网格仅作参考，请重新生成后再导出。")
                : QStringLiteral("%1\n\n当前显示网格仅作参考，请重新生成后再导出。")
                    .arg(m_meshResultStaleReason));
        return;
    }

    // Export from the authoritative VTK grid, not from an optional/stale
    // source .msh snapshot. Every importer feeds the same exporter contract.
    const QString foamFormat = QStringLiteral("OpenFOAM polyMesh (目录)");
    const QString gmshFormat = QStringLiteral("Gmsh MSH (*.msh)");
    const QString vtkFormat  = QStringLiteral("VTK Legacy (*.vtk)");
    const QString vtuFormat  = QStringLiteral("VTK XML (*.vtu)");
    const QString fluentFormat = QStringLiteral("Fluent MSH (*.msh)");
    const QString ensightFormat = QStringLiteral("EnSight Gold (*.case + *.geo)");
    bool accepted = false;
    const QString format = QInputDialog::getItem(nullptr, QStringLiteral("导出网格"),
        QStringLiteral("文件格式"),
        {foamFormat, gmshFormat, vtkFormat, vtuFormat, fluentFormat, ensightFormat},
        0, false, &accepted);
    if (!accepted) return;

    const QString project = PublicVariables::instance()
        .get(PublicConstants::kProjectDirectoryKey).toString();
    const QString outputDir = QDir(project).exists() ? project : QDir::homePath();
    const MshPickMap& pickMap = MeshGridIO::instance().getMeshMapRef();
    MeshGridIO& io = MeshGridIO::instance();
    QString error;
    QString outputPath;
    bool success = false;

    if (format == foamFormat)
    {
        const QString baseDir = QFileDialog::getExistingDirectory(nullptr,
            QStringLiteral("选择 OpenFOAM Case（或 constant/polyMesh）目录"), outputDir);
        if (baseDir.isEmpty()) return;
        const QDir selected(baseDir);
        if (selected.dirName().compare(QStringLiteral("polyMesh"), Qt::CaseInsensitive) == 0)
            outputPath = selected.absolutePath();
        else if (selected.dirName().compare(QStringLiteral("constant"), Qt::CaseInsensitive) == 0)
            outputPath = selected.filePath(QStringLiteral("polyMesh"));
        else
            outputPath = selected.filePath(QStringLiteral("constant/polyMesh"));
        success = io.exportOpenFoamPolyMesh(outputPath, m_importedGrid, pickMap, &error);
    }
    else
    {
        const QString suffix = format == vtkFormat ? QStringLiteral(".vtk")
            : format == vtuFormat ? QStringLiteral(".vtu")
            : format == ensightFormat ? QStringLiteral(".case") : QStringLiteral(".msh");
        const QString title = QStringLiteral("导出 %1").arg(format.section(QLatin1Char(' '), 0, 0));
        outputPath = QFileDialog::getSaveFileName(nullptr, title,
            QDir(outputDir).filePath(QStringLiteral("mesh") + suffix),
            format == vtkFormat ? QStringLiteral("VTK Legacy (*.vtk)")
            : format == vtuFormat ? QStringLiteral("VTK XML (*.vtu)")
            : format == ensightFormat ? QStringLiteral("EnSight Gold (*.case)")
            : QStringLiteral("MSH 网格 (*.msh)"));
        if (outputPath.isEmpty()) return;
        if (!outputPath.endsWith(suffix, Qt::CaseInsensitive)) outputPath += suffix;
        if (format == gmshFormat)
            success = io.exportGmshMsh(outputPath, m_importedGrid, pickMap, &error);
        else if (format == fluentFormat)
            success = io.exportFluentMsh(outputPath, m_importedGrid, pickMap, &error);
        else if (format == ensightFormat)
            success = io.exportEnsightGold(outputPath, m_importedGrid, pickMap, &error);
        else if (format == vtkFormat || format == vtuFormat)
        {
            QTemporaryFile staged(QDir(QFileInfo(outputPath).absolutePath())
                .filePath(QStringLiteral(".mesh-export-XXXXXX") + suffix));
            if (staged.open())
            {
                staged.close();
                if (format == vtkFormat)
                {
                    auto writer = vtkSmartPointer<vtkUnstructuredGridWriter>::New();
                    writer->SetFileName(staged.fileName().toUtf8().constData());
                    writer->SetInputData(m_importedGrid);
                    writer->SetFileTypeToBinary();
                    success = writer->Write() != 0;
                }
                else
                {
                    auto writer = vtkSmartPointer<vtkXMLUnstructuredGridWriter>::New();
                    writer->SetFileName(staged.fileName().toUtf8().constData());
                    writer->SetInputData(m_importedGrid);
                    writer->SetDataModeToBinary();
                    success = writer->Write() != 0;
                }
                if (success)
                    success = copyFileAtomically(staged.fileName(), outputPath);
            }
            if (!success) error = QStringLiteral("无法写入 VTK 网格文件：%1").arg(outputPath);
        }
    }

    if (!success)
    {
        const QString message = error.isEmpty() ? QStringLiteral("导出失败，请检查网格数据与目标路径。") : error;
        onShowLogMsg(QStringLiteral("[ERROR][网格导出] ") + message);
        QMessageBox::warning(nullptr, QStringLiteral("导出失败"), message);
        return;
    }
    onShowLogMsg(QStringLiteral("[网格导出] %1：%2").arg(format, outputPath));
}

void MeshModuleController::onClearGrid(bool isClearGridDirect)
{
	if (!m_visualWidgetService) return;

	if (!isClearGridDirect)
	{
		auto ret = QMessageBox::question(nullptr, "提示", "是否清除网格数据？", QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
		if (ret != QMessageBox::Yes) return;
	}

	GmshRuntime::Exclusive runtime(false);
	if (!runtime.acquired())
	{
		onShowLogMsg(QStringLiteral("[提示] 当前正在生成或处理网格，暂不能清除当前结果。"));
		return;
	}

	static const QString kMeshSurfId = QString("mesh.imported.surface");
	static const QString kMeshLineId = QString("mesh.imported.line");
	static const QString kBoundaryLayerEdgeId = QStringLiteral("mesh.boundarylayer.internalEdges");

	endInteractiveTagPick();
	// The isolated preview owns temporary visibility; clear it first.
	clearLocalTrialPreview();
	// 移除画面网格Actor，几何不受影响
	m_visualWidgetService->removeProp(kMeshSurfId, true);
	m_visualWidgetService->removeProp(kMeshLineId, true);
	m_visualWidgetService->removeProp(kBoundaryLayerEdgeId, true);
	m_visualWidgetService->removeProp(QStringLiteral("mesh.localTrial.preview"), true);
	m_visualWidgetService->removeProp(QStringLiteral("corrosion.tag.highlight"), true);

	// 仅清空Gmsh网格单元，保留导入的OCC几何，下次可直接重划分
	try
	{
		if (gmsh::isInitialized())
		{
			onShowLogMsg("开始清空Gmsh网格数据...");
			gmsh::model::mesh::clear();
		}
	}
	catch (...) {}

	// 保证几何可见
	m_visualWidgetService->setGroupVisible("Geometry", true, false);
	m_visualWidgetService->render();

	// 清除网格对象与所有派生状态，避免 UI 仍把已删除网格当作有效结果。
	m_pendingMeshSettingsReason.clear();
    PublicVariables::instance().set(QStringLiteral("mesh.settings.pending"), false, "mesh");
	m_importedGrid = nullptr;
	m_hasGrid = false;
	m_resultPlanUuid.clear();
	m_pendingResultPlanUuid.clear();
	m_meshResultStale = false;
	m_meshResultStaleReason.clear();
    m_cadVolumeDeviationPercent = -1.0;
    m_cadVolumeDeviationSolid = 0;
	PublicVariables::instance().set(QStringLiteral("mesh.result.stale"), false, "mesh");
	PublicVariables::instance().set(QStringLiteral("mesh.result.stale.reason"), QString(), "mesh");
	m_sourceFileName.clear();
	m_useImportedVtkForNextProjectSave = false;
	m_splitCacheSource = nullptr;
	m_splitCacheLine = nullptr;
	m_splitCacheNonLine = nullptr;
	m_previewGrid = nullptr;
	m_previewSurfaceGrid = nullptr;
	m_previewLineGrid = nullptr;
	MeshGridIO::instance().setMeshMap(MshPickMap{});
	setMeshResultNodesEnabled(m_gridNode, false);

	onShowLogMsg("网格数据已清空");
	refreshMeshUiState();
}

void MeshModuleController::onMeshGlobalBindCon(MeshGlobalMeshingWidget* w)
{
	m_globalMeshingWidget = w;
    connect(w, &QObject::destroyed, this, [this, w] {
        if (m_globalMeshingWidget == w) m_globalMeshingWidget = nullptr;
    });
	connect(w, &MeshGlobalMeshingWidget::logMessage, this, &MeshModuleController::onShowLogMsg);
	connect(w, &MeshGlobalMeshingWidget::sigLoadingStart, this, &MeshModuleController::startLoadingTip);
	connect(w, &MeshGlobalMeshingWidget::sigLoadingStop, this, &MeshModuleController::stopLoadingTip);
}

void MeshModuleController::onMeshSingleBindCon(MeshSingleMeshingWidget* w)
{
	m_singleMeshingWidget = w;
    connect(w, &QObject::destroyed, this, [this, w] {
        if (m_singleMeshingWidget == w) m_singleMeshingWidget = nullptr;
    });
	connect(w, &MeshSingleMeshingWidget::logMessage, this, &MeshModuleController::onShowLogMsg);
	connect(w, &MeshSingleMeshingWidget::sigLoadingStart, this, &MeshModuleController::startLoadingTip);
	connect(w, &MeshSingleMeshingWidget::sigLoadingStop, this, &MeshModuleController::stopLoadingTip);
}

void MeshModuleController::onSmeshPartitionBindCon(MeshSmeshPartitionWidget* w)
{
	m_smeshPartitionWidget = w;
    connect(w, &QObject::destroyed, this, [this, w] {
        if (m_smeshPartitionWidget == w) m_smeshPartitionWidget = nullptr;
    });
	connect(w, &MeshSmeshPartitionWidget::logMessage, this, &MeshModuleController::onShowLogMsg);
}

void MeshModuleController::onSmeshSweepBindCon(MeshSmeshSweepWidget* w)
{
	m_smeshSweepWidget = w;
    connect(w, &QObject::destroyed, this, [this, w] {
        if (m_smeshSweepWidget == w) m_smeshSweepWidget = nullptr;
    });
	connect(w, &MeshSmeshSweepWidget::logMessage, this, &MeshModuleController::onShowLogMsg);
	connect(w, &MeshSmeshSweepWidget::sigLoadingStart, this, &MeshModuleController::startLoadingTip);
	connect(w, &MeshSmeshSweepWidget::sigLoadingStop, this, &MeshModuleController::stopLoadingTip);
}

void MeshModuleController::onMeshQualityBindCon(MeshQualityCheckWidget* w)
{
	connect(w, &MeshQualityCheckWidget::logMessage, this, &MeshModuleController::onShowLogMsg);
	connect(w, &MeshQualityCheckWidget::sigLoadingStart, this, &MeshModuleController::startLoadingTip);
	connect(w, &MeshQualityCheckWidget::sigLoadingStop, this, &MeshModuleController::stopLoadingTip);
}

bool MeshModuleController::selectBaseMeshEngine(int engine)
{
    if (!m_gridNode || m_isGridLoading || GmshRuntime::isBusy()) return false;
    auto* page = baseMeshingPage();
    if (!page || !page->selectBaseEngine(engine)) return false;
    refreshMeshUiState();
    return true;
}

MeshGlobalMeshingWidget* MeshModuleController::baseMeshingPage() const
{
    if (m_globalMeshingWidget) return m_globalMeshingWidget;
    // Meshing worker is intentionally not attached to any user-facing SubMesh.
    return nullptr;
}

void MeshModuleController::attachBaseMeshingPage(MeshGlobalMeshingWidget* page, bool newProject)
{
    if (!m_gridNode || !page) return;
    // The old global page is retained only as the meshing worker/controller.
    // Never expose it as Mesh 1: Mesh 1 and Mesh N must be the SAME SubMesh page.
    if (auto* owner = dynamic_cast<QWidget*>(m_gridNode->getPage())) {
        page->setParent(owner);
        page->hide();
    }
    for (int i = 0; i < m_gridNode->childCount(); ++i)
        if (auto* existing = dynamic_cast<ProjectNode*>(m_gridNode->child(i)))
            if (existing->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshTet") &&
                existing->text(0).trimmed() == QStringLiteral("网格 1"))
                return;
    const QString meshUuid = m_gridNode->data(0, ProjectNode::RoleUuid).toString();
    const auto legacyScope = MeshSmeshWorkflowState::defaultTetScopeForPlan(meshUuid);
    const QString uuid = QUuid::createUuid().toString();
    MeshSmeshWorkflowState::TetTask task;
    task.planUuid = meshUuid;
    task.taskUuid = uuid;
    task.title = QStringLiteral("网格 1");
    task.sizingScope = newProject ? 1 : 0; // Preserve legacy surface inheritance on load.
    task.allVolumes = newProject || legacyScope.all;
    if (!task.allVolumes) task.volumeUiIds = legacyScope.volumeUiIds;
    auto valueOr = [](const QString& key, const QVariant& fallback) {
        const auto value = PublicVariables::instance().get(key);
        return value.isValid() ? value : fallback;
    };
    task.targetSize = valueOr(QStringLiteral("mesh.global.lenMax"), 5.0).toDouble() *
                      valueOr(QStringLiteral("mesh.global.sizeFactor"), 1.0).toDouble();
    task.fineness = valueOr(QStringLiteral("mesh.smesh.netgen.fineness"), 2).toInt();
    task.surfaceCurvature = 1;
    task.optimize = valueOr(QStringLiteral("mesh.smesh.netgen.optimize"), true).toBool() ? 1 : 0;
    task.automaticMinSize = valueOr(QStringLiteral("mesh.smesh.netgen.automaticMinSize"), true).toBool() ? 1 : 0;
    task.manualMinSize = valueOr(QStringLiteral("mesh.global.lenMin"), 0.5).toDouble();
    if (task.fineness == 5) {
        task.growthRate = valueOr(QStringLiteral("mesh.smesh.netgen.growthRate"), 0.3).toDouble();
        task.nbSegPerEdge = valueOr(QStringLiteral("mesh.smesh.netgen.nbSegPerEdge"), 1.0).toDouble();
        task.nbSegPerRadius = valueOr(QStringLiteral("mesh.smesh.netgen.nbSegPerRadius"), 2.0).toDouble();
    }
    MeshSmeshWorkflowState::upsertTetTask(task);
    auto* submeshPage = new MeshSmeshTetWidget();
    submeshPage->setOperation(meshUuid, uuid);
    auto* node = new ProjectNode(task.title, uuid, static_cast<BasePage*>(submeshPage));
    applyMeshTreeNodePolicy(node, QStringLiteral("SmeshTet"));
    node->setText(0, task.title);
    m_gridNode->insertChild(0, node); // Mesh 1 must precede Mesh 2 even in old projects.
    m_gridNode->setExpanded(true);
}

QVariantMap MeshModuleController::subMeshOccupancyForPlan(const QString& planUuid,
                                                        const QString& excludedTaskUuid) const
{
    QVariantMap owners;
    if (!m_gridNode || planUuid != m_gridNode->data(0, ProjectNode::RoleUuid).toString())
        return owners;

    // Only the nodes that actually exist in the project tree may own domains.
    // Historical task records are not ownership (deleted/converted nodes can
    // leave stale records in mesh.smesh.tet.tasks).
    QHash<QString, QString> liveTetTitles;
    bool liveSweep = false;
    for (int i = 0; i < m_gridNode->childCount(); ++i) {
        auto* node = dynamic_cast<ProjectNode*>(m_gridNode->child(i));
        if (!node) continue;
        const QString kind = node->data(0, ProjectNode::RoleKind).toString();
        if (kind == QStringLiteral("SmeshTet"))
            liveTetTitles.insert(node->data(0, ProjectNode::RoleUuid).toString(), node->text(0));
        else if (kind == QStringLiteral("SmeshSweep"))
            liveSweep = true;
    }
    for (const auto& task : MeshSmeshWorkflowState::tetTasksForPlan(planUuid)) {
        if (task.taskUuid == excludedTaskUuid ||
            !liveTetTitles.contains(task.taskUuid)) continue;
        const QString title = liveTetTitles.value(task.taskUuid);
        if (task.allVolumes) {
            owners.insert(QStringLiteral("__catch_all_owner__"), title);
            continue;
        }
        for (int id : task.volumeUiIds)
            if (id > 0) owners.insert(QString::number(id), title);
    }
    if (liveSweep) {
        for (const auto& sweep : MeshSmeshWorkflowState::sweepTasksForPlan(planUuid))
            if (!sweep.partitionRegion && sweep.objectId > 0)
                owners.insert(QString::number(sweep.objectId), QStringLiteral("扫掠网格"));
    }
    return owners;
}

void MeshModuleController::requestStopCurrentMesh()
{
    auto* base = baseMeshingPage();
    if (base) base->requestStopMesh();
}

void MeshModuleController::onMeshGlobal()
{
    if (!m_gridNode) return;
    setActiveMeshPlan(m_gridNode);
    // "总网格设置" must open the Mesh root, not silently jump into Mesh 1.
    if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
        pm->setCurrentItem(m_gridNode);
}

void MeshModuleController::onMeshSingle()
{
	if (!m_gridNode) return;
	if (m_isGridLoading || GmshRuntime::isBusy())
	{
		QMessageBox::information(nullptr, tr("局部网格预览"), tr("当前正在生成或处理网格，请稍候。"));
		return;
	}

	// Legacy compatibility only: this dialog is no longer exposed in the normal
	// Ribbon/product flow. Keep the event path so old integrations do not break.
	// It does not create a project-tree task or replace the authoritative result.
	QDialog dialog;
	dialog.setWindowTitle(tr("局部网格预览"));
	dialog.resize(560, 720);
	auto* layout = new QVBoxLayout(&dialog);
	layout->setContentsMargins(0, 0, 0, 0);
	auto* w = new MeshSingleMeshingWidget(&dialog);
	w->setMeshTaskIdentity(QStringLiteral("MeshRoot"),
		m_gridNode->data(0, ProjectNode::RoleUuid).toString(), QStringLiteral("网格"));
	w->setPreviewOnly(true);
	onMeshSingleBindCon(w);
	layout->addWidget(w);
	w->beforeLoad();
	dialog.exec();
	w->beforeUnload();
	m_singleMeshingWidget = nullptr;
}

void MeshModuleController::onMeshMixed()
{
	// Legacy V8.8 action/event compatibility. "Mixed" is no longer a separate
	// plan; adding a Sweep method to the current Mesh naturally creates a mixed mesh.
	onMeshGlobal();
}

void MeshModuleController::onGenerateActivePlan()
{
	generateCurrentMeshConfiguration();
}

void MeshModuleController::generateCurrentMeshConfiguration()
{
	const MeshPlanDescriptor cfg = activeMeshPlanDescriptor();
	if (!cfg.isValid())
	{
		QMessageBox::information(nullptr, tr("生成网格"), tr("请先打开“网格”并完成基础网格设置。"));
		return;
	}
	if (m_isGridLoading || GmshRuntime::isBusy())
	{
		QMessageBox::information(nullptr, tr("生成网格"), tr("当前正在生成或处理网格，请稍候。"));
		return;
	}

    if (auto* overview = dynamic_cast<MeshOverviewPage*>(m_gridNode->getPage()))
        if (!overview->commitScope()) return;
	clearLocalTrialPreview();
    const QString rootUuid = m_gridNode->data(0, ProjectNode::RoleUuid).toString();
    // Commit edits from every open scoped NETGEN page before collecting tasks.
    // Otherwise clicking Mesh -> Generate could use yesterday's saved settings.
    if (cfg.engine == MeshEngine::Smesh && m_gridNode)
        for (int i = 0; i < m_gridNode->childCount(); ++i) {
            auto* node = dynamic_cast<ProjectNode*>(m_gridNode->child(i));
            if (!node || node->data(0, ProjectNode::RoleKind).toString() != QStringLiteral("SmeshTet"))
                continue;
            if (auto* page = dynamic_cast<MeshSmeshTetWidget*>(node->getPage()))
                if (!page->commitSettings()) return;
        }
    bool hasLiveSweep = false;
    if (m_gridNode) for (int i = 0; i < m_gridNode->childCount(); ++i)
        if (auto* node = dynamic_cast<ProjectNode*>(m_gridNode->child(i)))
            if (node->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshSweep"))
                hasLiveSweep = true;
    const bool hasSweepMethods = cfg.engine == MeshEngine::Smesh && hasLiveSweep &&
        !MeshSmeshWorkflowState::sweepTasksForPlan(rootUuid).isEmpty();

    // A new/partially saved project can have a valid CAD scope but no actual
    // Tet task. Create an editable default task on first Generate rather than
    // silently doing nothing or claiming that the geometry was not loaded.
    if (cfg.engine == MeshEngine::Smesh && !hasLiveSweep) {
        bool hasTet = false;
        for (int i = 0; i < m_gridNode->childCount(); ++i)
            if (auto* child = dynamic_cast<ProjectNode*>(m_gridNode->child(i)))
                if (child->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshTet")) {
                    hasTet = true;
                    break;
                }
        if (!hasTet && m_globalMeshingWidget)
            attachBaseMeshingPage(m_globalMeshingWidget, true);
    }

    // Every child is the same SubMesh model. There is no implicit "global"
    // Tet pass: all regions come from SmeshTet nodes, including Mesh 1.
    if (cfg.engine == MeshEngine::Smesh && !hasSweepMethods)
    {
        if (!m_globalMeshingWidget) m_globalMeshingWidget = baseMeshingPage();
        if (!m_globalMeshingWidget) {
            QMessageBox::warning(nullptr, tr("网格生成"), tr("SMESH 工作器未初始化。"));
            return;
        }
        auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
        if (!geo) return;
        QSet<int> present;
        for (const auto& binding : geo->entityBindings(3)) {
            const int id = binding.toObject().value(QStringLiteral("id")).toInt();
            if (id > 0) present.insert(id);
        }
        const auto parentScope = MeshSmeshWorkflowState::mainGeometryScopeForPlan(rootUuid);
        QSet<int> known;
        if (parentScope.all) known = present;
        else for (int id : parentScope.volumeUiIds) {
            if (!present.contains(id)) {
                QMessageBox::warning(nullptr, tr("网格作用范围"),
                    tr("总 Mesh 关联的实体 %1 已不存在，请重新选择主几何。").arg(id));
                return;
            }
            known.insert(id);
        }
        if (known.isEmpty()) {
            QMessageBox::warning(nullptr, tr("网格作用范围"), tr("当前网格尚未关联有效实体。"));
            return;
        }
        QSet<QString> liveNodes;
        for (int i = 0; i < m_gridNode->childCount(); ++i)
            if (auto* node = dynamic_cast<ProjectNode*>(m_gridNode->child(i)))
                if (node->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshTet"))
                    liveNodes.insert(node->data(0, ProjectNode::RoleUuid).toString());
        QVector<MeshSmeshWorkflowState::TetTask> configuredTasks;
        for (auto task : MeshSmeshWorkflowState::tetTasksForPlan(rootUuid)) {
            if (!liveNodes.contains(task.taskUuid)) continue;
            configuredTasks.push_back(task);
        }
        if (configuredTasks.size() != liveNodes.size()) {
            QMessageBox::warning(nullptr, tr("网格生成"), tr("网格任务与几何作用域未能对应，请打开“网格 1”核对实体选择。"));
            return;
        }
        const auto resolved=MeshSmeshWorkflowState::resolveTetTasks(configuredTasks,known);
        if(!resolved.error.isEmpty()) {
            QMessageBox::warning(nullptr,tr("网格区域冲突"),resolved.error);return;
        }
        const auto& tasks=resolved.tasks;
        if (tasks.isEmpty()) {
            QMessageBox::information(nullptr, tr("网格生成"), tr("当前没有需要划分的实体。"));
            return;
        }
        m_globalMeshingWidget->generateBaseMeshForTetTasks(tasks, false);
        return;
    }
    if (hasSweepMethods)
	{
        // The sweep worker resolves Main Shape CAD IDs and passes the selected
        // native Solid indices through the additive scoped Bridge entry point.
		onSmeshSweep();
		if (auto* node = findDirectChildByKind(m_gridNode, QStringLiteral("SmeshSweep")))
		{
			if (auto* page = dynamic_cast<MeshSmeshSweepWidget*>(node->getPage()))
			{
				if (!m_globalMeshingWidget)
					m_globalMeshingWidget = baseMeshingPage();
				if (m_globalMeshingWidget)
					page->setBaseVolumeSize(m_globalMeshingWidget->baseVolumeSize());
				page->generateMesh();
				return;
			}
		}
		QMessageBox::warning(nullptr, tr("生成网格"), tr("扫掠设置暂时无法读取，请重新打开“扫掠”后再试。"));
		return;
	}

	if (!m_globalMeshingWidget && m_gridNode)
		m_globalMeshingWidget = baseMeshingPage();
	if (!m_globalMeshingWidget)
	{
		QMessageBox::warning(nullptr, tr("生成网格"), tr("网格设置页面暂时不可用，请重新打开工程后再试。"));
		return;
	}
	m_globalMeshingWidget->generateBaseMesh();
}

void MeshModuleController::generateSmeshTetPreview(const QString& planUuid, const QString& taskUuid)
{
    generateSmeshTetTask(planUuid, taskUuid, true);
}

void MeshModuleController::generateSmeshTetCurrent(const QString& planUuid, const QString& taskUuid)
{
    generateSmeshTetTask(planUuid, taskUuid, false);
}

void MeshModuleController::generateSmeshTetTask(const QString& planUuid, const QString& taskUuid,
                                                bool isolatedTrial)
{
    if (!m_gridNode || planUuid != m_gridNode->data(0, ProjectNode::RoleUuid).toString()) return;
    if (auto* overview = dynamic_cast<MeshOverviewPage*>(m_gridNode->getPage()))
        if (!overview->commitScope()) return;
    if (m_isGridLoading || GmshRuntime::isBusy()) {
        QMessageBox::information(nullptr, tr("分域网格"), tr("当前网格任务尚未结束。"));
        return;
    }
    bool hasLiveSweep = false;
    for (int i = 0; i < m_gridNode->childCount(); ++i)
        if (auto* node = dynamic_cast<ProjectNode*>(m_gridNode->child(i)))
            if (node->data(0, ProjectNode::RoleKind).toString() == QStringLiteral("SmeshSweep"))
                hasLiveSweep = true;
    if (hasLiveSweep && !MeshSmeshWorkflowState::sweepTasksForPlan(planUuid).isEmpty()) {
        QMessageBox::information(nullptr, tr("分域网格"),
            tr("当前方案包含扫掠。为保证扫掠与四面体的共享接口，请从网格根节点统一生成。"));
        return;
    }
    const auto cfg = activeMeshPlanDescriptor();
    if (cfg.engine != MeshEngine::Smesh) return;
    const auto layers=MeshBoundaryLayerSettings::load();
    if(!isolatedTrial&&layers.enabled&&layers.dimension==3&&(layers.planUuid.isEmpty()||layers.planUuid==planUuid)) {
        QMessageBox::information(nullptr,tr("边界层生成"),
            tr("边界层需要在体填充前统一准备共享端面。请从网格总节点生成；本节点可独立试划分。"));
        return;
    }
    QVector<MeshSmeshWorkflowState::TetTask> tasks;
    const auto allTasks = MeshSmeshWorkflowState::tetTasksForPlan(planUuid);
    for (auto task : allTasks) if (task.taskUuid == taskUuid) {
        if (task.allVolumes) {
            auto* geo = ServiceRegistry::instance().getService<PreProcessingService>();
            if (!geo) return;
            const QVariantMap occupied = subMeshOccupancyForPlan(planUuid, taskUuid);
            const auto scope = MeshSmeshWorkflowState::mainGeometryScopeForPlan(planUuid);
            QSet<int> allowed;
            if (!scope.all)
                for (int id : scope.volumeUiIds) allowed.insert(id);
            for (const auto& binding : geo->entityBindings(3)) {
                const int id = binding.toObject().value(QStringLiteral("id")).toInt();
                if (id > 0 && (scope.all || allowed.contains(id)) && !occupied.contains(QString::number(id)))
                    task.volumeUiIds.push_back(id);
            }
            std::sort(task.volumeUiIds.begin(), task.volumeUiIds.end());
        }
        const auto mainScope = MeshSmeshWorkflowState::mainGeometryScopeForPlan(planUuid);
        if (!mainScope.all) {
            QSet<int> allowed;
            for (int id : mainScope.volumeUiIds) allowed.insert(id);
            for (int id : task.volumeUiIds)
                if (!allowed.contains(id)) {
                    QMessageBox::warning(nullptr, tr("网格作用范围"),
                        tr("实体 %1 不属于总 Mesh 主几何，请调整此 SubMesh 的作用域。").arg(id));
                    return;
                }
        }
        if (!task.volumeUiIds.isEmpty()) tasks.push_back(task);
        break;
    }
    if (tasks.isEmpty()) {
        QMessageBox::warning(nullptr, tr("分域网格"), tr("请先为当前 SubMesh 选择有效实体。"));
        return;
    }
    if (!m_globalMeshingWidget)
        m_globalMeshingWidget = baseMeshingPage();
    if (!m_globalMeshingWidget) return;
    // Trials are stateless and have their own output directory.
    // Official incremental batches reuse the parent native session and are
    // displayed as incomplete until all Main Shape domains are computed.
    if (isolatedTrial)
        m_globalMeshingWidget->generateBaseMeshForTetTasks(tasks, true);
    else
        m_globalMeshingWidget->generateBaseMeshForTetIncremental(tasks);
}

void MeshModuleController::quickCheckBoundaryLayerForPlan(const QString& planUuid)
{
    if (!m_gridNode || planUuid.trimmed().isEmpty()) return;
    const QString rootUuid = m_gridNode->data(0, ProjectNode::RoleUuid).toString();
    if (rootUuid != planUuid.trimmed())
    {
        QMessageBox::information(nullptr, tr("快速检查"), tr("当前边界层不属于正在编辑的网格。"));
        return;
    }
    if (m_isGridLoading || GmshRuntime::isBusy())
    {
        QMessageBox::information(nullptr, tr("快速检查"), tr("当前正在生成或处理网格，请稍候。"));
        return;
    }
    auto* node = findDirectChildByKind(m_gridNode, QStringLiteral("SmeshSweep"));
    auto* page = node ? dynamic_cast<MeshSmeshSweepWidget*>(node->getPage()) : nullptr;
    if (!page || MeshSmeshWorkflowState::sweepTasksForPlan(rootUuid).isEmpty())
    {
        QMessageBox::information(nullptr, tr("快速检查"),
            tr("当前没有扫掠任务。纯 Tet 边界层暂时仍需完整生成；有 Sweep 时可只检查相关邻域。"));
        return;
    }
    if (!m_smeshSweepWidget) onSmeshSweepBindCon(page);
    page->setMeshPlanIdentity(rootUuid, QStringLiteral("网格"));
    if (!m_globalMeshingWidget)
        m_globalMeshingWidget = baseMeshingPage();
    if (m_globalMeshingWidget) page->setBaseVolumeSize(m_globalMeshingWidget->baseVolumeSize());
    clearLocalTrialPreview();
    page->quickCheckBoundaryLayer();
}

void MeshModuleController::onSmeshPartition()
{
	if (!m_gridNode) return;
	const MeshPlanDescriptor cfg = activeMeshPlanDescriptor();
	if (!cfg.supports(MeshCapability::Partition))
	{
		QMessageBox::information(nullptr, tr("扫掠分块"),
			tr("当前基础方法不支持扫掠分块，请先在“网格设置”中改用“自动体网格”。"));
		return;
	}

	if (auto* existed = findDirectChildByKind(m_gridNode, QStringLiteral("SmeshPartition")))
	{
		if (auto* page = dynamic_cast<MeshSmeshPartitionWidget*>(existed->getPage()))
		{
			if (!m_smeshPartitionWidget) onSmeshPartitionBindCon(page);
			page->setMeshPlanIdentity(m_gridNode->data(0, ProjectNode::RoleUuid).toString(), QStringLiteral("网格"));
		}
		if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>()) pm->setCurrentItem(existed);
		return;
	}

	auto* w = new MeshSmeshPartitionWidget();
	w->setMeshPlanIdentity(m_gridNode->data(0, ProjectNode::RoleUuid).toString(), QStringLiteral("网格"));
	onSmeshPartitionBindCon(w);
	auto* node = new ProjectNode(QStringLiteral("扫掠分块"), QUuid::createUuid().toString(), static_cast<BasePage*>(w));
	applyMeshTreeNodePolicy(node, QStringLiteral("SmeshPartition"));
	insertMeshNodeOrdered(m_gridNode, node, meshRootOrder);
	m_gridNode->setExpanded(true);
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>()) pm->setCurrentItem(node);
}

void MeshModuleController::onSmeshSweep()
{
	if (!m_gridNode) return;
	const MeshPlanDescriptor cfg = activeMeshPlanDescriptor();
	if (!cfg.supports(MeshCapability::Sweep))
	{
		QMessageBox::information(nullptr, tr("扫掠"),
			tr("当前基础方法不支持扫掠，请先在“网格设置”中改用“自动体网格”。"));
		return;
	}

	if (auto* existed = findDirectChildByKind(m_gridNode, QStringLiteral("SmeshSweep")))
	{
		if (auto* page = dynamic_cast<MeshSmeshSweepWidget*>(existed->getPage()))
		{
			if (!m_smeshSweepWidget) onSmeshSweepBindCon(page);
			page->setMeshPlanIdentity(m_gridNode->data(0, ProjectNode::RoleUuid).toString(), QStringLiteral("网格"));
			if (!m_globalMeshingWidget) m_globalMeshingWidget = baseMeshingPage();
			if (m_globalMeshingWidget) page->setBaseVolumeSize(m_globalMeshingWidget->baseVolumeSize());
		}
		if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>()) pm->setCurrentItem(existed);
		return;
	}

    MeshSmeshWorkflowState::setExplicitRegionSelection(
        m_gridNode->data(0, ProjectNode::RoleUuid).toString(), true);
	auto* w = new MeshSmeshSweepWidget();
	w->setMeshPlanIdentity(m_gridNode->data(0, ProjectNode::RoleUuid).toString(), QStringLiteral("网格"));
	if (!m_globalMeshingWidget) m_globalMeshingWidget = baseMeshingPage();
	if (m_globalMeshingWidget) w->setBaseVolumeSize(m_globalMeshingWidget->baseVolumeSize());
	onSmeshSweepBindCon(w);
	auto* node = new ProjectNode(QStringLiteral("扫掠"), QUuid::createUuid().toString(), static_cast<BasePage*>(w));
	applyMeshTreeNodePolicy(node, QStringLiteral("SmeshSweep"));
	insertMeshNodeOrdered(m_gridNode, node, meshRootOrder);
	m_gridNode->setExpanded(true);
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>()) pm->setCurrentItem(node);
}

void MeshModuleController::onSmeshTet()
{
    if (!m_gridNode) return;
    if (m_isGridLoading || GmshRuntime::isBusy())
    {
        QMessageBox::information(nullptr, tr("添加网格"), tr("当前正在生成网格，请完成或终止当前任务后再添加。"));
        return;
    }
    const MeshPlanDescriptor cfg = activeMeshPlanDescriptor();
    if (cfg.engine != MeshEngine::Smesh || !cfg.supports(MeshCapability::VolumeSize))
    {
        QMessageBox::information(nullptr, tr("添加网格"),
            tr("当前仅支持 SMESH/NETGEN 四面体 SubMesh。"));
        return;
    }
    MeshSmeshWorkflowState::setExplicitRegionSelection(
        m_gridNode->data(0, ProjectNode::RoleUuid).toString(), true);
    const QString uuid = QUuid::createUuid().toString();
    auto* page = new MeshSmeshTetWidget();
    page->setOperation(m_gridNode->data(0, ProjectNode::RoleUuid).toString(), uuid);
    normalizeTetOperationNames(m_gridNode);
    const int nextNumber = nextTetOperationNumber(m_gridNode);
    auto* node = new ProjectNode(tr("网格 %1").arg(nextNumber), uuid, static_cast<BasePage*>(page));
    applyMeshTreeNodePolicy(node, QStringLiteral("SmeshTet"));
    // The policy provides behavior, while each operation has its own visible name.
    node->setText(0, tr("网格 %1").arg(nextNumber));
    insertMeshNodeOrdered(m_gridNode, node, meshRootOrder);
    m_gridNode->setExpanded(true);
    if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
        pm->setCurrentItem(node);
}

void MeshModuleController::onCtrlVolume()
{
	if (!m_gridNode) return;
	ProjectNode* owner = activeMeshPlanNode();
	const MeshPlanDescriptor plan = activeMeshPlanDescriptor();
	if (!owner || !plan.isValid())
	{
		QMessageBox::information(nullptr, QStringLiteral("体尺寸"), QStringLiteral("请先打开网格设置。"));
		return;
	}
	if (!plan.supports(MeshCapability::VolumeSize))
	{
		QMessageBox::information(nullptr, QStringLiteral("体尺寸"),
			QStringLiteral("当前基础网格方法暂不支持体尺寸。"));
		return;
	}
	if (auto* existed = findDirectChildByKind(owner, QStringLiteral("VolumeControl")))
	{
		if (auto* page = dynamic_cast<MeshVolumeControlWidget*>(existed->getPage()))
			bindOwnedControlWidget(page, owner);
		if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
			pm->setCurrentItem(existed);
		return;
	}

	auto* w = new MeshVolumeControlWidget();
	bindOwnedControlWidget(w, owner);
	auto* node = new ProjectNode(QStringLiteral("体尺寸"), QUuid::createUuid().toString(), static_cast<BasePage*>(w));
	applyMeshTreeNodePolicy(node, QStringLiteral("VolumeControl"));
	insertMeshNodeOrdered(owner, node, meshRootOrder);
	owner->setExpanded(true);
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
		pm->setCurrentItem(node);
}

void MeshModuleController::onCtrlSurface()
{
	if (!m_gridNode) return;
	ProjectNode* owner = activeMeshPlanNode();
	const MeshPlanDescriptor plan = activeMeshPlanDescriptor();
	if (!owner || !plan.isValid())
	{
		QMessageBox::information(nullptr, QStringLiteral("面尺寸"), QStringLiteral("请先打开网格设置。"));
		return;
	}
	if (!plan.supports(MeshCapability::SurfaceSize))
	{
		QMessageBox::information(nullptr, QStringLiteral("面尺寸"),
			QStringLiteral("当前基础网格方法暂不支持面尺寸。"));
		return;
	}
	if (auto* existed = findDirectChildByKind(owner, QStringLiteral("FaceControl")))
	{
		if (auto* page = dynamic_cast<MeshFaceControlWidget*>(existed->getPage()))
			bindOwnedControlWidget(page, owner);
		if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
			pm->setCurrentItem(existed);
		return;
	}

	auto* w = new MeshFaceControlWidget();
	bindOwnedControlWidget(w, owner);
	auto* node = new ProjectNode(QStringLiteral("面尺寸"), QUuid::createUuid().toString(), static_cast<BasePage*>(w));
	applyMeshTreeNodePolicy(node, QStringLiteral("FaceControl"));
	insertMeshNodeOrdered(owner, node, meshRootOrder);
	owner->setExpanded(true);
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
		pm->setCurrentItem(node);
}

void MeshModuleController::onCtrlEdge()
{
	if (!m_gridNode) return;
	ProjectNode* owner = activeMeshPlanNode();
	const MeshPlanDescriptor plan = activeMeshPlanDescriptor();
	if (!owner || !plan.isValid())
	{
		QMessageBox::information(nullptr, QStringLiteral("边尺寸"), QStringLiteral("请先打开网格设置。"));
		return;
	}
	if (!plan.supports(MeshCapability::EdgeSize))
	{
		QMessageBox::information(nullptr, QStringLiteral("边尺寸"),
			QStringLiteral("当前基础网格方法暂不支持边尺寸。"));
		return;
	}
	if (auto* existed = findDirectChildByKind(owner, QStringLiteral("EdgeControl")))
	{
		if (auto* page = dynamic_cast<MeshEdgeControlWidget*>(existed->getPage()))
			bindOwnedControlWidget(page, owner);
		if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
			pm->setCurrentItem(existed);
		return;
	}

	auto* w = new MeshEdgeControlWidget();
	bindOwnedControlWidget(w, owner);
	auto* node = new ProjectNode(QStringLiteral("边尺寸"), QUuid::createUuid().toString(), static_cast<BasePage*>(w));
	applyMeshTreeNodePolicy(node, QStringLiteral("EdgeControl"));
	insertMeshNodeOrdered(owner, node, meshRootOrder);
	owner->setExpanded(true);
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
		pm->setCurrentItem(node);
}

void MeshModuleController::onBoundaryLayer()
{
	if (!m_gridNode) return;
	ProjectNode* owner = activeMeshPlanNode();
	const MeshPlanDescriptor plan = activeMeshPlanDescriptor();
	if (!owner || !plan.isValid())
	{
		QMessageBox::information(nullptr, QStringLiteral("边界层"), QStringLiteral("请先打开网格设置。"));
		return;
	}
	if (!plan.supports(MeshCapability::BoundaryLayer))
	{
		QMessageBox::information(nullptr, QStringLiteral("边界层"),
			QStringLiteral("当前基础网格方法暂不支持边界层。"));
		return;
	}
	if (auto* existed = findDirectChildByKind(owner, QStringLiteral("BoundaryLayer")))
	{
		if (auto* page = dynamic_cast<MeshBoundaryLayerWidget*>(existed->getPage()))
			page->setOwnerPlan(owner->data(0, ProjectNode::RoleUuid).toString(), meshOwnerDisplayName(owner));
		if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
			pm->setCurrentItem(existed);
		return;
	}

	auto* w = new MeshBoundaryLayerWidget();
	w->setOwnerPlan(owner->data(0, ProjectNode::RoleUuid).toString(), meshOwnerDisplayName(owner));
	auto* node = new ProjectNode(QStringLiteral("边界层"), QUuid::createUuid().toString(), static_cast<BasePage*>(w));
	applyMeshTreeNodePolicy(node, QStringLiteral("BoundaryLayer"));
	insertMeshNodeOrdered(owner, node, meshRootOrder);
	owner->setExpanded(true);
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
		pm->setCurrentItem(node);
}

void MeshModuleController::onQualityStd()
{
	if (!m_gridNode) return;
	if (!m_importedGrid || m_importedGrid->GetNumberOfCells() <= 0)
	{
		QMessageBox::information(nullptr, QStringLiteral("质量检查"),
			QStringLiteral("请先生成或导入网格，再进行质量检查。"));
		return;
	}
	if (auto* existed = findMeshNodeByKind(m_gridNode, QStringLiteral("MeshQuality")))
	{
		if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
			pm->setCurrentItem(existed);
		return;
	}

	auto* w = new MeshQualityCheckWidget();
	onMeshQualityBindCon(w);
	auto* node = new ProjectNode(QStringLiteral("质量检查"), QUuid::createUuid().toString(), static_cast<BasePage*>(w));
	applyMeshTreeNodePolicy(node, QStringLiteral("MeshQuality"));
	insertMeshNodeOrdered(m_gridNode, node, meshRootOrder);
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
		pm->setCurrentItem(node);
}

QObject* MeshModuleController::engineeringMeshFilterNotifier() const
{
    return m_gridEditingWidget.data();
}

bool MeshModuleController::openEngineeringMeshFilter()
{
    if (!m_gridNode || !m_importedGrid || m_importedGrid->GetNumberOfCells() <= 0
        || m_meshResultStale)
        return false;
    onMeshEdit(); // The existing GridEditingWidget owns view filters and caching.
    return !m_gridEditingWidget.isNull();
}

void MeshModuleController::onMeshEdit()
{
    if (!m_gridNode || !m_importedGrid || m_importedGrid->GetNumberOfCells() <= 0)
    {
        QMessageBox::information(nullptr, QStringLiteral("网格显示"),
            QStringLiteral("请先生成或导入网格，再使用显示控制。"));
        return;
    }
    if (m_meshResultStale)
    {
        QMessageBox::information(nullptr, QStringLiteral("网格需要重新生成"),
            QStringLiteral("当前网格已过期，请重新生成后使用网格显示控制。"));
        return;
    }

    auto* frame = ServiceRegistry::instance().getService<UiFrameService>();
    if (!frame)
        return;
    if (!m_gridEditingWidget)
    {
        auto* panel = new GridEditingWidget();
        panel->setObjectName(QStringLiteral("meshDisplayRightPanel"));
        panel->setProperty("keepDocked", true);
        panel->setProperty("visualControlPanel", true);
        // No mesh-tree node: the existing global display/filter widget lives
        // beside the viewport and stays available while editing boundaries.
        frame->addWidget(panel, QStringLiteral("网格显示"));
        m_gridEditingWidget = panel;
    }
    m_gridEditingWidget->setEditableGrid(m_importedGrid, m_sourceFileName);
    frame->setWidgetVisible(m_gridEditingWidget, true);
}

QVariantMap MeshModuleController::cadVolumeAudit() const
{
    if (!m_hasGrid || m_meshResultStale || m_cadVolumeDeviationPercent < 0.0)
        return {};
    return {{QStringLiteral("worst_percent"), m_cadVolumeDeviationPercent},
            {QStringLiteral("worst_partition_solid"), m_cadVolumeDeviationSolid}};
}

void MeshModuleController::onShowLogMsg(const QString& msg)
{
    // The actual mesher may emit a numeric comparison. Persist the summary in
    // mesh.json for an explicit quality inspection rather than presenting it
    // as an unsolicited warning in the user log.
    if (msg.startsWith(QStringLiteral("CAD volume audit:"))) {
        static const QRegularExpression pattern(
            QStringLiteral("worst solid=(\\d+)\\s+relative error=([0-9.]+)%"));
        const auto match = pattern.match(msg);
        if (match.hasMatch()) {
            bool percentOk = false;
            const double percent = match.captured(2).toDouble(&percentOk);
            if (percentOk && std::isfinite(percent) && percent >= 0.0 && percent <= 100.0) {
                m_cadVolumeDeviationPercent = percent;
                m_cadVolumeDeviationSolid = match.captured(1).toInt();
            }
        }
    }
    static const QLoggingCategory diagnostics("tmsr.mesh.diagnostics", QtWarningMsg);
    qCDebug(diagnostics).noquote() << msg;
    const QString text = MeshLogPresentation::message(msg);
    if (m_outputService && !text.isEmpty())
        m_outputService->outputLog(text);
}

void MeshModuleController::startLoadingTip(const QString& text)
{
	m_isGridLoading = true;
	refreshMeshUiState();
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
	{
		pm->startLoadingTip(text);
	}
}

void MeshModuleController::stopLoadingTip(bool success, const QString& text)
{
	m_isGridLoading = false;
	if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
	{
		pm->stopLoadingTip(success, text);
	}
	refreshMeshUiState();
}

MeshModuleController::MeshType MeshModuleController::onCheckMshFileType(const QString& path)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return Unknown;
	}

	// 只读取前 10 KB 数据，既能应对复杂的头部注释，又能保证极其优异的 I/O 性能
	QByteArray buffer = file.read(10240);
	file.close();

	if (buffer.isEmpty()) {
		return Unknown;
	}

	// ==========================================
	// 1. Gmsh 格式检测
	// ==========================================
	// Gmsh 无论文本还是二进制格式，文件头部必然会定义 $MeshFormat 区域
	if (buffer.contains("$MeshFormat")) {
		return Gmsh;
	}

	// ==========================================
	// 2. Fluent Mesh 格式检测
	// ==========================================
	// 转换为字符串进行文本/正则匹配（Fluent 的控制结构都是 ASCII 的圆括号指令）
	QString headerText = QString::fromUtf8(buffer);

	// a. 检测 Fluent 的通用注释标志或 Zone 声明：如 (0 "Fluent ...") 或 (0 "Grid:")
	if (headerText.contains("(0 \"") || headerText.contains("(0 ") || headerText.contains("Fluent")) {
		return Fluent;
	}

	// b. 更加严谨的正则匹配：查找符合 Fluent 标准的 Scheme 标签，例如 (10 ( 或 (12 ( 或 (13 (
	// 这些对应着 Fluent 的节点(10)、面(12)、单元(13) 数据块头部
	QRegularExpression fluentPattern(R"(\(\s*(10|12|13|2|39)\s*\(.*\))");
	if (fluentPattern.match(headerText).hasMatch()) {
		return Fluent;
	}

	// c. 针对部分特殊二进制封装的 Fluent 格式做二次模糊识别
	// 检查是否存在连续两个以上独立 Scheme 小括号
	if (buffer.count('(') > 5 && buffer.count(')') > 5) {
		// 如果包含 Fluent 的标准索引号
		if (headerText.contains("(10") || headerText.contains("(12") || headerText.contains("(13")) {
			return Fluent;
		}
	}
	return Unknown;
}

void MeshModuleController::displayCurrentGrid(bool restoreSnapshotDisplay)
{
    ProjectLoadTiming timing("mesh.display");
	const qint64 rev = PublicVariables::instance().get("pick_structure_revision").toLongLong();
	PublicVariables::instance().set("pick_structure_revision", rev + 1, "project_dir");

	const bool hasUsableGrid = m_hasGrid && m_importedGrid && m_importedGrid->GetNumberOfCells() > 0;
	setMeshResultNodesEnabled(m_gridNode, hasUsableGrid && !m_meshResultStale);
	if (!m_visualWidgetService || !hasUsableGrid)
		return;

    const bool useDisplaySnapshot = restoreSnapshotDisplay;
    const QString meshId = useDisplaySnapshot
        ? geometryBindingState().value("mesh_id").toString() : QString();
    auto savedSurface = useDisplaySnapshot
        ? MeshDisplaySnapshot::load(m_sourceFileName, meshId, m_importedGrid)
        : vtkSmartPointer<vtkPolyData>();
    timing.mark(savedSurface ? "displayCacheHit" : "displayCacheMiss");

    const bool hasPrepared = m_preparedGrid.GetPointer() == m_importedGrid.GetPointer();
	const int generatedBoundaryPatchCount = ensureAutomaticBoundaryPatchesFromGrid(
        m_importedGrid,
        hasPrepared ? m_preparedExteriorSurface.GetPointer() : savedSurface.GetPointer(),
        hasPrepared ? m_preparedOriginalExterior.get() : nullptr);
    timing.mark("automaticBoundaryPatches");
	if (generatedBoundaryPatchCount > 0)
	{
        const bool hasUiFaceProvenance = m_importedGrid->GetFieldData() &&
            m_importedGrid->GetFieldData()->GetArray("CadFaceUiMap");
        if (hasUiFaceProvenance)
            onShowLogMsg(QStringLiteral("[网格边界] 已建立 %1 个选择组；分块子面已按分块前的几何 UI 面归并。")
                .arg(generatedBoundaryPatchCount));
        else
            onShowLogMsg(QStringLiteral("[网格边界][警告] 当前网格缺少分块前几何面身份记录！显示的 CAD_FACE 编号是临时 BREP 面编号，"
                                        "不能认为是几何模块的原始面。请重新生成 SMESH 网格并重新关联合例。"));
	}

	// This presentation owns the mesh group and is about to make it the active
	// scene. Release any gate left by a previous post-processing page first.
	m_visualWidgetService->setGroupVisible(QStringLiteral("网格"), true, false);

	static const QString kMeshSurfId = QString("mesh.imported.surface");
	static const QString kMeshLineId = QString("mesh.imported.line");
	static const QString kBoundaryLayerEdgeId = QStringLiteral("mesh.boundarylayer.internalEdges");
	m_visualWidgetService->removeProp(kMeshSurfId, false);
	m_visualWidgetService->removeProp(kMeshLineId, false);
	m_visualWidgetService->removeProp(kBoundaryLayerEdgeId, false);

	// 这里不再先 splitGridByDim / vtkExtractCells 再抽 surface。
	// surface/line 的真实输入由 meshDisplayApplyGlobalState 一次性从 m_importedGrid 构造，
	// 避免导入阶段重复拷贝网格和重复构造外表面。
	auto emptySurface = vtkSmartPointer<vtkPolyData>::New();
	auto surfaceMapper = vtkSmartPointer<vtkPolyDataMapper>::New();
	surfaceMapper->SetInputData(emptySurface);
	surfaceMapper->ScalarVisibilityOff();

	auto surfActor = vtkSmartPointer<vtkActor>::New();
	surfActor->SetMapper(surfaceMapper);
	auto* surfProp = surfActor->GetProperty();
	surfProp->SetRepresentationToSurface();
	surfProp->SetColor(0.78, 0.78, 0.78);
	surfProp->SetEdgeVisibility(MeshDisplayStyle::edgesVisible());
	surfProp->SetEdgeColor(0.0, 0.0, 0.0);
	surfProp->SetLineWidth(1.0);
	m_visualWidgetService->addProp(kMeshSurfId, surfActor, QString("网格"), QString("导入网格-面/体"), true, true);

	auto emptyLine = vtkSmartPointer<vtkUnstructuredGrid>::New();
	auto lineMapper = vtkSmartPointer<vtkDataSetMapper>::New();
	lineMapper->SetInputData(emptyLine);
	lineMapper->ScalarVisibilityOff();

	auto lineActor = vtkSmartPointer<vtkActor>::New();
	lineActor->SetMapper(lineMapper);
	auto* lineProp = lineActor->GetProperty();
	lineProp->SetColor(0.78, 0.78, 0.78);
	lineProp->SetLineWidth(2.0);
	lineProp->SetSpecular(0.0);
	lineProp->RenderLinesAsTubesOn();
	m_visualWidgetService->addProp(kMeshLineId, lineActor, QString("网格"), QString("导入网格-线"), true, true);

	m_previewSurfaceGrid = m_importedGrid;
	m_previewSurfaceActor = surfActor;
	m_previewSurfaceMapper = surfaceMapper;
	m_previewLineGrid = emptyLine;
	m_previewLineActor = lineActor;
	m_previewLineMapper = lineMapper;

	m_previewGrid = m_previewSurfaceGrid;
	m_previewActor = m_previewSurfaceActor;
	m_previewMapper = m_previewSurfaceMapper;

	// 网格导入/预览后默认只显示网格。
	m_visualWidgetService->setGroupVisible("Geometry", false, false);

	// 全局显示控制在这里统一应用。该函数会从 m_importedGrid 一次性构造：
	// 1) 只包含外表面/必要内部分界面的 surface；
	// 2) 带 vtkOriginalCellIds / vtkOriginalFaceIds / vtkOriginalFaceKeys 的拾取映射；
	// 3) 线单元显示网格。
    auto readySurface = savedSurface;
    if (!readySurface && hasPrepared) readySurface = m_preparedDisplaySurface;
    if (!readySurface) readySurface=meshDisplayBuildMappedSurface(m_importedGrid,false,{}, {},true);
    m_boundarySurface=readySurface; m_boundarySurfaceGrid=m_importedGrid;
	meshDisplayApplyGlobalState(m_importedGrid,
		m_previewSurfaceActor,
		m_previewSurfaceMapper,
		m_previewLineActor,
		m_previewLineMapper, readySurface);

    timing.mark("surfaceAndLines");
    if (useDisplaySnapshot && !savedSurface) {
        MeshDisplaySnapshot::save(m_sourceFileName, meshId, m_importedGrid, m_boundarySurface);
        timing.mark("saveDisplayCache");
    }
	updateBoundaryLayerResultOverlay();
    timing.mark("boundaryLayerOverlay");
	if (m_meshResultStale)
		applyMeshResultStalePresentation();

	if (auto* dsMapper = vtkDataSetMapper::SafeDownCast(m_previewLineMapper))
	{
		m_previewLineGrid = vtkUnstructuredGrid::SafeDownCast(dsMapper->GetInput());
	}

	// 必须在网格 prop 完成更新后再同步 PickManager 结构，否则会抓到旧 actor/mapper。
	PickManager::instance().updateStructure();
	if (m_gridEditingWidget && m_importedGrid && m_importedGrid->GetNumberOfCells() > 0)
		m_gridEditingWidget->setEditableGrid(m_importedGrid, m_sourceFileName);
	m_visualWidgetService->render();
}

void MeshModuleController::updateBoundaryLayerResultOverlay()
{
	if (!m_visualWidgetService || !m_importedGrid)
		return;

	static const QString kBoundaryLayerEdgeId = QStringLiteral("mesh.boundarylayer.internalEdges");
	m_visualWidgetService->removeProp(kBoundaryLayerEdgeId, false);

	vtkCellData* cellData = m_importedGrid->GetCellData();
	vtkDataArray* exactAdded = cellData ? cellData->GetArray("BoundaryLayerAddedCell") : nullptr;
	vtkDataArray* level = cellData ? cellData->GetArray("BoundaryLayerNeighbourLevel") : nullptr;
	const bool hasExactAdded = exactAdded && exactAdded->GetNumberOfTuples() == m_importedGrid->GetNumberOfCells();
	const bool hasNeighbour = level && level->GetNumberOfTuples() == m_importedGrid->GetNumberOfCells();
	if (!hasExactAdded && !hasNeighbour)
		return;

	auto ids = vtkSmartPointer<vtkIdList>::New();
	for (vtkIdType cid = 0; cid < m_importedGrid->GetNumberOfCells(); ++cid)
	{
		if (hasExactAdded && exactAdded->GetTuple1(cid) > 0.5)
		{
			ids->InsertNextId(cid);
			continue;
		}
		if (!hasExactAdded && hasNeighbour && level->GetTuple1(cid) > 0.0)
			ids->InsertNextId(cid);
	}
	if (ids->GetNumberOfIds() <= 0)
		return;

	auto extracted = vtkSmartPointer<vtkExtractCells>::New();
	extracted->SetInputData(m_importedGrid);
	extracted->SetCellList(ids);
	extracted->Update();

	// vtkExtractCells 的输出是 vtkUnstructuredGrid，而 vtkFeatureEdges 只接受
	// vtkPolyData。直接把前者接到后者，整条管道会在每次 Update 时报
	// "Input for connection index 0 ... is of type vtkUnstructuredGrid, but a
	// vtkPolyData is required."，Windows 下由 vtkWin32OutputWindow 弹窗刷屏。
	// 因此先用 vtkDataSetSurfaceFilter 把边界层单元抽成外表面，再提"只被一个
	// 面使用"的边，得到边界层区域的开口外缘轮廓。
	auto boundarySurface = vtkSmartPointer<vtkDataSetSurfaceFilter>::New();
	boundarySurface->SetInputConnection(extracted->GetOutputPort());
	boundarySurface->Update();

	auto edges = vtkSmartPointer<vtkFeatureEdges>::New();
	edges->SetInputData(boundarySurface->GetOutput());
	edges->BoundaryEdgesOn();
	edges->FeatureEdgesOff();
	edges->ManifoldEdgesOff();
	edges->NonManifoldEdgesOff();
	edges->Update();

	auto mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
	mapper->SetInputConnection(edges->GetOutputPort());
	mapper->ScalarVisibilityOff();
	auto actor = vtkSmartPointer<vtkActor>::New();
	actor->SetMapper(mapper);
	actor->GetProperty()->SetLineWidth(1.5);
	actor->GetProperty()->LightingOff();
	actor->PickableOff();
	m_visualWidgetService->addProp(kBoundaryLayerEdgeId, actor, QStringLiteral("网格"),
		QStringLiteral("边界层内部边"), true, true);
}


vtkSmartPointer<vtkPolyData> MeshModuleController::boundarySurfaceData() const
{
    return !m_meshResultStale && m_boundarySurfaceGrid.GetPointer()==m_importedGrid.GetPointer()
        ? m_boundarySurface : vtkSmartPointer<vtkPolyData>();
}

vtkSmartPointer<vtkUnstructuredGrid> MeshModuleController::getVtkUnstructuredGrid()
{
	return m_importedGrid;
}

QString MeshModuleController::sourceMeshFilePath() const
{
	return m_sourceFileName;
}

static bool meshCanExportForSolver(vtkUnstructuredGrid* grid, bool stale,
	const QString& staleReason, QString* errMsg)
{
	if (!grid || grid->GetNumberOfCells() <= 0)
	{
		if (errMsg) *errMsg = QStringLiteral("当前没有可用于求解的网格，请先完成整体剖分。");
		return false;
	}
	if (stale)
	{
		if (errMsg)
			*errMsg = staleReason.isEmpty()
				? QStringLiteral("当前网格与几何或计算域不匹配，请重新生成网格。")
				: QStringLiteral("%1 请重新生成网格后再计算。").arg(staleReason);
		return false;
	}
	return true;
}

bool MeshModuleController::exportCurrentOpenFoamMesh(const QString& polyMeshDir, QString* errMsg)
{
    if (m_importedGrid && !meshGeometryMatchesCurrentModel())
        markMeshResultStale(QStringLiteral("几何或边界拓扑已改变"));
	if (!meshCanExportForSolver(m_importedGrid, m_meshResultStale, m_meshResultStaleReason, errMsg))
		return false;
	return MeshGridIO::instance().exportOpenFoamPolyMesh(
		polyMeshDir, m_importedGrid, MeshGridIO::instance().getMeshMapRef(), errMsg);
}

bool MeshModuleController::exportCurrentGmshMesh(const QString& filePath, QString* errMsg)
{
    if (m_importedGrid && !meshGeometryMatchesCurrentModel())
        markMeshResultStale(QStringLiteral("几何或边界拓扑已改变"));
    if (!meshCanExportForSolver(m_importedGrid, m_meshResultStale, m_meshResultStaleReason, errMsg))
        return false;
    return MeshGridIO::instance().exportGmshMsh(
        filePath, m_importedGrid, MeshGridIO::instance().getMeshMapRef(), errMsg);
}

void MeshModuleController::highlightBoundaryTag(int dim, int physId)
{
    if (physId <= 0)
        highlightBoundaryTags(dim, {});
    else
        highlightBoundaryTags(dim, {physId});
}

void MeshModuleController::highlightBoundaryTags(int dim, const QVector<int>& physIds)
{
    if (!m_visualWidgetService)
        return;
    const QString propId = QStringLiteral("corrosion.tag.highlight");
    m_visualWidgetService->removeProp(propId, false);

    QSet<int> wanted;
    for (int pid : physIds)
    {
        if (pid > 0)
            wanted.insert(pid);
    }

    if (wanted.isEmpty() || !m_importedGrid || m_importedGrid->GetNumberOfCells() <= 0)
    {
        m_visualWidgetService->render();
        return;
    }

    vtkSmartPointer<vtkPolyData> highlightPoly;
    if (dim == 3)
    {
        const auto domains = domainTagSets();
        QVector<MeshIdType> cellIds;
        for (const auto& set : domains)
        {
            if (wanted.contains(set.key.id))
                cellIds.append(set.cellIds);
        }
        if (!cellIds.isEmpty())
        {
            auto ids = vtkSmartPointer<vtkIdList>::New();
            const vtkIdType nTotal = m_importedGrid->GetNumberOfCells();
            for (MeshIdType cid : cellIds)
            {
                if (cid >= 0 && cid < nTotal)
                    ids->InsertNextId(static_cast<vtkIdType>(cid));
            }
            if (ids->GetNumberOfIds() > 0)
            {
                auto extract = vtkSmartPointer<vtkExtractCells>::New();
                extract->SetInputData(m_importedGrid);
                extract->SetCellList(ids);
                auto surf = vtkSmartPointer<vtkDataSetSurfaceFilter>::New();
                surf->SetInputConnection(extract->GetOutputPort());
                surf->Update();
                highlightPoly = surf->GetOutput();
            }
        }
    }
    else if (dim == 2)
    {
        const auto patches = boundaryTagSets(2);
        QVector<qint64> faceKeys;
        for (const auto& set : patches)
        {
            if (wanted.contains(set.key.id))
                faceKeys.append(set.faceKeys);
        }
        if (!faceKeys.isEmpty())
        {
            auto poly = vtkSmartPointer<vtkPolyData>::New();
            poly->SetPoints(m_importedGrid->GetPoints());
            auto polys = vtkSmartPointer<vtkCellArray>::New();
            const vtkIdType nCells = m_importedGrid->GetNumberOfCells();
            for (qint64 rawKey : faceKeys)
            {
                const vtkIdType cid = MeshSubEntityKey::cellId(rawKey);
                const int localId = MeshSubEntityKey::localId(rawKey);
                if (cid < 0 || cid >= nCells) continue;
                vtkCell* cell = m_importedGrid->GetCell(cid);
                if (!cell || localId < 0 || localId >= cell->GetNumberOfFaces()) continue;
                vtkCell* face = cell->GetFace(localId);
                if (face && face->GetNumberOfPoints() >= 3)
                    polys->InsertNextCell(face->GetPointIds());
            }
            if (polys->GetNumberOfCells() > 0)
            {
                poly->SetPolys(polys);
                highlightPoly = poly;
            }
        }
    }

    if (highlightPoly && highlightPoly->GetNumberOfCells() > 0)
    {
        m_visualWidgetService->setGroupVisible(QStringLiteral("网格"), true, false);
        auto mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
        mapper->SetInputData(highlightPoly);
        mapper->ScalarVisibilityOff();
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(-6.0, -6.0);
        auto actor = vtkSmartPointer<vtkActor>::New();
        actor->SetMapper(mapper);
        if (dim == 3)
        {
            actor->GetProperty()->SetColor(0.12, 0.62, 0.98);
            actor->GetProperty()->SetOpacity(0.92);
            actor->GetProperty()->SetEdgeVisibility(true);
            actor->GetProperty()->SetEdgeColor(0.04, 0.25, 0.55);
            actor->GetProperty()->SetLineWidth(1.8);
        }
        else
        {
            actor->GetProperty()->SetColor(1.0, 0.42, 0.06);
            actor->GetProperty()->SetOpacity(0.95);
            actor->GetProperty()->SetEdgeVisibility(true);
            actor->GetProperty()->SetEdgeColor(1.0, 0.88, 0.22);
            actor->GetProperty()->SetLineWidth(2.4);
        }
        actor->GetProperty()->SetAmbient(0.35);
        actor->GetProperty()->SetDiffuse(0.75);
        actor->PickableOff();
        m_visualWidgetService->addProp(propId, actor, QStringLiteral("网格"),
                                       QStringLiteral("腐蚀域/边界高亮"), false, false);
        m_visualWidgetService->setVisible(propId, true, true);
    }
    else
    {
        m_visualWidgetService->render();
    }
}

QVector<int> MeshModuleController::adjacentDomainIdsForBoundaryTag(int bdrPhysId) const
{
    QVector<int> result;
    if (bdrPhysId <= 0 || !m_importedGrid || m_importedGrid->GetNumberOfCells() <= 0)
        return result;

    const auto domains = domainTagSets();
    if (domains.isEmpty())
        return result;

    QHash<vtkIdType, int> cellToDomain;
    for (const auto& d : domains)
    {
        for (MeshIdType cid : d.cellIds)
            cellToDomain.insert(static_cast<vtkIdType>(cid), d.key.id);
    }

    const auto patches = boundaryTagSets(2);
    QVector<qint64> faceKeys;
    for (const auto& set : patches)
    {
        if (set.key.id == bdrPhysId)
        {
            faceKeys = set.faceKeys;
            break;
        }
    }
    if (faceKeys.isEmpty())
        return result;

    auto* grid = const_cast<vtkUnstructuredGrid*>(m_importedGrid.GetPointer());
    if (!grid->GetLinks())
        grid->BuildLinks();

    QSet<int> foundDomains;
    auto neighbors = vtkSmartPointer<vtkIdList>::New();
    const vtkIdType nCells = grid->GetNumberOfCells();
    for (qint64 rawKey : faceKeys)
    {
        const vtkIdType cid = MeshSubEntityKey::cellId(rawKey);
        const int localId = MeshSubEntityKey::localId(rawKey);
        if (cid < 0 || cid >= nCells)
            continue;

        const int dom0 = cellToDomain.value(cid, -1);
        if (dom0 > 0)
            foundDomains.insert(dom0);

        vtkCell* cell = grid->GetCell(cid);
        if (!cell || localId < 0 || localId >= cell->GetNumberOfFaces())
            continue;
        vtkCell* face = cell->GetFace(localId);
        if (!face || face->GetNumberOfPoints() < 3)
            continue;

        neighbors->Reset();
        grid->GetCellNeighbors(cid, face->GetPointIds(), neighbors);
        for (vtkIdType i = 0; i < neighbors->GetNumberOfIds(); ++i)
        {
            const int domN = cellToDomain.value(neighbors->GetId(i), -1);
            if (domN > 0)
                foundDomains.insert(domN);
        }
    }

    result.reserve(foundDomains.size());
    for (int d : foundDomains)
        result.push_back(d);
    std::sort(result.begin(), result.end());
    return result;
}

void MeshModuleController::onTagPickMouseEvent(vtkObject* caller, unsigned long eid, void* clientData, void*)
{
    auto* self = static_cast<MeshModuleController*>(clientData);
    auto* iren = vtkRenderWindowInteractor::SafeDownCast(caller);
    if (!self || !self->m_tagPickActive || !iren)
        return;

    const int* pos = iren->GetEventPosition();
    if (!pos)
        return;

    if (eid == vtkCommand::LeftButtonPressEvent)
    {
        self->m_tagPickDownPos[0] = pos[0];
        self->m_tagPickDownPos[1] = pos[1];
        self->m_tagPickMouseDown = true;
        return;
    }

    if (eid == vtkCommand::LeftButtonReleaseEvent)
    {
        if (!self->m_tagPickMouseDown)
            return;
        self->m_tagPickMouseDown = false;

        const int dx = pos[0] - self->m_tagPickDownPos[0];
        const int dy = pos[1] - self->m_tagPickDownPos[1];
        if (dx * dx + dy * dy > 25)
            return; // Dragged to orbit/pan; ignore pick.

        if (!self->m_visualWidgetService || !self->m_tagPickOverlayActor)
            return;
        vtkRenderer* ren = self->m_visualWidgetService->renderer();
        if (!ren)
            return;

        auto picker = vtkSmartPointer<vtkCellPicker>::New();
        picker->SetTolerance(0.003);
        picker->PickFromListOn();
        picker->AddPickList(self->m_tagPickOverlayActor);
        if (!picker->Pick(pos[0], pos[1], 0.0, ren))
            return;

        const vtkIdType cid = picker->GetCellId();
        if (cid < 0 || cid >= self->m_tagPickCellPhysIds.size())
            return;

        const int physId = self->m_tagPickCellPhysIds[static_cast<qsizetype>(cid)];
        auto cb = self->m_tagPickCallback;
        if (cb && physId > 0)
            cb(physId);
    }
}

void MeshModuleController::beginInteractiveTagPick(int dim, std::function<void(int physId)> onPicked, bool internalInterfacesOnly)
{
    endInteractiveTagPick();

    if (!m_visualWidgetService || !m_importedGrid || m_importedGrid->GetNumberOfCells() <= 0 || !onPicked)
        return;
    vtkRenderWindowInteractor* iren = m_visualWidgetService->interactor();
    if (!iren)
        return;

    m_visualWidgetService->setGroupVisible(QStringLiteral("网格"), true, false);

    auto combinedPoly = vtkSmartPointer<vtkPolyData>::New();
    m_tagPickCellPhysIds.clear();

    if (dim == 2)
    {
        auto patches = boundaryTagSets(2);
        if (internalInterfacesOnly)
        {
            QVector<MeshTagSet> ifaceOnly;
            for (const auto& set : patches)
            {
                if (adjacentDomainIdsForBoundaryTag(set.key.id).size() >= 2)
                    ifaceOnly.push_back(set);
            }
            if (!ifaceOnly.isEmpty())
                patches = ifaceOnly;
        }

        combinedPoly->SetPoints(m_importedGrid->GetPoints());
        auto polys = vtkSmartPointer<vtkCellArray>::New();
        const vtkIdType nCells = m_importedGrid->GetNumberOfCells();
        for (const auto& set : patches)
        {
            if (set.key.id <= 0)
                continue;
            for (qint64 rawKey : set.faceKeys)
            {
                const vtkIdType cid = MeshSubEntityKey::cellId(rawKey);
                const int localId = MeshSubEntityKey::localId(rawKey);
                if (cid < 0 || cid >= nCells)
                    continue;
                vtkCell* cell = m_importedGrid->GetCell(cid);
                if (!cell || localId < 0 || localId >= cell->GetNumberOfFaces())
                    continue;
                vtkCell* face = cell->GetFace(localId);
                if (face && face->GetNumberOfPoints() >= 3)
                {
                    polys->InsertNextCell(face->GetPointIds());
                    m_tagPickCellPhysIds.push_back(set.key.id);
                }
            }
        }
        combinedPoly->SetPolys(polys);
    }
    else if (dim == 3)
    {
        auto pts = vtkSmartPointer<vtkPoints>::New();
        auto polys = vtkSmartPointer<vtkCellArray>::New();
        const vtkIdType nTotal = m_importedGrid->GetNumberOfCells();
        const auto domains = domainTagSets();
        for (const auto& dom : domains)
        {
            if (dom.key.id <= 0 || dom.cellIds.isEmpty())
                continue;
            auto ids = vtkSmartPointer<vtkIdList>::New();
            for (MeshIdType cid : dom.cellIds)
            {
                if (cid >= 0 && cid < nTotal)
                    ids->InsertNextId(static_cast<vtkIdType>(cid));
            }
            if (ids->GetNumberOfIds() == 0)
                continue;

            auto extract = vtkSmartPointer<vtkExtractCells>::New();
            extract->SetInputData(m_importedGrid);
            extract->SetCellList(ids);
            auto surf = vtkSmartPointer<vtkDataSetSurfaceFilter>::New();
            surf->SetInputConnection(extract->GetOutputPort());
            surf->Update();

            vtkPolyData* domPoly = surf->GetOutput();
            if (!domPoly || domPoly->GetNumberOfCells() <= 0 || !domPoly->GetPoints())
                continue;

            const vtkIdType ptOffset = pts->GetNumberOfPoints();
            const vtkIdType nDomPts = domPoly->GetNumberOfPoints();
            for (vtkIdType p = 0; p < nDomPts; ++p)
                pts->InsertNextPoint(domPoly->GetPoint(p));

            auto cellIds = vtkSmartPointer<vtkIdList>::New();
            for (vtkIdType c = 0; c < domPoly->GetNumberOfCells(); ++c)
            {
                vtkCell* polyCell = domPoly->GetCell(c);
                if (!polyCell || polyCell->GetNumberOfPoints() < 3)
                    continue;
                cellIds->Reset();
                for (vtkIdType i = 0; i < polyCell->GetNumberOfPoints(); ++i)
                    cellIds->InsertNextId(ptOffset + polyCell->GetPointId(i));
                polys->InsertNextCell(cellIds);
                m_tagPickCellPhysIds.push_back(dom.key.id);
            }
        }
        combinedPoly->SetPoints(pts);
        combinedPoly->SetPolys(polys);
    }

    if (m_tagPickCellPhysIds.isEmpty() || combinedPoly->GetNumberOfCells() <= 0)
        return;

    const bool xrayMode = (dim == 2 && internalInterfacesOnly);

    if (vtkActor* surfActor = vtkActor::SafeDownCast(
            m_visualWidgetService->getProp(QStringLiteral("mesh.imported.surface"))))
    {
        m_savedMeshSurfActor = surfActor;
        m_savedMeshSurfOpacity = surfActor->GetProperty() ? surfActor->GetProperty()->GetOpacity() : 1.0;
        m_savedMeshSurfPickable = (surfActor->GetPickable() != 0);
        if (xrayMode && surfActor->GetProperty())
            surfActor->GetProperty()->SetOpacity(0.18);
        surfActor->SetPickable(0);
    }

    auto mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    mapper->SetInputData(combinedPoly);
    mapper->ScalarVisibilityOff();
    mapper->SetResolveCoincidentTopologyToPolygonOffset();
    mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(
        xrayMode ? -2.0 : -1.0, xrayMode ? -2.0 : -1.0);

    m_tagPickOverlayActor = vtkSmartPointer<vtkActor>::New();
    m_tagPickOverlayActor->SetMapper(mapper);
    if (xrayMode)
    {
        m_tagPickOverlayActor->GetProperty()->SetColor(0.32, 0.62, 0.85);
        m_tagPickOverlayActor->GetProperty()->SetOpacity(0.45);
        m_tagPickOverlayActor->GetProperty()->SetEdgeVisibility(true);
        m_tagPickOverlayActor->GetProperty()->SetEdgeColor(0.14, 0.34, 0.52);
        m_tagPickOverlayActor->GetProperty()->SetLineWidth(1.0);
    }
    else
    {
        m_tagPickOverlayActor->GetProperty()->SetColor(0.78, 0.78, 0.78);
        m_tagPickOverlayActor->GetProperty()->SetOpacity(1.0);
        m_tagPickOverlayActor->GetProperty()->SetEdgeVisibility(true);
        m_tagPickOverlayActor->GetProperty()->SetEdgeColor(0.12, 0.12, 0.12);
        m_tagPickOverlayActor->GetProperty()->SetLineWidth(1.0);
    }
    m_tagPickOverlayActor->PickableOn();

    const QString overlayPropId = QStringLiteral("corrosion.tag.pick.overlay");
    m_visualWidgetService->addProp(overlayPropId, m_tagPickOverlayActor, QStringLiteral("网格"),
                                   QStringLiteral("腐蚀视口点选层"), false, false);
    m_visualWidgetService->setVisible(overlayPropId, true, true);

    m_tagPickDim = dim;
    m_tagPickCallback = std::move(onPicked);
    m_tagPickActive = true;
    m_tagPickMouseDown = false;
    m_tagPickInteractor = iren;

    m_tagPickPressCb = vtkSmartPointer<vtkCallbackCommand>::New();
    m_tagPickPressCb->SetClientData(this);
    m_tagPickPressCb->SetCallback(&MeshModuleController::onTagPickMouseEvent);

    m_tagPickReleaseCb = vtkSmartPointer<vtkCallbackCommand>::New();
    m_tagPickReleaseCb->SetClientData(this);
    m_tagPickReleaseCb->SetCallback(&MeshModuleController::onTagPickMouseEvent);

    iren->AddObserver(vtkCommand::LeftButtonPressEvent, m_tagPickPressCb, 10.0f);
    iren->AddObserver(vtkCommand::LeftButtonReleaseEvent, m_tagPickReleaseCb, 10.0f);
}

void MeshModuleController::endInteractiveTagPick()
{
    if (m_tagPickInteractor)
    {
        if (m_tagPickPressCb)
            m_tagPickInteractor->RemoveObserver(m_tagPickPressCb);
        if (m_tagPickReleaseCb)
            m_tagPickInteractor->RemoveObserver(m_tagPickReleaseCb);
    }
    m_tagPickInteractor = nullptr;
    m_tagPickPressCb = nullptr;
    m_tagPickReleaseCb = nullptr;
    m_tagPickCallback = nullptr;
    m_tagPickActive = false;
    m_tagPickMouseDown = false;
    m_tagPickCellPhysIds.clear();
    m_tagPickOverlayActor = nullptr;

    if (m_savedMeshSurfActor)
    {
        if (m_savedMeshSurfActor->GetProperty())
            m_savedMeshSurfActor->GetProperty()->SetOpacity(m_savedMeshSurfOpacity);
        m_savedMeshSurfActor->SetPickable(m_savedMeshSurfPickable ? 1 : 0);
        m_savedMeshSurfActor = nullptr;
    }

    if (m_visualWidgetService)
    {
        m_visualWidgetService->removeProp(QStringLiteral("corrosion.tag.pick.overlay"), false);
        m_visualWidgetService->render();
    }
}

bool MeshModuleController::exportCurrentThorSwanMesh(const QString& thorMeshDir, QString* errMsg)
{
    if (m_importedGrid && !meshGeometryMatchesCurrentModel())
        markMeshResultStale(QStringLiteral("几何或边界拓扑已改变"));
	if (!meshCanExportForSolver(m_importedGrid, m_meshResultStale, m_meshResultStaleReason, errMsg))
		return false;
    const double scale = MeshLengthUnit::metresPerCoordinate();
    if (!std::isfinite(scale) || scale <= 0.0) {
        if (errMsg) *errMsg = QStringLiteral("请先确认工程长度单位。");
        return false;
    }
    // VTK GetCell uses mutable lookup state. The writer owns a separate grid
    // while the GUI continues painting its original mesh.
    auto snapshot = vtkSmartPointer<vtkUnstructuredGrid>::New();
    snapshot->DeepCopy(m_importedGrid);
    const MshPickMap pick = MeshGridIO::instance().getMeshMapRef();
    class ExportProgress final : public QProgressDialog {
    public:
        using QProgressDialog::QProgressDialog;
        void reject() override {}
    };
    ExportProgress progress(QStringLiteral("正在准备求解网格…"), QString(), 0, 0,
        QApplication::activeWindow());
    progress.setCancelButton(nullptr);
    progress.setWindowModality(Qt::ApplicationModal);
    progress.setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint);
    progress.setMinimumDuration(0);
    bool ok = false;
    QString error;
    auto* worker = QThread::create([&] {
        try {
            MeshGridIO writer;
            ok = writer.exportThorSwanMesh(thorMeshDir, snapshot, pick, &error, scale);
        } catch (const std::exception& exception) {
            error = QString::fromUtf8(exception.what());
        } catch (...) {
            error = QStringLiteral("求解网格导出失败。");
        }
    });
    QObject::connect(worker, &QThread::finished, &progress, &QDialog::accept);
    worker->start();
    progress.exec();
    worker->wait();
    delete worker;
    if (errMsg) *errMsg = error;
    return ok;
}

bool MeshModuleController::exportIiinDatFile(const QString& filePath, QString* errMsg)
{
	Q_UNUSED(filePath);
	// 仅保留接口兼容：MeshModuleControllerService 仍声明此虚函数。
	// Base_Mesh 已彻底移除 IIIN.DAT 的读写实现，绝不再“空操作后返回成功”。
	if (errMsg)
		*errMsg = QStringLiteral("IIIN.DAT 已从网格模块移除，不再支持该导出格式。");
	return false;
}


void MeshModuleController::splitGridByDim(vtkUnstructuredGrid* src,
	vtkSmartPointer<vtkUnstructuredGrid>& outLine,
	vtkSmartPointer<vtkUnstructuredGrid>& outNonLine)
{
	outLine = nullptr;
	outNonLine = nullptr;
	if (!src)
		return;

	if (m_splitCacheSource == src && m_splitCacheNonLine)
	{
		outLine = m_splitCacheLine;
		outNonLine = m_splitCacheNonLine;
		return;
	}

	auto lineIds = vtkSmartPointer<vtkIdList>::New();
	auto nonLineIds = vtkSmartPointer<vtkIdList>::New();

	const vtkIdType nCells = src->GetNumberOfCells();
	for (vtkIdType cid = 0; cid < nCells; ++cid)
	{
		vtkCell* c = src->GetCell(cid);
		if (!c)
			continue;

		const int dim = meshDisplayCellDimensionFast(src, cid);
		if (dim == 1)
		{
			lineIds->InsertNextId(cid);
		}
		else
		{
			nonLineIds->InsertNextId(cid);
		}
	}

	auto sourceWithIds = meshDisplayCopyWithFullCellIds(src);

	if (lineIds->GetNumberOfIds() > 0)
	{
		auto ex = vtkSmartPointer<vtkExtractCells>::New();
		ex->SetInputData(sourceWithIds);
		ex->SetCellList(lineIds);
		ex->Update();
		outLine = vtkUnstructuredGrid::SafeDownCast(ex->GetOutput());
	}

	if (nonLineIds->GetNumberOfIds() > 0)
	{
		auto ex = vtkSmartPointer<vtkExtractCells>::New();
		ex->SetInputData(sourceWithIds);
		ex->SetCellList(nonLineIds);
		ex->Update();
		outNonLine = vtkUnstructuredGrid::SafeDownCast(ex->GetOutput());
	}

	// splitGridByDim 只做维度拆分，不再追加工程专用分组表面。
	// 分组表面属于业务选择/高亮数据，不能混入显示网格；否则打开工程后会显示重复壳。

	m_splitCacheSource = src;
	m_splitCacheLine = outLine;
	m_splitCacheNonLine = outNonLine;
}

vtkSmartPointer<vtkActor> MeshModuleController::createSurfaceActor(vtkPolyData* surface) const
{
	if (!surface)
		return nullptr;

	auto mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
	mapper->SetInputData(surface);
	mapper->ScalarVisibilityOff();

	auto actor = vtkSmartPointer<vtkActor>::New();
	actor->SetMapper(mapper);

	auto* p = actor->GetProperty();
	p->SetColor(0.78, 0.78, 0.78);  // 与导入网格默认色一致
	p->SetSpecular(0.0);            // 避免高光导致“发亮”
	p->SetEdgeVisibility(MeshDisplayStyle::edgesVisible());
	p->SetEdgeColor(0.0, 0.0, 0.0); // 黑色边
	p->SetLineWidth(1.0);

	return actor;
}

vtkSmartPointer<vtkActor> MeshModuleController::createLineActor(vtkUnstructuredGrid* grid) const
{
	if (!grid)
		return nullptr;

	auto mapper = vtkSmartPointer<vtkDataSetMapper>::New();
	mapper->SetInputData(grid);
	mapper->ScalarVisibilityOff();

	auto actor = vtkSmartPointer<vtkActor>::New();
	actor->SetMapper(mapper);

	auto* p = actor->GetProperty();
	p->SetColor(0.78, 0.78, 0.78); // 与面/体网格默认颜色保持一致
	p->SetLineWidth(2.0);
	p->SetSpecular(0.0);
	p->RenderLinesAsTubesOn();

	return actor;
}




vtkSmartPointer<vtkUnstructuredGrid> MeshModuleController::getVtkUnstructuredGridSolid()
{
	return m_previewSurfaceGrid;
}

vtkSmartPointer<vtkUnstructuredGrid> MeshModuleController::getVtkUnstructuredGridLine()
{
	return m_previewLineGrid;
}

bool MeshModuleController::autoGroupingBySpatialBins(int binCount, const QString& targetArrayName,
    int startValue, const QString& groupPrefix, QString* errMsg)
{
    Q_UNUSED(binCount); Q_UNUSED(targetArrayName); Q_UNUSED(startValue); Q_UNUSED(groupPrefix);
    if (errMsg) *errMsg = QStringLiteral("旧 MATYPE/LAYER 自动分组功能已移除");
    return false;
}

bool MeshModuleController::groupByCoordinateRange(double xmin, double xmax, double ymin,
    double ymax, double zmin, double zmax, const QString& targetArrayName, int value,
    const QString& groupName, QString* errMsg)
{
    Q_UNUSED(xmin); Q_UNUSED(xmax); Q_UNUSED(ymin); Q_UNUSED(ymax); Q_UNUSED(zmin); Q_UNUSED(zmax);
    Q_UNUSED(targetArrayName); Q_UNUSED(value); Q_UNUSED(groupName);
    if (errMsg) *errMsg = QStringLiteral("旧 MATYPE/LAYER 范围分组功能已移除");
    return false;
}

void MeshModuleController::applyMeshResultStalePresentation()
{
    // A stale mesh is still a complete previous result. Do not alter its visual
    // appearance: dimming it made result view and CAD-control edit mode look
    // ambiguous. Staleness is represented by the project/tree state and by
    // disabling result-dependent actions until remeshing succeeds.
}

bool MeshModuleController::meshGeometryMatchesCurrentModel() const
{
    const auto bindings = geometryBindingState();
    const auto solids = bindings.value(QStringLiteral("solids")).toArray();
    const auto faces = bindings.value(QStringLiteral("faces")).toArray();
    // Standalone imported meshes do not depend on the project's CAD objects.
    if (solids.isEmpty() && faces.isEmpty()) return true;
    auto* geometry = ServiceRegistry::instance().getService<PreProcessingService>();
    if (!geometry) return false;
    for (const int dim : {3, 2}) {
        const auto references = dim == 3 ? solids : faces;
        if (references.isEmpty()) continue;
        const auto current = geometry->entityBindings(dim);
        if (dim == 3 && m_gridNode &&
            MeshSmeshWorkflowState::mainGeometryScopeForPlan(m_gridNode->getUuid()).all &&
            references.size() != current.size()) return false;
        const auto keyOf = [](const QJsonObject& entity) -> QString {
            const auto owner = entity.value(QStringLiteral("geometry_uuid")).toString();
            const auto revision = entity.value(QStringLiteral("topology_revision")).toString();
            const int index = entity.value(QStringLiteral("subshape_index")).toInt();
            const int dimension = entity.value(QStringLiteral("dim")).toInt();
            if (owner.isEmpty() || revision.isEmpty() || index <= 0 || dimension < 1 || dimension > 3)
                return {};
            return owner + QChar(0x1f) + revision + QChar(0x1f) + QString::number(index)
                + QChar(0x1f) + QString::number(dimension);
        };
        QHash<QString, int> currentIds;
        for (const auto& value : current) {
            const auto entity = value.toObject();
            const QString key = keyOf(entity);
            if (key.isEmpty()) continue;
            if (currentIds.contains(key)) currentIds[key] = 0; // Ambiguous binding.
            else currentIds.insert(key, entity.value(QStringLiteral("id")).toInt());
        }
        QSet<int> matched;
        for (const auto& value : references) {
            const QString key = keyOf(value.toObject());
            const int id = key.isEmpty() ? 0 : currentIds.value(key);
            if (id <= 0 || matched.contains(id)) return false;
            matched.insert(id);
        }
    }
    return true;
}

void MeshModuleController::markMeshSettingsPending(const QString& reason)
{
    if (m_importedGrid && m_importedGrid->GetNumberOfCells() > 0) {
        m_pendingMeshSettingsReason = reason.isEmpty() ? QStringLiteral("网格参数已修改") : reason;
        PublicVariables::instance().set(QStringLiteral("mesh.settings.pending"), true, "mesh");
    }
    // The existing cells, zones, patches and mesh revision remain unchanged.
    refreshMeshUiState();
}

void MeshModuleController::markMeshResultStale(const QString& reason)
{
    if (!m_importedGrid || m_importedGrid->GetNumberOfCells() <= 0)
    {
        refreshMeshUiState();
        return;
    }

    const QString normalized = reason.trimmed().isEmpty()
        ? QStringLiteral("网格控制已修改")
        : reason.trimmed();

    m_meshResultStale = true;
    m_meshResultStaleReason = normalized;
    PublicVariables::instance().set(QStringLiteral("mesh.result.stale"), true, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.result.stale.reason"), normalized, "mesh");

    setMeshResultNodesEnabled(m_gridNode, false);
    applyMeshResultStalePresentation();
    if (m_visualWidgetService)
        m_visualWidgetService->render();

    refreshMeshUiState();
}

void MeshModuleController::markMeshResultFresh()
{
    m_pendingMeshSettingsReason.clear();
    PublicVariables::instance().set(QStringLiteral("mesh.settings.pending"), false, "mesh");
    // Do not discard saved CAD bindings merely because the mesh revision changed.
    // A later setGeneratedGeometryBindings() will replace them with bindings for
    // the new result. Until then, bindings_mesh_id != mesh_id prevents applying
    // an old zone map to a new mesh. This also preserves the old metadata for
    // project recovery and diagnostics instead of silently erasing it.
    QJsonObject state = geometryBindingState();
    const QString previousRevision = state.value(QStringLiteral("mesh_id")).toString();
    if (!state.value(QStringLiteral("solids")).toArray().isEmpty()
        && state.value(QStringLiteral("bindings_mesh_id")).toString().isEmpty()
        && !previousRevision.isEmpty())
        state.insert(QStringLiteral("bindings_mesh_id"), previousRevision);
    state.insert(QStringLiteral("mesh_id"),
                 QUuid::createUuid().toString(QUuid::WithoutBraces));
    PublicVariables::instance().set(QStringLiteral("mesh.geometry.bindings"),
                                    state.toVariantMap(), "mesh");
    m_meshResultStale = false;
    m_meshResultStaleReason.clear();
    PublicVariables::instance().set(QStringLiteral("mesh.result.stale"), false, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.result.stale.reason"), QString(), "mesh");
    setMeshResultNodesEnabled(m_gridNode,
        m_importedGrid && m_importedGrid->GetNumberOfCells() > 0);
    refreshMeshUiState();
}

void MeshModuleController::markMeshControlsChangedForPlan(const QString& planUuid, const QString& reason)
{
    if (planOwnsCurrentResult(planUuid)) {
        if (reason == QStringLiteral("网格作用范围已修改"))
            markMeshResultStale(reason);
        else
            markMeshSettingsPending(reason);
    } else {
        refreshMeshUiState();
    }
}

void MeshModuleController::markMeshControlsChanged(const QString& reason)
{
    markMeshControlsChangedForPlan(m_activePlanUuid, reason);
}

namespace
{
    bool sameEdgeControlRules(const QVector<EdgeControlRule>& a, const QVector<EdgeControlRule>& b)
    {
        if (a.size() != b.size()) return false;
        for (int i = 0; i < a.size(); ++i)
            if (a[i].planUuid != b[i].planUuid ||
                a[i].methodUuid != b[i].methodUuid ||
                a[i].ownerTaskKind != b[i].ownerTaskKind ||
                a[i].ownerTaskUuid != b[i].ownerTaskUuid ||
                a[i].edgeIds != b[i].edgeIds ||
                a[i].partitionEdgeRefs != b[i].partitionEdgeRefs ||
                a[i].divisions != b[i].divisions ||
                !qFuzzyCompare(a[i].bias + 1.0, b[i].bias + 1.0))
                return false;
        return true;
    }

    bool sameFaceControlRules(const QVector<FaceControlRule>& a, const QVector<FaceControlRule>& b)
    {
        if (a.size() != b.size()) return false;
        for (int i = 0; i < a.size(); ++i)
            if (a[i].planUuid != b[i].planUuid ||
                a[i].methodUuid != b[i].methodUuid ||
                a[i].ownerTaskKind != b[i].ownerTaskKind ||
                a[i].ownerTaskUuid != b[i].ownerTaskUuid ||
                a[i].faceIds != b[i].faceIds ||
                a[i].partitionFaceRefs != b[i].partitionFaceRefs ||
                !qFuzzyCompare(a[i].localSizeFactor + 1.0, b[i].localSizeFactor + 1.0) ||
                a[i].curvatureRefine != b[i].curvatureRefine ||
                a[i].curvatureElementsPer2Pi != b[i].curvatureElementsPer2Pi ||
                a[i].minimumSizeMode != b[i].minimumSizeMode ||
                !qFuzzyCompare(a[i].manualMinimumSize + 1.0,b[i].manualMinimumSize + 1.0))
                return false;
        return true;
    }

    bool sameVolumeControlRules(const QVector<VolumeControlRule>& a, const QVector<VolumeControlRule>& b)
    {
        if (a.size() != b.size()) return false;
        for (int i = 0; i < a.size(); ++i)
            if (a[i].planUuid != b[i].planUuid ||
                a[i].methodUuid != b[i].methodUuid ||
                a[i].ownerTaskKind != b[i].ownerTaskKind ||
                a[i].ownerTaskUuid != b[i].ownerTaskUuid ||
                a[i].volumeIds != b[i].volumeIds ||
                !qFuzzyCompare(a[i].localSizeFactor + 1.0, b[i].localSizeFactor + 1.0))
                return false;
        return true;
    }

    template <typename Rule>
    bool meshControlRuleBelongsToPlan(const Rule& rule, const QString& planUuid)
    {
        if (planUuid.trimmed().isEmpty()) return false;
        const QString owner = !rule.planUuid.trimmed().isEmpty()
            ? rule.planUuid.trimmed() : rule.ownerTaskUuid.trimmed();
        return owner == planUuid.trimmed();
    }

    template <typename Rule>
    QVector<Rule> meshControlRulesForPlan(const QVector<Rule>& rules, const QString& planUuid)
    {
        QVector<Rule> out;
        for (const Rule& rule : rules)
            if (meshControlRuleBelongsToPlan(rule, planUuid))
                out.push_back(rule);
        return out;
    }
}

void MeshModuleController::setEdgeControlRules(const QVector<EdgeControlRule>& rules)
{
    if (sameEdgeControlRules(m_edgeRules, rules))
        return;
    const bool affectsCurrentResult = !m_resultPlanUuid.isEmpty() &&
        !sameEdgeControlRules(meshControlRulesForPlan(m_edgeRules, m_resultPlanUuid),
                              meshControlRulesForPlan(rules, m_resultPlanUuid));
    m_edgeRules = rules;
    if (affectsCurrentResult) markMeshSettingsPending(QStringLiteral("边尺寸已修改"));
    else refreshMeshUiState();
}

void MeshModuleController::setFaceControlRules(const QVector<FaceControlRule>& rules)
{
    if (sameFaceControlRules(m_faceRules, rules))
        return;
    const bool affectsCurrentResult = !m_resultPlanUuid.isEmpty() &&
        !sameFaceControlRules(meshControlRulesForPlan(m_faceRules, m_resultPlanUuid),
                              meshControlRulesForPlan(rules, m_resultPlanUuid));
    m_faceRules = rules;
    if (affectsCurrentResult) markMeshSettingsPending(QStringLiteral("面尺寸已修改"));
    else refreshMeshUiState();
}

void MeshModuleController::setVolumeControlRules(const QVector<VolumeControlRule>& rules)
{
    if (sameVolumeControlRules(m_volumeRules, rules))
        return;
    const bool affectsCurrentResult = !m_resultPlanUuid.isEmpty() &&
        !sameVolumeControlRules(meshControlRulesForPlan(m_volumeRules, m_resultPlanUuid),
                                meshControlRulesForPlan(rules, m_resultPlanUuid));
    m_volumeRules = rules;
    if (affectsCurrentResult) markMeshSettingsPending(QStringLiteral("体尺寸已修改"));
    else refreshMeshUiState();
}

QVector<EdgeControlRule> MeshModuleController::edgeControlRules() const
{
	return m_edgeRules;
}

QVector<FaceControlRule> MeshModuleController::faceControlRules() const
{
	return m_faceRules;
}

QVector<VolumeControlRule> MeshModuleController::volumeControlRules() const
{
	return m_volumeRules;
}
