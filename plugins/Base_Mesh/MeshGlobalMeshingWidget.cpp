#include "MeshCompactDoubleSpinBox.h"
#include "MeshGlobalMeshingWidget.h"
#include "core/MeshSettingsUi.h"
#include "MeshModuleController.h"
#include "ui_MeshGlobalMeshingWidget.h"

#include <QCoreApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QSet>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QFileInfo>
#include <QFile>
#include <QSaveFile>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QMessageBox>
#include <QMetaObject>
#include <QThread>
#include <QUrl>
#include <QVariant>
#include <algorithm>
#include <cmath>

#include <BRep_Builder.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <STEPControl_Writer.hxx>
#include <TopoDS_Compound.hxx>

#include <MeshGridIO.h>
#include <ServiceRegistry.h>
#include <gmsh.h>

#include <vtkActor.h>
#include <vtkDataSetMapper.h>
#include <vtkProperty.h>
#include <vtkUnstructuredGrid.h>
#include <vtkUnstructuredGridReader.h>

#include "services/MeshModuleControllerService.h"
#include "services/PreProcessingService.h"
#include "services/VisualWidgetService.h"
#include "PublicConstants.h"
#include "PublicVariables.h"
#include "core/MeshGlobalWorker.h"
#include "core/SmeshRuntime.h"
#include "core/MeshingPlan.h"
#include "core/NetgenSizing.h"
#include "core/MeshAutoSizing.h"
#include "core/GmshSizing.h"
#include "core/MeshSmeshWorkflowState.h"
#include "core/SmeshShapeIndexMap.h"
#include "core/MeshLengthUnit.h"
#include <mesh/MeshWorkingPaths.h>
#include "MeshBoundaryLayerConfig.h"

namespace
{
constexpr int kBaseAutoTet = 0;
constexpr int kBaseAdvancedTet = 1;
constexpr int kBaseHexDominant = 2;
constexpr int kBaseSurfaceTri = 10;
constexpr int kBaseSurfaceQuad = 11;

int baseMethodChoiceFromLegacy(int dimension, int backend, int elemType)
{
    if (dimension == 2)
        return elemType == 2 ? kBaseSurfaceQuad : kBaseSurfaceTri;
    if (elemType == 4) return kBaseHexDominant;
    return backend == 0 ? kBaseAutoTet : kBaseAdvancedTet;
}
}

MeshGlobalMeshingWidget::MeshGlobalMeshingWidget(QWidget* parent)
    : BasePage("MeshGlobalMeshingWidget"), ui(new Ui::MeshGlobalMeshingWidget)
{
    ui->setupUi(this);
    ui->verticalLayout->insertWidget(0, m_selectionPresentation.createViewSelector(this));
    m_stopButton = new QPushButton(tr("终止生成"), this);
    m_stopButton->setObjectName(QStringLiteral("stopMeshGeneration"));
    m_stopButton->setEnabled(false);
    m_stopButton->setToolTip(tr("独立试划分：可立即结束NETGEN子进程；正式增量生成：当前实体结束后停止。"));
    ui->horizontalLayout->insertWidget(ui->horizontalLayout->indexOf(ui->generateButton), m_stopButton);
    connect(m_stopButton, &QPushButton::clicked, this, &MeshGlobalMeshingWidget::requestStopMesh);

    m_configurationSummary = new QLabel(this);
    m_configurationSummary->setWordWrap(true);
    m_configurationSummary->setStyleSheet(QStringLiteral("color: palette(text);"));
    m_configurationSummary->setText(tr("配置网格方法与作用域；全部实体和指定实体使用同一套生成流程。"));
    ui->verticalLayout->insertWidget(2, m_configurationSummary);

    initCombos();
    initNetgenAdvancedUi();
    initGmshSizingUi();

    // A single density entry works for both Gmsh and SMESH. Existing project
    // parameters remain untouched until the user explicitly selects a preset.
    m_densityGroup = new QGroupBox(tr("网格控制"), this);
    m_densityGroup->setObjectName(QStringLiteral("meshDensityGroup"));
    auto* densityLayout = new QVBoxLayout(m_densityGroup);
    m_lengthUnitHint = new QLabel(m_densityGroup);
    m_lengthUnitHint->setObjectName(QStringLiteral("meshLengthUnitHint"));
    m_lengthUnitHint->setWordWrap(true);
    m_lengthUnitHint->setToolTip(MeshLengthUnit::help());
    densityLayout->addWidget(m_lengthUnitHint);
    auto* quickMethodLayout = new QHBoxLayout();
    auto* quickMethodLabel = new QLabel(tr("网格方法"), m_densityGroup);
    m_quickMethod = new QComboBox(m_densityGroup);
    m_quickMethod->setObjectName(QStringLiteral("meshQuickMethod"));
    quickMethodLayout->addWidget(quickMethodLabel);
    quickMethodLayout->addWidget(m_quickMethod, 1);
    densityLayout->addLayout(quickMethodLayout);
    auto* densityRow = new QHBoxLayout();
    densityRow->addWidget(new QLabel(tr("默认尺寸预设"), m_densityGroup));
    m_densityPreset = new QComboBox(m_densityGroup);
    m_densityPreset->setObjectName(QStringLiteral("meshDensityPreset"));
    m_densityPreset->addItem(tr("较少（根据几何）"), QStringLiteral("few"));
    m_densityPreset->addItem(tr("标准（根据几何）"), QStringLiteral("normal"));
    m_densityPreset->addItem(tr("精细（根据几何）"), QStringLiteral("fine"));
    m_densityPreset->addItem(tr("自定义参数"), QStringLiteral("custom"));
    densityRow->addWidget(m_densityPreset, 1);
    densityLayout->addLayout(densityRow);
    // The old target-size spin box lives in a hidden advanced group. Keep an
    // always-visible, editable control in the simple workflow.
    auto* sizeRow = new QHBoxLayout();
    sizeRow->addWidget(new QLabel(tr("目标尺寸"), m_densityGroup));
    m_quickTargetSize = new MeshCompactDoubleSpinBox(m_densityGroup);
    m_quickTargetSize->setObjectName(QStringLiteral("meshQuickTargetSize"));
    m_quickTargetSize->setDecimals(ui->dsMax->decimals());
    m_quickTargetSize->setRange(ui->dsMax->minimum(), ui->dsMax->maximum());
    m_quickTargetSize->setSingleStep(ui->dsMax->singleStep());
    m_quickTargetSize->setValue(ui->dsMax->value() * ui->dsFactor->value());
    m_quickTargetSize->setToolTip(tr("默认四面体作用域的目标尺寸；其他四面体节点可独立覆盖。与模型采用相同长度单位。"));
    sizeRow->addWidget(m_quickTargetSize, 1);
    densityLayout->addLayout(sizeRow);
    auto* precisionRow = new QHBoxLayout();
    m_netgenQuickPrecisionLabel = new QLabel(tr("SMESH 精细度"), m_densityGroup);
    precisionRow->addWidget(m_netgenQuickPrecisionLabel);
    m_netgenQuickPrecision = new QComboBox(m_densityGroup);
    m_netgenQuickPrecision->setObjectName(QStringLiteral("meshNetgenQuickPrecision"));
    m_netgenQuickPrecision->addItem(tr("经济（较粗）"), 1);
    m_netgenQuickPrecision->addItem(tr("标准"), 2);
    m_netgenQuickPrecision->addItem(tr("精细"), 3);
    m_netgenQuickPrecision->addItem(tr("自定义参数"), -1);
    m_netgenQuickPrecision->setToolTip(tr("NETGEN 原生精细度会影响边分段、曲率细化和尺寸增长率，但不设置单元数量上限。要减少体单元，请选择“较少”网格量并检查局部规则。"));
    precisionRow->addWidget(m_netgenQuickPrecision, 1);
    densityLayout->addLayout(precisionRow);
    m_densityHint = new QLabel(m_densityGroup);
    m_densityHint->setObjectName(QStringLiteral("meshDensityExplanation"));
    m_densityHint->setWordWrap(true);
    densityLayout->addWidget(m_densityHint);
    m_reduceMeshButton = new QPushButton(tr("减少网格数量"), m_densityGroup);
    m_reduceMeshButton->setObjectName(QStringLiteral("meshReduceQuantity"));
    m_reduceMeshButton->setToolTip(tr("每次将默认四面体目标尺寸增大一倍；独立 SubMesh 参数保持不变。保留精细度、曲率和最小尺寸方式。"));
    densityLayout->addWidget(m_reduceMeshButton);
    m_showExpertSettings = new QCheckBox(tr("显示高级参数"), m_densityGroup);
    m_showExpertSettings->setObjectName(QStringLiteral("meshShowExpertSettings"));
    m_showExpertSettings->setChecked(false);
    densityLayout->addWidget(m_showExpertSettings);
    ui->verticalLayout->insertWidget(ui->verticalLayout->indexOf(ui->groupParams), m_densityGroup);
    connect(m_densityPreset, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        if (m_initializingUi || m_applyingDensityPreset) return;
        if (m_densityPreset->currentData().toString() != QStringLiteral("custom"))
            applyDensityPreset();
        updateSimpleSizingUi();
        notifyMeshPlanChanged(tr("整体网格量已修改"));
    });
    connect(m_quickTargetSize, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double value) {
                if (m_initializingUi || m_applyingDensityPreset) return;
                // The quick control edits the effective (factored) size.
                ui->dsFactor->setValue(1.0);
                ui->dsMax->setValue(value);
            });
    connect(m_netgenQuickPrecision, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) {
                if (m_initializingUi || m_applyingDensityPreset) return;
                const int fineness = m_netgenQuickPrecision->currentData().toInt();
                if (fineness < 0) return;  // Display-only for custom/curvature-off.
                // Change the two hidden native controls as a single transaction.
                // Previously each signal could refresh a stale parameter summary.
                switchToCustomPreset();
                {
                    const QSignalBlocker bCurve(m_netgenSurfaceCurvature), bFine(m_netgenFineness);
                    m_netgenFineness->setCurrentIndex(m_netgenFineness->findData(fineness));
                }
                PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.fineness"), fineness, "mesh");
                updateNetgenAdvancedUi();
                updateSimpleSizingUi();
                notifyMeshPlanChanged(tr("NETGEN 曲面精度已修改"));
                refreshConfigurationSummary();
            });
    connect(m_showExpertSettings, &QCheckBox::toggled, this, [this]() {
        updateBackendHint();
        updateSimpleSizingUi();
    });
    connect(m_reduceMeshButton, &QPushButton::clicked, this, [this]() {
        // Root controls are defaults, never an edit of independent SubMeshes.
        switchToCustomPreset();
        ui->dsMax->setValue(std::min(ui->dsMax->maximum(), ui->dsMax->value() * 2.0));
        m_presetBaseSize = ui->dsMax->value() * ui->dsFactor->value();
        updateSimpleSizingUi();
        notifyMeshPlanChanged(tr("默认尺寸上限已增大一倍"));
    });
    connect(m_quickMethod, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (m_initializingUi || idx < 0) return;
        const int legacyIndex = ui->cmbBackend->findData(m_quickMethod->itemData(idx));
        if (legacyIndex >= 0 && legacyIndex != ui->cmbBackend->currentIndex())
            ui->cmbBackend->setCurrentIndex(legacyIndex);
    });

    // Scope is intrinsic to the default Tet operation. "All" means selecting
    // every solid; it is NOT a second, independent global meshing operation.
    m_defaultTetScopeGroup = new QGroupBox(tr("作用域"), this);
    auto* defaultLayout = new QVBoxLayout(m_defaultTetScopeGroup);
    m_defaultTetScopeMode = new QComboBox(m_defaultTetScopeGroup);
    m_defaultTetScopeMode->addItem(tr("全部实体"), true);
    m_defaultTetScopeMode->addItem(tr("指定实体"), false);
    defaultLayout->addWidget(m_defaultTetScopeMode);
    m_defaultTetScopeFilter = new QLineEdit(m_defaultTetScopeGroup);
    m_defaultTetScopeFilter->setPlaceholderText(tr("查找实体名称或编号"));
    defaultLayout->addWidget(m_defaultTetScopeFilter);
    m_defaultTetScopeList = new QListWidget(m_defaultTetScopeGroup);
    m_defaultTetScopeList->setSelectionMode(QAbstractItemView::NoSelection);
    m_defaultTetScopeList->setMinimumHeight(160);
    defaultLayout->addWidget(m_defaultTetScopeList);
    m_defaultTetScopeHint = new QLabel(m_defaultTetScopeGroup);
    m_defaultTetScopeHint->setWordWrap(true);
    defaultLayout->addWidget(m_defaultTetScopeHint);
    auto* defaultActions = new QHBoxLayout();
    auto* selectAll = new QPushButton(tr("全选"), m_defaultTetScopeGroup);
    auto* clearAll = new QPushButton(tr("清空"), m_defaultTetScopeGroup);
    auto* saveScope = new QPushButton(tr("保存作用域"), m_defaultTetScopeGroup);
    defaultActions->addWidget(selectAll);
    defaultActions->addWidget(clearAll);
    defaultActions->addWidget(saveScope);
    defaultLayout->addLayout(defaultActions);
    ui->verticalLayout->insertWidget(ui->verticalLayout->indexOf(ui->horizontalLayout), m_defaultTetScopeGroup);
    connect(m_defaultTetScopeMode, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, [this]() { updateDefaultTetScopeUi(); });
    connect(m_defaultTetScopeFilter, &QLineEdit::textChanged, this, [this](const QString& filter) {
        for (int i = 0; i < m_defaultTetScopeList->count(); ++i) {
            auto* item = m_defaultTetScopeList->item(i);
            item->setHidden(!item->text().contains(filter, Qt::CaseInsensitive));
        }
    });
    connect(m_defaultTetScopeList, &QListWidget::itemChanged, this,
        [this](QListWidgetItem*) { updateDefaultTetScopeUi(); });
    connect(selectAll, &QPushButton::clicked, this, [this]() {
        for (int i = 0; i < m_defaultTetScopeList->count(); ++i)
            m_defaultTetScopeList->item(i)->setCheckState(Qt::Checked);
        updateDefaultTetScopeUi();
    });
    connect(clearAll, &QPushButton::clicked, this, [this]() {
        for (int i = 0; i < m_defaultTetScopeList->count(); ++i)
            m_defaultTetScopeList->item(i)->setCheckState(Qt::Unchecked);
        updateDefaultTetScopeUi();
    });
    connect(saveScope, &QPushButton::clicked, this, [this]() { saveDefaultTetScope(); });
    updateDefaultTetScopeUi();

    auto* scopeGroup = new QGroupBox(tr("局部网格控制"), this);
    scopeGroup->setObjectName("meshScopeGroup");
    auto* scopeLayout = new QVBoxLayout(scopeGroup);
    m_meshSizeHint = new QLabel(scopeGroup);
    m_meshSizeHint->setObjectName("meshSizeHint");
    m_meshSizeHint->setWordWrap(true);
    scopeLayout->addWidget(m_meshSizeHint);
    m_domainSettings = new QPushButton(tr("按体加密…"), scopeGroup);
    m_domainSettings->setObjectName("domainMeshSettings");
    scopeLayout->addWidget(m_domainSettings);
    auto* addTetOperation = new QPushButton(tr("添加网格…"), scopeGroup);
    addTetOperation->setToolTip(tr("在 Mesh 下添加‘网格 2、网格 3……’，可分别选择实体和目标尺寸。"));
    scopeLayout->addWidget(addTetOperation);
    m_faceSettings = new QPushButton(tr("按面加密…"), scopeGroup);
    m_faceSettings->setObjectName("faceMeshSettings");
    scopeLayout->addWidget(m_faceSettings);
    auto* edgeSettings = new QPushButton(tr("按边加密…"), scopeGroup);
    edgeSettings->setObjectName("edgeMeshSettings");
    scopeLayout->addWidget(edgeSettings);
    m_meshSizeResult = new QLabel(tr("网格数量将在生成后显示（不保证精确数量）。"), scopeGroup);
    m_meshSizeResult->setObjectName("meshSizeResult");
    m_meshSizeResult->setWordWrap(true);
    m_meshSizeResult->setTextInteractionFlags(Qt::TextSelectableByMouse);
    scopeLayout->addWidget(m_meshSizeResult);
    ui->verticalLayout->insertWidget(ui->verticalLayout->indexOf(ui->horizontalLayout), scopeGroup);
    auto openControl = [this](const char* method) {
        if (auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
            if (auto* obj = dynamic_cast<QObject*>(svc))
                QMetaObject::invokeMethod(obj, method, Qt::DirectConnection);
    };
    connect(m_domainSettings, &QPushButton::clicked, this, [openControl]() { openControl("openDomainMeshSettings"); });
    connect(m_faceSettings, &QPushButton::clicked, this, [openControl]() { openControl("openFaceMeshSettings"); });
    connect(edgeSettings, &QPushButton::clicked, this, [openControl]() { openControl("openEdgeMeshSettings"); });
    connect(addTetOperation, &QPushButton::clicked, this, [openControl]() {
        openControl("addSmeshTetOperation");
    });

    connect(ui->cmbDim, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MeshGlobalMeshingWidget::onDimChanged);
    connect(ui->cmbBackend, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MeshGlobalMeshingWidget::onBaseMethodChanged);

    // Any change to the formal Mesh configuration invalidates the previous
    // result, but the old mesh remains visible as a reference until regeneration.
    auto configurationChanged = [this]() {
        updateGmshSizingUi();
        updateSimpleSizingUi();
        notifyMeshPlanChanged(tr("网格设置已修改"));
    };
    connect(ui->cmbDim, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [configurationChanged](int) { configurationChanged(); });
    connect(ui->cmbBackend, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [configurationChanged](int) { configurationChanged(); });
    connect(ui->cmbAlgo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, configurationChanged](int) { switchToCustomPreset(); configurationChanged(); });
    connect(ui->dsMin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this, configurationChanged](double) { switchToCustomPreset(); configurationChanged(); });
    connect(ui->dsMax, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this, configurationChanged](double value) {
                if (!m_initializingUi && !m_applyingDensityPreset) {
                    switchToCustomPreset();
                    m_presetBaseSize = value * ui->dsFactor->value();
                }
                configurationChanged();
            });
    connect(ui->dsFactor, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this, configurationChanged](double value) {
                switchToCustomPreset();
                if (!m_initializingUi && !m_applyingDensityPreset)
                    m_presetBaseSize = ui->dsMax->value() * value;
                configurationChanged();
            });
    connect(ui->spSmooth, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [configurationChanged](int) { configurationChanged(); });
    connect(ui->chkFix, &QCheckBox::toggled, this,
            [configurationChanged](bool) { configurationChanged(); });
    connect(ui->dsTol, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [configurationChanged](double) { configurationChanged(); });

    onDimChanged(ui->cmbDim->currentIndex());
    const QVariant savedAlgorithm = PublicVariables::instance().get(QStringLiteral("mesh.global.algorithm"));
    const int savedAlgorithmIndex = savedAlgorithm.isValid() ? ui->cmbAlgo->findData(savedAlgorithm.toInt()) : -1;
    if (savedAlgorithmIndex >= 0) ui->cmbAlgo->setCurrentIndex(savedAlgorithmIndex);
    beforeLoad();
    m_initializingUi = false;
    updateSimpleSizingUi();
    persistBaseSettings();
    refreshConfigurationSummary();
}

