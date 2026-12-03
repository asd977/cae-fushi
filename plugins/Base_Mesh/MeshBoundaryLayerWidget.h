#pragma once

#include "MeshCompactDoubleSpinBox.h"
#include <BasePage.h>
#include <ServiceRegistry.h>
#include <services/PreProcessingService.h>
#include <services/MeshModuleControllerService.h>

#include "MeshBoundaryLayerConfig.h"
#include "core/MeshControlSelectionPresentation.h"
#include "core/MeshSettingsUi.h"
#include "core/MeshSmeshWorkflowState.h"
#include "core/MeshLengthUnit.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QMessageBox>
#include <QMetaObject>
#include <QPushButton>
#include <QRadioButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <vtkUnstructuredGrid.h>

#include <algorithm>
#include <cmath>

// Header-only: keep the existing Base_Mesh build layout unchanged.
// Boundary-layer settings are mesh controls: edits are persisted immediately;
// no separate "Apply" step is required.
class MeshBoundaryLayerWidget final : public BasePage
{
public:
    explicit MeshBoundaryLayerWidget(QWidget* parent = nullptr)
        : BasePage("MeshBoundaryLayerWidget")
    {
        Q_UNUSED(parent);
        buildUi();
        loadToUi();
        updateModeText();
        updateTotalThickness();
        updateWallSummary();
        updateStatusSummary();


    }

    ~MeshBoundaryLayerWidget() override
    {
        beforeUnload();
    }

    void setOwnerPlan(const QString& planUuid, const QString& planName)
    {
        m_planUuid = planUuid.trimmed();
        m_planName = planName.trimmed();
        const auto current = MeshBoundaryLayerSettings::load();
        if (current.planUuid.isEmpty() && !m_planUuid.isEmpty())
        {
            auto migrated = current;
            migrated.planUuid = m_planUuid;
            MeshBoundaryLayerSettings::save(migrated);
        }
    }

    void beforeLoad() override
    {
        if (hasCurrentMesh()) m_meshInvalidatedByEdit = false;
        // Wall/edge selection is CAD-based. Existing mesh data is preserved but
        // hidden by default so surface triangles cannot interfere with CAD picking.
        // Users can explicitly enable a non-pickable reference mesh if needed.
        m_selectionPresentation.enter();
        loadToUi();
        updateModeText();
        updateTotalThickness();
        updateWallSummary();
        updateStatusSummary();


        syncSelectedHighlight();
        MeshSettingsUi::simplify(this);

        if (m_enable->isChecked() && m_manualBoundary->isChecked())
            QTimer::singleShot(0, this, [this]() { beginViewportPick(false); });
    }

