#include "MeshCompactDoubleSpinBox.h"
#include "core/SmeshFailureExplanation.h"
#include "MeshModuleController.h"
#include "MeshSmeshSweepWidget.h"
#include "core/MeshSettingsUi.h"
#include "core/MeshFaceSizePolicy.h"
#include "MeshBoundaryLayerConfig.h"

#include "core/SmeshRuntime.h"
#include "core/SmeshShapeIndexMap.h"
#include <mesh/MeshWorkingPaths.h>
#include "core/MeshWorkerBase.h"

#include <ServiceRegistry.h>
#include <EventManager.h>
#include <services/MeshModuleControllerService.h>
#include <services/PreProcessingService.h>
#include "PublicConstants.h"

#include <QCheckBox>
#include <QAbstractItemView>
#include <QDialog>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QSizePolicy>
#include <QGroupBox>
#include <QGridLayout>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHash>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QMetaObject>
#include <QSet>
#include <QSignalBlocker>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <exception>
#include <functional>
#include <utility>

using namespace MeshSmeshWorkflowState;

MeshSmeshSweepWidget::MeshSmeshSweepWidget(QWidget* parent)
    : BasePage("MeshSmeshSweepWidget")
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    auto* title = new QLabel(tr("扫掠"), this);
    root->addWidget(m_selectionPresentation.createViewSelector(this));
    QFont f = title->font(); f.setBold(true); f.setPointSize(f.pointSize() + 2); title->setFont(f);
    root->addWidget(title);

    m_ownerLabel = new QLabel(tr("扫掠只作用于加入列表的区域；其他区域按各自的网格任务计算。扫掠区域的横向密度由“起始面尺寸”控制，纵向密度由“扫掠层数”控制。"), this);
    m_ownerLabel->setWordWrap(true);
    m_ownerLabel->setStyleSheet(QStringLiteral("color: palette(mid);"));
    m_ownerLabel->hide(); // The current workflow hint below already explains this scope.

    m_hint = new QLabel(this);
    MeshSettingsUi::hideExplanation(m_ownerLabel);
    m_hint->setWordWrap(true);
    root->addWidget(m_hint);

    auto* sweepGroup = new QGroupBox(tr("扫掠区域"), this);
    auto* form = new QFormLayout(sweepGroup);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_objectMode = new QComboBox(this);
    m_objectMode->addItem(tr("几何体"), 0);
    m_objectMode->addItem(tr("分块"), 1);
    m_objectMode->setVisible(false);
    // 这些数值控件只作为内部状态保存，不再让用户直接编辑 Region/Face ID。
    // 分块后 Face ID 会重新编号，暴露数字输入既难用也容易把旧编号带到新 Region。
    m_objectId = new QSpinBox(this); m_objectId->setRange(0, 1000000); m_objectId->hide();
    m_sourceFace = new QSpinBox(this); m_sourceFace->setRange(0, 1000000); m_sourceFace->hide();
    m_targetFace = new QSpinBox(this); m_targetFace->setRange(0, 1000000); m_targetFace->hide();
    m_objectDisplay = new QLabel(tr("未选择"), this);
    m_sourceFaceDisplay = new QLabel(tr("未选择"), this);
    m_targetFaceDisplay = new QLabel(tr("未选择"), this);
    m_layers = new QSpinBox(this); m_layers->setRange(1, 10000); m_layers->setValue(10);
    m_sourceSize = new MeshCompactDoubleSpinBox(this); m_sourceSize->setRange(1.0e-9, 1.0e12); m_sourceSize->setDecimals(8); m_sourceSize->setValue(5.0);
    m_quadSource = new QCheckBox(tr("起始面优先四边形"), this); m_quadSource->setChecked(true);
    m_strategy = new QComboBox(this);
    m_strategy->addItem(tr("六面体优先"), 1);
    m_strategy->addItem(tr("严格扫掠"), 0);
    m_layers->setToolTip(tr("沿扫掠方向生成的层数。层数越大，扫掠方向上的网格越密。"));
    m_sourceSize->setToolTip(tr("只控制本扫掠节点起始面的网格密度。源面使用 NETGEN 标准表面参数，不跟随总体四面体加密；轴向密度由层数控制。"));
    m_quadSource->setToolTip(tr("开启后允许起始面生成四边形及三角形，分别扫掠为六面体及棱柱；关闭后使用三角形起始面。"));
    m_strategy->setToolTip(tr("混合方式保留指定扫掠域，剩余域使用四面体；扫掠域仍须满足 SMESH 原生算法要求，失败时不会自动换算法。"));

    auto makePickRow = [this](QLabel* display, QPushButton*& button,
                              const QString& buttonText, const std::function<void()>& fn)
    {
        auto* w = new QWidget(this);
        auto* l = new QHBoxLayout(w); l->setContentsMargins(0,0,0,0);
        display->setMinimumHeight(28);
        display->setMinimumWidth(0);
        display->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        display->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        display->setStyleSheet(QStringLiteral("QLabel { padding: 4px 8px; border: 1px solid palette(midlight); border-radius: 2px; background: palette(base); }"));
        button = new QPushButton(buttonText, w);
        l->addWidget(display, 1); l->addWidget(button);
        connect(button, &QPushButton::clicked, this, fn);
        return w;
    };

    form->addRow(tr("区域"), makePickRow(m_objectDisplay, m_objectPickButton, tr("图形区选择"), [this]() { beginObjectPick(); }));
    form->addRow(tr("起始面"), makePickRow(m_sourceFaceDisplay, m_sourcePickButton, tr("选择起始面"), [this]() { beginFacePick(true); }));
    form->addRow(tr("目标面"), makePickRow(m_targetFaceDisplay, m_targetPickButton, tr("选择目标面"), [this]() { beginFacePick(false); }));
    form->addRow(tr("纵向层数（细化）"), m_layers);
    form->addRow(tr("横向尺寸（起始面）"), m_sourceSize);
    form->addRow(tr("起始面网格"), m_quadSource);
    form->addRow(tr("扫掠方式"), m_strategy);
    root->addWidget(sweepGroup);

    auto* analyzeRow = new QGridLayout();
    auto* autoBtn = new QPushButton(tr("识别端面"), this);
    auto* addBtn = new QPushButton(tr("加入 / 更新"), this);
    m_batchAddCad = new QPushButton(tr("批量添加"), this);
    m_syncRegions = new QPushButton(tr("添加全部分块"), this);
    m_partitionButton = new QPushButton(tr("分块设置…"), this);
    m_batchAddCad->setToolTip(tr("一次选择多个几何体并识别兼容端面。默认只加入有唯一兼容方向的对象；其他域保留既有四面体配置，也可选择加入待设置列表。"));
    m_syncRegions->setToolTip(tr("将当前所有分块加入扫掠列表并自动识别扫掠方向。已设置好的任务会保留，无法自动确定的分块可继续手动设置。"));
    m_partitionButton->setToolTip(tr("只有复杂区域无法直接扫掠时才需要分块。分块只服务于扫掠网格，不修改原始几何。"));
    analyzeRow->addWidget(autoBtn, 0, 0);
    analyzeRow->addWidget(addBtn, 0, 1);
    // These batch actions are mutually exclusive in refreshMode().
    analyzeRow->addWidget(m_batchAddCad, 1, 0);
    analyzeRow->addWidget(m_syncRegions, 1, 0);
    analyzeRow->addWidget(m_partitionButton, 1, 1);
    analyzeRow->setColumnStretch(0, 1);
    analyzeRow->setColumnStretch(1, 1);
    root->addLayout(analyzeRow);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(7);
    m_table->setHorizontalHeaderLabels({tr("区域"), tr("起始面"), tr("目标面"), tr("状态"), tr("纵向层数"), tr("横向尺寸"), tr("起始面网格")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->verticalHeader()->hide();
    m_table->setMinimumHeight(160);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    root->addWidget(m_table);

    auto* taskRow = new QGridLayout();
    auto* removeBtn = new QPushButton(tr("移除"), this);
    auto* clearBtn = new QPushButton(tr("清空"), this);
    auto* previewBtn = new QPushButton(tr("定位当前扫掠区域"), this);
    m_quickCheckButton = new QPushButton(tr("快速检查当前区域"), this);
    m_quickCheckButton->setToolTip(tr("只临时计算当前扫掠区域及直接相关区域，用于调层数、横向尺寸和边界层参数；不会替换正式网格。"));
    taskRow->addWidget(removeBtn, 0, 0);
    taskRow->addWidget(clearBtn, 0, 1);
    taskRow->addWidget(previewBtn, 1, 0);
    taskRow->addWidget(m_quickCheckButton, 1, 1);
    taskRow->setColumnStretch(0, 1);
    taskRow->setColumnStretch(1, 1);
    root->addLayout(taskRow);

    connect(previewBtn, &QPushButton::clicked, this, [this]()
    {
        if (auto* view = findChild<QComboBox*>(QStringLiteral("meshSettingsViewSelector")))
            view->setCurrentIndex(0);
        if (hasPartition())
            showCurrentPartitionSelection();
        else if (m_objectId->value() > 0)
            m_selectionPresentation.setSelectedEntities(3, {m_objectId->value()});
    });
    if (auto* view = findChild<QComboBox*>(QStringLiteral("meshSettingsViewSelector")))
        connect(view, &QComboBox::currentIndexChanged, this, [this](int index) {
            if (index != 1 || !hasPartition()) return;
            stopPick();
            m_selectionPresentation.refresh();
        });
    connect(autoBtn, &QPushButton::clicked, this, &MeshSmeshSweepWidget::autoAnalyze);
    connect(addBtn, &QPushButton::clicked, this, &MeshSmeshSweepWidget::addOrUpdateTask);
    connect(m_batchAddCad, &QPushButton::clicked, this, &MeshSmeshSweepWidget::batchAddCadVolumes);
    connect(m_syncRegions, &QPushButton::clicked, this, &MeshSmeshSweepWidget::syncAllPartitionRegions);
    connect(m_partitionButton, &QPushButton::clicked, this, []()
    {
        EventManager::instance().sendEvent(PublicConstants::kActionPreprocessMeshPartition);
    });
    connect(removeBtn, &QPushButton::clicked, this, &MeshSmeshSweepWidget::removeTask);
    connect(clearBtn, &QPushButton::clicked, this, &MeshSmeshSweepWidget::clearTasks);
    connect(m_quickCheckButton, &QPushButton::clicked, this, &MeshSmeshSweepWidget::quickCheckCurrentRegion);
    connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int) { applyTaskToEditors(row); });
    connect(m_strategy, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int)
    {
        savePlanSettings(tr("扫掠方式已修改"));
    });

    loadState();
    refreshMode();
}

void MeshSmeshSweepWidget::setMeshPlanIdentity(const QString& uuid, const QString& displayName)
{
    m_planUuid = uuid.trimmed();
    m_planName = displayName.trimmed();
    setProperty("meshPlanUuid", m_planUuid);
    if (m_ownerLabel)
        m_ownerLabel->setText(tr("扫掠只作用于加入列表的区域；其他区域按各自的网格任务计算。"));
    loadState();
    refreshMode();
}

void MeshSmeshSweepWidget::setBaseVolumeSize(double size)
{
    if (size > 0.0) m_baseVolumeSize = size;
}

void MeshSmeshSweepWidget::generateMesh()
{
    generate(false);
}

void MeshSmeshSweepWidget::quickCheckCurrentRegion()
{
    SweepTask task = currentTask();
    QString error;
    if (!validateTask(task, &error))
    {
        const int row = m_table ? m_table->currentRow() : -1;
        if (row >= 0 && row < m_tasks.size()) task = m_tasks[row];
    }
    if (!validateTask(task, &error))
    {
        QMessageBox::information(this, tr("快速检查"), tr("请先选中一个已设置好起始面/目标面的扫掠区域。\n%1").arg(error));
        return;
    }
    generate(true, QVector<SweepTask>{task});
}