void MeshGlobalMeshingWidget::setMeshTaskIdentity(const QString& kind, const QString& uuid, const QString& displayName)
{
    m_meshTaskKind = kind.trimmed();
    m_meshTaskUuid = uuid.trimmed();
    m_meshTaskName = displayName.trimmed();
    setProperty("meshTaskKind", m_meshTaskKind);
    setProperty("meshTaskUuid", m_meshTaskUuid);
    reloadDefaultTetScope();
    refreshConfigurationSummary();
}

void MeshGlobalMeshingWidget::generateMesh()
{
    if (!saveDefaultTetScope()) return;
    // The page is the authoritative Mesh root. Let the controller decide
    // whether the final run is base-only or base + scoped Sweep methods.
    auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (auto* obj = svc ? dynamic_cast<QObject*>(svc) : nullptr)
    {
        if (QMetaObject::invokeMethod(obj, "generateCurrentMeshConfiguration", Qt::DirectConnection))
            return;
    }
    onGenerate();
}

bool MeshGlobalMeshingWidget::commitDefaultTetScope()
{
    return saveDefaultTetScope();
}

void MeshGlobalMeshingWidget::generateBaseMesh()
{
    m_requestedTetTasks.clear();
    m_requestedTetPreview = false;
    m_requestedTetIncremental = false;
    onGenerate();
}

void MeshGlobalMeshingWidget::generateBaseMeshForTetTasks(
    const QVector<MeshSmeshWorkflowState::TetTask>& tasks, bool previewOnly)
{
    m_requestedTetTasks = tasks;
    m_requestedTetPreview = previewOnly;
    m_requestedTetIncremental = false;
    onGenerate();
}

void MeshGlobalMeshingWidget::generateBaseMeshForTetIncremental(
    const QVector<MeshSmeshWorkflowState::TetTask>& tasks)
{
    m_requestedTetTasks = tasks;
    m_requestedTetPreview = false;
    m_requestedTetIncremental = true;
    onGenerate();
}

double MeshGlobalMeshingWidget::baseVolumeSize() const
{
    return ui && ui->dsMax ? ui->dsMax->value() : 5.0;
}

MeshGlobalMeshingWidget::~MeshGlobalMeshingWidget()
{
	if (m_thread)
	{
        if (m_thread->isRunning() && m_canCancelNativeTet) {
            m_thread->requestInterruption();
            SmeshRuntime::requestImmediateCancel(true);
            SmeshRuntime::setTetCancellation(true);
        }
		m_thread->quit();
		m_thread->wait();
		delete m_thread;
		m_thread = nullptr;
	}
	delete ui;
}

void MeshGlobalMeshingWidget::notifyMeshPlanChanged(const QString& reason)
{
	if (m_initializingUi) return;
	persistBaseSettings();
	refreshConfigurationSummary();
	auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
	if (!svc) return;
	if (auto* obj = dynamic_cast<QObject*>(svc))
	{
		QMetaObject::invokeMethod(obj, "markMeshControlsChangedForPlan", Qt::DirectConnection,
			Q_ARG(QString, m_meshTaskUuid),
			Q_ARG(QString, reason.trimmed().isEmpty() ? tr("网格设置已修改") : reason));
		QMetaObject::invokeMethod(obj, "refreshMeshUiState", Qt::DirectConnection);
	}
}

void MeshGlobalMeshingWidget::persistBaseSettings()
{
    if (!ui) return;
    const int dim = ui->cmbDim->currentData().toInt();
    const int choice = ui->cmbBackend->currentData().toInt();
    PublicVariables::instance().set(QStringLiteral("mesh.global.dimension"), dim, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.backend"), selectedBackendCode(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.elemType"), selectedElementTypeCode(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.algorithm"), ui->cmbAlgo->currentData().toInt(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.baseMethodChoice"), choice, "mesh");
    PublicVariables::instance().set(dim == 2 ? QStringLiteral("mesh.global.baseMethod2D")
                                             : QStringLiteral("mesh.global.baseMethod3D"), choice, "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.lenMin"), ui->dsMin->value(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.lenMax"), ui->dsMax->value(), "mesh");
    if (m_densityPreset) {
        PublicVariables::instance().set(QStringLiteral("mesh.global.densityPreset"),
            m_densityPreset->currentData().toString(), "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.global.densityPresetBase"),
            m_presetBaseSize, "mesh");
    }
    PublicVariables::instance().set(QStringLiteral("mesh.global.sizeFactor"), ui->dsFactor->value(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.smoothing"), ui->spSmooth->value(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.fixShape"), ui->chkFix->isChecked(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.tolerance"), ui->dsTol->value(), "mesh");
    if (m_netgenMinSizeMode)
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.automaticMinSize"),
                                        m_netgenMinSizeMode->currentData().toBool(), "mesh");
    if (m_gmshMinSizeMode) {
        PublicVariables::instance().set("mesh.gmsh.automaticMinSize", m_gmshMinSizeMode->currentData().toBool(), "mesh");
        PublicVariables::instance().set("mesh.gmsh.curvatureElements",
            m_gmshCurvature->isChecked() ? m_gmshCurvatureElements->value() : 0, "mesh");
        PublicVariables::instance().set("mesh.gmsh.surfaceAlgorithm", m_gmshSurfaceAlgorithm->currentData().toInt(), "mesh");
        PublicVariables::instance().set("mesh.gmsh.extendFromBoundary", m_gmshExtendFromBoundary->currentData().toInt(), "mesh");
        PublicVariables::instance().set("mesh.gmsh.transitionDistanceFactor",m_gmshTransitionDistance->value(),"mesh");
    }
}

void MeshGlobalMeshingWidget::reloadDefaultTetScope()
{
    if (!m_defaultTetScopeList || m_meshTaskUuid.isEmpty()) return;
    auto* service = ServiceRegistry::instance().getService<PreProcessingService>();
    const auto scope = MeshSmeshWorkflowState::defaultTetScopeForPlan(m_meshTaskUuid);
    const QSignalBlocker blockMode(m_defaultTetScopeMode);
    const QSignalBlocker blockList(m_defaultTetScopeList);
    m_defaultTetScopeMode->setCurrentIndex(scope.all ? 0 : 1);
    m_defaultTetScopeList->clear();
    QSet<int> selected;
    for (int id : scope.volumeUiIds) selected.insert(id);
    if (service)
        for (const auto& value : service->entityBindings(3)) {
            const QJsonObject obj = value.toObject();
            const int id = obj.value(QStringLiteral("id")).toInt();
            if (id <= 0) continue;
            const QString name = obj.value(QStringLiteral("name")).toString().trimmed();
            auto* item = new QListWidgetItem(name.isEmpty() ? tr("实体 %1").arg(id)
                : tr("%1（实体 %2）").arg(name).arg(id), m_defaultTetScopeList);
            item->setData(Qt::UserRole, id);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(selected.contains(id) ? Qt::Checked : Qt::Unchecked);
        }
    updateDefaultTetScopeUi();
}

void MeshGlobalMeshingWidget::updateDefaultTetScopeUi()
{
    if (!m_defaultTetScopeGroup) return;
    const bool all = m_defaultTetScopeMode->currentData().toBool();
    m_defaultTetScopeList->setVisible(!all);
    m_defaultTetScopeFilter->setVisible(!all);
    int checked = 0;
    for (int i = 0; i < m_defaultTetScopeList->count(); ++i)
        if (m_defaultTetScopeList->item(i)->checkState() == Qt::Checked) ++checked;
    m_defaultTetScopeHint->setText(all
        ? tr("包含全部 %1 个实体；四面体或扫掠子节点优先。")
              .arg(m_defaultTetScopeList->count())
        : tr("已选 %1/%2 个实体；未分配的实体不参与本次计算。")
              .arg(checked).arg(m_defaultTetScopeList->count()));
}

bool MeshGlobalMeshingWidget::saveDefaultTetScope()
{
    if (m_meshTaskUuid.isEmpty()) return false;
    MeshSmeshWorkflowState::DefaultTetScope scope;
    scope.all = m_defaultTetScopeMode->currentData().toBool();
    for (int i = 0; i < m_defaultTetScopeList->count(); ++i) {
        const auto* item = m_defaultTetScopeList->item(i);
        if (item->checkState() == Qt::Checked)
            scope.volumeUiIds.push_back(item->data(Qt::UserRole).toInt());
    }
    if (!scope.all && scope.volumeUiIds.isEmpty()) {
        QMessageBox::information(this, tr("四面体作用域"), tr("请至少选择一个实体。"));
        return false;
    }
    const auto old = MeshSmeshWorkflowState::defaultTetScopeForPlan(m_meshTaskUuid);
    QSet<int> oldIds, newIds;
    for (int id : old.volumeUiIds) oldIds.insert(id);
    for (int id : scope.volumeUiIds) newIds.insert(id);
    if (old.all != scope.all || (!scope.all && oldIds != newIds)) {
        MeshSmeshWorkflowState::setDefaultTetScopeForPlan(m_meshTaskUuid, scope);
        notifyMeshPlanChanged(tr("默认四面体作用域已修改"));
    }
    updateDefaultTetScopeUi();
    return true;
}

void MeshGlobalMeshingWidget::beforeLoad()
{
    if (!m_initializingUi) m_selectionPresentation.enter();
    refreshLengthUnitUi();
    const bool oldInitializing = m_initializingUi;
    m_initializingUi = true;

    const QVariant dimValue = PublicVariables::instance().get(QStringLiteral("mesh.global.dimension"));
    const int savedDim = dimValue.isValid() && dimValue.toInt() == 2 ? 2 : 3;
    {
        QSignalBlocker blocker(ui->cmbDim);
        const int dimIdx = ui->cmbDim->findData(savedDim);
        if (dimIdx >= 0) ui->cmbDim->setCurrentIndex(dimIdx);
    }

    const QVariant backendValue = PublicVariables::instance().get(QStringLiteral("mesh.global.backend"));
    const QVariant elemValue = PublicVariables::instance().get(QStringLiteral("mesh.global.elemType"));
    const int backend = backendValue.isValid() ? std::clamp(backendValue.toInt(), 0, 1) : 0;
    const int elemType = elemValue.isValid() ? elemValue.toInt() : (savedDim == 2 ? 1 : 3);
    refreshBaseMethodCombo(savedDim, backend, elemType);
    if (m_quickMethod) {
        const QSignalBlocker blocker(m_quickMethod);
        m_quickMethod->clear();
        for (int i = 0; i < ui->cmbBackend->count(); ++i)
            m_quickMethod->addItem(ui->cmbBackend->itemText(i), ui->cmbBackend->itemData(i));
        m_quickMethod->setCurrentIndex(ui->cmbBackend->currentIndex());
    }

    {
        QSignalBlocker bMin(ui->dsMin), bMax(ui->dsMax), bFactor(ui->dsFactor),
            bSmooth(ui->spSmooth), bFix(ui->chkFix), bTol(ui->dsTol);
        auto restoreDouble = [](const QString& key, double fallback)
        {
            const QVariant v = PublicVariables::instance().get(key);
            return v.isValid() ? v.toDouble() : fallback;
        };
        ui->dsMin->setValue(restoreDouble(QStringLiteral("mesh.global.lenMin"), ui->dsMin->value()));
        ui->dsMax->setValue(restoreDouble(QStringLiteral("mesh.global.lenMax"), ui->dsMax->value()));
        ui->dsFactor->setValue(restoreDouble(QStringLiteral("mesh.global.sizeFactor"), ui->dsFactor->value()));
        const QVariant smoothing = PublicVariables::instance().get(QStringLiteral("mesh.global.smoothing"));
        if (smoothing.isValid()) ui->spSmooth->setValue(smoothing.toInt());
        const QVariant fix = PublicVariables::instance().get(QStringLiteral("mesh.global.fixShape"));
        if (fix.isValid()) ui->chkFix->setChecked(fix.toBool());
        ui->dsTol->setValue(restoreDouble(QStringLiteral("mesh.global.tolerance"), ui->dsTol->value()));
    }

    loadNetgenAdvancedSettings();
    loadGmshSizingSettings();
    {
        const QVariant preset = PublicVariables::instance().get(QStringLiteral("mesh.global.densityPreset"));
        const QString value = preset.isValid() ? preset.toString() : QStringLiteral("custom");
        const int idx = m_densityPreset->findData(value);
        const QSignalBlocker blocker(m_densityPreset);
        m_densityPreset->setCurrentIndex(idx < 0 ? m_densityPreset->findData(QStringLiteral("custom")) : idx);
        const QVariant storedBase = PublicVariables::instance().get(QStringLiteral("mesh.global.densityPresetBase"));
        m_presetBaseSize = storedBase.isValid() && storedBase.toDouble() > 0
            ? storedBase.toDouble() : ui->dsMax->value() * ui->dsFactor->value();
    }
    refreshAlgoCombo(savedDim);
    const QVariant savedAlgorithm = PublicVariables::instance().get(QStringLiteral("mesh.global.algorithm"));
    const int savedAlgorithmIndex = savedAlgorithm.isValid() ? ui->cmbAlgo->findData(savedAlgorithm.toInt()) : -1;
    if (savedAlgorithmIndex >= 0)
    {
        QSignalBlocker blocker(ui->cmbAlgo);
        ui->cmbAlgo->setCurrentIndex(savedAlgorithmIndex);
    }
    updateBackendHint();
    m_initializingUi = oldInitializing;
    updateSimpleSizingUi();
    reloadDefaultTetScope();
    refreshLengthUnitUi();
    refreshConfigurationSummary();
    for (auto* hint : {m_lengthUnitHint, m_configurationSummary, m_densityHint,
                      m_defaultTetScopeHint, m_meshSizeHint, m_netgenPrecisionHint,
                      m_netgenCustomHint, m_gmshPrecisionHint})
        MeshSettingsUi::hideExplanation(hint);
    MeshSettingsUi::simplify(this);
}

void MeshGlobalMeshingWidget::refreshLengthUnitUi()
{
    const QString symbol = MeshLengthUnit::symbol();
    if (m_lengthUnitHint)
        m_lengthUnitHint->setText(tr("%1。几何、网格尺寸及边界层厚度采用相同的长度单位。")
            .arg(MeshLengthUnit::interpretation()));
    ui->dsMin->setSuffix(QStringLiteral(" ") + symbol);
    ui->dsMax->setSuffix(QStringLiteral(" ") + symbol);
    ui->dsTol->setSuffix(QStringLiteral(" ") + symbol);
    if (m_quickTargetSize) m_quickTargetSize->setSuffix(QStringLiteral(" ") + symbol);
    if (m_netgenManualMinSize) m_netgenManualMinSize->setSuffix(QStringLiteral(" ") + symbol);
    if (m_netgenChordalError) m_netgenChordalError->setSuffix(QStringLiteral(" ") + symbol);
}

void MeshGlobalMeshingWidget::beforeUnload()
{
    m_selectionPresentation.leave();
}

void MeshGlobalMeshingWidget::initCombos()
{
    ui->pageNameLabel->setText(tr("网格"));
    ui->sectionTitleButton->setText(tr("基础网格"));
    ui->groupParams->setTitle(tr("基础网格"));
    ui->labelDim->setText(tr("模型维度"));
    ui->labelBackend->setText(tr("基础方法"));

    ui->cmbDim->clear();
    ui->cmbDim->addItem(tr("二维面网格"), 2);
    ui->cmbDim->addItem(tr("三维体网格"), 3);
    const QVariant dimValue = PublicVariables::instance().get(QStringLiteral("mesh.global.dimension"));
    const int savedDim = dimValue.isValid() && dimValue.toInt() == 2 ? 2 : 3;
    int dimIndex = ui->cmbDim->findData(savedDim);
    if (dimIndex < 0) dimIndex = 1;
    ui->cmbDim->setCurrentIndex(dimIndex);

    const QVariant backendValue = PublicVariables::instance().get(QStringLiteral("mesh.global.backend"));
    const QVariant elemValue = PublicVariables::instance().get(QStringLiteral("mesh.global.elemType"));
    const int backend = backendValue.isValid() ? std::clamp(backendValue.toInt(), 0, 1) : 0;
    const int elemType = elemValue.isValid() ? elemValue.toInt() : (savedDim == 2 ? 1 : 3);
    refreshBaseMethodCombo(savedDim, backend, elemType);

    // cmbElemType is retained only as an internal compatibility widget for old
    // .ui/project data. Product UI exposes a single "基础方法" selector.
    ui->labelElem->setVisible(false);
    ui->cmbElemType->setVisible(false);

    auto initialValue = [](const QString& key, double fallback) {
        const QVariant value = PublicVariables::instance().get(key);
        return value.isValid() ? value.toDouble() : fallback;
    };
    ui->dsMin->setValue(initialValue(QStringLiteral("mesh.global.lenMin"), 0.5));
    ui->dsMax->setValue(initialValue(QStringLiteral("mesh.global.lenMax"), 5.0));
    ui->dsFactor->setValue(initialValue(QStringLiteral("mesh.global.sizeFactor"), 1.0));
    ui->dsMin->setToolTip(tr("限制自动细化时允许达到的最小网格尺寸。"));
    ui->dsMax->setToolTip(tr("控制基础网格的目标尺寸。数值越小，网格越细。"));
    ui->dsFactor->setToolTip(tr("统一缩放当前网格尺寸。1.0 表示保持原设置。"));
    ui->spOrder->setValue(1);
    ui->spOrder->setVisible(false);
    ui->labelOrder->setVisible(false);
    ui->spSmooth->setValue(5);
    ui->chkFix->setChecked(true);
    ui->dsTol->setValue(1e-4);

    // Boundary-layer parameters have one authoritative page. Keep old widgets
    // hidden only for .ui compatibility; users configure the feature from the
    // "边界层" control under Mesh.
    ui->labelFix_2->setWordWrap(true);
    ui->labelFix_2->setText(tr("各域使用同一个网格任务；扫掠和四面体子节点可以设置不同的作用域。"));
    ui->chkBoundaryLayer->setVisible(false);
    ui->lblBL2->setVisible(false);
    ui->dsRatio->setVisible(false);
    ui->lblBL3->setVisible(false);
    ui->spLayers->setVisible(false);
    ui->lblBL4->setVisible(false);
    ui->spNNodes->setVisible(false);
    ui->lblBL5->setVisible(false);
    ui->editBLIds->setVisible(false);
}