    void beforeUnload() override
    {
        stopViewportPick();
        finishPartitionWallPick();
        clearHighlight();
        m_selectionPresentation.leave();
    }

protected:
    bool event(QEvent* ev) override
    {
        // GeometryWorkbench uses this small event bridge so Base_Mesh does not
        // take a compile-time dependency on the geometry plugin picker classes.
        if (ev && ev->type() == static_cast<QEvent::Type>(QEvent::User + 421))
        {
            const int dim = property("_geometryExternalPickDim").toInt();
            const int id = property("_geometryExternalPickId").toInt();
            const bool isPartitionFace = property("_geometryExternalPickIsPartitionFace").toBool();
            const int regionOrdinal = property("_geometryExternalPickRegionOrdinal").toInt();
            const bool append = property("_geometryExternalPickAppend").toBool();

            if (m_partitionPickStage == PickPartitionFace && isPartitionFace &&
                dim == 2 && id > 0 && regionOrdinal > 0)
            {
                QVariantMap info;
                QObject* bridge = geometryBridgeObject();
                const bool got = bridge && QMetaObject::invokeMethod(
                    bridge, "externalPartitionFaceInfo", Qt::DirectConnection,
                    Q_RETURN_ARG(QVariantMap, info), Q_ARG(QVariantList, partitionPlanes()),
                    Q_ARG(int, regionOrdinal), Q_ARG(int, id));
                if (!got || !info.value(QStringLiteral("valid")).toBool())
                {
                    finishPartitionWallPick();
                    QMessageBox::information(this, tr("边界层"), tr("无法读取所选分块壁面，请重新选择。"));
                    return true;
                }
                if (!info.value(QStringLiteral("isExternal"), true).toBool())
                {
                    finishPartitionWallPick();

                    if (append) beginPartitionWallPick();
                    return true;
                }
                togglePartitionWallRef(regionOrdinal, id);
                finishPartitionWallPick();
                if (append)
                    beginPartitionWallPick();
                else
                    syncSelectedHighlight();
                return true;
            }

            const bool selectable = m_manualBoundary->isChecked() ||
                                    (selectedDimension() == 3 && m_autoBoundary->isChecked());
            if (m_partitionPickStage == PickPartitionNone && dim == currentEntityDimension() && id > 0 &&
                m_enable->isChecked() && selectable)
            {
                togglePickedEntity(id);
            }
            return true;
        }
        return BasePage::event(ev);
    }

private:
    void buildUi()
    {
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(14, 12, 14, 12);
        outer->setSpacing(10);

        auto* titleRow = new QHBoxLayout();
        auto* title = new QLabel(tr("边界层"), this);
        QFont tf = title->font();
        tf.setBold(true);
        tf.setPointSize(tf.pointSize() + 2);
        title->setFont(tf);
        titleRow->addWidget(title);
        titleRow->addStretch(1);
        m_enable = new QCheckBox(tr("启用"), this);
        titleRow->addWidget(m_enable);
        outer->addLayout(titleRow);
        outer->addWidget(m_selectionPresentation.createViewSelector(this));

        m_referenceMesh = new QCheckBox(tr("显示上次网格（参考）"), this);
        m_referenceMesh->setChecked(false);
        m_referenceMesh->setToolTip(tr("默认隐藏已有网格，便于准确选择壁面；勾选后会以半透明方式显示上一次网格作为参考。"));
        outer->addWidget(m_referenceMesh);
        MeshSettingsUi::hideExplanation(m_referenceMesh);

        m_status = new QLabel(this);
        m_status->setWordWrap(true);
        m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
        outer->addWidget(m_status);
        m_lengthUnitHint = new QLabel(this);
        m_lengthUnitHint->setWordWrap(true);
        m_lengthUnitHint->setToolTip(MeshLengthUnit::help());
        outer->addWidget(m_lengthUnitHint);
        MeshSettingsUi::hideExplanation(m_lengthUnitHint);

        m_targetScope = new QGroupBox(tr("仅向指定域内加层"),this);
        m_targetScope->setObjectName(QStringLiteral("boundaryLayerTargetScope"));
        m_targetScope->setCheckable(true);
        m_targetScope->setChecked(false);
        auto* targetLayout=new QVBoxLayout(m_targetScope);
        auto* targetHint=new QLabel(tr("手动选择流固共享壁面时，必须勾选此项，并且只选接收边界层的一侧流体域；否则软件无法确定加层方向。普通外壁面可以不限定目标域。"),m_targetScope);
        targetHint->setWordWrap(true);targetLayout->addWidget(targetHint);
        MeshSettingsUi::hideExplanation(targetHint);
        auto* targetSearch=new QLineEdit(m_targetScope);
        targetSearch->setPlaceholderText(tr("搜索域名称或编号"));targetLayout->addWidget(targetSearch);
        targetSearch->setObjectName(QStringLiteral("boundaryLayerTargetSearch"));
        auto* targetActions=new QHBoxLayout();
        auto* selectVisible=new QPushButton(tr("选中搜索结果"),m_targetScope);
        auto* clearTargets=new QPushButton(tr("清空域选择"),m_targetScope);
        targetActions->addWidget(selectVisible);targetActions->addWidget(clearTargets);targetLayout->addLayout(targetActions);
        m_targetDomains=new QListWidget(m_targetScope);
        m_targetDomains->setObjectName(QStringLiteral("boundaryLayerTargetDomains"));
        m_targetDomains->setMaximumHeight(115);
        targetLayout->addWidget(m_targetDomains);outer->addWidget(m_targetScope);
        auto showTargetControls=[targetHint,targetSearch,selectVisible,clearTargets,this](bool shown) {
            for(QWidget* widget:{static_cast<QWidget*>(targetHint),static_cast<QWidget*>(targetSearch),
                    static_cast<QWidget*>(selectVisible),static_cast<QWidget*>(clearTargets),static_cast<QWidget*>(m_targetDomains)})
                widget->setVisible(shown);
        };
        connect(m_targetScope,&QGroupBox::toggled,this,showTargetControls);
        showTargetControls(false);
        connect(m_targetScope,&QGroupBox::toggled,this,[this](bool){if(!m_loadingUi)commitSettings();});
        connect(m_targetDomains,&QListWidget::itemChanged,this,[this](QListWidgetItem*){if(!m_loadingUi)commitSettings();});
        connect(targetSearch,&QLineEdit::textChanged,this,[this](const QString& text) {
            for(int i=0;i<m_targetDomains->count();++i) {
                auto* item=m_targetDomains->item(i);item->setHidden(!item->text().contains(text,Qt::CaseInsensitive));
            }
        });
        auto selectTargets=[this](bool select) {
            { QSignalBlocker blocker(m_targetDomains);
              for(int i=0;i<m_targetDomains->count();++i) {
                  auto* item=m_targetDomains->item(i);
                  if(!select || !item->isHidden())item->setCheckState(select?Qt::Checked:Qt::Unchecked);
              }
            }
            commitSettings();
        };
        connect(selectVisible,&QPushButton::clicked,this,[selectTargets](){selectTargets(true);});
        connect(clearTargets,&QPushButton::clicked,this,[selectTargets](){selectTargets(false);});

        // Wall selection: do not enumerate every CAD face. Large CFD models can
        // contain thousands of faces; viewport picking is the primary workflow.
        auto* walls = new QGroupBox(tr("1. 壁面选择"), this);
        auto* wallLayout = new QVBoxLayout(walls);

        auto* modeRow = new QHBoxLayout();
        m_autoBoundary = new QRadioButton(tr("目标域外表面（可排除）"), walls);
        m_manualBoundary = new QRadioButton(tr("只在选中壁面"), walls);
        modeRow->addWidget(m_autoBoundary);
        modeRow->addWidget(m_manualBoundary);
        modeRow->addStretch(1);
        wallLayout->addLayout(modeRow);

        m_wallSummary = new QLabel(walls);
        MeshSettingsUi::hideExplanation(m_wallSummary);
        m_wallSummary->setWordWrap(true);
        wallLayout->addWidget(m_wallSummary);

        auto* pickRow = new QHBoxLayout();
        m_pickViewport = new QPushButton(tr("选择壁面"), walls);
        m_pickViewport->setToolTip(tr("进入图形区连续选择原始 CAD 壁面。自动模式下用于排除不需要边界层的面；手动模式下直接选择需要边界层的壁面。再次单击可取消。"));
        m_pickPartitionWall = new QPushButton(tr("选择壁面"), walls);
        m_pickPartitionWall->setToolTip(tr("当前存在手动分块时，直接点击最终分块后的外壁面；分块归属由程序自动处理。Ctrl+单击可连续选择。"));
        m_removeSelected = new QPushButton(tr("移除选中"), walls);
        m_clearSelected = new QPushButton(tr("清空"), walls);
        pickRow->addWidget(m_pickViewport);
        pickRow->addWidget(m_pickPartitionWall);
        pickRow->addWidget(m_removeSelected);
        pickRow->addWidget(m_clearSelected);
        pickRow->addStretch(1);
        wallLayout->addLayout(pickRow);

        m_entityList = new QListWidget(walls);
        m_entityList->setAlternatingRowColors(true);
        m_entityList->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_entityList->setMinimumHeight(72);
        m_entityList->setMaximumHeight(130);
        m_entityList->setToolTip(tr("这里只显示当前已选择的壁面。"));
        wallLayout->addWidget(m_entityList);
        outer->addWidget(walls);

        auto* basic = new QGroupBox(tr("2. 层参数"), this);
        auto* form = new QFormLayout(basic);

        m_firstHeight = new MeshCompactDoubleSpinBox(basic);
        m_firstHeight->setDecimals(8);
        m_firstHeight->setRange(1e-9, 1e12);
        m_firstHeight->setValue(0.1);
        m_firstHeight->setToolTip(tr("使用工程长度单位，不随整体网格尺寸倍率缩放。"));
        form->addRow(tr("第一层高度"), m_firstHeight);

        m_layers = new QSpinBox(basic);
        m_layers->setRange(1, 200);
        m_layers->setValue(10);
        form->addRow(tr("层数"), m_layers);

        m_growth = new MeshCompactDoubleSpinBox(basic);
        m_growth->setDecimals(4);
        m_growth->setRange(1.0, 3.0);
        m_growth->setSingleStep(0.05);
        m_growth->setValue(1.2);
        m_growth->setToolTip(tr("相邻层厚度的增长比例。一般可从 1.1~1.3 开始调整。"));
        form->addRow(tr("增长率"), m_growth);

        m_total = new QLabel(basic);
        form->addRow(tr("总厚度（自动）"), m_total);

        m_extrusionMethod = new QComboBox(basic);
        m_extrusionMethod->addItem(tr("自动"), -1);
        m_extrusionMethod->addItem(tr("平滑偏移"), 0);
        m_extrusionMethod->addItem(tr("面偏移"), 1);
        m_extrusionMethod->addItem(tr("节点偏移"), 2);
        m_extrusionMethod->setToolTip(tr(
            "建议优先使用“自动”。系统会根据当前几何尝试合适的生成方式；"
            "复杂弯曲、凹角或窄间隙处如果生成失败，可再调整层参数或手动选择生成方式。"));
        form->addRow(tr("生成方式"), m_extrusionMethod);

        outer->addWidget(basic);

        auto* advanced = new QGroupBox(tr("高级兼容设置"), this);
        advanced->setVisible(false);
        auto* advancedForm = new QFormLayout(advanced);
        m_dimension = new QComboBox(advanced);
        m_dimension->addItem(tr("三维体网格"), 3);
        advancedForm->addRow(tr("适用网格"), m_dimension);

        m_sampling = new QSpinBox(advanced);
        m_sampling->setRange(2, 500);
        m_sampling->setValue(20);
        m_sampling->setToolTip(tr("仅用于兼容旧工程，当前版本无需设置。"));
        advancedForm->addRow(tr("兼容参数"), m_sampling);
        m_sampling->setVisible(false);
        if (auto* label = advancedForm->labelForField(m_sampling)) label->setVisible(false);
        outer->addWidget(advanced);

        outer->addStretch(1);

        connect(m_referenceMesh, &QCheckBox::toggled, this, [this](bool on)
        {
            m_selectionPresentation.setReferenceMeshVisible(on);
        });

        connect(m_enable, &QCheckBox::toggled, this, [this]()
        {
            if (m_loadingUi) return;
            updateEnabledState();
            commitSettings();
        });
        connect(m_dimension, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this]()
            {
                if (m_loadingUi) return;
                // 当前只保留 3D Face IDs。
                m_selectedIds.clear();
                m_partitionWallRefs.clear();
                syncSelectedList();
                updateModeText();
                updateEnabledState();
                commitSettings();
                if (m_manualBoundary->isChecked()) beginViewportPick(false);
            });
        connect(m_autoBoundary, &QRadioButton::toggled, this, [this](bool checked)
        {
            if (m_loadingUi || !checked) return;
            m_selectedIds.clear();
            m_partitionWallRefs.clear();
            syncSelectedList();
            updateEnabledState();
            commitSettings();
            finishPartitionWallPick();
            stopViewportPick();
        });
        connect(m_manualBoundary, &QRadioButton::toggled, this, [this](bool checked)
        {
            if (m_loadingUi || !checked) return;
            m_selectedIds.clear();
            m_partitionWallRefs.clear();
            syncSelectedList();
            updateEnabledState();
            commitSettings();
            finishPartitionWallPick();
            QTimer::singleShot(0, this, [this]() { beginViewportPick(true); });
        });