void MeshSmeshSweepWidget::quickCheckBoundaryLayer()
{
    const auto cfg = MeshBoundaryLayerSettings::load();
    if (!cfg.enabled)
    {
        QMessageBox::information(this, tr("快速检查"), tr("当前边界层未启用。"));
        return;
    }
    QVector<SweepTask> ready;
    for (const SweepTask& t : std::as_const(m_tasks))
    {
        QString err;
        if (validateTask(t, &err)) ready.push_back(t);
    }
    if (ready.isEmpty())
    {
        QMessageBox::information(this, tr("快速检查"), tr("当前没有可用于局部混合检查的扫掠区域；纯 Tet 边界层暂时仍需完整生成。"));
        return;
    }

    // Prefer Sweep tasks whose original owner matches a selected partition wall.
    // If no owner can be resolved, use one ready Sweep as the local anchor; the
    // Bridge also expands the diagnostic set to the selected boundary-wall owner.
    QSet<int> ownerIds;
    if (hasPartition() && !cfg.partitionWallRefs.trimmed().isEmpty())
    {
        QObject* bridge = geometryBridge();
        const QVariantList pp = planes();
        for (const QString& token : cfg.partitionWallRefs.split(QLatin1Char(','), Qt::SkipEmptyParts))
        {
            const QStringList parts = token.trimmed().split(QLatin1Char(':'));
            const int r = parts.value(0).toInt();
            const int f = parts.value(1).toInt();
            QVariantMap info;
            if (bridge && QMetaObject::invokeMethod(bridge, "externalPartitionFaceInfo", Qt::DirectConnection,
                    Q_RETURN_ARG(QVariantMap, info), Q_ARG(QVariantList, pp), Q_ARG(int, r), Q_ARG(int, f)) &&
                info.value(QStringLiteral("valid")).toBool())
                ownerIds.insert(info.value(QStringLiteral("ownerVolumeId")).toInt());
        }
    }
    QVector<SweepTask> focused;
    if (!ownerIds.isEmpty() && hasPartition())
    {
        QObject* bridge = geometryBridge();
        const QVariantList pp = planes();
        for (const SweepTask& t : ready)
        {
            QVariantMap ri;
            if (bridge && QMetaObject::invokeMethod(bridge, "externalPartitionRegionInfo", Qt::DirectConnection,
                    Q_RETURN_ARG(QVariantMap, ri), Q_ARG(QVariantList, pp), Q_ARG(int, t.objectId)) &&
                ownerIds.contains(ri.value(QStringLiteral("ownerVolumeId")).toInt()))
                focused.push_back(t);
        }
    }
    if (focused.isEmpty()) focused.push_back(ready.front());
    generate(true, focused);
}