void MeshGlobalMeshingWidget::initNetgenAdvancedUi()
{
    m_netgenBasicGroup = new QGroupBox(tr("网格密度"), this);
    m_netgenBasicGroup->setObjectName(QStringLiteral("netgenBasicGroup"));
    auto* basicForm = new QFormLayout(m_netgenBasicGroup);
    m_netgenAdvancedGroup = new QGroupBox(tr("高级设置"), this);
    m_netgenAdvancedGroup->setObjectName(QStringLiteral("netgenAdvancedGroup"));
    auto* form = new QFormLayout(m_netgenAdvancedGroup);

    m_netgenFineness = new QComboBox(m_netgenBasicGroup);
    m_netgenFineness->setObjectName(QStringLiteral("netgenFineness"));
    m_netgenFineness->addItem(tr("很粗"), 0);
    m_netgenFineness->addItem(tr("粗"), 1);
    m_netgenFineness->addItem(tr("标准"), 2);
    m_netgenFineness->addItem(tr("细"), 3);
    m_netgenFineness->addItem(tr("很细"), 4);
    m_netgenFineness->addItem(tr("自定义"), 5);
    m_netgenFineness->setToolTip(tr(
        "预设会同时调整尺寸过渡、几何边和弯曲区域的加密程度；"
        "切换精细度不会自动改变曲率、最小尺寸或优化开关。"));
    basicForm->addRow(tr("精细度"), m_netgenFineness);

    m_netgenMinSizeMode = new QComboBox(m_netgenBasicGroup);
    m_netgenMinSizeMode->setObjectName(QStringLiteral("netgenMinSizeMode"));
    m_netgenMinSizeMode->addItem(tr("自动"), true);
    m_netgenMinSizeMode->addItem(tr("手动限制"), false);
    m_netgenMinSizeMode->setToolTip(tr("自动模式向 NETGEN 传入 MinSize=0，由其按几何确定下限；自定义精细度也可使用自动模式。手动限制可能影响小特征。"));
    basicForm->addRow(tr("最小尺寸"), m_netgenMinSizeMode);
    auto* sizingHint = new QLabel(tr("网格长度参数采用工程长度单位（新工程为 m）；精细度、Growth、Seg 均无单位。"), m_netgenBasicGroup);
    MeshSettingsUi::hideExplanation(sizingHint);
    sizingHint->setWordWrap(true);
    basicForm->addRow(sizingHint);
    m_netgenShowAdvanced = new QCheckBox(tr("显示高级设置"), m_netgenBasicGroup);
    m_netgenShowAdvanced->setObjectName(QStringLiteral("netgenShowAdvanced"));
    basicForm->addRow(m_netgenShowAdvanced);

    m_netgenManualMinSize = new MeshCompactDoubleSpinBox(m_netgenAdvancedGroup);
    m_netgenManualMinSize->setObjectName(QStringLiteral("netgenManualMinSize"));
    m_netgenManualMinSize->setDecimals(ui->dsMin->decimals());
    m_netgenManualMinSize->setRange(0.0, ui->dsMin->maximum());
    m_netgenManualMinSize->setSingleStep(ui->dsMin->singleStep());
    m_netgenManualMinSize->setValue(ui->dsMin->value());
    m_netgenManualMinSize->setToolTip(tr("限制允许达到的最小尺寸；过大的下限可能阻止薄区加密。自动模式保留此数值但不使用。手动输入 0 表示不设置显式下限。"));
    form->addRow(tr("手动最小尺寸"), m_netgenManualMinSize);

    m_netgenSurfaceCurvature = new QCheckBox(tr("按曲率和边长限制尺寸"), m_netgenBasicGroup);
    m_netgenSurfaceCurvature->setObjectName("netgenSurfaceCurvature");
    m_netgenSurfaceCurvature->setChecked(true);
    m_netgenSurfaceCurvature->setToolTip(tr("NETGEN 原生曲率及边长尺寸条件；弦高和显式面规则独立生效。关闭后请检查小孔及曲面的贴合程度。"));
    // Preserve the native curvature switch independently of local Face rules.
    form->addRow(m_netgenSurfaceCurvature);
    m_netgenChordalErrorEnabled = new QCheckBox(tr("限制曲面弦高误差"), m_netgenAdvancedGroup);
    m_netgenChordalErrorEnabled->setObjectName(QStringLiteral("netgenChordalErrorEnabled"));
    m_netgenChordalErrorEnabled->setToolTip(tr("使用 NETGEN 原生条件限制网格面与 CAD 曲面的距离。可以关闭曲率及小特征自适应，仅使用此条件保持曲面贴合。"));
    form->addRow(m_netgenChordalErrorEnabled);
    m_netgenChordalError = new MeshCompactDoubleSpinBox(m_netgenAdvancedGroup);
    m_netgenChordalError->setObjectName(QStringLiteral("netgenChordalError"));
    m_netgenChordalError->setDecimals(6);
    m_netgenChordalError->setRange(0.000001,1.0e12);
    m_netgenChordalError->setValue(1.0);
    m_netgenChordalError->setToolTip(tr("模型长度单位。越小，曲面贴合越好，曲面网格通常也越密。该条件仍受最小尺寸限制。"));
    form->addRow(tr("弦高误差（模型长度单位）"),m_netgenChordalError);
    m_netgenPrecisionHint = new QLabel(m_netgenBasicGroup);
    m_netgenPrecisionHint->setObjectName("netgenPrecisionHint");
    m_netgenPrecisionHint->setWordWrap(true);
    basicForm->insertRow(3, m_netgenPrecisionHint);
    m_netgenRecommendedPrecision = new QPushButton(tr("恢复 NETGEN 标准精细度"), m_netgenBasicGroup);
    m_netgenRecommendedPrecision->setObjectName("netgenRecommendedPrecision");
    m_netgenRecommendedPrecision->setToolTip(tr("恢复 NETGEN 标准精细度；自动局部尺寸保持开启，不改变最小尺寸和优化设置。"));
    basicForm->insertRow(4, m_netgenRecommendedPrecision);

    m_netgenOptimize = new QCheckBox(tr("生成后优化网格"), m_netgenAdvancedGroup);
    m_netgenOptimize->setChecked(true);
    m_netgenOptimize->setToolTip(tr("通常建议开启，可改善较差单元；复杂大模型会增加一定计算时间。"));
    form->addRow(QString(), m_netgenOptimize);

    m_netgenGrowthRate = new MeshCompactDoubleSpinBox(m_netgenAdvancedGroup);
    m_netgenGrowthRate->setDecimals(3);
    m_netgenGrowthRate->setRange(0.01, 1.0);
    m_netgenGrowthRate->setSingleStep(0.05);
    m_netgenGrowthRate->setValue(0.3);
    m_netgenGrowthRate->setToolTip(tr(
        "控制网格从细区域向粗区域的变化速度。数值越小，尺寸过渡越平缓。仅“自定义”可编辑。"));
    form->addRow(tr("尺寸过渡率"), m_netgenGrowthRate);

    m_netgenSegPerEdge = new MeshCompactDoubleSpinBox(m_netgenAdvancedGroup);
    m_netgenSegPerEdge->setDecimals(2);
    m_netgenSegPerEdge->setRange(0.05, 20.0);
    m_netgenSegPerEdge->setSingleStep(0.25);
    m_netgenSegPerEdge->setValue(1.0);
    m_netgenSegPerEdge->setToolTip(tr(
        "控制几何边的基础离散密度。数值越大，边附近的网格通常越细。仅“自定义”可编辑。"));
    form->addRow(tr("每边分段密度"), m_netgenSegPerEdge);

    m_netgenSegPerRadius = new MeshCompactDoubleSpinBox(m_netgenAdvancedGroup);
    m_netgenSegPerRadius->setDecimals(2);
    m_netgenSegPerRadius->setRange(0.1, 50.0);
    m_netgenSegPerRadius->setSingleStep(0.5);
    m_netgenSegPerRadius->setValue(2.0);
    m_netgenSegPerRadius->setToolTip(tr(
        "调整原生曲率半径分段密度；越大通常越细。修改会自动切换为自定义精细度，曲率开关保持原设置。"));
    form->addRow(tr("每曲率半径分段"), m_netgenSegPerRadius);

    m_netgenCustomHint = new QLabel(m_netgenAdvancedGroup);
    m_netgenCustomHint->setWordWrap(true);
    m_netgenCustomHint->setText(tr(
        "标准预设使用 NETGEN 原生 Moderate 参数。选择“自定义”可以单独修改增长率、边分段和曲率半径分段。"));
    form->addRow(QString(), m_netgenCustomHint);

    // Place this immediately after the main parameter group; it is visible only
    // for the 3D SMESH/NETGEN Tet route.
    ui->verticalLayout->insertWidget(4, m_netgenBasicGroup);
    ui->verticalLayout->insertWidget(5, m_netgenAdvancedGroup);

    loadNetgenAdvancedSettings();

    auto persistAndInvalidate = [this]()
    {
        switchToCustomPreset();
        if (m_initializingUi) return;
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.fineness"),
                                        m_netgenFineness->currentData().toInt(), "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.surfaceCurvature"),
                                        m_netgenSurfaceCurvature->isChecked(), "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.chordalErrorEnabled"),
                                        m_netgenChordalErrorEnabled->isChecked(), "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.chordalError"),
                                        m_netgenChordalError->value(), "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.optimize"),
                                        m_netgenOptimize->isChecked(), "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.growthRate"),
                                        m_netgenGrowthRate->value(), "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.nbSegPerEdge"),
                                        m_netgenSegPerEdge->value(), "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.nbSegPerRadius"),
                                        m_netgenSegPerRadius->value(), "mesh");
        updateNetgenAdvancedUi();
        updateSimpleSizingUi();  // Match the visible quick settings to the native hypotheses.
        notifyMeshPlanChanged(tr("网格密度设置已修改"));
        refreshConfigurationSummary();
    };

    connect(m_netgenMinSizeMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, persistAndInvalidate](int) {
                if (!m_netgenMinSizeMode->currentData().toBool()) m_netgenShowAdvanced->setChecked(true);
                persistAndInvalidate();
            });
    connect(m_netgenRecommendedPrecision, &QPushButton::clicked, this, [this, persistAndInvalidate]() {
        {
            const QSignalBlocker a(m_netgenFineness);
            m_netgenFineness->setCurrentIndex(m_netgenFineness->findData(2));
        }
        updateNetgenAdvancedUi();
        persistAndInvalidate();
        notifyMeshPlanChanged(tr("已恢复 NETGEN 标准精细度；其他参数保持当前设置。"));
    });
    connect(m_netgenShowAdvanced, &QCheckBox::toggled, this,
            [this](bool) { updateNetgenAdvancedUi(); });
    connect(m_netgenManualMinSize, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double value) { ui->dsMin->setValue(value); });
    connect(ui->dsMin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double value) {
                QSignalBlocker blocker(m_netgenManualMinSize);
                m_netgenManualMinSize->setValue(value);
            });
    connect(m_netgenFineness, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [persistAndInvalidate](int) { persistAndInvalidate(); });
    connect(m_netgenSurfaceCurvature, &QCheckBox::toggled, this,
            [persistAndInvalidate](bool) { persistAndInvalidate(); });
    connect(m_netgenChordalErrorEnabled,&QCheckBox::toggled,this,
            [persistAndInvalidate](bool){persistAndInvalidate();});
    connect(m_netgenChordalError,QOverload<double>::of(&QDoubleSpinBox::valueChanged),this,
            [persistAndInvalidate](double){persistAndInvalidate();});
    connect(m_netgenOptimize, &QCheckBox::toggled, this,
            [persistAndInvalidate](bool) { persistAndInvalidate(); });
    connect(m_netgenGrowthRate, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [persistAndInvalidate](double) { persistAndInvalidate(); });
    connect(m_netgenSegPerEdge, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [persistAndInvalidate](double) { persistAndInvalidate(); });
    connect(m_netgenSegPerRadius, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this, persistAndInvalidate](double) {
                if (!m_initializingUi && m_netgenFineness->currentData().toInt() != 5)
                    m_netgenFineness->setCurrentIndex(m_netgenFineness->findData(5));
                else
                    persistAndInvalidate();
            });

    updateNetgenAdvancedUi();
}