        auto parametersChanged = [this]()
        {
            if (m_loadingUi) return;
            updateTotalThickness();
            commitSettings();
        };
        connect(m_firstHeight, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [parametersChanged](double) { parametersChanged(); });
        connect(m_growth, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [parametersChanged](double) { parametersChanged(); });
        connect(m_layers, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [parametersChanged](int) { parametersChanged(); });
        connect(m_extrusionMethod, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [parametersChanged](int) { parametersChanged(); });
        connect(m_sampling, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this](int) { if (!m_loadingUi) commitSettings(); });

        connect(m_pickViewport, &QPushButton::clicked, this,
                [this]() { beginViewportPick(true); });
        connect(m_pickPartitionWall, &QPushButton::clicked, this,
                [this]() { beginPartitionWallPick(); });
        connect(m_removeSelected, &QPushButton::clicked, this,
                [this]() { removeSelectedRows(); });
        connect(m_clearSelected, &QPushButton::clicked, this, [this]()
        {
            const bool selectable = m_manualBoundary->isChecked() ||
                                    (selectedDimension() == 3 && m_autoBoundary->isChecked());
            if (!selectable || (m_selectedIds.isEmpty() && m_partitionWallRefs.isEmpty())) return;
            m_selectedIds.clear();
            m_partitionWallRefs.clear();
            syncSelectedList();
            commitSettings();
        });
        connect(m_entityList, &QListWidget::itemDoubleClicked, this,
                [this](QListWidgetItem*) { removeSelectedRows(); });
        updateEnabledState();
    }

    int selectedDimension() const
    {
        return m_dimension ? m_dimension->currentData().toInt() : 3;
    }

    int currentEntityDimension() const
    {
        return 2;
    }

    QString selectedIdsText() const
    {
        QList<int> ordered = m_selectedIds.values();
        std::sort(ordered.begin(), ordered.end());
        QStringList out;
        for (int id : ordered) out << QString::number(id);
        return out.join(QLatin1Char(','));
    }

    MeshBoundaryLayerSettings::Config settingsFromUi() const
    {
        MeshBoundaryLayerSettings::Config c;
        c.planUuid = m_planUuid;
        c.enabled = m_enable->isChecked();
        c.dimension = selectedDimension();
        c.firstHeight = m_firstHeight->value();
        c.growthRate = m_growth->value();
        c.layers = m_layers->value();
        c.extrusionMethod = m_extrusionMethod ? m_extrusionMethod->currentData().toInt() : -1;
        c.sampling = m_sampling->value();
        c.automaticWall = m_autoBoundary->isChecked();
        c.wallIds = selectedIdsText();
        c.limitToTargetVolumes=m_targetScope->isChecked();
        QStringList targets;
        for(int i=0;i<m_targetDomains->count();++i) {
            auto* item=m_targetDomains->item(i);
            if(item->checkState()==Qt::Checked)targets.append(QString::number(item->data(Qt::UserRole).toInt()));
        }
        c.targetVolumeIds=targets.join(',');
        QStringList partitionRefs = m_partitionWallRefs.values();
        std::sort(partitionRefs.begin(), partitionRefs.end());
        c.partitionWallRefs = partitionRefs.join(QLatin1Char(','));
        return c;
    }

    static QString normalizedIds(const QString& ids)
    {
        QSet<int> parsed;
        QString err;
        if (ids.trimmed().isEmpty()) return QString();
        if (!MeshWorkerBase::parseEntityIds(ids, parsed, err)) return ids.trimmed();
        QList<int> ordered = parsed.values();
        std::sort(ordered.begin(), ordered.end());
        QStringList out;
        for (int id : ordered) out << QString::number(id);
        return out.join(QLatin1Char(','));
    }

    static bool sameSettings(const MeshBoundaryLayerSettings::Config& a,
                             const MeshBoundaryLayerSettings::Config& b)
    {
        return a.planUuid == b.planUuid &&
               a.enabled == b.enabled &&
               a.dimension == b.dimension &&
               std::abs(a.firstHeight - b.firstHeight) <= 1e-14 * std::max(1.0, std::abs(a.firstHeight)) &&
               std::abs(a.growthRate - b.growthRate) <= 1e-14 * std::max(1.0, std::abs(a.growthRate)) &&
               a.layers == b.layers &&
               a.extrusionMethod == b.extrusionMethod &&
               a.sampling == b.sampling &&
               a.automaticWall == b.automaticWall &&
               normalizedIds(a.wallIds) == normalizedIds(b.wallIds) &&
               a.limitToTargetVolumes==b.limitToTargetVolumes &&
               normalizedIds(a.targetVolumeIds)==normalizedIds(b.targetVolumeIds) &&
               a.partitionWallRefs.trimmed() == b.partitionWallRefs.trimmed();
    }

    void loadToUi()
    {
        m_loadingUi = true;
        const auto c = MeshBoundaryLayerSettings::load();

        m_targetScope->setChecked(c.limitToTargetVolumes);
        QSet<int> targetIds;QString targetError;
        MeshWorkerBase::parseEntityIds(c.targetVolumeIds,targetIds,targetError);
        m_targetDomains->clear();
        QSet<int> foundTargetIds;
        if(auto* geometry=ServiceRegistry::instance().getService<PreProcessingService>()) {
            for(const auto& value:geometry->entityBindings(3)) {
                const auto body=value.toObject();const int id=body.value("id").toInt();
                foundTargetIds.insert(id);
                auto* item=new QListWidgetItem(tr("%1（域 %2）").arg(body.value("name").toString()).arg(id),m_targetDomains);
                item->setData(Qt::UserRole,id);item->setFlags(item->flags()|Qt::ItemIsUserCheckable);
                item->setCheckState(targetIds.contains(id)?Qt::Checked:Qt::Unchecked);
            }
        }

        for(int id:targetIds)if(!foundTargetIds.contains(id)) {
            auto* item=new QListWidgetItem(tr("缺失域 #%1（请重新选择）").arg(id),m_targetDomains);
            item->setData(Qt::UserRole,id);item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(Qt::Checked);
        }
        {
            QSignalBlocker b1(m_enable), b2(m_dimension), b3(m_firstHeight), b4(m_growth),
                           b5(m_layers), b6(m_sampling), b7(m_autoBoundary), b8(m_manualBoundary),
                           b9(m_extrusionMethod);
            m_enable->setChecked(c.enabled);
            const int idx = m_dimension->findData(c.dimension);
            if (idx >= 0) m_dimension->setCurrentIndex(idx);
            m_firstHeight->setValue(c.firstHeight);
            m_growth->setValue(c.growthRate);
            m_layers->setValue(c.layers);
            const int methodIndex = m_extrusionMethod->findData(c.extrusionMethod);
            m_extrusionMethod->setCurrentIndex(methodIndex >= 0 ? methodIndex : 0);
            m_sampling->setValue(c.sampling);
            m_autoBoundary->setChecked(c.automaticWall);
            m_manualBoundary->setChecked(!c.automaticWall);
        }

        m_selectedIds.clear();
        m_partitionWallRefs.clear();
        if (!c.wallIds.trimmed().isEmpty())
        {
            QString err;
            MeshWorkerBase::parseEntityIds(c.wallIds, m_selectedIds, err);
        }
        for (const QString& ref : c.partitionWallRefs.split(QLatin1Char(','), Qt::SkipEmptyParts))
        {
            const QString normalized = ref.trimmed();
            if (!normalized.isEmpty()) m_partitionWallRefs.insert(normalized);
        }
        syncSelectedList();
        m_loadingUi = false;
        updateEnabledState();
    }

    void syncSelectedList()
    {
        if (!m_entityList) return;
        QList<int> ordered = m_selectedIds.values();
        std::sort(ordered.begin(), ordered.end());

        m_entityList->clear();
        for (int id : ordered)
        {
            QString label;
            if (selectedDimension() == 3)
                label = m_autoBoundary->isChecked() ? tr("排除面 #%1").arg(id) : tr("CAD 壁面 #%1").arg(id);
            else
                label = tr("边 #%1").arg(id);
            auto* item = new QListWidgetItem(label, m_entityList);
            item->setData(Qt::UserRole, QStringLiteral("cad"));
            item->setData(Qt::UserRole + 1, id);
        }
        QStringList partitionRefs = m_partitionWallRefs.values();
        std::sort(partitionRefs.begin(), partitionRefs.end());
        for (const QString& ref : partitionRefs)
        {
            const QStringList parts = ref.split(QLatin1Char(':'));
            const int region = parts.value(0).toInt();
            const int face = parts.value(1).toInt();
            auto* item = new QListWidgetItem(tr("分块 %1 / 壁面 %2").arg(region).arg(face), m_entityList);
            item->setData(Qt::UserRole, QStringLiteral("partition"));
            item->setData(Qt::UserRole + 1, ref);
        }
        updateWallSummary();
        syncSelectedHighlight();
    }

    void togglePickedEntity(int id)
    {
        if (m_selectedIds.contains(id))
            m_selectedIds.remove(id);
        else
            m_selectedIds.insert(id);
        syncSelectedList();
        commitSettings();
    }

    void removeSelectedRows()
    {
        const bool selectable = m_manualBoundary->isChecked() ||
                                (selectedDimension() == 3 && m_autoBoundary->isChecked());
        if (!selectable) return;
        const auto rows = m_entityList->selectedItems();
        if (rows.isEmpty()) return;
        for (const auto* item : rows)
        {
            const QString kind = item->data(Qt::UserRole).toString();
            if (kind == QStringLiteral("partition"))
                m_partitionWallRefs.remove(item->data(Qt::UserRole + 1).toString());
            else
                m_selectedIds.remove(item->data(Qt::UserRole + 1).toInt());
        }
        syncSelectedList();
        commitSettings();
    }

    QObject* geometryBridgeObject() const
    {
        auto* svc = ServiceRegistry::instance().getService<PreProcessingService>();
        return svc ? dynamic_cast<QObject*>(svc) : nullptr;
    }

    QVariantList partitionPlanes() const
    {
        return MeshSmeshWorkflowState::planePayload(
            MeshSmeshWorkflowState::partitionRulesForPlan(m_planUuid));
    }

    void beginPartitionWallPick()
    {
        if (!m_enable->isChecked() || !m_manualBoundary->isChecked())
        {
            QMessageBox::information(this, tr("边界层"), tr("分块壁面请选择“只在选中壁面”模式。"));
            return;
        }
        const QVariantList pp = partitionPlanes();
        if (pp.isEmpty())
        {
            QMessageBox::information(this, tr("边界层"), tr("当前没有扫掠分块。请先在“扫掠 → 分块设置”中创建分块。"));
            return;
        }
        stopViewportPick();
        finishPartitionWallPick();
        QObject* bridge = geometryBridgeObject();
        bool started = false;
        QStringList selectedRefs = m_partitionWallRefs.values();
        std::sort(selectedRefs.begin(), selectedRefs.end());
        const bool invoked = bridge && QMetaObject::invokeMethod(
            bridge, "beginExternalPartitionFaceScenePick", Qt::DirectConnection,
            Q_RETURN_ARG(bool, started), Q_ARG(QObject*, static_cast<QObject*>(this)),
            Q_ARG(QVariantList, pp), Q_ARG(bool, true),
            Q_ARG(QString, selectedRefs.join(QLatin1Char(','))));
        if (!invoked || !started)
        {
            QMessageBox::information(this, tr("边界层"), tr("无法进入分块壁面选择，请检查当前分块是否有效。"));
            return;
        }
        m_partitionPickStage = PickPartitionFace;
        m_partitionPickRegion = -1;
        m_pickPartitionWall->setText(tr("正在选择壁面…"));

    }

    void finishPartitionWallPick()
    {
        if (QObject* bridge = geometryBridgeObject())
            QMetaObject::invokeMethod(bridge, "stopExternalEntityPick", Qt::DirectConnection,
                                      Q_ARG(QObject*, static_cast<QObject*>(this)));
        m_partitionPickStage = PickPartitionNone;
        m_partitionPickRegion = -1;
        if (m_pickPartitionWall) m_pickPartitionWall->setText(tr("选择壁面"));
    }

    void togglePartitionWallRef(int region, int face)
    {
        if (region <= 0 || face <= 0) return;
        const QString ref = QStringLiteral("%1:%2").arg(region).arg(face);
        if (m_partitionWallRefs.contains(ref)) m_partitionWallRefs.remove(ref);
        else m_partitionWallRefs.insert(ref);
        syncSelectedList();
        commitSettings();
    }

    void beginViewportPick(bool showFailure)
    {
        const bool selectable = m_manualBoundary->isChecked() ||
                                (selectedDimension() == 3 && m_autoBoundary->isChecked());
        if (!m_enable->isChecked() || !selectable) return;

        // Manual 3D selection follows the final topology automatically.  This also
        // covers mode/dimension changes that programmatically restart picking, so a
        // hidden legacy CAD-face picker is never activated behind the single visible
        // “选择壁面” button.
        if (selectedDimension() == 3 && m_manualBoundary->isChecked() &&
            !partitionPlanes().isEmpty())
        {
            beginPartitionWallPick();
            return;
        }

        // Do not delete an existing mesh just to select CAD entities. The page
        // presentation guard has restored Geometry and hides the old mesh by default,
        // so Wall picking remains purely CAD-based. Optional reference display stays
        // non-pickable.
        QObject* bridge = geometryBridgeObject();
        bool started = false;
        bool invoked = false;
        if (bridge)
        {
            invoked = QMetaObject::invokeMethod(
                bridge, "beginExternalEntityPick", Qt::DirectConnection,
                Q_RETURN_ARG(bool, started),
                Q_ARG(QObject*, static_cast<QObject*>(this)),
                Q_ARG(int, currentEntityDimension()));
        }

        if (invoked && started)
        {
            if (selectedDimension() == 3 && m_autoBoundary->isChecked())
            {
                m_pickViewport->setText(tr("正在选择排除面…"));

            }
            else
            {
                m_pickViewport->setText(selectedDimension() == 3 ? tr("正在选择壁面…") : tr("正在选择边界…"));
            }
            return;
        }

        m_pickViewport->setText(selectedDimension() == 3
            ? (m_autoBoundary->isChecked() ? tr("选择排除面") : tr("选择壁面"))
            : tr("选择边界"));
        if (showFailure)
        {
            QMessageBox::information(this, tr("边界层"),
                tr("当前无法在图形区选择几何面，请重新打开模型后再试。"));
        }
    }

    void stopViewportPick()
    {
        QObject* bridge = geometryBridgeObject();
        if (bridge)
        {
            QMetaObject::invokeMethod(
                bridge, "stopExternalEntityPick", Qt::DirectConnection,
                Q_ARG(QObject*, static_cast<QObject*>(this)));
        }
        if (m_pickViewport)
            m_pickViewport->setText(selectedDimension() == 3
                ? (m_autoBoundary->isChecked() ? tr("选择排除面") : tr("选择壁面"))
                : tr("选择边界"));
    }

    bool hasCurrentMesh() const
    {
        auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        vtkUnstructuredGrid* grid = svc ? svc->getVtkUnstructuredGrid() : nullptr;
        return grid && grid->GetNumberOfCells() > 0;
    }

    void commitSettings()
    {
        if (m_loadingUi) return;

        const auto previous = MeshBoundaryLayerSettings::load();
        const auto current = settingsFromUi();
        if (sameSettings(previous, current))
        {
            updateStatusSummary();
            updateWallSummary();

            return;
        }

        MeshBoundaryLayerSettings::save(current);

        // Boundary-layer parameters change mesh topology. Preserve the old mesh
        // for visual comparison, but mark it stale so it cannot be treated as a
        // valid result until the user re-meshes.
        if (hasCurrentMesh())
        {
            notifyMeshControlsChanged(tr("边界层壁面或层参数已修改"));
            m_meshInvalidatedByEdit = true;
        }

        updateTotalThickness();
        updateStatusSummary();
        updateWallSummary();
        syncSelectedHighlight();


    }

    void updateModeText()
    {
        if (m_pickViewport) m_pickViewport->setText(
            m_autoBoundary->isChecked() ? tr("选择排除面") : tr("选择壁面"));
    }

    void updateEnabledState()
    {
        const bool enabled = m_enable->isChecked();
        m_dimension->setEnabled(enabled);
        m_firstHeight->setEnabled(enabled);
        m_growth->setEnabled(enabled);
        m_layers->setEnabled(enabled);
        m_extrusionMethod->setEnabled(enabled);
        m_extrusionMethod->setVisible(true);

        if (auto* form = qobject_cast<QFormLayout*>(m_extrusionMethod->parentWidget()->layout()))
            if (auto* label = form->labelForField(m_extrusionMethod)) label->setVisible(true);
        m_sampling->setEnabled(false);
        m_sampling->setVisible(false);
        if (auto* form = qobject_cast<QFormLayout*>(m_sampling->parentWidget()->layout()))
            if (auto* label = form->labelForField(m_sampling)) label->setVisible(false);
        m_autoBoundary->setEnabled(enabled);
        m_manualBoundary->setEnabled(enabled);
        m_targetScope->setEnabled(enabled);

        const bool selectable = enabled && (m_manualBoundary->isChecked() ||
            (selectedDimension() == 3 && m_autoBoundary->isChecked()));
        const bool partitionedManualWall = enabled && selectedDimension() == 3 &&
            m_manualBoundary->isChecked() && !partitionPlanes().isEmpty();

        // Manual 3D boundary-layer selection should present one action, not force
        // users to choose between "CAD wall" and "partition wall". With a partition
        // the final topology is the partition topology, so use that picker directly.
        m_pickViewport->setVisible(!partitionedManualWall);
        m_pickViewport->setEnabled(selectable && !partitionedManualWall);
        if (m_pickPartitionWall)
        {
            m_pickPartitionWall->setVisible(partitionedManualWall);
            m_pickPartitionWall->setEnabled(partitionedManualWall);
        }
        const bool hasSelection = !m_selectedIds.isEmpty() || !m_partitionWallRefs.isEmpty();
        m_removeSelected->setEnabled(selectable && hasSelection);
        m_clearSelected->setEnabled(selectable && hasSelection);
        m_entityList->setEnabled(selectable);


        if (!selectable)
        {
            stopViewportPick();
            clearHighlight();
        }
        else
        {
            syncSelectedHighlight();
        }
        updateWallSummary();
    }

    void updateTotalThickness()
    {
        MeshBoundaryLayerSettings::Config c;
        c.firstHeight = m_firstHeight->value();
        c.growthRate = m_growth->value();
        c.layers = m_layers->value();
        const double total = MeshBoundaryLayerSettings::totalThickness(c);
        m_total->setText(MeshLengthUnit::format(total, 10));
        m_firstHeight->setSuffix(QStringLiteral(" ") + MeshLengthUnit::symbol());
        if (m_lengthUnitHint)
            m_lengthUnitHint->setText(tr("%1；第一层高度与总厚度采用相同单位。")
                .arg(MeshLengthUnit::interpretation()));
    }

    void updateWallSummary()
    {
        if (!m_wallSummary) return;
        if (!m_enable->isChecked())
        {
            m_wallSummary->setText(tr("边界层已关闭；已选择的壁面仍会保留。"));
            return;
        }
        if (m_autoBoundary->isChecked())
        {
            if (selectedDimension() == 3)
            {
                m_wallSummary->setText(m_selectedIds.isEmpty()
                    ? tr("在目标域外边界生成边界层，目标域间接口不加层。")
                    : tr("在目标域外边界生成边界层，已排除 %1 个面；目标域间接口不加层。").arg(m_selectedIds.size()));
            }
            else
                m_wallSummary->setText(tr("自动模式：使用全部外边界。"));
            return;
        }
        const int manualCount = m_selectedIds.size() + m_partitionWallRefs.size();
        m_wallSummary->setText(selectedDimension() == 3
            ? tr("已选择 %1 个壁面。").arg(manualCount)
            : tr("已选择 %1 条边界曲线。").arg(m_selectedIds.size()));
    }

    void updateStatusSummary()
    {
        if (!m_status) return;
        const auto c = settingsFromUi();
        if (!c.enabled)
        {
            m_status->clear();
            return;
        }

        QString reason;
        if(!MeshBoundaryLayerSettings::validate(c,&reason)) {
            m_status->setText(tr("设置未完成：%1").arg(reason));return;
        }

        m_status->clear();
    }

    void notifyMeshControlsChanged(const QString& reason)
    {
        auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        if (!svc) return;
        if (auto* obj = dynamic_cast<QObject*>(svc))
        {
            QMetaObject::invokeMethod(obj, "markMeshControlsChangedForPlan", Qt::DirectConnection,
                                      Q_ARG(QString, m_planUuid), Q_ARG(QString, reason));
            m_selectionPresentation.refresh();
        }
    }

    void syncSelectedHighlight()
    {
        const bool selectable = m_manualBoundary->isChecked() ||
                                (selectedDimension() == 3 && m_autoBoundary->isChecked());
        if (!m_enable->isChecked() || !selectable)
        {
            clearHighlight();
            return;
        }

        QList<int> ids = m_selectedIds.values();
        std::sort(ids.begin(), ids.end());
        m_selectionPresentation.setSelectedEntities(currentEntityDimension(), ids);

        if (QObject* bridge = geometryBridgeObject())
        {
            QStringList refs = m_partitionWallRefs.values();
            std::sort(refs.begin(), refs.end());
            QMetaObject::invokeMethod(bridge, "showExternalPartitionFaceRefs", Qt::DirectConnection,
                                      Q_ARG(QVariantList, partitionPlanes()),
                                      Q_ARG(QString, refs.join(QLatin1Char(','))));
        }
    }

    void clearHighlight()
    {
        m_selectionPresentation.setSelectedEntities(currentEntityDimension(), {});
        if (auto* svc = ServiceRegistry::instance().getService<PreProcessingService>())
            svc->clearEntityHighlight();
    }