MeshSmeshSweepWidget::~MeshSmeshSweepWidget()
{
    stopPick();
    if (m_thread)
    {
        m_thread->requestInterruption();
        m_thread->quit();
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
}

QObject* MeshSmeshSweepWidget::geometryBridge() const
{
    auto* svc = ServiceRegistry::instance().getService<PreProcessingService>();
    return svc ? dynamic_cast<QObject*>(svc) : nullptr;
}

void MeshSmeshSweepWidget::beforeLoad()
{
    m_selectionPresentation.enter();
    loadState();
    refreshMode();
    QList<int> ids;
    for (const auto& task:m_tasks) if (!task.partitionRegion && !ids.contains(task.objectId)) ids.append(task.objectId);
    m_selectionPresentation.setSelectedEntities(3, ids);
    MeshSettingsUi::simplify(this);
}

void MeshSmeshSweepWidget::beforeUnload()
{
    stopPick();
    if (QObject* bridge = geometryBridge())
        QMetaObject::invokeMethod(bridge, "clearExternalPartitionRegionPreview", Qt::DirectConnection);
    m_selectionPresentation.leave();
}

void MeshSmeshSweepWidget::loadState()
{
    m_tasks = sweepTasksForPlan(m_planUuid);
    const MixedSettings settings = mixedSettingsForPlan(m_planUuid);
    if (m_strategy)
    {
        QSignalBlocker blocker(m_strategy);
        const int index = m_strategy->findData(settings.preferHex ? 1 : 0);
        if (index >= 0) m_strategy->setCurrentIndex(index);
    }
    refreshTable();
}

void MeshSmeshSweepWidget::saveState()
{
    if (m_planUuid.isEmpty()) return;
    for (SweepTask& task : m_tasks) task.planUuid = m_planUuid;
    replaceSweepTasksForPlan(m_planUuid, m_tasks);
    if (auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        if (auto* obj = dynamic_cast<QObject*>(svc))
            QMetaObject::invokeMethod(obj, "markMeshControlsChangedForPlan", Qt::DirectConnection,
                Q_ARG(QString, m_planUuid), Q_ARG(QString, tr("扫掠设置已修改")));
}

void MeshSmeshSweepWidget::savePlanSettings(const QString& reason)
{
    if (m_planUuid.isEmpty() || !m_strategy) return;
    MixedSettings settings;
    settings.planUuid = m_planUuid;
    settings.remainingSize = qMax(1.0e-9, m_baseVolumeSize);
    settings.preferHex = m_strategy->currentData().toInt() == 1;
    setMixedSettingsForPlan(settings);
    if (auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        if (auto* obj = dynamic_cast<QObject*>(svc))
            QMetaObject::invokeMethod(obj, "markMeshControlsChangedForPlan", Qt::DirectConnection,
                Q_ARG(QString, m_planUuid),
                Q_ARG(QString, reason.trimmed().isEmpty() ? tr("扫掠设置已修改") : reason));
}

bool MeshSmeshSweepWidget::hasPartition() const
{
    return !planePayload(partitionRulesForPlan(m_planUuid)).isEmpty();
}

QVariantList MeshSmeshSweepWidget::planes() const
{
    return planePayload(partitionRulesForPlan(m_planUuid));
}

void MeshSmeshSweepWidget::refreshMode()
{
    const bool partitioned = hasPartition();
    if (m_hint) m_hint->setStyleSheet(QString());
    if (m_batchAddCad) m_batchAddCad->setVisible(!partitioned);
    if (m_syncRegions) m_syncRegions->setVisible(partitioned);
    if (m_partitionButton) m_partitionButton->setText(partitioned ? tr("查看 / 修改分块…") : tr("分块设置…"));
    if (m_objectPickButton)
        m_objectPickButton->setText(partitioned ? tr("图形区选择分块") : tr("图形区选择几何体"));
    if (partitioned)
    {
        const int idx = m_objectMode->findData(1);
        if (idx >= 0) m_objectMode->setCurrentIndex(idx);
        m_objectMode->setEnabled(false);
        m_hint->clear();
    }
    else
    {
        const int idx = m_objectMode->findData(0);
        if (idx >= 0) m_objectMode->setCurrentIndex(idx);
        m_objectMode->setEnabled(false);
        m_hint->clear();
    }
    refreshPickDisplay();
}

void MeshSmeshSweepWidget::refreshPickDisplay()
{
    if (m_objectDisplay)
    {
        const int id = m_objectId ? m_objectId->value() : 0;
        m_objectDisplay->setText(id > 0
            ? (hasPartition() ? tr("分块 %1").arg(id) : tr("几何体 %1").arg(id))
            : tr("未选择"));
    }
    if (m_sourceFaceDisplay)
        m_sourceFaceDisplay->setText(m_sourceFace->value() > 0 ? tr("已选择") : tr("未选择"));
    if (m_targetFaceDisplay)
        m_targetFaceDisplay->setText(m_targetFace->value() > 0 ? tr("已选择") : tr("未选择"));
}

void MeshSmeshSweepWidget::showCurrentPartitionSelection()
{
    if (!hasPartition())
        return;
    QObject* bridge = geometryBridge();
    if (!bridge || !m_objectId || m_objectId->value() <= 0)
        return;

    const QVariantList payload = planes();
    const int region = m_objectId->value();
    const int source = m_sourceFace ? m_sourceFace->value() : 0;
    const int target = m_targetFace ? m_targetFace->value() : 0;
    bool shown = false;
    const bool invoked = QMetaObject::invokeMethod(
        bridge, "showExternalPartitionSweepSelection", Qt::DirectConnection,
        Q_RETURN_ARG(bool, shown), Q_ARG(QVariantList, payload), Q_ARG(int, region),
        Q_ARG(int, source), Q_ARG(int, target));
    if (!invoked || !shown)
        QMetaObject::invokeMethod(bridge, "highlightExternalPartitionRegion", Qt::DirectConnection,
                                  Q_RETURN_ARG(bool, shown), Q_ARG(QVariantList, payload), Q_ARG(int, region));
}

void MeshSmeshSweepWidget::refreshTable()
{
    const QSignalBlocker blocker(m_table);
    m_table->setRowCount(m_tasks.size());
    for (int row = 0; row < m_tasks.size(); ++row)
    {
        const SweepTask& t = m_tasks[row];
        const QString obj = t.partitionRegion ? tr("分块 %1").arg(t.objectId) : tr("几何体 %1").arg(t.objectId);
        const QString sourceText = t.sourceFaceId > 0 ? tr("已选择") : tr("待选");
        const QString targetText = t.targetFaceId > 0 ? tr("已选择") : tr("待选");
        const bool ready = t.sourceFaceId > 0 && t.targetFaceId > 0 && t.sourceFaceId != t.targetFaceId;
        const QString sourceKind = t.quadrangleSource ? tr("四边形优先") : tr("三角形");
        const QStringList values{obj, sourceText, targetText, ready ? tr("已选面") : tr("待设置"),
                                 QString::number(t.layers), QString::number(t.sourceSize, 'g', 8), sourceKind};
        for (int col = 0; col < values.size(); ++col) m_table->setItem(row, col, new QTableWidgetItem(values[col]));
    }
}

void MeshSmeshSweepWidget::applyTaskToEditors(int row)
{
    if (row < 0 || row >= m_tasks.size()) return;
    stopPick();
    const SweepTask& t = m_tasks[row];
    m_objectId->setValue(qMax(0, t.objectId));
    m_sourceFace->setValue(qMax(0, t.sourceFaceId));
    m_targetFace->setValue(qMax(0, t.targetFaceId));
    m_layers->setValue(qMax(1, t.layers));
    m_sourceSize->setValue(qMax(1.0e-9, t.sourceSize));
    m_quadSource->setChecked(t.quadrangleSource);
    refreshPickDisplay();
    if (!t.partitionRegion) m_selectionPresentation.setSelectedEntities(3, {t.objectId});
}

SweepTask MeshSmeshSweepWidget::currentTask() const
{
    SweepTask t;
    t.planUuid = m_planUuid;
    t.partitionRegion = hasPartition();
    t.objectId = m_objectId->value();
    t.sourceFaceId = m_sourceFace->value();
    t.targetFaceId = m_targetFace->value();
    t.layers = m_layers->value();
    t.sourceSize = m_sourceSize->value();
    t.quadrangleSource = m_quadSource->isChecked();
    return t;
}

bool MeshSmeshSweepWidget::validateTask(const SweepTask& t, QString* error) const
{
    auto fail = [&](const QString& s) { if (error) *error = s; return false; };
    if (t.objectId <= 0) return fail(tr("请先选择需要扫掠的区域。"));
    if (t.sourceFaceId <= 0 || t.targetFaceId <= 0) return fail(tr("请同时选择起始面和目标面。"));
    if (t.sourceFaceId == t.targetFaceId) return fail(tr("起始面和目标面不能是同一个面。"));
    if (t.layers < 1) return fail(tr("扫掠层数必须大于 0。"));
    if (!(t.sourceSize > 0.0)) return fail(tr("起始面网格尺寸必须大于 0。"));
    if (error) error->clear();
    return true;
}

void MeshSmeshSweepWidget::beginObjectPick()
{
    QObject* bridge = geometryBridge();
    if (!bridge) return;
    stopPick();
    bool ok = false;
    if (hasPartition())
    {
        const QVariantList payload = planes();
        QMetaObject::invokeMethod(bridge, "beginExternalPartitionRegionPick", Qt::DirectConnection,
                                  Q_RETURN_ARG(bool, ok), Q_ARG(QObject*, this), Q_ARG(QVariantList, payload));
    }
    else
    {
        QMetaObject::invokeMethod(bridge, "beginExternalEntityPick", Qt::DirectConnection,
                                  Q_RETURN_ARG(bool, ok), Q_ARG(QObject*, this), Q_ARG(int, 3));
    }
    if (ok)
    {
        m_pickMode = PickObject;
        m_hint->setStyleSheet(QString());
        m_hint->setText(hasPartition()
            ? tr("选择分块")
            : tr("选择几何体"));
    }
}

void MeshSmeshSweepWidget::beginFacePick(bool source)
{
    QObject* bridge = geometryBridge();
    if (!bridge) return;
    stopPick();
    const int object = m_objectId->value();
    if (object <= 0)
    {
        QMessageBox::information(this, tr("扫掠"),
                                 hasPartition() ? tr("请先选择一个分块。") : tr("请先选择一个几何体。"));
        return;
    }
    bool ok = false;
    if (hasPartition())
    {
        const QVariantList payload = planes();
        const int fixedFace = source ? m_targetFace->value() : m_sourceFace->value();
        QMetaObject::invokeMethod(bridge, "beginExternalPartitionSweepFacePick", Qt::DirectConnection,
                                  Q_RETURN_ARG(bool, ok), Q_ARG(QObject*, this), Q_ARG(QVariantList, payload),
                                  Q_ARG(int, object), Q_ARG(int, fixedFace), Q_ARG(bool, source));
    }
    else
    {
        QMetaObject::invokeMethod(bridge, "beginExternalSolidFacePick", Qt::DirectConnection,
                                  Q_RETURN_ARG(bool, ok), Q_ARG(QObject*, this), Q_ARG(int, object));
    }
    if (ok)
    {
        m_pickMode = source ? PickSource : PickTarget;
        m_hint->setText(source
            ? tr("选择起始面")
            : tr("选择目标面"));
    }
}

bool MeshSmeshSweepWidget::event(QEvent* ev)
{
    if (ev && ev->type() == static_cast<QEvent::Type>(QEvent::User + 421) && m_pickMode != PickNone)
    {
        const int dim = property("_geometryExternalPickDim").toInt();
        const int id = property("_geometryExternalPickId").toInt();
        const bool isRegion = property("_geometryExternalPickIsPartitionRegion").toBool();
        const bool isPartitionFace = property("_geometryExternalPickIsPartitionFace").toBool();
        const int pickedRegion = property("_geometryExternalPickRegionOrdinal").toInt();
        setProperty("_geometryExternalPickIsPartitionRegion", false);
        setProperty("_geometryExternalPickIsPartitionFace", false);
        setProperty("_geometryExternalPickRegionOrdinal", 0);

        if (m_pickMode == PickObject)
        {
            if ((hasPartition() && isRegion && id > 0) || (!hasPartition() && dim == 3 && id > 0))
            {
                const bool changed = m_objectId->value() != id;
                m_objectId->setValue(id);
                // Face ID 只在当前 Region 内有意义。切换分块时绝不能沿用上一块的面号。
                // 如果该分块已经保存过任务，则直接恢复它自己的设置；否则从空白开始。
                if (changed)
                {
                    int savedRow = -1;
                    for (int i = 0; i < m_tasks.size(); ++i)
                    {
                        if (m_tasks[i].partitionRegion == hasPartition() && m_tasks[i].objectId == id)
                        {
                            savedRow = i;
                            break;
                        }
                    }
                    if (savedRow >= 0)
                    {
                        const SweepTask& saved = m_tasks[savedRow];
                        m_sourceFace->setValue(qMax(0, saved.sourceFaceId));
                        m_targetFace->setValue(qMax(0, saved.targetFaceId));
                        m_layers->setValue(qMax(1, saved.layers));
                        m_sourceSize->setValue(qMax(1.0e-9, saved.sourceSize));
                        m_quadSource->setChecked(saved.quadrangleSource);
                        m_table->setCurrentCell(savedRow, 0);
                        m_table->selectRow(savedRow);
                    }
                    else
                    {
                        m_sourceFace->setValue(0);
                        m_targetFace->setValue(0);
                        m_table->clearSelection();
                    }
                }
            }
        }
        else if (m_pickMode == PickSource)
        {
            const bool validPartitionPick = hasPartition() && isPartitionFace && id > 0 &&
                                            pickedRegion == m_objectId->value();
            if (validPartitionPick || (!hasPartition() && dim == 2 && id > 0))
                m_sourceFace->setValue(id);
        }
        else if (m_pickMode == PickTarget)
        {
            const bool validPartitionPick = hasPartition() && isPartitionFace && id > 0 &&
                                            pickedRegion == m_objectId->value();
            if (validPartitionPick || (!hasPartition() && dim == 2 && id > 0))
                m_targetFace->setValue(id);
        }
        stopPick();
        refreshPickDisplay();
        showCurrentPartitionSelection();
        if (hasPartition())
        {
            m_hint->setStyleSheet(QString());
            if (m_sourceFace->value() <= 0)
                m_hint->setText(tr("分块 %1") .arg(m_objectId->value()));
            else if (m_targetFace->value() <= 0)
                m_hint->setText(tr("已选择起始面"));
            else
            {
                QString pairError;
                if (!validateTask(currentTask(), &pairError))
                {
                    m_hint->setStyleSheet(QStringLiteral("color: #b54708; font-weight: 600;"));
                    m_hint->setText(pairError);
                }
                else
                {
                    int sourceEdges = 0;
                    int targetEdges = 0;
                    QObject* bridge = geometryBridge();
                    if (bridge)
                    {
                        QVariantMap sourceInfo, targetInfo;
                        const QVariantList payload = planes();
                        const int region = m_objectId->value();
                        const int source = m_sourceFace->value();
                        const int target = m_targetFace->value();
                        const bool sourceOk = QMetaObject::invokeMethod(
                            bridge, "externalPartitionFaceInfo", Qt::DirectConnection,
                            Q_RETURN_ARG(QVariantMap, sourceInfo), Q_ARG(QVariantList, payload),
                            Q_ARG(int, region), Q_ARG(int, source));
                        const bool targetOk = QMetaObject::invokeMethod(
                            bridge, "externalPartitionFaceInfo", Qt::DirectConnection,
                            Q_RETURN_ARG(QVariantMap, targetInfo), Q_ARG(QVariantList, payload),
                            Q_ARG(int, region), Q_ARG(int, target));
                        if (sourceOk && sourceInfo.value(QStringLiteral("valid")).toBool())
                            sourceEdges = sourceInfo.value(QStringLiteral("edgeCount")).toInt();
                        if (targetOk && targetInfo.value(QStringLiteral("valid")).toBool())
                            targetEdges = targetInfo.value(QStringLiteral("edgeCount")).toInt();
                    }

                    if (sourceEdges > 0 && targetEdges > 0 && sourceEdges != targetEdges)
                    {
                        // Boolean/Partition can split one geometric circle or straight side into
                        // several topological edges.  Keep this visible as a warning, but do not
                        // force the user to rebuild geometry or use modelling history.
                        m_hint->setStyleSheet(QStringLiteral("color: #b54708; font-weight: 600;"));
                        m_hint->setText(tr(
                            "起始面与目标面的拓扑边数不一致：%1 / %2。")
                            .arg(sourceEdges).arg(targetEdges));
                    }
                    else
                    {
                        m_hint->setStyleSheet(QString());
                        m_hint->setText(tr("已选择起始面与目标面"));
                    }
                }
            }
        }
        return true;
    }
    return BasePage::event(ev);
}

void MeshSmeshSweepWidget::stopPick()
{
    if (QObject* bridge = geometryBridge())
        QMetaObject::invokeMethod(bridge, "stopExternalEntityPick", Qt::DirectConnection, Q_ARG(QObject*, this));
    m_pickMode = PickNone;
}

void MeshSmeshSweepWidget::autoAnalyze()
{
    QObject* bridge = geometryBridge();
    if (!bridge) { QMessageBox::warning(this, tr("扫掠"), tr("当前无法读取几何模型，请确认几何已正常加载。")); return; }
    QVariantMap analysis;
    bool invoked = false;
    if (hasPartition())
    {
        const QVariantList payload = planes();
        invoked = QMetaObject::invokeMethod(bridge, "externalAnalyzePartitionSweepRegion", Qt::DirectConnection,
                                             Q_RETURN_ARG(QVariantMap, analysis), Q_ARG(QVariantList, payload), Q_ARG(int, m_objectId->value()));
    }
    else
    {
        invoked = QMetaObject::invokeMethod(bridge, "externalAnalyzeSweepVolume", Qt::DirectConnection,
                                             Q_RETURN_ARG(QVariantMap, analysis), Q_ARG(int, m_objectId->value()));
    }
    if (!invoked || !analysis.value(QStringLiteral("valid")).toBool())
    {
        QMessageBox::information(this, tr("扫掠"),
                                 tr("未能自动识别扫掠方向。请手动选择起始面和目标面。"));
        return;
    }
    const QVariantList candidates = analysis.value(QStringLiteral("candidates")).toList();
    if (candidates.isEmpty())
    {
        QMessageBox::information(this, tr("扫掠"),
                                 tr("没有识别到可直接扫掠的方向。请手动选择起始面和目标面。"));
        return;
    }
    int chosen = 0;
    if (candidates.size() > 1)
    {
        QStringList labels;
        for (int i = 0; i < candidates.size(); ++i)
        {
            const QVariantMap c = candidates[i].toMap();
            const QVector3D dir = c.value(QStringLiteral("direction")).value<QVector3D>();
            const double ax = std::abs(dir.x()), ay = std::abs(dir.y()), az = std::abs(dir.z());
            QString directionText;
            if (ax >= ay && ax >= az) directionText = tr("X 方向");
            else if (ay >= ax && ay >= az) directionText = tr("Y 方向");
            else directionText = tr("Z 方向");
            const double distance = c.value(QStringLiteral("distance")).toDouble();
            labels.push_back(tr("方案 %1：%2，距离 %3")
                                 .arg(i + 1).arg(directionText)
                                 .arg(distance, 0, 'g', 6));
        }
        bool ok = false;
        const QString picked = QInputDialog::getItem(this, tr("选择扫掠方向"), tr("检测到多组可用方向，请选择一组："), labels, 0, false, &ok);
        if (!ok) return;
        chosen = qMax(0, labels.indexOf(picked));
    }
    const QVariantMap c = candidates[chosen].toMap();
    m_sourceFace->setValue(c.value(QStringLiteral("source")).toInt());
    m_targetFace->setValue(c.value(QStringLiteral("target")).toInt());

    QString autoError;
    if (hasPartition() && !validateTask(currentTask(), &autoError))
    {
        // 自动分析也必须经过和手选相同的基本拓扑校验，不能把 6 边/4 边
        // 这种组合写成“已设置”再等到 SMESH 生成阶段失败。
        m_sourceFace->setValue(0);
        m_targetFace->setValue(0);
        refreshPickDisplay();
        showCurrentPartitionSelection();
        m_hint->setStyleSheet(QStringLiteral("color: #b54708; font-weight: 600;"));
        m_hint->setText(tr("扫掠配对检查未通过：%1") .arg(autoError));
        return;
    }

    refreshPickDisplay();
    showCurrentPartitionSelection();
    m_hint->setStyleSheet(QString());
    m_hint->setText(tr("已识别起始面与目标面"));
}

void MeshSmeshSweepWidget::addOrUpdateTask()
{
    SweepTask t = currentTask();
    QString error;
    if (!validateTask(t, &error)) { QMessageBox::information(this, tr("扫掠"), error); return; }

    // “当前表格行”不再决定覆盖谁。用户可能刚从图形区切换到了另一个分块；
    // 只按 Region/Volume 身份更新，避免把分块 2 的设置误写进分块 1。
    int row = -1;
    for (int i = 0; i < m_tasks.size(); ++i)
    {
        if (m_tasks[i].partitionRegion == t.partitionRegion && m_tasks[i].objectId == t.objectId)
        {
            row = i;
            break;
        }
    }
    if (row >= 0)
        m_tasks[row] = t;
    else
    {
        m_tasks.push_back(t);
        row = m_tasks.size() - 1;
    }

    saveState();
    refreshTable();
    if (row >= 0 && row < m_tasks.size())
    {
        m_table->setCurrentCell(row, 0);
        m_table->selectRow(row);
        applyTaskToEditors(row);
    }
    m_hint->setStyleSheet(QString());
    m_hint->setText(hasPartition()
        ? tr("分块 %1") .arg(t.objectId)
        : tr("扫掠设置已保存。"));
}


void MeshSmeshSweepWidget::batchAddCadVolumes()
{
    if (hasPartition())
    {
        QMessageBox::information(this, tr("批量添加几何体"),
                                 tr("当前已启用扫掠分块，请使用“添加全部分块”。如需直接选择原始几何体，请先清除扫掠分块。"));
        return;
    }

    QObject* bridge = geometryBridge();
    if (!bridge)
    {
        QMessageBox::warning(this, tr("批量添加几何体"), tr("当前无法读取几何模型，请确认几何已正常加载。"));
        return;
    }

    bool hasStaleRegionTasks = false;
    for (const SweepTask& task : std::as_const(m_tasks))
    {
        if (task.partitionRegion) { hasStaleRegionTasks = true; break; }
    }
    if (hasStaleRegionTasks)
    {
        const auto answer = QMessageBox::question(
            this, tr("批量添加几何体"),
            tr("当前已取消分块，但扫掠列表中还保留着旧的分块对象。\n\n"
               "这些对象已经失效。继续后将先清除旧分块对象，再添加当前几何体。"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (answer != QMessageBox::Yes) return;
        for (int i = m_tasks.size() - 1; i >= 0; --i)
            if (m_tasks[i].partitionRegion) m_tasks.removeAt(i);
        saveState();
        refreshTable();
    }

    QVariantList entries;
    const bool entriesInvoked = QMetaObject::invokeMethod(
        bridge, "externalSolidEntries", Qt::DirectConnection,
        Q_RETURN_ARG(QVariantList, entries));
    if (!entriesInvoked || entries.isEmpty())
    {
        QMessageBox::information(this, tr("批量添加几何体"), tr("当前没有可用的几何体。"));
        return;
    }

    QSet<int> existingIds;
    for (const SweepTask& task : std::as_const(m_tasks))
        if (!task.partitionRegion && task.objectId > 0)
            existingIds.insert(task.objectId);

    QDialog dlg(this);
    dlg.setWindowTitle(tr("批量添加区域"));
    dlg.resize(580, 640);
    auto* layout = new QVBoxLayout(&dlg);

    auto* help = new QLabel(tr(
        "系统检查端面轮廓与拓扑对应关系。勾选下方选项后，仅加入可自动设置的扫掠域；其他对象保留既有网格配置。取消勾选可加入待手动配置对象。"), &dlg);
    help->setWordWrap(true);
    layout->addWidget(help);

    auto* onlyCompatible = new QCheckBox(tr("只添加具有唯一兼容扫掠方向的域"), &dlg);
    onlyCompatible->setChecked(true);
    onlyCompatible->setToolTip(tr("端面拓扑不对应或方向不明确的对象不会加入扫掠任务。它们保留原网格配置；可在四面体 SubMesh 中选择“全部未分配的实体”。不改动其他节点参数。"));
    layout->addWidget(onlyCompatible);
    auto* filter = new QLineEdit(&dlg);
    filter->setPlaceholderText(tr("按名称筛选"));
    layout->addWidget(filter);

    auto* list = new QListWidget(&dlg);
    list->setAlternatingRowColors(true);
    layout->addWidget(list, 1);

    for (const QVariant& value : entries)
    {
        const QVariantMap e = value.toMap();
        const int id = e.value(QStringLiteral("id")).toInt();
        const QString name = e.value(QStringLiteral("name")).toString();
        if (id <= 0) continue;

        QString text = tr("%1    [几何体 %2]").arg(name).arg(id);
        if (existingIds.contains(id)) text += tr("    （已在扫掠列表）");
        auto* item = new QListWidgetItem(text, list);
        item->setData(Qt::UserRole, id);
        item->setData(Qt::UserRole + 1, name);
        item->setData(Qt::UserRole + 2, e.value(QStringLiteral("visible")));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        if (existingIds.contains(id))
        {
            item->setCheckState(Qt::Unchecked);
            item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
        }
        else
        {
            item->setCheckState(e.value(QStringLiteral("selected")).toBool() ? Qt::Checked : Qt::Unchecked);
        }
    }

    auto updateFilter = [list, filter]()
    {
        const QString key = filter->text().trimmed();
        for (int i = 0; i < list->count(); ++i)
        {
            QListWidgetItem* item = list->item(i);
            const QString name = item->data(Qt::UserRole + 1).toString();
            item->setHidden(!key.isEmpty() && !name.contains(key, Qt::CaseInsensitive));
        }
    };
    connect(filter, &QLineEdit::textChanged, &dlg, [updateFilter](const QString&) { updateFilter(); });

    auto* selectRow = new QHBoxLayout();
    auto* checkFiltered = new QPushButton(tr("勾选筛选结果"), &dlg);
    auto* uncheckFiltered = new QPushButton(tr("取消筛选结果"), &dlg);
    auto* checkVisible = new QPushButton(tr("勾选当前可见几何体"), &dlg);
    auto* clearChecks = new QPushButton(tr("全不选"), &dlg);
    selectRow->addWidget(checkFiltered);
    selectRow->addWidget(uncheckFiltered);
    selectRow->addWidget(checkVisible);
    selectRow->addWidget(clearChecks);
    selectRow->addStretch(1);
    layout->addLayout(selectRow);

    auto setFiltered = [list](Qt::CheckState state)
    {
        for (int i = 0; i < list->count(); ++i)
        {
            QListWidgetItem* item = list->item(i);
            if (!item->isHidden() && item->flags().testFlag(Qt::ItemIsEnabled))
                item->setCheckState(state);
        }
    };
    connect(checkFiltered, &QPushButton::clicked, &dlg, [setFiltered]() { setFiltered(Qt::Checked); });
    connect(uncheckFiltered, &QPushButton::clicked, &dlg, [setFiltered]() { setFiltered(Qt::Unchecked); });
    connect(clearChecks, &QPushButton::clicked, &dlg, [list]()
    {
        for (int i = 0; i < list->count(); ++i)
        {
            QListWidgetItem* item = list->item(i);
            if (item->flags().testFlag(Qt::ItemIsEnabled)) item->setCheckState(Qt::Unchecked);
        }
    });
    connect(checkVisible, &QPushButton::clicked, &dlg, [list]()
    {
        for (int i = 0; i < list->count(); ++i)
        {
            QListWidgetItem* item = list->item(i);
            if (item->flags().testFlag(Qt::ItemIsEnabled) && item->data(Qt::UserRole + 2).toBool())
                item->setCheckState(Qt::Checked);
        }
    });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);
    if (dlg.exec() != QDialog::Accepted) return;

    QList<int> ids;
    for (int i = 0; i < list->count(); ++i)
    {
        QListWidgetItem* item = list->item(i);
        if (item->flags().testFlag(Qt::ItemIsEnabled) && item->checkState() == Qt::Checked)
        {
            const int id = item->data(Qt::UserRole).toInt();
            if (id > 0 && !existingIds.contains(id)) ids.push_back(id);
        }
    }
    if (ids.isEmpty())
    {
        QMessageBox::information(this, tr("批量添加几何体"), tr("没有勾选新的几何体。"));
        return;
    }

    QVariantList idPayload;
    idPayload.reserve(ids.size());
    for (int id : ids) idPayload.push_back(id);

    QVariantList analyses;
    const bool batchInvoked = QMetaObject::invokeMethod(
        bridge, "externalAnalyzeSweepVolumes", Qt::DirectConnection,
        Q_RETURN_ARG(QVariantList, analyses), Q_ARG(QVariantList, idPayload));

    QHash<int, QVariantMap> analysisById;
    if (batchInvoked)
    {
        for (const QVariant& value : analyses)
        {
            const QVariantMap a = value.toMap();
            const int id = a.value(QStringLiteral("volumeUiId")).toInt();
            if (id > 0) analysisById.insert(id, a);
        }
    }

    const int firstRow = m_tasks.size();
    int ready = 0;
    int ambiguous = 0;
    int pending = 0;
    int retained = 0;
    for (int id : ids)
    {
        SweepTask task;
        task.planUuid = m_planUuid;
        task.partitionRegion = false;
        task.objectId = id;
        task.sourceFaceId = -1;
        task.targetFaceId = -1;
        task.layers = m_layers->value();
        task.sourceSize = m_sourceSize->value();
        task.quadrangleSource = m_quadSource->isChecked();

        QVariantMap analysis = analysisById.value(id);
        if (analysis.isEmpty())
        {
            // 兼容旧 Geometry：批量接口不可用/遗漏时只对该对象回退一次单体 OCC 分析。
            QMetaObject::invokeMethod(bridge, "externalAnalyzeSweepVolume", Qt::DirectConnection,
                                      Q_RETURN_ARG(QVariantMap, analysis), Q_ARG(int, id));
        }
        const QVariantList candidates = analysis.value(QStringLiteral("candidates")).toList();
        if (onlyCompatible->isChecked() && (!analysis.value(QStringLiteral("valid")).toBool() || candidates.size()!=1))
        {
            ++retained;
            emit logMessage(tr("[扫掠] 几何体 %1 保留既有网格配置：%2").arg(id).arg(analysis.value(QStringLiteral("message")).toString()));
            continue;
        }
        if (analysis.value(QStringLiteral("valid")).toBool() && candidates.size() == 1)
        {
            const QVariantMap c = candidates.front().toMap();
            task.sourceFaceId = c.value(QStringLiteral("source")).toInt();
            task.targetFaceId = c.value(QStringLiteral("target")).toInt();
            if (task.sourceFaceId > 0 && task.targetFaceId > 0 && task.sourceFaceId != task.targetFaceId)
                ++ready;
            else
                ++pending;
        }
        else
        {
            if (candidates.size() > 1) ++ambiguous;
            else ++pending;
            emit logMessage(candidates.size() > 1
                ? tr("[扫掠] 几何体 %1 有多个可用扫掠方向，需要手动确认。").arg(id)
                : tr("[扫掠] 几何体 %1 未能自动确定扫掠方向，需要手动设置。").arg(id));
        }
        m_tasks.push_back(task);
    }

    saveState();
    refreshTable();
    if (firstRow >= 0 && firstRow < m_tasks.size())
    {
        m_table->setCurrentCell(firstRow, 0);
        m_table->selectRow(firstRow);
        applyTaskToEditors(firstRow);
    }

    const QString summary = tr("批量添加完成：新增 %1 个扫掠任务，其中 %2 个已自动设置、%3 个待确认；%4 个对象保留既有网格配置。需要统一处理其余域时，可在四面体 SubMesh 选择“全部未分配的实体”。")
        .arg(ids.size()-retained).arg(ready).arg(ambiguous + pending).arg(retained);
    m_hint->setText(summary + tr(""));
    emit logMessage(QStringLiteral("[扫掠] ") + summary);
}


void MeshSmeshSweepWidget::syncAllPartitionRegions()
{
    if (!hasPartition())
    {
        QMessageBox::information(this, tr("扫掠"), tr("当前没有启用的扫掠分块，请先点击“分块设置…”设置切面。"));
        return;
    }
    QObject* bridge = geometryBridge();
    if (!bridge)
    {
        QMessageBox::warning(this, tr("扫掠"), tr("当前无法读取几何模型，请确认几何已正常加载。"));
        return;
    }
    const QVariantList payload = planes();
    int regionCount = 0;
    const bool countInvoked = QMetaObject::invokeMethod(
        bridge, "externalPartitionRegionCount", Qt::DirectConnection,
        Q_RETURN_ARG(int, regionCount), Q_ARG(QVariantList, payload));
    if (!countInvoked || regionCount <= 0)
    {
        QMessageBox::information(this, tr("扫掠"), tr("当前切面没有形成有效分块。请先点击“查看 / 修改分块…”检查切面和分块预览。"));
        return;
    }

    QHash<int, SweepTask> existing;
    for (const SweepTask& task : std::as_const(m_tasks))
        if (task.partitionRegion && task.objectId > 0 && task.objectId <= regionCount)
            existing.insert(task.objectId, task);

    QVector<SweepTask> next;
    next.reserve(regionCount);
    int added = 0;
    int preserved = 0;
    int ready = 0;
    int ambiguous = 0;
    int pending = 0;
    int firstNeedsManual = -1;

    for (int region = 1; region <= regionCount; ++region)
    {
        if (existing.contains(region))
        {
            const SweepTask task = existing.value(region);
            next.push_back(task);
            ++preserved;
            QString taskError;
            if (task.sourceFaceId > 0 && task.targetFaceId > 0 &&
                task.sourceFaceId != task.targetFaceId && validateTask(task, &taskError))
            {
                ++ready;
            }
            else
            {
                ++pending;
                if (firstNeedsManual < 0) firstNeedsManual = region;
            }
            continue;
        }

        SweepTask task;
        task.planUuid = m_planUuid;
        task.partitionRegion = true;
        task.objectId = region;
        task.sourceFaceId = -1;
        task.targetFaceId = -1;
        task.layers = m_layers->value();
        task.sourceSize = m_sourceSize->value();
        task.quadrangleSource = m_quadSource->isChecked();

        QVariantMap analysis;
        const bool invoked = QMetaObject::invokeMethod(
            bridge, "externalAnalyzePartitionSweepRegion", Qt::DirectConnection,
            Q_RETURN_ARG(QVariantMap, analysis), Q_ARG(QVariantList, payload), Q_ARG(int, region));
        const QVariantList candidates = analysis.value(QStringLiteral("candidates")).toList();
        if (invoked && analysis.value(QStringLiteral("valid")).toBool() && candidates.size() == 1)
        {
            const QVariantMap c = candidates.front().toMap();
            task.sourceFaceId = c.value(QStringLiteral("source")).toInt();
            task.targetFaceId = c.value(QStringLiteral("target")).toInt();
            QString taskError;
            if (task.sourceFaceId > 0 && task.targetFaceId > 0 &&
                task.sourceFaceId != task.targetFaceId && validateTask(task, &taskError))
            {
                ++ready;
            }
            else
            {
                task.sourceFaceId = -1;
                task.targetFaceId = -1;
                ++pending;
                if (firstNeedsManual < 0) firstNeedsManual = region;
                if (!taskError.isEmpty())
                    emit logMessage(tr("[扫掠] 分块 %1 的自动配对未通过检查：%2") .arg(region).arg(taskError));
            }
        }
        else
        {
            if (candidates.size() > 1) ++ambiguous;
            else ++pending;
            if (firstNeedsManual < 0) firstNeedsManual = region;
            emit logMessage(candidates.size() > 1
                ? tr("[扫掠] 分块 %1 检测到多组扫掠方向，请手动选择。").arg(region)
                : tr("[扫掠] 分块 %1 未能自动确定扫掠方向，请手动设置。").arg(region));
        }

        // 关键：批量同步必须把所有 Region 都留在扫掠列表里。
        // 自动分析失败/多候选只意味着“待配置”，不能把 Region 悄悄丢掉。
        next.push_back(task);
        ++added;
    }

    m_tasks = next;
    saveState();
    refreshTable();
    if (!m_tasks.isEmpty())
    {
        const int row = firstNeedsManual > 0 ? firstNeedsManual - 1 : 0;
        m_table->setCurrentCell(qBound(0, row, m_tasks.size() - 1), 0);
        m_table->selectRow(qBound(0, row, m_tasks.size() - 1));
        applyTaskToEditors(qBound(0, row, m_tasks.size() - 1));
    }

    const QString summary = tr("分块任务已更新：共 %1 个，保留 %2 个，新增 %3 个；%4 个已设置，%5 个需要手动确认。")
        .arg(regionCount).arg(preserved).arg(added).arg(ready).arg(ambiguous + pending);
    m_hint->setText(summary + tr(""));
    emit logMessage(QStringLiteral("[扫掠] ") + summary);
}

void MeshSmeshSweepWidget::removeTask()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_tasks.size()) return;
    stopPick();
    m_tasks.removeAt(row);
    saveState();
    refreshTable();
    if (!m_tasks.isEmpty())
    {
        const int next = qMin(row, m_tasks.size() - 1);
        m_table->setCurrentCell(next, 0);
        m_table->selectRow(next);
        applyTaskToEditors(next);
    }
    else
    {
        m_objectId->setValue(0);
        m_sourceFace->setValue(0);
        m_targetFace->setValue(0);
        refreshPickDisplay();
    }
}

void MeshSmeshSweepWidget::clearTasks()
{
    stopPick();
    m_tasks.clear();
    saveState();
    refreshTable();
    m_objectId->setValue(0);
    m_sourceFace->setValue(0);
    m_targetFace->setValue(0);
    refreshPickDisplay();
}

void MeshSmeshSweepWidget::generate(bool localDiagnostic, const QVector<SweepTask>& forcedTasks)
{
    if (m_thread) { QMessageBox::information(this, tr("扫掠"), tr("当前正在生成网格，请稍候。")); return; }
    if (m_tasks.isEmpty() && forcedTasks.isEmpty()) { QMessageBox::information(this, tr("扫掠"), tr("请先添加至少一个扫掠对象。")); return; }
    const bool partitioned = hasPartition();
    QVector<SweepTask> activeTasks;
    const QVector<SweepTask> sourceTasks = localDiagnostic && !forcedTasks.isEmpty() ? forcedTasks : m_tasks;
    activeTasks.reserve(sourceTasks.size());
    int pendingTasks = 0;
    for (const SweepTask& t : sourceTasks)
    {
        if (t.partitionRegion != partitioned)
        {
            QMessageBox::warning(this, tr("扫掠"), tr("扫掠分块已发生变化，请重新添加扫掠对象。"));
            return;
        }
        if (t.sourceFaceId <= 0 || t.targetFaceId <= 0)
        {
            ++pendingTasks;
            continue;
        }
        QString error;
        if (!validateTask(t, &error))
        {
            QMessageBox::warning(this, tr("扫掠"), tr("对象 %1：%2").arg(t.objectId).arg(error));
            return;
        }
        activeTasks.push_back(t);
    }
    if (activeTasks.isEmpty())
    {
        QMessageBox::information(this, tr("扫掠"), tr("当前没有可以生成的扫掠任务。请先完成起始面和目标面设置。"));
        return;
    }
    if (!localDiagnostic && pendingTasks > 0)
    {
        QMessageBox::information(this, tr("扫掠"),
                                 tr("扫掠列表还有 %1 个“待设置”对象。\n\n"
                                    "请先完成这些对象的起始面和目标面设置。"
                                    "如果某个对象不需要扫掠，请从扫掠列表中删除，并为该域明确分配四面体或其他网格任务。")
                                     .arg(pendingTasks));
        return;
    }

    auto* geometry = ServiceRegistry::instance().getService<PreProcessingService>();
    if (!geometry) { QMessageBox::warning(this, tr("扫掠"), tr("当前无法读取几何模型，请确认几何已正常加载。")); return; }
    const QString cadPath = MeshWorkingPaths::brepPath();
    SmeshShapeIndexMap topology;
    if (!partitioned) {
        geometry->generateStepFile();
        topology = SmeshShapeIndexMap::load(cadPath);
        if (!topology.valid()) {
            QMessageBox::warning(this, tr("网格"), topology.error());
            return;
        }
    }
    // A partitioned mesh exports the preview directly. Preparing an unused
    // original BREP and reading its topology map would duplicate that work.
    const auto parentScope = MeshSmeshWorkflowState::mainGeometryScopeForPlan(m_planUuid);
    QSet<int> availableMainUiIds, mainUiIds;
    for (const auto& binding : geometry->entityBindings(3)) {
        const int id = binding.toObject().value(QStringLiteral("id")).toInt();
        if (id > 0) availableMainUiIds.insert(id);
    }
    if (parentScope.all) mainUiIds = availableMainUiIds;
    else for (int id : parentScope.volumeUiIds) {
        if (!availableMainUiIds.contains(id)) {
            QMessageBox::warning(this, tr("网格作用范围"), tr("指定的实体 %1 已不存在。").arg(id));
            return;
        }
        mainUiIds.insert(id);
    }
    if (mainUiIds.isEmpty()) {
        QMessageBox::warning(this, tr("网格作用范围"), tr("未选择有效实体。"));
        return;
    }
    QSet<int> usedOriginalIndices;
    QVector<int> mainSolidIndices;
    if (!partitioned) for (int id : mainUiIds) {
        const int index = topology.requireIndex(3, id);
        if (index <= 0 || usedOriginalIndices.contains(index)) {
            QMessageBox::warning(this, tr("网格作用范围"), tr("实体 %1 的原生 CAD 映射无效。").arg(id));
            return;
        }
        usedOriginalIndices.insert(index);
        if (!parentScope.all) mainSolidIndices.push_back(index);
    }
    std::sort(mainSolidIndices.begin(), mainSolidIndices.end());

    const QString tempGridDir = MeshWorkingPaths::tempGridDir();
    if (!QDir().mkpath(tempGridDir)) {
        QMessageBox::warning(this, tr("扫掠"), tr("无法创建当前工程的网格临时目录。"));
        return;
    }
    auto output = std::make_unique<QTemporaryDir>(
        QDir(tempGridDir).filePath(QStringLiteral("smeshSweep-XXXXXX")));
    if (!output->isValid()) { QMessageBox::warning(this, tr("扫掠"), tr("无法创建网格计算临时目录，请检查磁盘空间和目录权限。")); return; }
    // Keep QTemporaryDir's default auto-removal during all preflight checks.
    // A validation/Partition failure before the worker starts must not leave
    // another large abandoned smeshSweep-* directory behind.
    const QString workDir = output->path();

    QObject* bridge = geometryBridge();
    const QVariantList payload = planes();
    int previewRegionCount = 0;
    QHash<int, int> previewRegionToBrepIndex;
    QHash<int, int> previewRegionToOwner;
    QHash<int, QVariantList> partitionFaceIndices, partitionEdgeIndices;
    QHash<int, QVector<int>> partitionOwnerToBrepIndices;

    QString workingCad = cadPath;
    // Pair: FACE index in the BREP that will be given to SMESH, CAD UI face ID.
    // In particular, a manually split BREP index is NOT a Base_Geometry ID.
    QVector<QPair<int,int>> directFaceBindings;
    if (partitioned)
    {
        const bool previewOk = bridge && QMetaObject::invokeMethod(
            bridge, "externalPartitionRegionCount", Qt::DirectConnection,
            Q_RETURN_ARG(int, previewRegionCount), Q_ARG(QVariantList, payload));
        if (!previewOk || previewRegionCount <= 0)
        {
            QMessageBox::warning(this, tr("扫掠分块"),
                                 tr("当前切面没有形成有效分块。请回到“扫掠分块”，调整目标实体或切面位置后重新预览。"));
            return;
        }

        workingCad = QDir(workDir).filePath(QStringLiteral("smesh_partition.brep"));
        QVariantMap snapshot;
        const bool exported = QMetaObject::invokeMethod(
            bridge, "exportExternalPartitionMesh", Qt::DirectConnection,
            Q_RETURN_ARG(QVariantMap, snapshot), Q_ARG(QVariantList, payload),
            Q_ARG(QString, workingCad));
        const auto regions = snapshot.value(QStringLiteral("regions")).toList();
        if (!exported || !snapshot.value(QStringLiteral("valid")).toBool() ||
            regions.size() != previewRegionCount) {
            QMessageBox::warning(this, tr("扫掠分块"),
                tr("无法导出当前分块：%1").arg(snapshot.value(QStringLiteral("message")).toString()));
            return;
        }
        for (int i = 0; i < regions.size(); ++i) {
            const auto region = regions[i].toMap();
            const int owner = region.value(QStringLiteral("ownerVolumeId")).toInt();
            const int index = region.value(QStringLiteral("shapeIndex")).toInt();
            if (index <= 0 || !availableMainUiIds.contains(owner)) {
                QMessageBox::warning(this, tr("扫掠分块"), tr("分块 %1 的拓扑引用无效。").arg(i + 1));
                return;
            }
            previewRegionToBrepIndex.insert(i + 1, index);
            previewRegionToOwner.insert(i + 1, owner);
            partitionFaceIndices.insert(i + 1, region.value(QStringLiteral("faces")).toList());
            partitionEdgeIndices.insert(i + 1, region.value(QStringLiteral("edges")).toList());
            partitionOwnerToBrepIndices[owner].append(index);
        }
        for (const auto& binding : snapshot.value(QStringLiteral("faceBindings")).toList()) {
            const auto ids = binding.toList();
            directFaceBindings.append(qMakePair(ids.value(0).toInt(), ids.value(1).toInt()));
        }
        if (!parentScope.all) {
            mainSolidIndices.clear();
            for (int id : mainUiIds)
                mainSolidIndices += partitionOwnerToBrepIndices.value(id);
            std::sort(mainSolidIndices.begin(), mainSolidIndices.end());
        }
        emit logMessage(tr("[扫掠分块] 使用已预览的 %1 个分块。").arg(regions.size()));
    }
    auto partitionIndex = [](const QHash<int, QVariantList>& indices, int region, int local) {
        const auto found = indices.constFind(region);
        return found != indices.cend() && local > 0 && local <= found->size()
            ? found->at(local - 1).toInt() : 0;
    };

    QVector<SmeshRuntime::Request> requests;
    QVector<int> labels;
    // Parallel to requests: original Base_Geometry Volume id that owns this Sweep region.
    // For ordinary Sweep it is task.objectId; for manual partition Regions it is resolved
    // from Geometry's temporary OCC preview.  This lets a body-size rule remain meaningful
    // after manual partition without guessing temporary Region ids.
    QVector<int> requestOwnerVolumeIds;
    for (const SweepTask& task : activeTasks)
    {
        SmeshRuntime::Request req;
        req.brepPath = workingCad;
        req.layers = task.layers;
        req.sourceSize = task.sourceSize;
        req.quadrangleSource = task.quadrangleSource;
        req.tolerance = 1.0e-6;
        bool ok = true;
        int ownerVolumeId = task.objectId;
        if (partitioned)
        {
            ownerVolumeId = previewRegionToOwner.value(task.objectId);
            req.volumeShapeIndex = previewRegionToBrepIndex.value(task.objectId);
            req.sourceShapeIndex = partitionIndex(partitionFaceIndices, task.objectId, task.sourceFaceId);
            req.targetShapeIndex = partitionIndex(partitionFaceIndices, task.objectId, task.targetFaceId);
            ok = req.volumeShapeIndex > 0 && req.sourceShapeIndex > 0 && req.targetShapeIndex > 0;
        }
        else
        {
            req.volumeShapeIndex = topology.requireIndex(3, task.objectId);
            req.sourceShapeIndex = topology.requireIndex(2, task.sourceFaceId);
            req.targetShapeIndex = topology.requireIndex(2, task.targetFaceId);
            // All three entities are identified by persistent BREP indices.
            // Do not integrate mass/area or centre-of-mass solely for a fallback match.
            ok = req.volumeShapeIndex > 0 && req.sourceShapeIndex > 0 && req.targetShapeIndex > 0;
        }
        if (!ok)
        {
            QMessageBox::warning(this, tr("扫掠"), tr("无法读取对象 %1 的几何信息，请重新选择起始面和目标面。") .arg(task.objectId));
            return;
        }
        if (!mainUiIds.contains(ownerVolumeId)) {
            QMessageBox::warning(this, tr("网格作用范围"),
                tr("扫掠对象 %1 不在总 Mesh 的指定实体范围内。").arg(task.objectId));
            return;
        }
        requests.push_back(req);
        labels.push_back(task.objectId);
        requestOwnerVolumeIds.push_back(ownerVolumeId);
    }

    const double tetSize = qMax(1.0e-9, m_baseVolumeSize);
    const bool preferHex = m_strategy->currentData().toInt() == 1;

    // Boundary layer and Sweep are independent mesh controls.  Do not disable one
    // just because the other exists.  In the mixed SMESH path the Bridge applies
    // ViscousLayers2D on Sweep Source edges (side-wall layers carried by Prism_3D)
    // and ordinary 3D ViscousLayers on the remaining Tet solids.  No geometry
    // history or automatic repartitioning is required.
    SmeshRuntime::MixedBoundaryLayer mixedBoundaryLayer;
    {
        const auto cfg = MeshBoundaryLayerSettings::load();
        const bool belongsToPlan = cfg.planUuid.trimmed().isEmpty() || cfg.planUuid.trimmed() == m_planUuid;
        if (cfg.enabled && belongsToPlan)
        {
            if(cfg.limitToTargetVolumes && partitioned) {
                QMessageBox::information(this,tr("边界层"),tr("单侧边界层的目标域须对应原始 CAD 实体；当前存在额外分块，请先明确分块后的目标域。"));
                return;
            }
            QString blError;
            if (!MeshBoundaryLayerSettings::validate(cfg, &blError))
            {
                QMessageBox::warning(this, tr("边界层"), blError);
                return;
            }
            if (!preferHex)
            {
                QMessageBox::information(this, tr("边界层"),
                    tr("扫掠与边界层同时使用时，请选择“六面体优先”。\n\n"
                       "这样扫掠体的侧壁边界层会从起始面生成并随扫掠延伸，剩余区域仍使用普通 3D 边界层。"));
                return;
            }
            mixedBoundaryLayer.enabled = true;
            if (cfg.limitToTargetVolumes) {
                for (int id:MeshWorkerBase::parseIdSet(cfg.targetVolumeIds)) {
                    const int index=topology.requireIndex(3,id);
                    if (!index) {
                        QMessageBox::warning(this,tr("边界层"),tr("边界层目标域 %1 在 BREP 中没有对应实体。").arg(id));
                        return;
                    }
                    mixedBoundaryLayer.boundarySolidIndices.append(index);
                }
            }
            mixedBoundaryLayer.automaticWall = cfg.automaticWall;
            mixedBoundaryLayer.selectedWallsToIgnore = cfg.automaticWall;
            mixedBoundaryLayer.firstHeight = cfg.firstHeight;
            mixedBoundaryLayer.totalThickness = MeshBoundaryLayerSettings::totalThickness(cfg);
            mixedBoundaryLayer.layers = cfg.layers;
            mixedBoundaryLayer.stretchFactor = cfg.growthRate;
            // Keep -1 for Auto. SmeshRuntime::runMixed() will try the three
            // official SMESH extrusion methods in order and stop on the first
            // success. Explicit 0/1/2 selections still run exactly once.
            mixedBoundaryLayer.extrusionMethod = cfg.extrusionMethod;

            for (int faceId : MeshWorkerBase::parseIdSet(cfg.wallIds))
            {
                SmeshRuntime::ViscousWall wall;
                if (!partitioned)
                {
                    wall.shapeIndex = topology.requireIndex(2, faceId);
                    if (!wall.shapeIndex)
                    {
                        QMessageBox::warning(this, tr("边界层"), tr("面 %1 在 BREP 中无对应拓扑。").arg(faceId));
                        return;
                    }
                }
                mixedBoundaryLayer.walls.push_back(wall);
            }

            // Region-local picker IDs translate into this exact exported BREP.
            if (!cfg.partitionWallRefs.trimmed().isEmpty())
            {
                if (!partitioned || !bridge)
                {
                    QMessageBox::warning(this, tr("边界层"),
                                         tr("当前边界层引用了分块壁面，但扫掠分块已不存在或未生效。请重新选择边界层壁面。"));
                    return;
                }
                for (const QString& token : cfg.partitionWallRefs.split(QLatin1Char(','), Qt::SkipEmptyParts))
                {
                    const QStringList parts = token.trimmed().split(QLatin1Char(':'));
                    bool okRegion = false, okFace = false;
                    const int region = parts.value(0).toInt(&okRegion);
                    const int face = parts.value(1).toInt(&okFace);
                    if (!okRegion || !okFace || region <= 0 || face <= 0)
                    {
                        QMessageBox::warning(this, tr("边界层"), tr("分块壁面引用无效：%1").arg(token));
                        return;
                    }
                    QVariantMap info;
                    const bool got = QMetaObject::invokeMethod(
                        bridge, "externalPartitionFaceInfo", Qt::DirectConnection,
                        Q_RETURN_ARG(QVariantMap, info), Q_ARG(QVariantList, payload),
                        Q_ARG(int, region), Q_ARG(int, face));
                    if (!got || !info.value(QStringLiteral("valid")).toBool())
                    {
                        QMessageBox::warning(this, tr("边界层"),
                                             tr("无法读取分块 %1 / 面 %2，请重新选择该壁面。").arg(region).arg(face));
                        return;
                    }
                    if (!info.value(QStringLiteral("isExternal"), true).toBool())
                    {
                        QMessageBox::warning(this, tr("边界层"),
                                             tr("分块 %1 / 面 %2 是内部共享面，不能作为外壁边界层。").arg(region).arg(face));
                        return;
                    }
                    SmeshRuntime::ViscousWall wall;
                    wall.shapeIndex = partitionIndex(partitionFaceIndices, region, face);
                    if (wall.shapeIndex <= 0) {
                        QMessageBox::warning(this, tr("边界层"), tr("分块壁面拓扑引用无效，请重新选择。"));
                        return;
                    }
                    mixedBoundaryLayer.walls.push_back(wall);
                }
            }
            if (!mixedBoundaryLayer.automaticWall && mixedBoundaryLayer.walls.isEmpty())
            {
                QMessageBox::information(this, tr("边界层"), tr("手动边界层模式请至少选择一个壁面。"));
                return;
            }
            emit logMessage(tr("[边界层] 与扫掠同时生成：第一层=%1，层数=%2，增长率=%3，总厚度=%4。")
                            .arg(mixedBoundaryLayer.firstHeight, 0, 'g', 8)
                            .arg(mixedBoundaryLayer.layers)
                            .arg(mixedBoundaryLayer.stretchFactor, 0, 'g', 8)
                            .arg(mixedBoundaryLayer.totalThickness, 0, 'g', 8));
        }
    }

    QVector<SmeshRuntime::LocalSizeControl> localSizes;
    QVector<SmeshRuntime::EdgeSegmentsControl> edgeSegments;
    if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
    {
        auto belongs = [this](const auto& rule)
        {
            if (!rule.planUuid.trimmed().isEmpty()) return rule.planUuid.trimmed() == m_planUuid;
            if (!rule.ownerTaskUuid.trimmed().isEmpty()) return rule.ownerTaskUuid.trimmed() == m_planUuid;
            return rule.ownerTaskKind.isEmpty() || rule.ownerTaskKind == QStringLiteral("MeshRoot");
        };

        // A local body-size rule and Sweep are two independent concepts.  For a Sweep
        // body we do not send that rule back to NETGEN (the Bridge intentionally does
        // not remesh Sweep topology).  Instead, fold the same refinement factor into
        // Sweep's native controls: smaller source-face size + more longitudinal layers.
        // This is deterministic, keeps interfaces conformal, and avoids a second mesher
        // trying to modify cells that Sweep already owns.
        QVector<double> sweepBodyFactors(requests.size(), 1.0);
        QVector<double> sweepFaceFactors(requests.size(), 1.0);
        QSet<int> sweptPartitionRegions;
        for (int i = 0; i < labels.size(); ++i)
            if (partitioned) sweptPartitionRegions.insert(labels[i]);

        auto appendOriginalSize = [&](int dim, int id, double target) -> bool
        {
            SmeshRuntime::LocalSizeControl c;
            c.dimension = dim;
            if (partitioned) return false; // original CAD has a different BREP index space
            c.shapeIndex = topology.requireIndex(dim, id);
            if (c.shapeIndex <= 0) return false;
            c.targetSize = target;
            localSizes.push_back(c);
            return true;
        };

        auto appendPartitionRegionSize = [&](int regionOrdinal, double target) -> bool
        {
            SmeshRuntime::LocalSizeControl c;
            c.dimension = 3;
            c.shapeIndex = previewRegionToBrepIndex.value(regionOrdinal);
            if (c.shapeIndex <= 0) return false;
            c.targetSize = target;
            localSizes.push_back(c);
            return true;
        };
        auto parsePartitionRefs = [](const QString& text)
        {
            QVector<QPair<int, int>> refs;
            QSet<QString> seen;
            for (const QString& raw : text.split(QLatin1Char(','), Qt::SkipEmptyParts))
            {
                const QStringList p = raw.trimmed().split(QLatin1Char(':'));
                if (p.size() != 2) continue;
                bool okR = false, okL = false;
                const int region = p[0].toInt(&okR), local = p[1].toInt(&okL);
                if (!okR || !okL || region <= 0 || local <= 0) continue;
                const QString key = QStringLiteral("%1:%2").arg(region).arg(local);
                if (seen.contains(key)) continue;
                seen.insert(key);
                refs.push_back(qMakePair(region, local));
            }
            return refs;
        };

        int foldedBodyRuleCount = 0;
        int foldedFaceRuleCount = 0;
        int skippedOriginalFaceEdgeAfterPartition = 0;
        int skippedSweepPartitionFaceRules = 0;
        int skippedSweepPartitionEdgeRules = 0;
        int appliedPartitionFaceRules = 0;
        int appliedPartitionEdgeRules = 0;
        int unresolvedPartitionOwners = 0;

        // Body size: on Sweep bodies, interpret the factor relative to that Sweep's
        // current source size/layer count.  On ordinary Tet bodies it stays relative
        // to the base Tet size.  For a manually partitioned original body, apply the
        // same rule to every child Region: Sweep children are folded into Sweep, while
        // non-Sweep children are passed to NETGEN by their exported topology indices.
        QSet<int> customTetVolumeIds;
        if (!localDiagnostic)
            for (const auto& task : MeshSmeshWorkflowState::tetTasksForPlan(m_planUuid))
                if (task.targetSize > 0.0 && std::isfinite(task.targetSize))
                    for (int uiId : task.volumeUiIds) customTetVolumeIds.insert(uiId);
        for (const auto& r : meshSvc->volumeControlRules())
        {
            if (!belongs(r)) continue;
            if (!(r.localSizeFactor > 0.0) || !std::isfinite(r.localSizeFactor))
            {
                QMessageBox::warning(this, tr("体尺寸"), tr("体尺寸比例无效，请重新设置。"));
                return;
            }
            const double factor = qBound(0.01, r.localSizeFactor, 1.0);
            const double tetTarget = qMax(1.0e-9, tetSize * factor);

            for (int id : MeshWorkerBase::parseIdSet(r.volumeIds))
            {
                // Explicit Tet-node size takes precedence over the root size rule.
                if (customTetVolumeIds.contains(id)) continue;
                bool hitSweep = false;
                for (int i = 0; i < requestOwnerVolumeIds.size(); ++i)
                {
                    if (requestOwnerVolumeIds[i] != id) continue;
                    sweepBodyFactors[i] = qMin(sweepBodyFactors[i], factor);
                    hitSweep = true;
                }
                if (hitSweep) ++foldedBodyRuleCount;

                if (!partitioned)
                {
                    if (!hitSweep && !appendOriginalSize(3, id, tetTarget))
                    {
                        QMessageBox::warning(this, tr("体尺寸"), tr("无法读取体 %1 的几何信息，请重新选择该体。").arg(id));
                        return;
                    }
                    continue;
                }

                // Manual partition uses temporary Region ids.  Resolve every Region's
                // original owner through GeometryWorkbench and only send NETGEN rules
                // for sibling Regions not already owned by Sweep.
                bool foundOwner = false;
                for (int region = 1; region <= previewRegionCount; ++region)
                {
                    if (previewRegionToOwner.value(region) != id) continue;
                    foundOwner = true;
                    if (sweptPartitionRegions.contains(region)) continue;
                    if (!appendPartitionRegionSize(region, tetTarget))
                    {
                        QMessageBox::warning(this, tr("体尺寸"),
                                             tr("无法读取分块 %1 的几何信息，体尺寸规则无法应用。").arg(region));
                        return;
                    }
                }
                if (!foundOwner)
                    ++unresolvedPartitionOwners;
            }
        }

        // Face size: original CAD Face ids remain valid only before manual partition.
        // Once a partition exists, users can directly select Region:Face.  We do not
        // reconstruct Boolean history.  Sweep Source/Target faces fold into Sweep's
        // transverse source size; Sweep side faces are owned by Sweep and are skipped.
        for (const auto& r : meshSvc->faceControlRules())
        {
            if (!belongs(r)) continue;
            if (!MeshFaceSizePolicy::valid(r.localSizeFactor))
            {
                QMessageBox::warning(this, tr("面尺寸"), tr("面目标尺寸无效，请重新设置。"));
                return;
            }
            const double rawTarget = MeshFaceSizePolicy::target(r.localSizeFactor, tetSize);
            if (!(tetSize > 0.0) || !std::isfinite(tetSize) ||
                !(rawTarget > 0.0) || !std::isfinite(rawTarget)) {
                QMessageBox::warning(this, tr("面尺寸"), tr("当前 Tet 基础尺寸或面目标尺寸无效。"));
                return;
            }
            const double factor = qBound(0.01, rawTarget / tetSize, 1.0);
            const double tetTarget = qMax(1.0e-9, tetSize * factor);
            // Mixed Sweep's existing native size-factor range is [0.01,1].
            // Never pretend an absolute target below that supported range was met.
            if (MeshFaceSizePolicy::absolute(r.localSizeFactor) && rawTarget < tetSize * 0.01) {
                QMessageBox::warning(this, tr("面尺寸"),
                    tr("当前混合扫掠仅支持面目标尺寸不小于 Tet 基础尺寸的 1%。当前目标为 %1，最低可用为 %2。")
                        .arg(rawTarget, 0, 'g', 10).arg(tetSize * 0.01, 0, 'g', 10));
                return;
            }

            for (int id : MeshWorkerBase::parseIdSet(r.faceIds))
            {
                if (partitioned)
                {
                    ++skippedOriginalFaceEdgeAfterPartition;
                    continue;
                }
                bool folded = false;
                for (int i = 0; i < activeTasks.size() && i < sweepFaceFactors.size(); ++i)
                {
                    if (activeTasks[i].sourceFaceId != id && activeTasks[i].targetFaceId != id) continue;
                    sweepFaceFactors[i] = qMin(sweepFaceFactors[i], factor);
                    folded = true;
                }
                if (folded)
                {
                    ++foldedFaceRuleCount;
                    continue;
                }
                if (!appendOriginalSize(2, id, tetTarget))
                {
                    QMessageBox::warning(this, tr("面尺寸"), tr("无法读取面 %1 的几何信息，请重新选择该面。").arg(id));
                    return;
                }
            }

            if (!partitioned || r.partitionFaceRefs.trimmed().isEmpty()) continue;
            for (const auto& ref : parsePartitionRefs(r.partitionFaceRefs))
            {
                const int region = ref.first, face = ref.second;
                int sweepIndex = -1;
                for (int i = 0; i < activeTasks.size(); ++i)
                    if (activeTasks[i].partitionRegion && activeTasks[i].objectId == region)
                    { sweepIndex = i; break; }
                if (sweepIndex >= 0)
                {
                    if (activeTasks[sweepIndex].sourceFaceId == face || activeTasks[sweepIndex].targetFaceId == face)
                    {
                        if (sweepIndex < sweepFaceFactors.size())
                            sweepFaceFactors[sweepIndex] = qMin(sweepFaceFactors[sweepIndex], factor);
                        ++foldedFaceRuleCount;
                    }
                    else
                    {
                        ++skippedSweepPartitionFaceRules;
                    }
                    continue;
                }

                SmeshRuntime::LocalSizeControl c;
                c.dimension = 2;
                c.shapeIndex = partitionIndex(partitionFaceIndices, region, face);
                if (c.shapeIndex <= 0) {
                    QMessageBox::warning(this, tr("面尺寸"), tr("分块面拓扑引用无效，请重新选择。"));
                    return;
                }
                c.targetSize = tetTarget;
                localSizes.push_back(c);
                ++appliedPartitionFaceRules;
            }
        }

        for (const auto& r : meshSvc->edgeControlRules())
        {
            if (!belongs(r)) continue;
            for (int id : MeshWorkerBase::parseIdSet(r.edgeIds))
            {
                if (partitioned)
                {
                    ++skippedOriginalFaceEdgeAfterPartition;
                    continue;
                }
                SmeshRuntime::EdgeSegmentsControl c;
                c.shapeIndex = topology.requireIndex(1, id);
                if (!c.shapeIndex)
                {
                    QMessageBox::warning(this, tr("边尺寸"), tr("边 %1 在 BREP 中无对应拓扑，请重新生成几何。").arg(id));
                    return;
                }
                c.divisions = qMax(1, r.divisions);
                c.bias = (std::isfinite(r.bias) && r.bias > 0.0) ? r.bias : 1.0;
                edgeSegments.push_back(c);
            }

            if (!partitioned || r.partitionEdgeRefs.trimmed().isEmpty()) continue;
            for (const auto& ref : parsePartitionRefs(r.partitionEdgeRefs))
            {
                const int region = ref.first, edge = ref.second;
                // Sweep owns all edges of its Region: cap boundary edges come from the
                // Source/Target surface mesher and longitudinal edges are the layer count.
                // Do not attach a second NumberOfSegments to the same Sweep topology.
                if (sweptPartitionRegions.contains(region))
                {
                    ++skippedSweepPartitionEdgeRules;
                    continue;
                }
                SmeshRuntime::EdgeSegmentsControl c;
                c.shapeIndex = partitionIndex(partitionEdgeIndices, region, edge);
                if (c.shapeIndex <= 0) {
                    QMessageBox::warning(this, tr("边尺寸"), tr("分块边拓扑引用无效，请重新选择。"));
                    return;
                }
                c.divisions = qMax(1, r.divisions);
                c.bias = (std::isfinite(r.bias) && r.bias > 0.0) ? r.bias : 1.0;
                edgeSegments.push_back(c);
                ++appliedPartitionEdgeRules;
            }
        }

        // Apply folded factors exactly once, so duplicate/overlapping rules take the
        // finest requested factor instead of multiplying repeatedly.
        int refinedSweepCount = 0;
        for (int i = 0; i < requests.size(); ++i)
        {
            const double bodyFactor = sweepBodyFactors.value(i, 1.0);
            const double faceFactor = sweepFaceFactors.value(i, 1.0);
            const double transverseFactor = qMin(bodyFactor, faceFactor);
            bool changed = false;
            if (transverseFactor < 1.0 - 1.0e-12)
            {
                requests[i].sourceSize = qMax(1.0e-9, requests[i].sourceSize * transverseFactor);
                changed = true;
            }
            if (bodyFactor < 1.0 - 1.0e-12)
            {
                requests[i].layers = qMax(requests[i].layers,
                                          int(std::ceil(double(requests[i].layers) / bodyFactor)));
                changed = true;
            }
            if (changed)
            {
                ++refinedSweepCount;
                emit logMessage(tr("[尺寸控制] 扫掠对象 %1 已叠加细化：横向尺寸=%2，纵向层数=%3。")
                                .arg(labels.value(i))
                                .arg(requests[i].sourceSize, 0, 'g', 8)
                                .arg(requests[i].layers));
            }
        }

        // Strict Sweep can still use rules already folded into Sweep itself.  Only
        // residual NETGEN face/body/edge controls keep the old strict-mode restriction.
        if (!preferHex && (!localSizes.isEmpty() || !edgeSegments.isEmpty()))
        {
            QMessageBox::information(this, tr("尺寸控制"),
                tr("“严格扫掠”可以叠加扫掠体的体尺寸（以及起始面/目标面尺寸），"
                   "但不能同时给剩余 Tet 区使用普通体/面/边尺寸。\n\n"
                   "请改用“六面体优先”，或删除剩余区域的尺寸控制。"));
            return;
        }

        if (skippedOriginalFaceEdgeAfterPartition > 0)
            emit logMessage(tr("[尺寸控制][提示] 手动分块后已跳过 %1 个原始 CAD 面/边 ID；"
                               "分块后的局部尺寸请直接选择“分块面/分块边”。")
                            .arg(skippedOriginalFaceEdgeAfterPartition));
        if (appliedPartitionFaceRules > 0 || appliedPartitionEdgeRules > 0)
            emit logMessage(tr("[尺寸控制] 已加入分块局部尺寸请求：面=%1，边=%2。")
                            .arg(appliedPartitionFaceRules).arg(appliedPartitionEdgeRules));
        if (skippedSweepPartitionFaceRules > 0 || skippedSweepPartitionEdgeRules > 0)
            emit logMessage(tr("[尺寸控制][提示] Sweep 自身拓扑不重复挂局部算法：跳过扫掠侧壁面=%1、扫掠边=%2；"
                               "起始/目标面尺寸会折算到 Sweep 横向尺寸。")
                            .arg(skippedSweepPartitionFaceRules).arg(skippedSweepPartitionEdgeRules));
        if (unresolvedPartitionOwners > 0)
            emit logMessage(tr("[尺寸控制][警告] 有 %1 个体尺寸规则未能找到对应分块归属，请重新预览分块后再生成。")
                            .arg(unresolvedPartitionOwners));

        if (refinedSweepCount > 0 || !localSizes.isEmpty() || !edgeSegments.isEmpty())
            emit logMessage(tr("[尺寸控制] 本次生成：%1 个扫掠区域已叠加细化（命中体尺寸 %2 项、起始/目标面尺寸 %3 项）；普通 Tet 区应用 %4 个面/体尺寸、%5 个边分段。")
                            .arg(refinedSweepCount).arg(foldedBodyRuleCount).arg(foldedFaceRuleCount)
                            .arg(localSizes.size()).arg(edgeSegments.size()));
    }
    if (localDiagnostic && (!localSizes.isEmpty() || !edgeSegments.isEmpty()))
    {
        // Keep local controls in the request. The Bridge resolves them only against
        // the diagnostic CAD subset and skips topology references outside that subset.
        // This lets directly affected Tet neighbours retain their size rules without
        // dragging remote controls back into the local calculation.
        emit logMessage(tr("[快速检查] 仅应用落在当前受影响邻域内的体/面/边尺寸控制；远处控制自动跳过。"));
    }



    QJsonObject geometryBindings{{"solids", geometry->entityBindings(3)}, {"faces", geometry->entityBindings(2)}};
    if (partitioned) {
        QJsonObject owned;
        for (auto it = partitionOwnerToBrepIndices.constBegin();
             it != partitionOwnerToBrepIndices.constEnd(); ++it) {
            if (!mainUiIds.contains(it.key())) continue;
            QJsonArray ids;
            for (int nativeIndex : it.value()) ids.append(nativeIndex);
            owned.insert(QString::number(it.key()), ids);
        }
        geometryBindings["solid_region_ids"] = owned;
    }
    if (!partitioned)
    {
        QJsonArray boundSolids;
        for (const auto& value : geometryBindings.value("solids").toArray())
        {
            auto solid = value.toObject();
            const int index = topology.requireIndex(3, solid.value("id").toInt());
            if (index > 0) solid.insert(QStringLiteral("brep_index"), index);
            boundSolids.append(solid);
        }
        geometryBindings.insert(QStringLiteral("solids"), boundSolids);
        // The bridge writes original BREP Solid indices into the VTK matype
        // array, not CAD UI IDs (which may have a different ordering).
        geometryBindings.insert("solid_region_numbering","brep");
        QJsonArray boundFaces;
        for (const auto& value : geometryBindings.value("faces").toArray())
        {
            QJsonObject face = value.toObject();
            const int uiId = face.value("id").toInt();
            const int index = topology.requireIndex(2, uiId);
            if (index > 0)
            {
                face.insert(QStringLiteral("brep_index"), index);
                directFaceBindings.push_back(qMakePair(index, uiId));
            }
            boundFaces.append(face);
        }
        geometryBindings.insert(QStringLiteral("faces"), boundFaces);
    }
    QVector<int> selectedTetShapeIndices;
    QVector<SmeshRuntime::ScopedNetgenControl> tetNetgenControls;
    QSet<int> sweptTetDomains;
    for(const auto& task:activeTasks)if(!task.partitionRegion && task.objectId>0)sweptTetDomains.insert(task.objectId);
    // The current call always has at least one configured Sweep.  In manual
    // Partition mode the Sweep IDs are temporary Region ordinals, so there may
    // be no original CAD IDs in sweptTetDomains.  Do not reject an empty Tet
    // node just because of this difference in ID spaces.
    const auto tetAssignments=MeshSmeshWorkflowState::resolveTetTasks(
        MeshSmeshWorkflowState::tetTasksForPlan(m_planUuid), mainUiIds,
        sweptTetDomains, !activeTasks.isEmpty());
    if(!localDiagnostic && !tetAssignments.error.isEmpty()) {
        QMessageBox::warning(this,tr("SubMesh 作用域"),tetAssignments.error);return;
    }
    // New SMESH workflow: only mesh explicitly selected Sweep and Tet solids.
    // Existing projects without this flag retain their old auto-fill semantics.
    bool restrictTet = !localDiagnostic &&
        MeshSmeshWorkflowState::explicitRegionSelection(m_planUuid);
    if (!localDiagnostic)
    {
        const auto& tetTasks = tetAssignments.tasks;
        if (!tetTasks.isEmpty())
        {
            restrictTet = true;
            QSet<int> occupied;
            for (const auto& task : tetTasks)
                for (int uiId : task.volumeUiIds)
                {
                    if (occupied.contains(uiId))
                    {
                        QMessageBox::warning(this, tr("四面体操作"),
                            tr("体 %1 被多个四面体节点重复占用。").arg(uiId));
                        return;
                    }
                    occupied.insert(uiId);
                    if (!mainUiIds.contains(uiId)) {
                        QMessageBox::warning(this, tr("四面体操作"),
                            tr("实体 %1 不属于总 Mesh 的指定范围。").arg(uiId));
                        return;
                    }
                    QVector<int> indices;
                    if (partitioned) indices = partitionOwnerToBrepIndices.value(uiId);
                    else indices.push_back(topology.requireIndex(3, uiId));
                    if (indices.isEmpty()) {
                        QMessageBox::warning(this, tr("四面体操作"),
                            tr("实体 %1 缺少有效的分块映射。").arg(uiId));
                        return;
                    }
                    bool assignedAny = false;
                    for (int index : indices) {
                        if (index <= 0) {
                            QMessageBox::warning(this, tr("四面体操作"),
                                tr("实体 %1 缺少有效的 BREP 映射。").arg(uiId));
                            return;
                        }
                        // A manually split body can contain both a Sweep Region
                        // and other Regions requiring Tet, without overlap.
                        if (partitioned && std::any_of(requests.cbegin(), requests.cend(),
                                [index](const auto& req) { return req.volumeShapeIndex == index; }))
                            continue;
                        assignedAny = true;
                        selectedTetShapeIndices.push_back(index);
                        SmeshRuntime::ScopedNetgenControl options;
                        options.solidShapeIndex=index;options.fineness=task.fineness;
                        options.surfaceCurvature=task.surfaceCurvature;options.optimize=task.optimize;
                        options.chordalErrorEnabled=task.sizingScope==1?task.chordalErrorEnabled:-1;
                        options.chordalError=task.chordalError;
                        options.automaticMinSize=task.automaticMinSize;options.manualMinSize=task.manualMinSize;
                        options.growthRate=task.growthRate;options.nbSegPerEdge=task.nbSegPerEdge;options.nbSegPerRadius=task.nbSegPerRadius;
                        tetNetgenControls.push_back(options);
                        if (task.targetSize > 0.0 && std::isfinite(task.targetSize)) {
                            SmeshRuntime::LocalSizeControl control;
                            control.dimension = 3;
                            control.shapeIndex = index;
                            control.targetSize = task.targetSize;
                            // A positive BREP index is the authoritative target for
                            // this local size, including temporary split Regions.
                            localSizes.push_back(control);
                        }
                    }
                    if (!assignedAny) {
                        QMessageBox::warning(this, tr("四面体操作"),
                            tr("实体 %1 已全部分配扫掠，没有剩余四面体区域。").arg(uiId));
                        return;
                    }
                }
            emit logMessage(tr("[SMESH] 扫掠体 %1 个，四面体操作指定 %2 个体；未分配体不会自动补齐。"
                               "当前仍为单次整体计算，跨点击增量复用需要独立计算会话。")
                            .arg(requests.size()).arg(selectedTetShapeIndices.size()));
        }
    }
    // Compose the default Tet region with explicit Tet nodes using the same
    // rules as pure Tet: child overrides, and swept solids are excluded.
    if (!localDiagnostic)
    {
        const auto scope = MeshSmeshWorkflowState::defaultTetScopeForPlan(m_planUuid);
        QSet<int> knownUiIds;
        for (const auto& value : geometryBindings.value(QStringLiteral("solids")).toArray()) {
            const int id = value.toObject().value(QStringLiteral("id")).toInt();
            if (id > 0) knownUiIds.insert(id);
        }
        QSet<int> ownedUiIds;
        for (const auto& task : activeTasks)
            if (!task.partitionRegion && task.objectId > 0) ownedUiIds.insert(task.objectId);
        for (const auto& task : tetAssignments.tasks)
            for (int id : task.volumeUiIds) ownedUiIds.insert(id);
        QSet<int> rootUiIds;
        if (scope.all) rootUiIds = mainUiIds;
        else for (int id : scope.volumeUiIds) {
            if (!knownUiIds.contains(id) || !mainUiIds.contains(id)) {
                QMessageBox::warning(this, tr("四面体作用域"),
                    tr("默认四面体区域的实体 %1 不属于总 Mesh 范围。").arg(id));
                return;
            }
            rootUiIds.insert(id);
        }
        // In a manually split body only the specific swept Region is occupied;
        // a different Tet Region of the same original body stays available.
        if (!partitioned)
            for (int id : ownedUiIds) rootUiIds.remove(id);
        QSet<int> usedShapeIndices;
        for (int id : selectedTetShapeIndices) usedShapeIndices.insert(id);
        QSet<int> sweptIndices;
        for (const auto& req : requests) sweptIndices.insert(req.volumeShapeIndex);
        for (int id : rootUiIds) {
            QVector<int> indices;
            if (partitioned) indices = partitionOwnerToBrepIndices.value(id);
            else indices.push_back(topology.requireIndex(3, id));
            for (int index : indices) {
                if (index <= 0) {
                    QMessageBox::warning(this, tr("四面体作用域"),
                        tr("实体 %1 缺少 BREP 形状映射。").arg(id));
                    return;
                }
                if (!sweptIndices.contains(index) && !usedShapeIndices.contains(index)) {
                    selectedTetShapeIndices.push_back(index);
                    usedShapeIndices.insert(index);
                }
            }
        }
        // Explicit selection means the shape set is exactly root + children.
        restrictTet = true;
    }
    // A configured subset may be meshed for inspection, but must not replace
    // an authoritative all-domain grid or become solver input.
    bool partialConfiguredMesh = false;
    if (!localDiagnostic && restrictTet)
    {
        QSet<int> targetIndices;
        if (partitioned) {
            for (int id : mainUiIds)
                for (int index : partitionOwnerToBrepIndices.value(id)) targetIndices.insert(index);
        } else {
            for (int id : mainUiIds) targetIndices.insert(topology.requireIndex(3, id));
        }
        QSet<int> computedIndices;
        for (const auto& req : requests) computedIndices.insert(req.volumeShapeIndex);
        for (int index : selectedTetShapeIndices) computedIndices.insert(index);
        partialConfiguredMesh = !targetIndices.isEmpty() && computedIndices != targetIndices;
        if (partialConfiguredMesh)
            emit logMessage(tr("[网格] 已配置 %1/%2 个主几何实体，结果仅用于局部预览。")
                .arg(computedIndices.size()).arg(targetIndices.size()));
    }
    if(!preferHex && !tetNetgenControls.isEmpty()) {
        QMessageBox::information(this,tr("SubMesh 参数"),
            tr("严格扫掠路径尚不支持剩余四面体的独立 SubMesh 参数。请明确选择“六面体优先”，参数不会被忽略。"));return;
    }
    if (!parentScope.all)
        emit logMessage(tr("[网格] 总 Mesh 主几何：指定 %1 个原始实体，计算使用 %2 个 BREP 实体。")
            .arg(mainUiIds.size()).arg(mainSolidIndices.size()));
    emit logMessage(localDiagnostic
        ? tr("[快速检查] 临时计算 %1 个扫掠区域及其直接相关区域；不会替换正式网格。").arg(requests.size())
        : (restrictTet
            ? tr("[网格] 开始生成：扫掠 %1 个区域，四面体 %2 个区域。")
                .arg(requests.size()).arg(selectedTetShapeIndices.size())
            : tr("[扫掠] 生成 %1 个扫掠区域，其他区域使用基础四面体，目标尺寸 %2。")
                .arg(requests.size()).arg(tetSize, 0, 'g', 8)));
    emit sigLoadingStart(localDiagnostic ? tr("正在快速检查受影响区域...") : tr("正在生成网格..."));
    // After this point the asynchronous worker owns the directory lifetime.
    // On successful full import/save it is purged by the queued completion
    // callback; other completed runs are cleaned by the session-cache policy.
    output->setAutoRemove(false);
    m_thread = QThread::create([this, requests, labels, workDir, tetSize, preferHex, localSizes, edgeSegments,
                                 mixedBoundaryLayer, localDiagnostic, partialConfiguredMesh,
                                 geometryBindings, directFaceBindings,
                                 selectedTetShapeIndices, restrictTet,tetNetgenControls,mainSolidIndices]()
    {
        auto progress = [this](const QString& text)
        {
            if (text == QStringLiteral("SWEEP_PREVIEW_READY")) return;
            QMetaObject::invokeMethod(this, [this, text]() { emit logMessage(QStringLiteral("[网格计算] ") + text); }, Qt::QueuedConnection);
        };
        const SmeshRuntime::Result result = SmeshRuntime::runMixed(requests, labels, workDir, tetSize, localDiagnostic, progress, preferHex,
                                                          localSizes, edgeSegments, mixedBoundaryLayer, directFaceBindings,
                                                          selectedTetShapeIndices, restrictTet,tetNetgenControls,mainSolidIndices);
        MeshModuleController::PreparedGeneratedMesh prepared;
        if (result.ok && !localDiagnostic && !partialConfiguredMesh) {
            QMetaObject::invokeMethod(this, [this]() {
                emit logMessage(tr("[网格] 区域划分完成，正在准备网格显示..."));
            }, Qt::QueuedConnection);
            prepared = MeshModuleController::prepareGeneratedVtkMesh(result.vtkPath);
        }
        QMetaObject::invokeMethod(this, [this, result, prepared, localDiagnostic, partialConfiguredMesh,
                                         geometryBindings, workDir]()
        {
            bool success = result.ok;
            bool persistedFullMesh = false;
            QString message = result.message;
            if (!success)
            {
                const auto explanation = SmeshFailureExplanation::describe(message, geometryBindings.value("solids").toArray());
                if (!explanation.isEmpty()) message = explanation + QLatin1Char('\n') + message;
            }
            if (success)
            {
                auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>();
                if (localDiagnostic || partialConfiguredMesh)
                {
                    bool shown = false;
                    if (meshService)
                    {
                        if (auto* obj = dynamic_cast<QObject*>(meshService))
                            shown = QMetaObject::invokeMethod(obj, "showLocalTrialMesh", Qt::DirectConnection, Q_ARG(QString, result.vtkPath));
                    }
                    if (!shown)
                    {
                        success = false;
                        message += tr("\n局部网格已生成，但临时预览显示失败。");
                    }
                }
                else
                {
                    if (meshService)
                    {
                        if (auto* obj = dynamic_cast<QObject*>(meshService))
                            QMetaObject::invokeMethod(obj, "prepareMeshResultForPlan", Qt::DirectConnection, Q_ARG(QString, m_planUuid));
                    }
                    QString error;
                    auto* controller = dynamic_cast<MeshModuleController*>(meshService);
                    if (!controller || !controller->importPreparedGeneratedVtkMesh(
                            result.vtkPath, prepared, &error))
                    {
                        success = false;
                        message += tr("\n网格已生成，但导入显示失败：%1").arg(error);
                    }
                    else {
                        if (auto* controller = dynamic_cast<MeshModuleController*>(meshService)) controller->setGeneratedGeometryBindings(geometryBindings);
                        persistedFullMesh = meshService->saveProject();
                        if (!persistedFullMesh) {
                            message += tr("\n网格已显示，但自动保存工程失败。请检查工程目录写权限。");
                            emit logMessage(tr("[WARN][网格] 自动保存失败，请检查工程目录写权限并手动保存。"));
                        }
                    }
                }
            }
            // The authoritative grid was imported AND persisted.  The SMESH
            // input BREP / STEP / VTK intermediates are now disposable; clean
            // only this completed sweep directory away from the GUI thread.
            // Failed and local-trial runs retain their diagnostics until the
            // next safe session-cache purge.
            if (success && persistedFullMesh && !localDiagnostic && !partialConfiguredMesh) {
                QThreadPool::globalInstance()->start([workDir]() {
                    const QFileInfo info(workDir);
                    if (info.isDir() && !info.isSymLink() &&
                        info.fileName().startsWith(QStringLiteral("smeshSweep-")))
                        QDir(info.absoluteFilePath()).removeRecursively();
                });
            }
            emit logMessage(QStringLiteral("[网格诊断] ") + result.message);
            if (!success)
                emit logMessage(QStringLiteral("[ERROR][网格] ") + message);
            else if (localDiagnostic || partialConfiguredMesh)
                emit logMessage(tr("[网格] 局部试划分完成，结果仅用于预览。"));
            emit sigLoadingStop(success, success
                ? (localDiagnostic ? tr("快速检查完成") : partialConfiguredMesh ? tr("局部网格预览完成") : tr("网格生成完成"))
                : (localDiagnostic ? tr("快速检查失败") : partialConfiguredMesh ? tr("局部网格预览失败") : tr("网格生成失败")));
            // A successful result is reflected by the mesh view, status bar
            // and the completion log. No blocking success dialog.
            if (!success)
            {
                QMessageBox::warning(this, localDiagnostic ? tr("快速检查") : tr("生成网格"),
                                     localDiagnostic
                                         ? tr("局部检查失败。详细信息可在输出窗口查看。")
                                         : tr("网格生成失败。请检查扫掠对象、起始面/目标面和网格尺寸设置。详细信息可在输出窗口查看。"));
            }
        }, Qt::QueuedConnection);
    });
    QThread* thread = m_thread;
    connect(thread, &QThread::finished, this, [this, thread]()
    {
        if (m_thread == thread) m_thread = nullptr;
        thread->deleteLater();
    });
    thread->start();
}