void MeshGlobalMeshingWidget::initGmshSizingUi()
{
    m_gmshSizingGroup = new QGroupBox(tr("曲面精度与尺寸"), this);
    m_gmshSizingGroup->setObjectName("gmshSizingGroup");
    auto* form = new QFormLayout(m_gmshSizingGroup);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_gmshMinSizeMode = new QComboBox(m_gmshSizingGroup);
    m_gmshMinSizeMode->setObjectName("gmshMinSizeMode");
    m_gmshMinSizeMode->addItem(tr("自动（不设手动下限）"), true);
    m_gmshMinSizeMode->addItem(tr("手动下限"), false);
    m_gmshMinSizeMode->setToolTip(tr("自动模式向 Gmsh 传入最小尺寸 0，允许原生尺寸场继续细化。手动下限会限制曲率和局部尺寸细化；这不是最终单元边长的保证。"));
    form->addRow(tr("最小尺寸方式"), m_gmshMinSizeMode);
    m_gmshSurfacePrecision = new QComboBox(m_gmshSizingGroup);
    m_gmshSurfacePrecision->setObjectName("gmshSurfacePrecision");
    m_gmshSurfacePrecision->addItem(tr("均衡"), GmshSizing::balancedCurvatureElements);
    m_gmshSurfacePrecision->addItem(tr("精细"), GmshSizing::fineCurvatureElements);
    m_gmshSurfacePrecision->addItem(tr("自定义"), -1);
    m_gmshSurfacePrecision->addItem(tr("关闭曲率加密"), 0);
    m_gmshSurfacePrecision->setToolTip(tr("均衡按完整圆周 12 段控制曲率尺寸，精细使用 24 段。弯曲区域会自动加密；更高精度会增加网格数量。此设置不保证固定的贴合误差或单元总数。"));
    form->addRow(tr("曲面精度"), m_gmshSurfacePrecision);
    m_gmshPrecisionHint = new QLabel(m_gmshSizingGroup);
    m_gmshPrecisionHint->setObjectName("gmshPrecisionHint");
    m_gmshPrecisionHint->setWordWrap(true);
    form->addRow(m_gmshPrecisionHint);
    m_gmshRecommendedPrecision = new QPushButton(tr("自动设置网格参数"), m_gmshSizingGroup);
    m_gmshRecommendedPrecision->setObjectName("gmshRecommendedPrecision");
    m_gmshRecommendedPrecision->setToolTip(tr("启用均衡曲率、自动最小尺寸、自动表面算法和渐变传播；三维四面体采用 HXT 体算法。保留当前整体尺寸上限。"));
    form->addRow(m_gmshRecommendedPrecision);
    m_gmshCurvature = new QCheckBox(tr("曲率自适应"), m_gmshSizingGroup);
    m_gmshCurvature->setObjectName("gmshCurvature");
    m_gmshCurvature->setToolTip(tr("使用 Gmsh 原生曲率尺寸控制，按曲面曲率加密；不会修改或修复几何。"));
    form->addRow(m_gmshCurvature);
    m_gmshShowAdvanced = new QCheckBox(tr("显示高级设置"), m_gmshSizingGroup);
    m_gmshShowAdvanced->setObjectName("gmshShowAdvanced");
    form->addRow(m_gmshShowAdvanced);
    m_gmshCurvatureElements = new QSpinBox(m_gmshSizingGroup);
    m_gmshCurvatureElements->setObjectName("gmshCurvatureElements");
    m_gmshCurvatureElements->setRange(3, 1000);
    m_gmshCurvatureElements->setValue(GmshSizing::balancedCurvatureElements);
    m_gmshCurvatureLabel = new QLabel(tr("曲率圆周分段数"), m_gmshSizingGroup);
    m_gmshCurvatureLabel->setBuddy(m_gmshCurvatureElements);
    m_gmshCurvatureElements->setToolTip(tr("Gmsh 原生 MeshSizeFromCurvature：完整圆周 2π 的目标分段数。数值越大，曲率区域越细。"));
    form->addRow(m_gmshCurvatureLabel, m_gmshCurvatureElements);
    m_gmshSurfaceAlgorithm = new QComboBox(m_gmshSizingGroup);
    m_gmshSurfaceAlgorithm->setObjectName("gmshSurfaceAlgorithm");
    m_gmshSurfaceAlgorithm->addItem(tr("自动"),2);
    m_gmshSurfaceAlgorithm->addItem(tr("曲面自适应"),1);
    m_gmshSurfaceAlgorithm->addItem(tr("德洛内"),5);
    m_gmshSurfaceAlgorithm->addItem(tr("前沿德洛内"),6);
    m_gmshSurfaceAlgorithmLabel = new QLabel(tr("边界表面算法"),m_gmshSizingGroup);
    m_gmshSurfaceAlgorithm->setToolTip(tr("体网格先生成边界表面。自动模式对平面使用德洛内，对曲面使用自适应算法；体算法仍由“算法”设置选择。"));
    form->addRow(m_gmshSurfaceAlgorithmLabel,m_gmshSurfaceAlgorithm);
    m_gmshExtendFromBoundary = new QComboBox(m_gmshSizingGroup);
    m_gmshExtendFromBoundary->setObjectName("gmshExtendFromBoundary");
    m_gmshExtendFromBoundary->addItem(tr("内部逐步变粗"),3);
    m_gmshExtendFromBoundary->addItem(tr("细尺寸保留在表面"),-2);
    m_gmshExtendFromBoundary->addItem(tr("细尺寸延伸到整个内部（数量较多）"),1);
    m_gmshExtendFromBoundary->addItem(tr("关闭边界尺寸传播（高级）"),0);
    m_gmshExtendFromBoundary->setToolTip(tr("仅表面：在相邻表面保持尺寸过渡，体内部使用整体尺寸和局部控制。表面及体内部：细尺寸还会向内部传播，网格可能显著增加。关闭：取消传播，但可能增加尺寸过渡处的质量优化耗时。曲率加密由曲面精度单独控制。"));
    m_gmshExtensionLabel=new QLabel(tr("内部网格密度"),m_gmshSizingGroup);
    form->addRow(m_gmshExtensionLabel,m_gmshExtendFromBoundary);
    m_gmshLimitInterior = new QPushButton(tr("改为内部逐步变粗"), m_gmshSizingGroup);
    m_gmshLimitInterior->setObjectName("gmshLimitInterior");
    m_gmshLimitInterior->setToolTip(tr("仅调整内部尺寸传播及过渡距离，保留曲面精度、整体尺寸、手动下限、算法和局部规则。不能保证固定单元数量。"));
    form->addRow(m_gmshLimitInterior);
    m_gmshTransitionDistance=new MeshCompactDoubleSpinBox(m_gmshSizingGroup);
    m_gmshTransitionDistance->setObjectName("gmshTransitionDistance");
    m_gmshTransitionDistance->setRange(.01,100);m_gmshTransitionDistance->setDecimals(2);m_gmshTransitionDistance->setValue(1);
    m_gmshTransitionDistance->setToolTip(tr("渐变传播在此距离内从实际边界网格尺寸过渡到整体尺寸。距离为此倍数乘以尺寸上限，使用模型长度单位。由 Gmsh 原生 Extend 尺寸场完成，不修改几何。"));
    m_gmshTransitionLabel=new QLabel(tr("过渡距离 / 尺寸上限"),m_gmshSizingGroup);
    form->addRow(m_gmshTransitionLabel,m_gmshTransitionDistance);
    ui->verticalLayout->insertWidget(ui->verticalLayout->indexOf(ui->groupParams) + 1, m_gmshSizingGroup);
    // Load before publishing anything so new pages and legacy pages remain distinguishable.
    loadGmshSizingSettings();
    connect(m_gmshSurfacePrecision, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        const int preset = m_gmshSurfacePrecision->currentData().toInt();
        m_gmshCustomPrecision = preset == -1;
        {
            const QSignalBlocker b0(m_gmshCurvature), b1(m_gmshCurvatureElements);
            m_gmshCurvature->setChecked(preset != 0);
            if (preset > 0) m_gmshCurvatureElements->setValue(preset);
        }
        if (preset == -1) m_gmshShowAdvanced->setChecked(true);
        switchToCustomPreset();
        updateGmshSizingUi(); notifyMeshPlanChanged(tr("曲面精度已修改，请重新生成网格"));
    });
    connect(m_gmshRecommendedPrecision, &QPushButton::clicked, this, [this]() {
        switchToCustomPreset();
        m_gmshCustomPrecision = false;
        {
            const QSignalBlocker b0(m_gmshMinSizeMode), b1(m_gmshCurvature), b2(m_gmshCurvatureElements), b3(m_gmshSurfaceAlgorithm), b4(m_gmshExtendFromBoundary), b5(m_gmshTransitionDistance), b6(ui->cmbAlgo);
            m_gmshMinSizeMode->setCurrentIndex(m_gmshMinSizeMode->findData(true));
            m_gmshCurvature->setChecked(true);
            m_gmshCurvatureElements->setValue(GmshSizing::balancedCurvatureElements);
            m_gmshSurfaceAlgorithm->setCurrentIndex(m_gmshSurfaceAlgorithm->findData(2));
            m_gmshExtendFromBoundary->setCurrentIndex(m_gmshExtendFromBoundary->findData(3));
            m_gmshTransitionDistance->setValue(1.0);
            if(selectedBackendCode()==1&&selectedElementTypeCode()==3&&ui->cmbDim->currentData().toInt()==3)
                ui->cmbAlgo->setCurrentIndex(ui->cmbAlgo->findData(10));
        }
        updateGmshSizingUi(); notifyMeshPlanChanged(tr("已启用均衡曲率、自动最小尺寸、自动表面算法和渐变传播（过渡距离为尺寸上限）；三维四面体采用 HXT 体算法。请重新生成网格"));
    });
    connect(m_gmshLimitInterior, &QPushButton::clicked, this, [this]() {
        switchToCustomPreset();
        {
            const QSignalBlocker b0(m_gmshExtendFromBoundary), b1(m_gmshTransitionDistance);
            m_gmshExtendFromBoundary->setCurrentIndex(m_gmshExtendFromBoundary->findData(3));
            m_gmshTransitionDistance->setValue(1.0);
        }
        updateGmshSizingUi();
        notifyMeshPlanChanged(tr("内部改为渐变尺寸，曲面精度及局部规则保持原设置；请重新生成网格"));
    });
    connect(m_gmshMinSizeMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        if (!m_gmshMinSizeMode->currentData().toBool()) m_gmshShowAdvanced->setChecked(true);
        switchToCustomPreset();
        updateGmshSizingUi();
        notifyMeshPlanChanged(tr("Gmsh 最小尺寸方式已修改"));
    });
    connect(m_gmshCurvature, &QCheckBox::toggled, this, [this]() {
        switchToCustomPreset();
        updateGmshSizingUi(); notifyMeshPlanChanged(tr("Gmsh 曲率设置已修改"));
    });
    connect(m_gmshCurvatureElements, QOverload<int>::of(&QSpinBox::valueChanged), this, [this]() {
        switchToCustomPreset();
        updateGmshSizingUi(); notifyMeshPlanChanged(tr("Gmsh 曲率设置已修改"));
    });
    connect(m_gmshShowAdvanced, &QCheckBox::toggled, this, [this]() { updateGmshSizingUi(); });
    connect(m_gmshSurfaceAlgorithm,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](){switchToCustomPreset();notifyMeshPlanChanged(tr("边界表面算法已修改"));});
    connect(m_gmshExtendFromBoundary,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](){updateGmshSizingUi();notifyMeshPlanChanged(tr("边界尺寸传播设置已修改"));});
    connect(m_gmshTransitionDistance,QOverload<double>::of(&QDoubleSpinBox::valueChanged),this,[this](){switchToCustomPreset();notifyMeshPlanChanged(tr("边界尺寸过渡距离已修改"));});
}

void MeshGlobalMeshingWidget::loadGmshSizingSettings()
{
    if (!m_gmshSizingGroup) return;
    auto& pv = PublicVariables::instance();
    const QVariant mode = pv.get("mesh.gmsh.automaticMinSize");
    const QVariant oldMinimum = pv.get("mesh.global.lenMin");
    const bool automatic = mode.isValid() ? mode.toBool() : (!oldMinimum.isValid() || oldMinimum.toDouble() == 0);
    const QVariant segments = pv.get("mesh.gmsh.curvatureElements");
    const int curvature = segments.isValid() ? segments.toInt() : (oldMinimum.isValid() ? 0 : GmshSizing::balancedCurvatureElements);
    m_gmshCustomPrecision = curvature > 0 && curvature != GmshSizing::balancedCurvatureElements && curvature != GmshSizing::fineCurvatureElements;
    const QSignalBlocker b0(m_gmshMinSizeMode), b1(m_gmshCurvature), b2(m_gmshCurvatureElements), b3(m_gmshShowAdvanced), b4(m_gmshSurfaceAlgorithm), b5(m_gmshExtendFromBoundary), b6(m_gmshTransitionDistance);
    m_gmshMinSizeMode->setCurrentIndex(m_gmshMinSizeMode->findData(automatic));
    m_gmshCurvature->setChecked(curvature > 0);
    m_gmshCurvatureElements->setValue(curvature > 0 ? curvature : GmshSizing::balancedCurvatureElements);
    m_gmshShowAdvanced->setChecked(!automatic);
    const QVariant surfaceAlgorithm = pv.get("mesh.gmsh.surfaceAlgorithm");
    const int selectedAlgorithm = surfaceAlgorithm.isValid() ? surfaceAlgorithm.toInt() : oldMinimum.isValid() ? 6 : 2;
    const int surfaceIndex = m_gmshSurfaceAlgorithm->findData(selectedAlgorithm);
    m_gmshSurfaceAlgorithm->setCurrentIndex(surfaceIndex>=0?surfaceIndex:0);
    const QVariant extend=pv.get("mesh.gmsh.extendFromBoundary");
    const int extendMode=extend.isValid()?extend.toInt():oldMinimum.isValid()?1:3;
    const int extendIndex=m_gmshExtendFromBoundary->findData(extendMode);
    m_gmshExtendFromBoundary->setCurrentIndex(extendIndex>=0?extendIndex:0);
    const QVariant transition=pv.get("mesh.gmsh.transitionDistanceFactor");
    m_gmshTransitionDistance->setValue(transition.isValid()?transition.toDouble():1.0);
    updateGmshSizingUi();
}

void MeshGlobalMeshingWidget::updateGmshSizingUi()
{
    if (!m_gmshSizingGroup) return;
    const bool visible = selectedBackendCode() == 1 && selectedElementTypeCode() != 5;
    const bool quick3D = ui->cmbDim->currentData().toInt() == 3
        && selectedElementTypeCode() == 3;
    const bool expertShown = !quick3D || (m_showExpertSettings && m_showExpertSettings->isChecked());
    const bool advanced = expertShown; // No second nested advanced toggle.
    const bool manual = !m_gmshMinSizeMode->currentData().toBool();
    const int segments = m_gmshCurvature->isChecked() ? m_gmshCurvatureElements->value() : 0;
    {
        const QSignalBlocker block(m_gmshSurfacePrecision);
        const int preset = segments > 0 && m_gmshCustomPrecision ? -1 : m_gmshSurfacePrecision->findData(segments);
        m_gmshSurfacePrecision->setCurrentIndex(preset >= 0 ? preset : m_gmshSurfacePrecision->findData(-1));
    }
    QStringList hints;
    hints << (segments == 0 ? tr("曲率加密已关闭，圆弧可能被粗折面替代。")
                           : tr("曲面精度控制圆弧贴合；越精细，表面网格越多。"));
    if (segments > 0 && manual) hints << tr("手动最小尺寸会限制曲面与局部加密。自动下限允许继续细化，不用于减少网格数量。");
    const int extension = m_gmshExtendFromBoundary->currentData().toInt();
    const bool volumeSettings = ui->cmbDim->currentData().toInt()==3;
    if (volumeSettings && extension == 1)
        hints << tr("当前细尺寸延伸到整个体内部，曲面或局部加密可能造成数千万单元。建议改为内部逐步变粗。");
    else if (volumeSettings && extension == 3)
        hints << tr("内部尺寸逐步变粗；薄小域及局部规则仍可能需要细网格。");
    else if (volumeSettings) hints << tr("体内部由整体尺寸与局部控制决定；更快的尺寸变化可能增加质量优化耗时。");
    m_gmshPrecisionHint->setText(hints.join(QLatin1Char('\n')));
    m_gmshLimitInterior->setVisible(volumeSettings && extension != 3);
    m_gmshRecommendedPrecision->setVisible(segments == 0 || manual);
    m_gmshSizingGroup->setVisible(visible && expertShown);
    m_gmshShowAdvanced->setVisible(false);
    m_gmshCurvature->setVisible(advanced);
    m_gmshSurfaceAlgorithmLabel->setVisible(advanced&&ui->cmbDim->currentData().toInt()==3);
    m_gmshSurfaceAlgorithm->setVisible(advanced&&ui->cmbDim->currentData().toInt()==3);
    m_gmshCurvatureLabel->setVisible(advanced);
    m_gmshCurvatureElements->setVisible(advanced);
    m_gmshCurvatureElements->setEnabled(m_gmshCurvature->isChecked());
    m_gmshExtendFromBoundary->setVisible(volumeSettings);
    m_gmshExtensionLabel->setVisible(volumeSettings);
    m_gmshTransitionLabel->setVisible(advanced&&volumeSettings&&extension==3);
    m_gmshTransitionDistance->setVisible(advanced&&volumeSettings&&extension==3);
    if (!visible) return;
    ui->labelAlgo->setText(ui->cmbDim->currentData().toInt()==3?tr("体网格算法"):tr("表面算法"));
    ui->labelMin->setVisible(advanced && manual);
    ui->dsMin->setVisible(advanced && manual);
    ui->labelMin->setText(tr("手动最小尺寸"));
    for (QWidget* field : std::initializer_list<QWidget*>{ui->labelFactor, ui->dsFactor,
        ui->labelTol, ui->dsTol, ui->labelAlgo, ui->cmbAlgo, ui->labelSmooth, ui->spSmooth})
        field->setVisible(advanced);
}

void MeshGlobalMeshingWidget::loadNetgenAdvancedSettings()
{
    if (!m_netgenFineness) return;

    auto getBool = [](const QString& key, bool fallback)
    {
        const QVariant v = PublicVariables::instance().get(key);
        return v.isValid() ? v.toBool() : fallback;
    };
    auto getInt = [](const QString& key, int fallback)
    {
        const QVariant v = PublicVariables::instance().get(key);
        return v.isValid() ? v.toInt() : fallback;
    };
    auto getDouble = [](const QString& key, double fallback)
    {
        const QVariant v = PublicVariables::instance().get(key);
        return v.isValid() ? v.toDouble() : fallback;
    };

    QSignalBlocker b0(m_netgenFineness), b1(m_netgenSurfaceCurvature), b2(m_netgenOptimize),
                   b3(m_netgenGrowthRate), b4(m_netgenSegPerEdge), b5(m_netgenSegPerRadius);
    const QSignalBlocker chordalCheckBlock(m_netgenChordalErrorEnabled),chordalValueBlock(m_netgenChordalError);
    const int fineness = std::clamp(getInt(QStringLiteral("mesh.smesh.netgen.fineness"), 2), 0, 5);
    QSignalBlocker bMode(m_netgenMinSizeMode), bMinimum(m_netgenManualMinSize), bAdvanced(m_netgenShowAdvanced);
    const QVariant storedMinimum = PublicVariables::instance().get(QStringLiteral("mesh.global.lenMin"));
    const bool automatic = getBool(QStringLiteral("mesh.smesh.netgen.automaticMinSize"),
                                   !storedMinimum.isValid() || storedMinimum.toDouble() == 0.0);
    m_netgenMinSizeMode->setCurrentIndex(m_netgenMinSizeMode->findData(automatic));
    m_netgenManualMinSize->setValue(ui->dsMin->value());
    m_netgenShowAdvanced->setChecked(!automatic || fineness == 5
        || !getBool(QStringLiteral("mesh.smesh.netgen.optimize"), true));
    const int fi = m_netgenFineness->findData(fineness);
    m_netgenFineness->setCurrentIndex(fi >= 0 ? fi : 2);
    m_netgenSurfaceCurvature->setChecked(getBool(QStringLiteral("mesh.smesh.netgen.surfaceCurvature"),true));
    m_netgenChordalErrorEnabled->setChecked(getBool(QStringLiteral("mesh.smesh.netgen.chordalErrorEnabled"),false));
    m_netgenChordalError->setValue(getDouble(QStringLiteral("mesh.smesh.netgen.chordalError"),1.0));
    m_netgenOptimize->setChecked(getBool(QStringLiteral("mesh.smesh.netgen.optimize"), true));
    m_netgenGrowthRate->setValue(std::clamp(getDouble(QStringLiteral("mesh.smesh.netgen.growthRate"), 0.3), 0.01, 1.0));
    m_netgenSegPerEdge->setValue(std::clamp(getDouble(QStringLiteral("mesh.smesh.netgen.nbSegPerEdge"), 1.0), 0.05, 20.0));
    m_netgenSegPerRadius->setValue(std::clamp(getDouble(QStringLiteral("mesh.smesh.netgen.nbSegPerRadius"), 2.0), 0.1, 50.0));
    updateNetgenAdvancedUi();
}