private:
    enum PartitionPickStage { PickPartitionNone = 0, PickPartitionRegion, PickPartitionFace };
    bool m_loadingUi = false;
    bool m_meshInvalidatedByEdit = false;
    QString m_planUuid;
    QString m_planName;
    MeshControlSelectionPresentation m_selectionPresentation;
    QSet<int> m_selectedIds;
    QSet<QString> m_partitionWallRefs;
    PartitionPickStage m_partitionPickStage = PickPartitionNone;
    int m_partitionPickRegion = -1;

    QCheckBox* m_enable = nullptr;
    QGroupBox* m_targetScope = nullptr;
    QListWidget* m_targetDomains = nullptr;
    QCheckBox* m_referenceMesh = nullptr;
    QComboBox* m_dimension = nullptr;
    QDoubleSpinBox* m_firstHeight = nullptr;
    QLabel* m_lengthUnitHint = nullptr;
    QDoubleSpinBox* m_growth = nullptr;
    QSpinBox* m_layers = nullptr;
    QComboBox* m_extrusionMethod = nullptr;
    QSpinBox* m_sampling = nullptr;
    QLabel* m_total = nullptr;
    QLabel* m_status = nullptr;
    QRadioButton* m_autoBoundary = nullptr;
    QRadioButton* m_manualBoundary = nullptr;
    QLabel* m_wallSummary = nullptr;
    QListWidget* m_entityList = nullptr;
    QPushButton* m_pickViewport = nullptr;
    QPushButton* m_pickPartitionWall = nullptr;
    QPushButton* m_removeSelected = nullptr;
    QPushButton* m_clearSelected = nullptr;
};