void MeshGlobalMeshingWidget::updateNetgenAdvancedUi()
{
    if (!m_netgenAdvancedGroup) return;
    const int dim = ui->cmbDim->currentData().toInt();
    const bool visible = dim == 3 && ui->cmbBackend->currentData().toInt() == kBaseAutoTet;
    // Shared controls belong to the advanced section for NETGEN, while other
    // methods retain their existing layout and values.
    if (visible != m_netgenSharedFieldsInAdvanced) {
        auto* form = qobject_cast<QFormLayout*>(m_netgenAdvancedGroup->layout());
        if (visible) {
            ui->gridLayout->removeWidget(ui->labelFactor);
            ui->gridLayout->removeWidget(ui->dsFactor);
            ui->gridLayout->removeWidget(ui->labelTol);
            ui->gridLayout->removeWidget(ui->dsTol);
            form->addRow(ui->labelFactor, ui->dsFactor);
            form->addRow(ui->labelTol, ui->dsTol);
        } else {
            for (QWidget* field : {static_cast<QWidget*>(ui->dsFactor), static_cast<QWidget*>(ui->dsTol)}) {
                const auto row = form->takeRow(field);
                delete row.labelItem;
                delete row.fieldItem;
            }
            ui->gridLayout->addWidget(ui->labelFactor, 9, 0);
            ui->gridLayout->addWidget(ui->dsFactor, 9, 1);
            ui->gridLayout->addWidget(ui->labelTol, 12, 0);
            ui->gridLayout->addWidget(ui->dsTol, 12, 1);
        }
        m_netgenSharedFieldsInAdvanced = visible;
    }
    const bool expert = m_showExpertSettings && m_showExpertSettings->isChecked();
    m_netgenBasicGroup->setVisible(visible && expert);
    m_netgenAdvancedGroup->setVisible(visible && expert);
    m_netgenShowAdvanced->setVisible(false); // A single expert toggle at the top.
    if (!visible) return;

    const int fineness = m_netgenFineness->currentData().toInt();
    const bool custom = fineness == 5;
    const bool automatic = m_netgenMinSizeMode->currentData().toBool();
    m_netgenManualMinSize->setEnabled(!automatic);
    m_netgenChordalError->setEnabled(m_netgenChordalErrorEnabled->isChecked());
    m_netgenRecommendedPrecision->setVisible(true);
    m_netgenPrecisionHint->setText(m_netgenChordalErrorEnabled->isChecked()
        ? tr("使用原生弦高误差限制曲面偏差；最小尺寸仍可能限制曲面细化。局部面规则可独立加密。")
        : !m_netgenSurfaceCurvature->isChecked()
        ? tr("曲率自适应已关闭：曲面、小孔和窄区可能出现严重失真。局部面规则可以独立开启加密。")
        : (!automatic ? tr("手动最小尺寸可能限制孔槽和小圆角的细化。")
            : tr("原生自动最小尺寸；用精细度、每曲率半径分段和局部规则控制密度。")));
    // Fineness and minimum size are independent native NETGEN controls.
    // Custom + MinSize=0 is supported; never disable one based on the other.
    m_netgenCustomHint->setText(custom
        ? tr("自定义：可分别设置增长率、每边分段密度和每曲率半径分段。")
        : tr("原生精细度预设同时控制增长率、边分段与曲率分段。"));
    if (!custom && fineness >= 0 && fineness <= 4)
    {
        static const double growth[] = {0.7, 0.5, 0.3, 0.2, 0.1};
        static const double segEdge[] = {0.3, 0.5, 1.0, 2.0, 3.0};
        static const double segRadius[] = {1.0, 1.5, 2.0, 3.0, 5.0};
        QSignalBlocker b1(m_netgenGrowthRate), b2(m_netgenSegPerEdge), b3(m_netgenSegPerRadius);
        m_netgenGrowthRate->setValue(growth[fineness]);
        m_netgenSegPerEdge->setValue(segEdge[fineness]);
        m_netgenSegPerRadius->setValue(segRadius[fineness]);
    }
    m_netgenGrowthRate->setEnabled(custom);
    m_netgenSegPerEdge->setEnabled(custom);
    // Radius density can be adjusted directly; changing a native preset's
    // value promotes it to UserDefined while retaining displayed edge/growth.
    m_netgenSegPerRadius->setEnabled(true);
}

bool MeshGlobalMeshingWidget::selectBaseEngine(int engine)
{
    if (!ui || engine < 0 || engine > 1 || (m_thread && m_thread->isRunning()))
        return false;
    const int dimIndex = ui->cmbDim->findData(3);
    if (dimIndex < 0) return false;
    if (ui->cmbDim->currentIndex() != dimIndex)
        ui->cmbDim->setCurrentIndex(dimIndex);
    const int choice = engine == 1 ? kBaseAdvancedTet : kBaseAutoTet;
    const int index = ui->cmbBackend->findData(choice);
    if (index < 0) return false;
    if (ui->cmbBackend->currentIndex() != index)
        ui->cmbBackend->setCurrentIndex(index);
    return true;
}

void MeshGlobalMeshingWidget::refreshBaseMethodCombo(int dim, int preferredBackend, int preferredElemType)
{
    int preferredChoice = -1;
    const QVariant specificChoice = PublicVariables::instance().get(
        dim == 2 ? QStringLiteral("mesh.global.baseMethod2D") : QStringLiteral("mesh.global.baseMethod3D"));
    if (specificChoice.isValid()) preferredChoice = specificChoice.toInt();
    if (preferredBackend >= 0 && preferredElemType >= 0)
        preferredChoice = baseMethodChoiceFromLegacy(dim, preferredBackend, preferredElemType);
    if (preferredChoice < 0 && ui->cmbBackend->currentData().isValid())
        preferredChoice = ui->cmbBackend->currentData().toInt();

    QSignalBlocker blocker(ui->cmbBackend);
    ui->cmbBackend->clear();
    if (dim == 2)
    {
        ui->cmbBackend->addItem(tr("Gmsh（三角形）"), kBaseSurfaceTri);
        ui->cmbBackend->addItem(tr("Gmsh（四边形）"), kBaseSurfaceQuad);
    }
    else
    {
        ui->cmbBackend->addItem(tr("SMESH / NETGEN"), kBaseAutoTet);
        ui->cmbBackend->addItem(tr("Gmsh（四面体）"), kBaseAdvancedTet);
        ui->cmbBackend->addItem(tr("Gmsh（六面体主导）"), kBaseHexDominant);
    }

    int idx = ui->cmbBackend->findData(preferredChoice);
    if (idx < 0) idx = 0;
    ui->cmbBackend->setCurrentIndex(idx);

    // Keep the hidden legacy element combo synchronized so old code/project
    // readers that inspect it still observe the effective element type.
    QSignalBlocker elemBlocker(ui->cmbElemType);
    ui->cmbElemType->clear();
    ui->cmbElemType->addItem(QString::number(selectedElementTypeCode()), selectedElementTypeCode());
    ui->cmbElemType->setCurrentIndex(0);
}

int MeshGlobalMeshingWidget::selectedBackendCode() const
{
    const int dim = ui->cmbDim->currentData().toInt();
    if (dim == 2) return 1;
    const int choice = ui->cmbBackend->currentData().toInt();
    return choice == kBaseAutoTet ? 0 : 1;
}

int MeshGlobalMeshingWidget::selectedElementTypeCode() const
{
    const int dim = ui->cmbDim->currentData().toInt();
    const int choice = ui->cmbBackend->currentData().toInt();
    if (dim == 2) return choice == kBaseSurfaceQuad ? 2 : 1;
    if (choice == kBaseHexDominant) return 4;
    return 3;
}

void MeshGlobalMeshingWidget::refreshAlgoCombo(int dim)
{
    QSignalBlocker blocker(ui->cmbAlgo);
    const int previous = ui->cmbAlgo->currentData().isValid() ? ui->cmbAlgo->currentData().toInt() : -1;
    ui->cmbAlgo->clear();
    const int choice = ui->cmbBackend->currentData().toInt();

    if (dim == 2)
    {
        if (choice == kBaseSurfaceQuad)
        {
            ui->cmbAlgo->addItem(tr("自动四边形"), 8);
        }
        else
        {
            ui->cmbAlgo->addItem(tr("自动"), 2);
            ui->cmbAlgo->addItem(QStringLiteral("Delaunay"), 5);
            ui->cmbAlgo->addItem(QStringLiteral("Frontal-Delaunay"), 6);
        }
    }
    else if (choice == kBaseAutoTet)
    {
        ui->cmbAlgo->addItem(tr("自动"), 0);
    }
    else if (choice == kBaseAdvancedTet)
    {
        ui->cmbAlgo->addItem(QStringLiteral("Delaunay"), 1);
        ui->cmbAlgo->addItem(QStringLiteral("Frontal"), 4);
        ui->cmbAlgo->addItem(tr("HXT（大模型）"), 10);
    }
    else if (choice == kBaseHexDominant)
    {
        ui->cmbAlgo->addItem(tr("六面体主导"), 9);
    }
    else
    {
        ui->cmbAlgo->addItem(tr("笛卡尔网格"), 0);
    }

    int idx = ui->cmbAlgo->findData(previous);
    if (idx < 0) idx = 0;
    ui->cmbAlgo->setCurrentIndex(idx);
}

void MeshGlobalMeshingWidget::onDimChanged(int)
{
    const int dim = ui->cmbDim->currentData().toInt();
    const QVariant backendValue = PublicVariables::instance().get(QStringLiteral("mesh.global.backend"));
    const QVariant elemValue = PublicVariables::instance().get(QStringLiteral("mesh.global.elemType"));
    const int backend = backendValue.isValid() ? std::clamp(backendValue.toInt(), 0, 1) : 0;
    const int elemType = elemValue.isValid() ? elemValue.toInt() : (dim == 2 ? 1 : 3);
    refreshBaseMethodCombo(dim, -1, -1);
    if (!ui->cmbBackend->currentData().isValid())
        refreshBaseMethodCombo(dim, backend, elemType);
    refreshAlgoCombo(dim);
    onBaseMethodChanged(ui->cmbBackend->currentIndex());
}

void MeshGlobalMeshingWidget::onBaseMethodChanged(int)
{
    const int dim = ui->cmbDim->currentData().toInt();
    const int choice = ui->cmbBackend->currentData().toInt();
    refreshAlgoCombo(dim);

    // Compact selector mirrors the legacy combo. No second configuration source.
    if (m_quickMethod) {
        QSignalBlocker blocker(m_quickMethod);
        m_quickMethod->clear();
        for (int i = 0; i < ui->cmbBackend->count(); ++i)
            m_quickMethod->addItem(ui->cmbBackend->itemText(i), ui->cmbBackend->itemData(i));
        m_quickMethod->setCurrentIndex(ui->cmbBackend->currentIndex());
    }

    // Synchronize hidden compatibility state first, then publish the effective
    // backend/element codes consumed by existing workers and project files.
    {
        QSignalBlocker elemBlocker(ui->cmbElemType);
        ui->cmbElemType->clear();
        ui->cmbElemType->addItem(QString::number(selectedElementTypeCode()), selectedElementTypeCode());
        ui->cmbElemType->setCurrentIndex(0);
    }
    PublicVariables::instance().set(QStringLiteral("mesh.global.backend"), selectedBackendCode(), "mesh");
    PublicVariables::instance().set(QStringLiteral("mesh.global.elemType"), selectedElementTypeCode(), "mesh");
    PublicVariables::instance().set(dim == 2 ? QStringLiteral("mesh.global.baseMethod2D")
                                             : QStringLiteral("mesh.global.baseMethod3D"), choice, "mesh");

    const bool autoTet = dim == 3 && choice == kBaseAutoTet;
    const bool advancedTet = dim == 3 && choice == kBaseAdvancedTet;
    const bool hexDominant = dim == 3 && choice == kBaseHexDominant;
    for (QWidget* field : std::initializer_list<QWidget*>{ui->labelFactor, ui->dsFactor, ui->labelTol, ui->dsTol})
        field->setVisible(true);

    ui->labelAlgo->setVisible(!autoTet);
    ui->cmbAlgo->setVisible(!autoTet);
    ui->labelSmooth->setVisible(advancedTet || hexDominant || dim == 2);
    ui->spSmooth->setVisible(advancedTet || hexDominant || dim == 2);
    ui->labelMin->setVisible(!autoTet);
    ui->dsMin->setVisible(!autoTet);
    ui->labelFix->setVisible(advancedTet || hexDominant || dim == 2);
    ui->chkFix->setVisible(advancedTet || hexDominant || dim == 2);
    ui->labelBackend->setVisible(true);
    ui->cmbBackend->setVisible(true);

    ui->labelMax->setText(autoTet ? tr("目标网格尺寸") : tr("自适应尺寸上限"));
    ui->dsMax->setToolTip(tr("全局尺寸上限，数值越大允许更粗的网格；曲率、薄小域、局部规则及边界层仍可要求更细尺寸。上限不是所有单元的实际边长。"));
    ui->labelTol->setText(tr("容差"));
    ui->groupParams->setTitle(tr("基础网格"));
    if (!m_initializingUi && m_densityPreset &&
        m_densityPreset->currentData().toString() != QStringLiteral("custom") &&
        dim == 3 && selectedElementTypeCode() == 3)
        applyDensityPreset();
    updateNetgenAdvancedUi();
    updateBackendHint();
    updateSimpleSizingUi();
    refreshConfigurationSummary();
}

void MeshGlobalMeshingWidget::updateBackendHint()
{
    updateNetgenAdvancedUi();
    updateGmshSizingUi();
    const Params p = collectParams();
    const MeshingPlan plan = MeshingRouter::resolveGlobal(p);

    if (!plan.valid)
    {
        ui->labelFix_2->setText(tr("当前设置无法生成网格：%1").arg(plan.error));
        ui->cmbAlgo->setEnabled(false);
        ui->spSmooth->setEnabled(false);
        ui->chkFix->setEnabled(false);
        return;
    }

    ui->labelFix_2->setText(tr("%1：%2")
        .arg(plan.methodName, plan.workflowHint));

    const bool gmshOptions = plan.usesGmshSpecificOptions;
    ui->cmbAlgo->setEnabled(true);
    ui->spSmooth->setEnabled(gmshOptions);
    ui->chkFix->setEnabled(false);
    ui->chkFix->setVisible(false);
    ui->labelFix->setVisible(false);

    if (plan.backend == MeshingBackendKind::SmeshNetgen)
    {
        ui->cmbAlgo->setToolTip(tr("当前方法支持体、面、边尺寸控制。"));
        ui->spSmooth->setToolTip(tr("当前方法会自动进行网格优化，无需额外设置光顺次数。"));
        ui->chkFix->setToolTip(tr("当前方法会直接使用已准备好的几何模型。"));
        ui->labelTol->setText(tr("几何映射容差"));
        ui->dsMin->setToolTip(tr("限制自动细化时允许达到的最小网格尺寸。"));
        ui->dsMax->setToolTip(tr("控制基础网格的目标尺寸；局部尺寸控制可在此基础上进一步加密。"));
    }
    else
    {
        const bool gmshHexDominant = p.dimension == 3 && p.elemType == 4;
        ui->cmbAlgo->setToolTip(gmshHexDominant
            ? tr("尝试生成六面体主导网格；复杂几何中仍可能包含其他类型单元。")
            : QString());
        ui->spSmooth->setToolTip(QString());
        ui->chkFix->setToolTip(QString());
        ui->labelTol->setText(tr("共形拓扑容差"));
        ui->dsMin->setToolTip(tr("限制自动细化时允许达到的最小网格尺寸。"));
        ui->dsMax->setToolTip(tr("控制基础网格的目标尺寸。"));
    }
}

Params MeshGlobalMeshingWidget::collectParams() const
{
    Params p;
    p.meshPlanUuid = m_meshTaskUuid;
    p.dimension = ui->cmbDim->currentData().toInt();
    p.globalMeshingBackend = selectedBackendCode();
    p.netgenAutomaticMinSize = m_netgenMinSizeMode && m_netgenMinSizeMode->currentData().toBool();
    p.gmshAutomaticMinSize = m_gmshMinSizeMode && m_gmshMinSizeMode->currentData().toBool();
    p.gmshCurvatureElements = m_gmshCurvature && m_gmshCurvature->isChecked() ? m_gmshCurvatureElements->value() : 0;
    p.gmshSurfaceAlgorithm = m_gmshSurfaceAlgorithm ? m_gmshSurfaceAlgorithm->currentData().toInt() : 2;
    p.gmshExtendFromBoundary = m_gmshExtendFromBoundary ? m_gmshExtendFromBoundary->currentData().toInt() : 3;
    p.gmshTransitionDistanceFactor=m_gmshTransitionDistance?m_gmshTransitionDistance->value():1.0;
    p.netgenFineness = m_netgenFineness ? m_netgenFineness->currentData().toInt() : 2;
    p.netgenSurfaceCurvature = m_netgenSurfaceCurvature ? m_netgenSurfaceCurvature->isChecked() : true;
    p.netgenChordalErrorEnabled = m_netgenChordalErrorEnabled && m_netgenChordalErrorEnabled->isChecked();
    p.netgenChordalError = m_netgenChordalError ? m_netgenChordalError->value() : 1.0;
    p.netgenOptimize = m_netgenOptimize ? m_netgenOptimize->isChecked() : true;
    p.netgenGrowthRate = m_netgenGrowthRate ? m_netgenGrowthRate->value() : 0.3;
    p.netgenNbSegPerEdge = m_netgenSegPerEdge ? m_netgenSegPerEdge->value() : 1.0;
    p.netgenNbSegPerRadius = m_netgenSegPerRadius ? m_netgenSegPerRadius->value() : 2.0;
    p.elemType = selectedElementTypeCode();
    p.meshMode = MeshMode::GlobalMesh;
    p.lenMin = ui->dsMin->value();
    p.lenMax = ui->dsMax->value();
    p.sizeFactor = ui->dsFactor->value();
    p.elementOrder = 1;
    p.algorithm = ui->cmbAlgo->currentData().toInt();
    p.smoothing = ui->spSmooth->value();
    p.fixShape = ui->chkFix->isChecked();
    p.tolerance = ui->dsTol->value();

    QString blError;
    MeshBoundaryLayerSettings::applyToParams(p, &blError);
    return p;
}

void MeshGlobalMeshingWidget::refreshConfigurationSummary()
{
    if (!m_configurationSummary || !ui) return;

    const Params p = collectParams();
    const MeshingPlan plan = MeshingRouter::resolveGlobal(p);
    QString base = plan.valid ? plan.methodName : tr("尚未完成");
    int sweepCount = 0;
    int localControlCount = 0;
    bool boundaryLayer = false;

    if (!m_meshTaskUuid.isEmpty())
    {
        sweepCount = MeshSmeshWorkflowState::sweepTasksForPlan(m_meshTaskUuid).size();
        if (auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        {
            auto belongs = [this](const auto& rule)
            {
                if (!rule.planUuid.trimmed().isEmpty()) return rule.planUuid.trimmed() == m_meshTaskUuid;
                if (!rule.ownerTaskUuid.trimmed().isEmpty()) return rule.ownerTaskUuid.trimmed() == m_meshTaskUuid;
                return rule.ownerTaskKind.isEmpty() || rule.ownerTaskKind == QStringLiteral("MeshRoot");
            };
            for (const auto& r : svc->volumeControlRules()) if (belongs(r)) ++localControlCount;
            for (const auto& r : svc->faceControlRules()) if (belongs(r)) ++localControlCount;
            for (const auto& r : svc->edgeControlRules()) if (belongs(r)) ++localControlCount;
        }
        const auto bl = MeshBoundaryLayerSettings::load();
        boundaryLayer = bl.enabled && (bl.planUuid.isEmpty() || bl.planUuid == m_meshTaskUuid);
    }

    QStringList parts;
    parts << tr("基础网格：%1").arg(base);
    if (plan.valid && plan.backend == MeshingBackendKind::Gmsh) {
        parts << (p.gmshAutomaticMinSize ? tr("最小尺寸：不设手动下限") : tr("最小尺寸：手动 %1").arg(p.lenMin, 0, 'g', 8))
              << (p.gmshCurvatureElements > 0 ? tr("曲面精度：圆周 %1 段").arg(p.gmshCurvatureElements) : tr("曲率自适应：关闭"));
        if(p.dimension==3) parts << tr("体算法：%1").arg(ui->cmbAlgo->currentText())
            << tr("尺寸传播：%1").arg(m_gmshExtendFromBoundary->currentText());
    }
    if (plan.valid && plan.backend == MeshingBackendKind::SmeshNetgen)
        parts << (p.netgenAutomaticMinSize ? tr("最小尺寸：自动")
            : tr("最小尺寸：手动 %1").arg(p.lenMin, 0, 'g', 8))
              << tr("精细度：%1").arg(m_netgenFineness->currentText())
              << (p.netgenSurfaceCurvature ? tr("曲率自适应：开启") : tr("曲率自适应：关闭"));
        if(p.netgenChordalErrorEnabled)
            parts << tr("曲面弦高误差：%1").arg(p.netgenChordalError,0,'g',6);
    if (sweepCount > 0)
    {
        if (plan.valid && plan.backend == MeshingBackendKind::SmeshNetgen)
            parts << tr("扫掠：%1 个区域").arg(sweepCount);
        else
            parts << tr("扫掠：已保留 %1 项（当前方法不使用）").arg(sweepCount);
    }
    if (localControlCount > 0)
    {
        if (plan.valid && plan.supportsLocalControls)
            parts << tr("尺寸控制：%1 组").arg(localControlCount);
        else
            parts << tr("尺寸控制：已保留 %1 组（当前方法不使用）").arg(localControlCount);
    }
    if (boundaryLayer)
    {
        const bool activeBoundaryLayer = plan.valid && plan.backend == MeshingBackendKind::SmeshNetgen;
        parts << (activeBoundaryLayer ? tr("边界层：已设置") : tr("边界层：已保留（当前方法不使用）"));
    }
    if (m_showExpertSettings && !m_showExpertSettings->isChecked() && m_densityPreset
        && p.dimension == 3 && p.elemType == 3) {
        QStringList simple;
        simple << tr("%1（%2）").arg(base, plan.backendName)
               << tr("网格量：%1").arg(m_densityPreset->currentText().section(QStringLiteral(" — "), 0, 0));
        if (sweepCount > 0) simple << tr("扫掠 %1 个域").arg(sweepCount);
        if (localControlCount > 0) simple << tr("局部规则 %1 组").arg(localControlCount);
        if (boundaryLayer) simple << tr("边界层已设置");
        m_configurationSummary->setText(simple.join(QStringLiteral(" · ")));
    } else {
        m_configurationSummary->setText(parts.join(QStringLiteral("    ·    ")));
    }
    m_configurationSummary->setToolTip(tr("网格根节点仅汇总各域网格操作；默认四面体作用域可选全部或指定实体，其他四面体节点可覆盖默认尺寸。"));
    if (m_meshSizeHint) {
        m_meshSizeHint->setText(tr("已设置 %1 组局部尺寸。局部加密与扫掠、边界层仍独立生效。")
            .arg(localControlCount));
        m_domainSettings->setEnabled(plan.valid && plan.supportsLocalControls && p.dimension==3);
        m_faceSettings->setEnabled(plan.valid && plan.supportsLocalControls);
    }
}

void MeshGlobalMeshingWidget::showGeneratedMeshSize(qint64 volumeCells, qint64 surfaceCells)
{
    if (!m_meshSizeResult) return;
    const QString volume = volumeCells >= 10000
        ? tr("%1 万（%2 个）").arg(volumeCells / 10000.0, 0, 'f', 2).arg(volumeCells)
        : tr("%1 个").arg(volumeCells);
    m_meshSizeResult->setText(volumeCells > 0
        ? tr("上一次：体网格 %1；表面网格 %2 个。\n想减少数量：把“整体网格量”改成“较少”，重新生成。此处显示实测数量。")
            .arg(volume).arg(surfaceCells)
        : tr("最近一次剖分：表面单元 %1 个。修改设置后需重新生成。").arg(surfaceCells));
}

void MeshGlobalMeshingWidget::switchToCustomPreset()
{
    if (m_initializingUi || m_applyingDensityPreset || !m_densityPreset) return;
    if (m_densityPreset->currentData().toString() == QStringLiteral("custom")) return;
    const QSignalBlocker blocker(m_densityPreset);
    m_densityPreset->setCurrentIndex(m_densityPreset->findData(QStringLiteral("custom")));
    // Keep the anchor when only curve or minimum-size rules were edited.
}

void MeshGlobalMeshingWidget::applyDensityPreset()
{
    if (!m_densityPreset || !ui) return;
    const QString mode = m_densityPreset->currentData().toString();
    if (mode == QStringLiteral("custom")) return;
    m_applyingDensityPreset = true;
    const bool autoTet = selectedBackendCode() == 0
        && ui->cmbBackend->currentData().toInt() == kBaseAutoTet;
    const bool gmsh = selectedBackendCode() == 1 && selectedElementTypeCode() == 3;
    // All presets are calculated from the current native CAD, never from a
    // previously entered target size. The main Mesh scope determines the scale.
    auto* geometry = ServiceRegistry::instance().getService<PreProcessingService>();
    const auto cad = geometry ? geometry->nativeCadSnapshot() : nullptr;
    const auto main = MeshSmeshWorkflowState::mainGeometryScopeForPlan(m_meshTaskUuid);
    if (!main.all && main.volumeUiIds.isEmpty()) {
        m_applyingDensityPreset = false;
        const QSignalBlocker block(m_densityPreset);
        m_densityPreset->setCurrentIndex(m_densityPreset->findData(QStringLiteral("custom")));
        m_densityHint->setText(tr("请先在父 Mesh 选择几何实体，再使用尺寸预设。"));
        return;
    }
    const auto scale = cad ? MeshAutoSizing::measure(*cad,
        main.all ? QVector<int>{} : main.volumeUiIds) : MeshAutoSizing::Scale{};
    if (!scale.valid) {
        m_applyingDensityPreset = false;
        const QSignalBlocker block(m_densityPreset);
        m_densityPreset->setCurrentIndex(m_densityPreset->findData(QStringLiteral("custom")));
        m_densityHint->setText(tr("无法读取原生 CAD 几何尺寸；保留原参数，请先加载模型。"));
        return;
    }
    const auto preset = MeshAutoSizing::infer(scale, mode);
    {
        const QSignalBlocker maxBlock(ui->dsMax), factorBlock(ui->dsFactor),
            minBlock(ui->dsMin);
        ui->dsMax->setValue(std::clamp(preset.maxSize,
            ui->dsMax->minimum(), ui->dsMax->maximum()));
        ui->dsFactor->setValue(1.0);
        if (autoTet) ui->dsMin->setValue(preset.minSize);
    }
    m_presetBaseSize = preset.maxSize;
    if (autoTet) {
        // The user chose a CAD-based preset, so using a CAD-based minimum is
        // intentional; manual edits afterwards switch the UI to Custom.
        const QSignalBlocker minBlock(m_netgenMinSizeMode), manualBlock(m_netgenManualMinSize);
        m_netgenMinSizeMode->setCurrentIndex(m_netgenMinSizeMode->findData(false));
        m_netgenManualMinSize->setValue(preset.minSize);
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.parentSizingEnabled"), true, "mesh");
    }
    m_densityHint->setText(tr("已按 CAD 尺寸推算：主尺度 %1、最大尺寸 %2、最小尺寸 %3。")
        .arg(scale.extent,0,'g',6).arg(preset.maxSize,0,'g',6).arg(preset.minSize,0,'g',6));
    if (autoTet) {
        // CAD-derived Max/Min and native fineness form one explicit preset.
        const int fineness = preset.fineness;
        const QSignalBlocker bF(m_netgenFineness), bC(m_netgenSurfaceCurvature),
            bM(m_netgenMinSizeMode), bMin(ui->dsMin), bManual(m_netgenManualMinSize);
        m_netgenFineness->setCurrentIndex(m_netgenFineness->findData(fineness));
        m_netgenSurfaceCurvature->setChecked(true);
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.fineness"), fineness, "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.surfaceCurvature"), true, "mesh");
        PublicVariables::instance().set(QStringLiteral("mesh.smesh.netgen.automaticMinSize"),
            m_netgenMinSizeMode->currentData().toBool(), "mesh");
    } else if (gmsh) {
        const QSignalBlocker b(m_gmshCurvature),
            c(m_gmshCurvatureElements), d(m_gmshExtendFromBoundary);
        // Gmsh retains its own minimum-size mode, but uses the CAD-based Max.
        m_gmshCurvature->setChecked(true);
        const int segments = mode == QStringLiteral("few") ? 10
            : mode == QStringLiteral("fine") ? 18 : 12;
        m_gmshCurvatureElements->setValue(segments);
        m_gmshCustomPrecision = (segments != GmshSizing::balancedCurvatureElements
            && segments != GmshSizing::fineCurvatureElements);
        m_gmshExtendFromBoundary->setCurrentIndex(m_gmshExtendFromBoundary->findData(-2));
        // The previous Extend field over *all* surfaces could keep tiny
        // curvature sizes throughout small solids. Do not recreate it here.
    }
    m_applyingDensityPreset = false;
    updateNetgenAdvancedUi();
    updateGmshSizingUi();
}

void MeshGlobalMeshingWidget::updateSimpleSizingUi()
{
    if (!m_densityPreset || !ui) return;
    const Params p = collectParams();
    const MeshingPlan plan = MeshingRouter::resolveGlobal(p);
    const bool quick = p.dimension == 3 && p.elemType == 3 &&
        (plan.backend == MeshingBackendKind::Gmsh || plan.backend == MeshingBackendKind::SmeshNetgen);
    const bool expert = m_showExpertSettings->isChecked();
    m_densityGroup->setTitle(plan.backend == MeshingBackendKind::SmeshNetgen
        ? tr("默认四面体参数") : tr("网格控制"));
    if (m_defaultTetScopeGroup)
        m_defaultTetScopeGroup->setVisible(plan.backend == MeshingBackendKind::SmeshNetgen && p.dimension == 3);
    const QString mode = m_densityPreset->currentData().toString();
    m_densityGroup->setVisible(quick);
    if (!quick) {
        // Other meshing routes retain their existing specialist settings.
        ui->groupParams->setVisible(true);
        return;
    }

    // Hiding the complete legacy group is intentional: hiding individual rows
    // was overridden by later backend refreshes and left the clutter on screen.
    ui->groupParams->setVisible(expert);
    m_gmshSizingGroup->setVisible(expert && plan.backend == MeshingBackendKind::Gmsh);
    m_netgenBasicGroup->setVisible(expert && plan.backend == MeshingBackendKind::SmeshNetgen);
    // One-click precision is available even when the detailed NETGEN controls are hidden.
    m_netgenQuickPrecision->setVisible(plan.backend == MeshingBackendKind::SmeshNetgen);
    m_netgenQuickPrecisionLabel->setVisible(plan.backend == MeshingBackendKind::SmeshNetgen);
    {
        QSignalBlocker bSize(m_quickTargetSize), bPrecision(m_netgenQuickPrecision);
        m_quickTargetSize->setValue(std::clamp(p.lenMax * p.sizeFactor,
            m_quickTargetSize->minimum(), m_quickTargetSize->maximum()));
        const int precision = p.netgenSurfaceCurvature ? p.netgenFineness : -1;
        const int idx = m_netgenQuickPrecision->findData(precision);
        m_netgenQuickPrecision->setCurrentIndex(idx >= 0 ? idx : m_netgenQuickPrecision->findData(-1));
    }
    m_netgenAdvancedGroup->setVisible(expert && plan.backend == MeshingBackendKind::SmeshNetgen);
    m_reduceMeshButton->setVisible(true);
    m_reduceMeshButton->setText(tr("减少网格数量"));

    QString hint;
    if (mode == QStringLiteral("custom")) {
        hint = tr("当前使用自定义参数；再次点击减少网格数量，会将默认尺寸上限增大一倍，保留其他参数。局部规则和共享面仍可能限制放粗效果。");
    } else if (mode == QStringLiteral("few")) {
        hint = plan.backend == MeshingBackendKind::SmeshNetgen
            ? tr("根据主几何尺寸推算较粗的网格；短边和曲面仍按 NETGEN 原生局部尺寸处理。")
            : tr("整体目标尺寸较大；小特征仍可能引起局部加密。");
    } else if (mode == QStringLiteral("fine")) {
        hint = tr("根据主几何尺寸推算较细的网格；复杂装配可能显著增加单元数量。");
    } else {
        hint = plan.backend == MeshingBackendKind::SmeshNetgen
            ? tr("根据主几何尺寸推算最大/最小尺寸，并使用 NETGEN 原生标准精细度。")
            : tr("标准整体密度，曲面精度由 Gmsh 规则控制。");
    }
    if (plan.backend == MeshingBackendKind::Gmsh) {
        hint += tr(" 目标尺寸 %1；曲率圆周 %2 段。")
            .arg(p.lenMax * p.sizeFactor, 0, 'g', 5)
            .arg(p.gmshCurvatureElements);
    } else {
        hint += tr(" 目标尺寸 %1；NETGEN 精细度 %2；最小尺寸 %3。")
            .arg(p.lenMax * p.sizeFactor, 0, 'g', 5)
            .arg(p.netgenFineness)
            .arg(p.netgenAutomaticMinSize ? tr("自动") : QString::number(p.lenMin * p.sizeFactor, 'g', 5));
    }
    if (plan.backend == MeshingBackendKind::SmeshNetgen)
        hint += p.netgenSurfaceCurvature
            ? tr(" NETGEN 曲率及局部尺寸自适应已开启；粗细仍受共享表面及几何约束。")
            : tr(" NETGEN 曲率及局部尺寸自适应已关闭；曲面保形可能降低。");
    if (plan.backend == MeshingBackendKind::SmeshNetgen && !m_meshTaskUuid.isEmpty()) {
        const auto tasks=MeshSmeshWorkflowState::tetTasksForPlan(m_meshTaskUuid);
        if(!tasks.isEmpty())
            hint += tr(" 当前 %1 个四面体 SubMesh 使用各自参数；如已覆盖全部实体，默认尺寸不会改变其数量。")
                .arg(tasks.size());
    }
    hint += tr(" 生成完成后显示实际体单元数。");
    m_densityHint->setText(hint);
}

void MeshGlobalMeshingWidget::onGenerate()
{
	PreProcessingService* service = ServiceRegistry::instance().getService<PreProcessingService>();
	if (!service)
	{
		QMessageBox::warning(this, "生成网格", "当前无法读取几何模型，请确认几何已正常加载。");
		return;
	}

    // Consume the pending request now; errors must not affect a later unscoped run.
    const auto requestedTetTasks = m_requestedTetTasks;
    const bool requestedPreview = m_requestedTetPreview;
    const bool requestedIncremental = m_requestedTetIncremental;
    m_requestedTetTasks.clear();
    m_requestedTetPreview = false;
    m_requestedTetIncremental = false;
    Params p = collectParams();
    p.netgenSurfaceElementLimit=std::max<qint64>(0,PublicVariables::instance().get(QStringLiteral("mesh.smesh.surfaceElementLimit")).toLongLong());
    // A trial is ALWAYS isolated, even when the parent has explicit sizing.
    // Otherwise a seemingly harmless preview can poison the official native
    // session and alter already computed shared faces.
    if (requestedPreview) p.smeshIsolatedTetPreview = true;
    // A local trial without explicit parent sizing has NO persistent parent
    // sizing contract. Never pick an arbitrary sibling as a global default:
    // it would silently determine shared-face mesh density for other solids.
    if (!requestedTetTasks.isEmpty()) {
        const QVariant enabled = PublicVariables::instance().get(QStringLiteral("mesh.smesh.parentSizingEnabled"));
        p.netgenParentSizingExplicit = enabled.isValid() && enabled.toBool();
        const bool completeDomainSizing=std::all_of(requestedTetTasks.begin(),requestedTetTasks.end(),[](const auto& task) {
            return task.sizingScope==1 && task.targetSize>0 && task.fineness>=0 &&
                task.surfaceCurvature>=0 && task.optimize>=0 && task.automaticMinSize>=0;
        });
        if (p.netgenParentSizingExplicit) {
            auto get = [](const QString& key, const QVariant& fallback) {
                const auto v = PublicVariables::instance().get(key);
                return v.isValid() ? v : fallback;
            };
            p.lenMax = get(QStringLiteral("mesh.global.lenMax"), 5.0).toDouble();
            p.lenMin = get(QStringLiteral("mesh.global.lenMin"), 0.5).toDouble();
            p.sizeFactor = 1.0;
            p.netgenAutomaticMinSize = get(QStringLiteral("mesh.smesh.netgen.automaticMinSize"), true).toBool();
            p.netgenFineness = get(QStringLiteral("mesh.smesh.netgen.fineness"), 2).toInt();
            p.netgenSurfaceCurvature = get(QStringLiteral("mesh.smesh.netgen.surfaceCurvature"),true).toBool();
            p.netgenChordalErrorEnabled = get(QStringLiteral("mesh.smesh.netgen.chordalErrorEnabled"),false).toBool();
            p.netgenChordalError = get(QStringLiteral("mesh.smesh.netgen.chordalError"),1.0).toDouble();
            p.netgenOptimize = get(QStringLiteral("mesh.smesh.netgen.optimize"), true).toBool();
            p.netgenGrowthRate = get(QStringLiteral("mesh.smesh.netgen.growthRate"), 0.3).toDouble();
            p.netgenNbSegPerEdge = get(QStringLiteral("mesh.smesh.netgen.nbSegPerEdge"), 1.0).toDouble();
            p.netgenNbSegPerRadius = get(QStringLiteral("mesh.smesh.netgen.nbSegPerRadius"), 2.0).toDouble();
        } else if(completeDomainSizing) {
            emit logMessage(tr("[SMESH整域控制] 所选节点已配置表面与体尺寸，无需再指定父级表面尺寸；共享面由原生子网格顺序解析。"));
        } else {
            if (!requestedPreview) {
                QMessageBox::warning(this, tr("父 Mesh 全局尺寸"),
                    tr("要生成可增量维护的整体共形网格，请先在父 Mesh 勾选“指定全局尺寸”，设置未单独配置区域的默认参数。\n"
                       "未设置父级尺寸时只支持单域独立试算，不会借用第一个 SubMesh 的参数去控制其他域。"));
                return;
            }
            if (requestedTetTasks.size() != 1 || requestedTetTasks.front().targetSize <= 0.0 ||
                requestedTetTasks.front().fineness < 0 || requestedTetTasks.front().surfaceCurvature < 0 ||
                requestedTetTasks.front().optimize < 0 || requestedTetTasks.front().automaticMinSize < 0) {
                QMessageBox::warning(this, tr("独立试算"),
                    tr("未指定父 Mesh 尺寸时，请选择一个具有明确尺寸参数的 SubMesh 进行独立试算。"));
                return;
            }
            const auto& trial = requestedTetTasks.front();
            p.smeshIsolatedTetPreview = true;
            p.lenMax = trial.targetSize;
            p.sizeFactor = 1.0;
            p.netgenAutomaticMinSize = trial.automaticMinSize != 0;
            p.lenMin = trial.manualMinSize;
            p.netgenFineness = trial.fineness;
            p.netgenSurfaceCurvature = trial.surfaceCurvature != 0;
            p.netgenOptimize = trial.optimize != 0;
            p.netgenGrowthRate = trial.growthRate > 0.0 ? trial.growthRate : 0.3;
            p.netgenNbSegPerEdge = trial.nbSegPerEdge > 0.0 ? trial.nbSegPerEdge : 1.0;
            p.netgenNbSegPerRadius = trial.nbSegPerRadius > 0.0 ? trial.nbSegPerRadius : 2.0;
            emit logMessage(tr("[SMESH独立试算] 父 Mesh 未设置全局尺寸，仅当前 SubMesh「%1」用自己的参数生成临时结果。"
                "此参数不是其他实体的默认值，结果不加入跨节点的累积 Mesh。")
                .arg(trial.title.isEmpty() ? trial.taskUuid : trial.title));
        }
    }
    // Individual SubMesh Generate appends; Mesh root Generate explicitly
    // rebuilds all configured SubMeshes so edited parameters are applied.
    // A root Compute is transactional: always construct a fresh native parent.
    // Local previews/increments are the only cases allowed to reuse the session.
    p.smeshResetParentMesh = !requestedPreview && !requestedIncremental;
	const MeshingPlan plan = MeshingRouter::resolveGlobal(p);

    // Log the resolved parent settings, after a scoped request has restored them
    // from storage. collectParams() can still contain the selected child's UI.
    emit logMessage(tr("[网格单位] %1。最大尺寸=%2；最小尺寸=%3；几何容差=%4。长度参数使用工程坐标值。")
        .arg(MeshLengthUnit::interpretation(), MeshLengthUnit::format(p.lenMax),
             plan.backend == MeshingBackendKind::SmeshNetgen && p.netgenAutomaticMinSize
                 ? tr("自动") : MeshLengthUnit::format(p.lenMin),
             MeshLengthUnit::format(p.tolerance)));
	updateBackendHint();
	if (!plan.valid)
	{
		QMessageBox::warning(this, tr("生成网格"), plan.error);
		return;
	}
    // Do not fall through to the legacy unscoped "Max=5" path when a
    // Mesh plan already contains SubMeshes. Root Generate must use the
    // configured task set and an explicit root sizing contract.
    if (requestedTetTasks.isEmpty() && plan.backend == MeshingBackendKind::SmeshNetgen &&
        !m_meshTaskUuid.isEmpty() &&
        !MeshSmeshWorkflowState::tetTasksForPlan(m_meshTaskUuid).isEmpty()) {
        QMessageBox::warning(this, tr("Mesh 生成"),
            tr("当前 Mesh 已配置独立 SubMesh。请在父 Mesh 中使用“生成已配置的区域”，"
               "不要通过基础网格的默认参数跳过分域设置。"));
        return;
    }
    if (!requestedTetTasks.isEmpty() && plan.backend != MeshingBackendKind::SmeshNetgen)
    {
        QMessageBox::warning(this, tr("四面体区域"), tr("分域划分只支持 SMESH/NETGEN 三维四面体。"));
        return;
    }
    if (plan.backend == MeshingBackendKind::SmeshNetgen) {
        double minimum = 0.0;
        QString sizingError;
        if (!NetgenSizing::resolveMinimum(p.netgenAutomaticMinSize, p.netgenFineness,
                p.lenMin, p.lenMax, p.sizeFactor, minimum, sizingError)) {
            QMessageBox::warning(this, tr("生成网格"), sizingError);
            return;
        }
    }
    if (m_densityPreset && p.dimension == 3 && p.elemType == 3) {
        const QString mode = m_densityPreset->currentData().toString();
        emit logMessage(tr("[网格启动快照][%6] 网格量=%1；Max=%2；Min=%3；精细度=%4；曲率=%5")
            .arg(!requestedTetTasks.isEmpty() ? tr("分域任务参数")
                : (mode == QStringLiteral("custom") ? tr("自定义") : m_densityPreset->currentText()))
            .arg(p.lenMax * p.sizeFactor, 0, 'g', 6)
            .arg(plan.backend == MeshingBackendKind::SmeshNetgen && p.netgenAutomaticMinSize
                ? tr("自动") : QString::number(p.lenMin * p.sizeFactor, 'g', 6))
            .arg(plan.backend == MeshingBackendKind::SmeshNetgen
                ? QString::number(p.netgenFineness) : tr("不适用"))
            .arg(plan.backend == MeshingBackendKind::Gmsh
                ? tr("圆周 %1 段").arg(p.gmshCurvatureElements)
                : (p.netgenSurfaceCurvature ? tr("开") : tr("关")))
            .arg(requestedTetTasks.isEmpty() ? tr("当前基础配置")
                : (p.netgenParentSizingExplicit ? tr("父Mesh显式设置") : tr("当前节点独立试算，不作为全局默认"))));
    }
	emit logMessage(QStringLiteral("[网格参数] %1 | 后端=%2").arg(plan.methodName).arg(plan.backendName));
	emit logMessage(QStringLiteral("[网格方案] %1").arg(plan.workflowHint));
	PublicVariables::instance().set(PublicConstants::kMeshDimension, p.dimension, "mesh");

    const QString dataDir = MeshWorkingPaths::dataDir();
    const QString brepPath = MeshWorkingPaths::brepPath();
    QString filePath;
    if (plan.backend == MeshingBackendKind::Gmsh) {
        p.nativeCad = service->nativeCadSnapshot();
        if (!p.nativeCad || p.nativeCad->shape.IsNull()) {
            QMessageBox::warning(this, tr("生成网格"), tr("无法取得原生几何，请确认模型已正确生成。"));
            return;
        }
        emit logMessage(QStringLiteral("几何源：CAE 原生 OCC 拓扑"));
    } else {
        // Deliberately visible in the Mesh log: unlike the EXE, the Mesh and
        // Geometry plugins are separate DLLs and can be stale after deployment.
        emit logMessage(QStringLiteral("[部署诊断 v22][Base_Mesh] 程序目录：%1；几何工作目录：%2")
            .arg(QCoreApplication::applicationDirPath(), dataDir));
        service->generateStepFile();
        const QFileInfo brepInfo(brepPath);
        if (!brepInfo.isFile() || brepInfo.size() <= 0) {
            const QString message = tr("几何准备失败，未生成有效的 BREP 文件：%1").arg(brepPath);
            emit logMessage(message);
            QMessageBox::warning(this, tr("生成网格"), message);
            return;
        }
        filePath = brepPath;
        emit logMessage(QStringLiteral("几何源：%1").arg(QFileInfo(filePath).fileName()));
    }
	{
		QString blError;
		Params check = p;
		const auto cfg = MeshBoundaryLayerSettings::load();
		if (cfg.enabled && cfg.dimension == p.dimension && !MeshBoundaryLayerSettings::applyToParams(check, &blError))
		{
			QMessageBox::warning(this, "生成网格", blError);
			return;
		}
	}

	if (p.useBoundaryLayer)
	{
		const auto cfg = MeshBoundaryLayerSettings::load();
		const double totalThickness = MeshBoundaryLayerSettings::totalThickness(cfg);
		if (!(totalThickness > 0.0) || !std::isfinite(totalThickness))
		{
			QMessageBox::warning(this, "生成网格", "边界层总厚度无效，请检查第一层高度、增长率和层数。");
			return;
		}
		emit logMessage(QString("边界层参数：第一层=%1，层数=%2，增长率=%3，总厚度=%4")
			.arg(p.blSize).arg(p.blLayers).arg(p.blRatio).arg(totalThickness));
	}

	p.inputStepPath = filePath;
	if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
	{
		p.edgeRules = meshSvc->edgeControlRules();
		p.faceRules = meshSvc->faceControlRules();
		p.volumeRules = meshSvc->volumeControlRules();

		auto keepOwned = [this](const auto& rule)
		{
			// V8.8: planUuid is the authoritative owner. Legacy fields are only
			// used when loading older projects that have not been migrated yet.
			if (!m_meshTaskUuid.isEmpty() && !rule.planUuid.isEmpty())
				return rule.planUuid == m_meshTaskUuid;
			if (!m_meshTaskUuid.isEmpty() && !rule.ownerTaskUuid.isEmpty())
				return rule.ownerTaskUuid == m_meshTaskUuid;
			if (rule.ownerTaskKind.isEmpty())
				return m_meshTaskKind == QStringLiteral("MeshRoot");
			return rule.ownerTaskKind == m_meshTaskKind;
		};
		p.edgeRules.erase(std::remove_if(p.edgeRules.begin(), p.edgeRules.end(),
			[&](const EdgeControlRule& r) { return !keepOwned(r); }), p.edgeRules.end());
		p.faceRules.erase(std::remove_if(p.faceRules.begin(), p.faceRules.end(),
			[&](const FaceControlRule& r) { return !keepOwned(r); }), p.faceRules.end());
		p.volumeRules.erase(std::remove_if(p.volumeRules.begin(), p.volumeRules.end(),
			[&](const VolumeControlRule& r) { return !keepOwned(r); }), p.volumeRules.end());
		// Keep the previous (possibly stale) mesh visible while generating.
		// MeshGlobalWorker resets its own Gmsh/SMESH work model; deleting the
		// current displayed result here would lose a useful fallback if meshing fails.
		emit logMessage(QString("读取局部控制：边%1 面%2 体%3")
			.arg(p.edgeRules.size())
			.arg(p.faceRules.size())
			.arg(p.volumeRules.size()));
		if (!plan.supportsLocalControls &&
			(!p.edgeRules.isEmpty() || !p.faceRules.isEmpty() || !p.volumeRules.isEmpty()))
		{
			emit logMessage(QStringLiteral(
				"[提示] 当前笛卡尔网格方法暂不应用体、面、边尺寸控制；这些设置会保留，不会丢失。"));
		}
	}


	if (plan.backend == MeshingBackendKind::Gmsh)
	{
		double effectiveMinimum = 0;
		QString error;
		if (!GmshSizing::resolveMinimum(p.gmshAutomaticMinSize, p.lenMin, p.lenMax, p.sizeFactor,
			p.gmshCurvatureElements, effectiveMinimum, error)) {
			QMessageBox::warning(this, tr("生成网格"), error); return;
		}
	}
	if (!p.netgenAutomaticMinSize && !p.gmshAutomaticMinSize && p.lenMin > p.lenMax)
	{
		QMessageBox::warning(this, "生成网格", "自适应尺寸下限不能大于自适应尺寸上限。");
		return;
	}

	if (!p.nativeCad && (p.inputStepPath.isEmpty() || !QFileInfo::exists(p.inputStepPath)))
	{
		QMessageBox::warning(this, "生成网格", "几何文件不存在，请先确认几何模型能够正常导出。");
		return;
	}

	// 工作网格输出到每工程的用户可写目录，Solver 通过同一 MeshWorkerBase 路径读取。
	if (!QDir().mkpath(MeshWorkerBase::tempDirPath()))
	{
		QMessageBox::warning(this, "生成网格", "无法创建网格计算临时目录：" + MeshWorkerBase::tempDirPath());
		return;
	}

	emit logMessage("准备临时目录：" + MeshWorkerBase::tempDirPath());

	// 启动 worker
	QJsonObject geometryBindings{{"solids", service->entityBindings(3)},
	                                  {"faces", service->entityBindings(2)}};
    if (plan.backend == MeshingBackendKind::SmeshNetgen)
    {
        const SmeshShapeIndexMap shapeMap = SmeshShapeIndexMap::load(filePath);
        if (shapeMap.valid())
        {
            QJsonArray boundFaces;
            for (const auto& value : geometryBindings.value("faces").toArray())
            {
                QJsonObject face = value.toObject();
                const int index = shapeMap.requireIndex(2, face.value("id").toInt());
                if (index > 0) face.insert(QStringLiteral("brep_index"), index);
                boundFaces.append(face);
            }
            geometryBindings.insert(QStringLiteral("faces"), boundFaces);
            QJsonArray boundSolids;
            for(const auto& value:geometryBindings.value("solids").toArray()){
                auto solid=value.toObject();const int index=shapeMap.requireIndex(3,solid.value("id").toInt());
                if(index>0)solid.insert("brep_index",index);boundSolids.append(solid);
            }
            geometryBindings.insert("solids",boundSolids);
            // The native NETGEN exporter writes source BREP solid indices as matype.
            geometryBindings.insert("solid_region_numbering","brep");
        }
    }
    bool partialTetPreview = requestedPreview;
    if (!requestedTetTasks.isEmpty())
    {
        const SmeshShapeIndexMap shapeMap = SmeshShapeIndexMap::load(filePath);
        if (!shapeMap.valid()) {
            QMessageBox::warning(this, tr("分域网格"), shapeMap.error());
            return;
        }
        // Parent Mesh Main Shape is independent of its computed SubMesh regions.
        // The bridge builds ShapeToMesh from these CAD solids; children only
        // select which of the parent's solids actually receive NETGEN Compute.
        const auto parentScope = MeshSmeshWorkflowState::mainGeometryScopeForPlan(m_meshTaskUuid);
        p.smeshAutoPartition = parentScope.autoPartition;
        QSet<int> parentUiIds;
        if (parentScope.all) {
            for (const auto& value : geometryBindings.value(QStringLiteral("solids")).toArray()) {
                const int id = value.toObject().value(QStringLiteral("id")).toInt();
                if (id > 0) parentUiIds.insert(id);
            }
        } else {
            for (int id : parentScope.volumeUiIds) {
                const int shapeIndex = shapeMap.requireIndex(3, id);
                if (shapeIndex <= 0) {
                    QMessageBox::warning(this, tr("Mesh 主几何"),
                        tr("主几何实体 %1 的 BREP 映射不存在，请重新选择主几何。").arg(id));
                    return;
                }
                parentUiIds.insert(id);
                p.smeshMainSolidIndices.push_back(shapeIndex);
            }
        }
        if (parentUiIds.isEmpty()) {
            QMessageBox::warning(this, tr("Mesh 主几何"), tr("总 Mesh 尚未关联任何实体。"));
            return;
        }
        p.smeshParentSolidCount = parentUiIds.size();
        QSet<int> knownSolids;
        for (const auto& item : geometryBindings.value(QStringLiteral("solids")).toArray())
            if (item.toObject().value(QStringLiteral("id")).toInt() > 0)
                knownSolids.insert(item.toObject().value(QStringLiteral("id")).toInt());
        QSet<int> selectedUiIds;
        for (const auto& task : requestedTetTasks)
            for (int id : task.volumeUiIds)
            {
                if (!knownSolids.contains(id) || !parentUiIds.contains(id) || selectedUiIds.contains(id)) {
                    QMessageBox::warning(this, tr("分域网格"),
                        tr("区域实体 %1 无效或重复分配；请检查四面体节点。").arg(id));
                    return;
                }
                const int shapeIndex = shapeMap.requireIndex(3, id);
                if (shapeIndex <= 0) {
                    QMessageBox::warning(this, tr("分域网格"), tr("实体 %1 的几何映射已失效，请重新生成几何。").arg(id));
                    return;
                }
                selectedUiIds.insert(id);
                p.smeshSelectedSolidIndices.push_back(shapeIndex);
            }
        // Selection controls Compute, not hypothesis registration. Register
        // all known sibling settings before the first native SMESH Compute
        // so later batches do not replace existing shared-edge dependencies.
        // A stateless single-SubMesh trial must not let unrelated siblings
        // override its faces. Persistent incremental mode instead registers
        // the entire configured policy BEFORE meshing the selected domains.
        auto plannedTasks = p.smeshIsolatedTetPreview
            ? requestedTetTasks : MeshSmeshWorkflowState::tetTasksForPlan(m_meshTaskUuid);
        for (const auto& requested : requestedTetTasks) {
            bool replaced = false;
            for (auto& planned : plannedTasks) if (planned.taskUuid == requested.taskUuid) {
                planned = requested;
                replaced = true;
                break;
            }
            if (!replaced) plannedTasks.push_back(requested);
        }
        QSet<int> assignedIds;
        for (const auto& task : plannedTasks) if (!task.allVolumes)
            for (int id : task.volumeUiIds) assignedIds.insert(id);
        // Use the same explicit-before-catch-all policy for native shared-face
        // hypothesis selection. No application face ownership is introduced.
        const auto priorityTasks=MeshSmeshWorkflowState::resolveTetTasks(plannedTasks,parentUiIds);
        if(!priorityTasks.error.isEmpty()) {
            QMessageBox::warning(this,tr("SubMesh 优先级"),priorityTasks.error);return;
        }
        for(const auto& task:priorityTasks.tasks)
            for(int id:task.volumeUiIds)p.smeshTetPriorityUiIds.append(id);
        QSet<int> configuredIds;
        for (auto task : plannedTasks) {
            if (task.allVolumes) {
                task.volumeUiIds.clear();
                for (int id : parentUiIds)
                    if (!assignedIds.contains(id)) task.volumeUiIds.push_back(id);
            }
            if (!task.volumeUiIds.isEmpty()) {
                static const QStringList nativeNames = {QStringLiteral("VeryCoarse"), QStringLiteral("Coarse"),
                    QStringLiteral("Moderate"), QStringLiteral("Fine"), QStringLiteral("VeryFine"),
                    QStringLiteral("UserDefined")};
                const int nativeIndex = std::clamp(task.fineness, 0, 5);
                emit logMessage(tr("[SMESH节点请求] %1: %2 个实体; Max=%3 Min=%4 Fineness=%5 曲率=%6 优化=%7%8")
                    .arg(task.title.isEmpty() ? task.taskUuid : task.title)
                    .arg(task.volumeUiIds.size())
                    .arg(task.targetSize, 0, 'g', 8)
                    .arg(task.automaticMinSize == 1 ? tr("自动") : QString::number(task.manualMinSize, 'g', 8))
                    .arg(nativeNames[nativeIndex])
                    .arg(task.surfaceCurvature == 1 ? tr("开") : tr("关"))
                    .arg(task.optimize == 1 ? tr("开") : tr("关"))
                    .arg(task.fineness == 5 ? tr("; Growth=%1 SegEdge=%2 SegRadius=%3")
                        .arg(task.growthRate, 0, 'g', 6).arg(task.nbSegPerEdge, 0, 'g', 6)
                        .arg(task.nbSegPerRadius, 0, 'g', 6) : QString()));
            }
            for (int id : task.volumeUiIds) {
                if (!knownSolids.contains(id) || !parentUiIds.contains(id) || configuredIds.contains(id)) {
                    QMessageBox::warning(this, tr("分域网格"),
                        tr("区域实体 %1 无效或重复分配；请检查四面体节点。").arg(id));
                    return;
                }
                configuredIds.insert(id);
                if (std::isfinite(task.targetSize) && task.targetSize > 0.0)
                    p.smeshTetSizeByUiId.insert(id, task.targetSize);
                if (task.sizingScope == 1 || task.chordalErrorEnabled >= 0 || task.fineness >= 0 || task.surfaceCurvature >= 0 ||
                    task.optimize >= 0 || task.automaticMinSize >= 0) {
                    Params::SmeshTetNativeOptions settings;
                    settings.sizingScope = task.sizingScope;
                    settings.fineness = task.fineness;
                    settings.surfaceCurvature = task.surfaceCurvature;
                    settings.chordalErrorEnabled = task.chordalErrorEnabled;
                    settings.chordalError = task.chordalError;
                    settings.optimize = task.optimize;
                    settings.automaticMinSize = task.automaticMinSize;
                    settings.manualMinSize = task.manualMinSize;
                    settings.growthRate = task.growthRate;
                    settings.nbSegPerEdge = task.nbSegPerEdge;
                    settings.nbSegPerRadius = task.nbSegPerRadius;
                    p.smeshTetOptionsByUiId.insert(id, settings);
                }
            }
        }
        emit logMessage(tr("[SMESH任务配置] 已登记 %1 个域的任务参数；仅计算本次选中的域，共享子网格依赖由 SMESH 调度。")
            .arg(configuredIds.size()));
        if (selectedUiIds.isEmpty()) {
            QMessageBox::warning(this, tr("分域网格"), tr("没有选中的实体。"));
            return;
        }
        partialTetPreview = requestedPreview || selectedUiIds.size() < parentUiIds.size();
        const QString modeText = requestedPreview
            ? tr("独立试划分（不会加入原生增量会话）")
            : (requestedIncremental ? tr("正式增量计算（保存在当前原生会话；未完成全域前不作为求解网格）")
                : (partialTetPreview ? tr("根节点生成已配置区域（尚非全域网格）") : tr("根节点生成完整网格")));
        emit logMessage(tr("[SMESH计算模式] %1；本次选择 %2/%3 个主几何实体。")
            .arg(modeText).arg(selectedUiIds.size()).arg(parentUiIds.size()));
    }

	if (m_thread && m_thread->isRunning())
	{
		emit logMessage(QStringLiteral("[提示] 当前正在生成网格，请稍候。"));
		return;
	}

	m_thread = new QThread(this);
	MeshWorkerBase* worker = new MeshGlobalWorker(p);
    // Isolate partial previews from the authoritative tempGrid/mesh.vtk files.
    // Otherwise a later export or solver path could pick up a preview mesh.
    const QString outputDir = partialTetPreview
        ? QDir(MeshWorkerBase::tempDirPath()).filePath(
            requestedPreview ? QStringLiteral("tet-preview") : QStringLiteral("tet-incremental"))
        : MeshWorkerBase::tempDirPath();
    if (!QDir().mkpath(outputDir)) {
        delete worker;
        m_thread->deleteLater();
        m_thread = nullptr;
        QMessageBox::warning(this, tr("分域网格"), tr("无法创建局部网格预览目录。"));
        return;
    }
    worker->m_tempDirPath = outputDir;
    worker->m_tempStepPath = partialTetPreview
        ? QDir(outputDir).filePath(QStringLiteral("geometry.step")) : MeshWorkerBase::tempStepPath();
    worker->m_tempMshPath = partialTetPreview
        ? QDir(outputDir).filePath(QStringLiteral("mesh.msh")) : MeshWorkerBase::tempMshPath();
    worker->m_tempVtkPath = partialTetPreview
        ? QDir(outputDir).filePath(QStringLiteral("mesh.vtk")) : MeshWorkerBase::tempVtkPath();
    worker->m_tempNasPath = partialTetPreview
        ? QDir(outputDir).filePath(QStringLiteral("mesh.nas")) : MeshWorkerBase::tempNasPath();
    m_stopRequested = false;
    m_canCancelNativeTet = plan.backend == MeshingBackendKind::SmeshNetgen &&
        (SmeshRuntime::supportsTetCancellation() ||
         (requestedPreview && SmeshRuntime::supportsImmediateTetStop()));
    if (m_canCancelNativeTet)
        SmeshRuntime::setTetCancellation(false);
    SmeshRuntime::requestImmediateCancel(false);
    m_stopButton->setEnabled(m_canCancelNativeTet);
    if (!m_canCancelNativeTet && plan.backend == MeshingBackendKind::SmeshNetgen)
        emit logMessage(tr("[WARN][网格] 当前网格组件不支持中途停止，请更新网格组件。"));
	worker->moveToThread(m_thread);
	emit sigLoadingStart(plan.loadingText);

	connect(m_thread, &QThread::started, worker, [worker]() { worker->run(); });
	connect(worker, &MeshWorkerBase::log, this, [this](const QString& s) { emit logMessage(s); });
    connect(worker, &MeshWorkerBase::meshSizeMeasured, this, &MeshGlobalMeshingWidget::showGeneratedMeshSize);
    m_lastNativeCompleted = -1;
    m_lastNativeTotal = -1;
    connect(worker, &MeshWorkerBase::nativeTetCoverageMeasured, this,
        [this](qint64 completed, qint64 total) {
            m_lastNativeCompleted = completed;
            m_lastNativeTotal = total;
            emit logMessage(tr("[SMESH原生完成范围] %1/%2 个实体").arg(completed).arg(total));
        });

	const bool importGeneratedVtkDirectly = plan.importGeneratedVtkDirectly;
	connect(worker, &MeshWorkerBase::finishedOK, this,
        [this, importGeneratedVtkDirectly, geometryBindings, partialTetPreview, requestedPreview, requestedIncremental](const QString& msh, const QString& vtk, const QString& nas) {
        m_stopButton->setEnabled(false);
        if (m_stopRequested) {
            emit logMessage(tr("[网格] 任务已停止，原有网格已保留。"));
            if (m_thread) m_thread->quit();
            ui->generateButton->setEnabled(true);
            emit sigLoadingStop(false, tr("网格任务已终止"));
            return;
        }
        // The last incremental SubMesh can complete the parent. Only then
        // publish the cumulative result as the authoritative solver grid.
        // Trials NEVER publish, regardless of how many domains they contain.
        bool incrementalNowComplete = requestedIncremental &&
            m_lastNativeTotal > 0 && m_lastNativeCompleted == m_lastNativeTotal;
        QString authoritativeVtk = vtk;
        if (incrementalNowComplete) {
            QFile source(vtk);
            QSaveFile output(MeshWorkerBase::tempVtkPath());
            if (!source.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) {
                emit logMessage(tr("[SMESH提交] 全域网格已生成，但无法打开正式 VTK 路径；本次仍保留累积结果。"));
                incrementalNowComplete = false;
            } else {
                bool copied = true;
                while (!source.atEnd()) {
                    const QByteArray data = source.read(4 * 1024 * 1024);
                    if ((data.isEmpty() && source.error() != QFileDevice::NoError) || output.write(data) != data.size()) {
                        copied = false;
                        break;
                    }
                }
                if (!copied || !output.commit()) {
                    incrementalNowComplete = false;
                    emit logMessage(tr("[SMESH提交] 正式 VTK 原子提交失败，保留上一次正式结果。"));
                } else {
                    authoritativeVtk = MeshWorkerBase::tempVtkPath();
                    QFile::remove(MeshWorkerBase::tempMshPath());
                    QFile::remove(MeshWorkerBase::tempNasPath());
                    emit logMessage(tr("[SMESH提交] %1/%2 域已全部完成，累积 VTK 已原子提交为正式网格。")
                        .arg(m_lastNativeCompleted).arg(m_lastNativeTotal));
                }
            }
        }
        if (partialTetPreview && !incrementalNowComplete) {
            if (auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
                if (auto* obj = dynamic_cast<QObject*>(svc))
                    QMetaObject::invokeMethod(obj, "showLocalTrialMesh", Qt::DirectConnection, Q_ARG(QString, vtk));
            emit logMessage(requestedPreview
                ? tr("[网格] 试划分完成，结果仅用于预览。")
                : (requestedIncremental
                    ? tr("[网格] 所选区域已生成，其余区域尚未完成。当前显示为局部预览，区域续算需在关闭工程前完成。")
                    : tr("[网格] 已配置区域生成完成，其余区域尚未划分，当前结果仅用于预览。")));
            if (m_thread) m_thread->quit();
            ui->generateButton->setEnabled(true);
            emit logMessage(tr("[SMESH分域] 正在恢复界面任务状态…"));
            emit sigLoadingStop(true, requestedPreview ? tr("试划分完成") : tr("区域网格已生成，待补齐整体"));
            emit logMessage(tr("[SMESH分域] 界面任务状态已恢复。"));
            return;
        }
		//appendLog("整体网格成功。");
		//QMessageBox::information(this, "生成网格", "生成成功！");
		MeshModuleControllerService* service = ServiceRegistry::instance().getService<MeshModuleControllerService>();
		if (service)
		{
			if (auto* obj = dynamic_cast<QObject*>(service))
				QMetaObject::invokeMethod(obj, "prepareMeshResultForPlan", Qt::DirectConnection, Q_ARG(QString, m_meshTaskUuid));
			QString err;
			bool imported = false;
			if (importGeneratedVtkDirectly)
			{
				auto* controller = dynamic_cast<MeshModuleController*>(service);
				if (!controller)
				{
					err = QStringLiteral("MeshModuleController 类型转换失败，无法回读当前后端生成的 VTK 网格");
				}
				else
				{
					imported = controller->importGeneratedVtkMesh(authoritativeVtk, &err);
				}
			}
			else
			{
				imported = service->importCurrentGmshMesh(&err);
			}
			if (!imported)
			{
				emit logMessage(QString("[ERROR]内存导入失败：%1").arg(err));
				QMessageBox::warning(this, "生成网格", "网格已生成，但暂时无法显示。请查看输出窗口中的详细信息。");
			}
			else if (auto* controller = dynamic_cast<MeshModuleController*>(service))
				controller->setGeneratedGeometryBindings(geometryBindings);
		}

		if (m_thread)
		{
			m_thread->quit();
		}

		// 恢复按钮状态
		ui->generateButton->setEnabled(true);
		emit sigLoadingStop(true, "网格生成完成");
		});

	connect(worker, &MeshWorkerBase::finishedFail, this, [this](const QString& err) {
        m_stopButton->setEnabled(false);
        if (m_stopRequested || err.contains(QStringLiteral("SMESH_CANCELLED"))) {
            emit logMessage(tr("[网格] 任务已停止，原有网格已保留。"));
            if (m_thread) m_thread->quit();
            ui->generateButton->setEnabled(true);
            emit sigLoadingStop(false, tr("网格任务已终止"));
            return;
        }

        const bool nativeMeshNeedsRebuild =
            err.contains(QStringLiteral("reset/rebuild the parent Mesh")) ||
            err.contains(QStringLiteral("reset and regenerate parent Mesh")) ||
            err.contains(QStringLiteral("use Mesh root Generate to rebuild"));
        const bool boundaryLayerNeedsAdjustment =
            !nativeMeshNeedsRebuild && err.startsWith(tr("边界层未能生成"));

        QString failureStatus;
        if (nativeMeshNeedsRebuild) {
            failureStatus = tr("Mesh 需要重新生成");
            emit logMessage(tr("[WARN][网格] 几何或网格参数已修改，请从网格总节点重新生成已配置区域。"));
            QMessageBox::warning(this, tr("Mesh 需要重新生成"),
                tr("已完成区域的参数或主几何发生变化。请点击 Mesh 总节点的“生成已配置的区域”，重新生成所有已配置 SubMesh；原有预览不会被此次失败覆盖。"));
        } else if (boundaryLayerNeedsAdjustment) {
            failureStatus = tr("边界层参数需要调整");
            emit logMessage(QStringLiteral("[WARN]") + err);
            QMessageBox::warning(this, tr("边界层设置"),
                tr("边界层未能生成。请检查所选壁面，并尝试减小第一层高度、层数或增长率。详细信息可在输出窗口查看。"));
        } else if (err.contains(QStringLiteral("Not yet supported case"))) {
            failureStatus=tr("所选壁面组合暂不支持");
            emit logMessage(QStringLiteral("[ERROR]网格生成失败：")+err);
            QMessageBox::warning(this,tr("边界层壁面组合"),
                tr("当前网格方法不支持部分顶点处加层面与多个不加层面相交的收口组合。\n"
                   "请明确选择边界层壁面；减小层厚或切换挤出方法不能解决这类拓扑限制。\n本次没有生成完整网格。"));
        } else {
            failureStatus = tr("网格生成失败");
            emit logMessage(QStringLiteral("[ERROR]网格生成失败：") + err);
            QMessageBox::critical(this, tr("生成网格"),
                tr("网格生成失败。请检查几何模型、网格尺寸和网格方法设置。详细信息可在输出窗口查看。"));
        }

        if (m_thread)
            m_thread->quit();
        ui->generateButton->setEnabled(true);
        emit sigLoadingStop(false, failureStatus);
    });

	connect(m_thread, &QThread::finished, worker, &QObject::deleteLater);
	QThread* const finishedThread = m_thread;
	connect(finishedThread, &QThread::finished, this, [this, finishedThread]() {
		if (m_thread == finishedThread)
			m_thread = nullptr;
        m_stopButton->setEnabled(false);
		finishedThread->deleteLater();
	});
	ui->generateButton->setEnabled(false);
	emit logMessage(tr("[网格] 开始生成：%1%2。")
        .arg(plan.methodName, requestedPreview ? tr("（试划分）") : QString()));
	m_thread->start();
}

void MeshGlobalMeshingWidget::requestStopMesh()
{
    if (!m_thread || !m_thread->isRunning()) {
        emit logMessage(tr("[网格] 当前没有正在运行的网格任务。"));
        return;
    }
    if (!m_canCancelNativeTet) {
        emit logMessage(tr("[WARN][网格] 当前任务不支持中途停止。"));
        return;
    }
    m_stopRequested = true;
    m_stopButton->setEnabled(false);
    m_thread->requestInterruption();
    SmeshRuntime::requestImmediateCancel(true);
    SmeshRuntime::setTetCancellation(true);
    emit logMessage(tr("[网格] 正在停止，请稍候。"));
}

void MeshGlobalMeshingWidget::onExportAs()
{
	const QString savePath = QFileDialog::getSaveFileName(this, "另存为网格", QString(), "Gmsh (*.msh);;VTK (*.vtk);;Nastran (*.nas);;All (*.*)");
	if (savePath.isEmpty())
		return;

	// 这里不再调用 gmsh::write（因为生成在 worker 线程里，UI 线程不碰 gmsh）
	// 直接复制 tempGrid 里的文件即可
	QString src;
	if (savePath.endsWith(".msh", Qt::CaseInsensitive))
	{
		src = MeshWorkerBase::tempMshPath();
	}
	else if (savePath.endsWith(".vtk", Qt::CaseInsensitive))
	{
		src = MeshWorkerBase::tempVtkPath();
	}
	else if (savePath.endsWith(".nas", Qt::CaseInsensitive))
	{
		src = MeshWorkerBase::tempNasPath();
	}
	else
	{
		src = MeshWorkerBase::tempMshPath(); // 默认 msh
	}

	if (!QFileInfo::exists(src))
	{
		QMessageBox::warning(this, "导出", "当前没有可导出的网格，请先生成网格。");
		return;
	}

	QFile::remove(savePath);
	if (!QFile::copy(src, savePath))
	{
		QMessageBox::warning(this, "导出", "复制失败。");
		return;
	}
	emit logMessage("已另存为：" + savePath);
}

void MeshGlobalMeshingWidget::onOpenTempDir()
{
	QDesktopServices::openUrl(QUrl::fromLocalFile(MeshWorkerBase::tempDirPath()));
}

void MeshGlobalMeshingWidget::on_generateButton_clicked()
{
	if (m_thread && m_thread->isRunning())
	{
		QMessageBox::information(this, tr("生成网格"), tr("当前正在生成网格，请稍候。"));
		return;
	}
	generateMesh();
}
