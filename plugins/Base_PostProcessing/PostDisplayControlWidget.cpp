#include "PostDisplayControlWidget.h"
#include <CaeDisclosureToggle.h>

#include "PostVisualUtils.h"
#include "OptimizationFieldResults.h"
#include "OptimizationResultCatalog.h"
#include "PostViewArchive.h"
#include "PostOverlayControls.h"
#include "PostSettingsAppearance.h"
#include "ResultDisplayNames.h"
#include "ui_PostDisplayControlWidget.h"

#include <EventManager.h>
#include <services/VisualWidgetService.h>
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <ProjectOpenState.h>

#include <vtkScalarBarActor.h>
#include <vtkCallbackCommand.h>
#include <vtkCommand.h>
#include <vtkRenderWindow.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QAbstractItemView>
#include <QDir>
#include <QDirIterator>
#include <QDateTime>
#include <QRegularExpression>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QVBoxLayout>
#include <QListWidget>

#include <algorithm>
#include <optional>

namespace {
QJsonObject loadOptimizationJson(const QString& filename)
{
    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QJsonParseError error;
    const auto json = QJsonDocument::fromJson(file.readAll(), &error);
    return error.error == QJsonParseError::NoError && json.isObject() ? json.object() : QJsonObject{};
}

// Resolve the saved study and evaluation against the current project's canonical
// root. This also rejects absolute paths outside the project and symlink escapes.
QString safeOptimizationPath(const QString& parent, const QString& path)
{
    if (parent.isEmpty() || path.isEmpty()) return {};
    const QString base = QDir::fromNativeSeparators(QFileInfo(parent).canonicalFilePath());
    const QString child = QDir::fromNativeSeparators(
        QFileInfo(QDir(parent).absoluteFilePath(path)).canonicalFilePath());
    if (base.isEmpty() || child.isEmpty() ||
        !child.startsWith(base + QLatin1Char('/'), Qt::CaseInsensitive)) return {};
    return child;
}
}

PostDisplayControlWidget::PostDisplayControlWidget(VisualWidgetService* visualService,
                                                   QWidget* parent)
    : QWidget(parent), ui(new Ui::PostDisplayControlWidget), m_visualService(visualService)
{
    ui->setupUi(this);
    // A result source selector belongs to post-processing, not to the
    // optimization navigation tree. Each selection reuses a single cloud node.
    auto* optimizationGroup = new QGroupBox(QStringLiteral("优化方案结果"), this);
    optimizationGroup->setObjectName(QStringLiteral("postOptimizationSourceGroup"));
    optimizationGroup->setProperty("postControlSection", true);
    auto* sourceLayout = new QVBoxLayout(optimizationGroup);
    sourceLayout->setContentsMargins(8, 7, 8, 7);
    sourceLayout->setSpacing(5);
    auto* form = new QFormLayout;
    m_optimizationProfiles = new QComboBox(optimizationGroup);
    m_optimizationProfiles->setObjectName(QStringLiteral("postOptimizationProfile"));
    m_optimizationTasks = new QComboBox(optimizationGroup);
    m_optimizationTasks->setObjectName(QStringLiteral("postOptimizationTask"));
    m_optimizationEvaluations = new QComboBox(optimizationGroup);
    m_optimizationEvaluations->setObjectName(QStringLiteral("postOptimizationEvaluation"));
    m_optimizationField = new QComboBox(optimizationGroup);
    m_optimizationField->setObjectName(QStringLiteral("postOptimizationField"));
    m_optimizationField->addItem(QStringLiteral("温度云图"), QStringLiteral("T"));
    m_optimizationField->addItem(QStringLiteral("速度幅值云图"), QStringLiteral("U_mag"));
    m_optimizationField->addItem(QStringLiteral("压力云图"), QStringLiteral("p"));
    form->addRow(QStringLiteral("优化方案"), m_optimizationProfiles);
    form->addRow(QStringLiteral("优化任务"), m_optimizationTasks);
    form->addRow(QStringLiteral("评价结果"), m_optimizationEvaluations);
    form->addRow(QStringLiteral("物理量"), m_optimizationField);
    sourceLayout->addLayout(form);
    auto* row = new QHBoxLayout;
    m_optimizationLoad = new QPushButton(QStringLiteral("加载云图"), optimizationGroup);
    m_optimizationLoad->setObjectName(QStringLiteral("postOptimizationLoad"));
    auto* refresh = new QPushButton(QStringLiteral("刷新列表"), optimizationGroup);
    refresh->setObjectName(QStringLiteral("postOptimizationRefresh"));
    row->addWidget(m_optimizationLoad, 1);
    row->addWidget(refresh);
    sourceLayout->addLayout(row);
    m_optimizationStatus = new QLabel(optimizationGroup);
    m_optimizationStatus->setObjectName(QStringLiteral("postOptimizationStatus"));
    m_optimizationStatus->setWordWrap(true);
    m_optimizationStatus->setTextFormat(Qt::PlainText);
    sourceLayout->addWidget(m_optimizationStatus);
    // Optimization evaluation selection is rarely used while tuning a cloud plot.
    // Keep the functionality, but place it in an optional section below the
    // everyday display controls instead of occupying the top of the dock.

    connect(refresh, &QPushButton::clicked, this,
            &PostDisplayControlWidget::refreshOptimizationProfiles);
    connect(m_optimizationProfiles, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int) { refreshOptimizationTasks(); });
    connect(m_optimizationTasks, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int) { refreshOptimizationEvaluations(); });
    connect(m_optimizationEvaluations, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int) { syncOptimizationLoadState(); });
    connect(m_optimizationField, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int) { syncOptimizationLoadState(); });
    connect(m_optimizationLoad, &QPushButton::clicked, this, [this]() {
        const QString source = m_optimizationEvaluations->currentData().toString();
        if (source.isEmpty()) return;
        m_optimizationStatus->setText(QStringLiteral("正在读取已完成的求解结果…"));
        EventManager::instance().sendEvent(QStringLiteral("post.optimization.load"),
             {{QStringLiteral("directory"), source},
              {QStringLiteral("field"), m_optimizationField->currentData().toString()},
              {QStringLiteral("profile"), m_optimizationProfiles->currentText()},
              {QStringLiteral("evaluation"), m_optimizationEvaluations->currentText()}});
    });
    EventManager::instance().registerHandler(
        QStringLiteral("post.optimization.load.done"), this,
        [this](const QVariantMap& state) {
            m_optimizationStatus->setText(state.value(QStringLiteral("message")).toString());
        });
    EventManager::instance().registerHandler(
        QString::fromLatin1(ProjectOpenState::finishedEvent), this,
        [this](const QVariantMap&) {
            if (isVisible()) refreshOptimizationProfiles();
        });
    EventManager::instance().registerHandler(
        QStringLiteral("optimization.changed"), this,
        [this](const QVariantMap& state) {
            if (isVisible() && !state.value(QStringLiteral("running")).toBool())
                refreshOptimizationProfiles();
        });
    // Keep the result source synchronized with the plan/run selected in the
    // project tree. Previously the left tree could show Plan 01 while this
    // dock still showed Plan 04, making a valid cloud look "missing".
    EventManager::instance().registerHandler(
        PublicConstants::kEventProjectTreeSelectionChanged, this,
        [this](const QVariantMap& state) {
            if (!isVisible()) return;
            if (state.value(QStringLiteral("module")) != QStringLiteral("Optimization")) return;
            const QString profileId = state.value(QStringLiteral("profileId")).toString();
            if (profileId.isEmpty()) return;
            int index = m_optimizationProfiles->findData(profileId);
            if (index < 0) {
                refreshOptimizationProfiles();
                index = m_optimizationProfiles->findData(profileId);
            }
            if (index >= 0 && index != m_optimizationProfiles->currentIndex())
                m_optimizationProfiles->setCurrentIndex(index);
            const QString study = state.value(QStringLiteral("study")).toString();
            if (!study.isEmpty()) {
                const int task = m_optimizationTasks->findData(study);
                if (task >= 0) m_optimizationTasks->setCurrentIndex(task);
            }
        });
    // Advanced result-management tools share this dock, but they should not
    // overwhelm the controls used for everyday field visualization.
    auto* toolsToggle = new QToolButton(this);
    toolsToggle->setObjectName(QStringLiteral("postMoreToolsToggle"));
    toolsToggle->setText(QStringLiteral("更多工具"));
    toolsToggle->setCheckable(true);
    CaeUi::setupDisclosureToggle(toolsToggle);
    auto* toolsPanel = new QWidget(this);
    toolsPanel->setObjectName(QStringLiteral("postMoreToolsPanel"));
    auto* toolsLayout = new QVBoxLayout(toolsPanel);
    toolsLayout->setContentsMargins(0, 0, 0, 0);
    toolsLayout->setSpacing(6);
    toolsLayout->addWidget(optimizationGroup);
    toolsLayout->addWidget(new PostViewArchive(visualService, toolsPanel));
    toolsLayout->addWidget(new PostOverlayControls(visualService, toolsPanel));
    toolsPanel->hide();
    connect(toolsToggle, &QToolButton::toggled, this,
            [toolsPanel](bool expanded) {
                toolsPanel->setVisible(expanded);
            });
    const int tail = ui->verticalLayout->count() - 1; // before the stretch
    ui->verticalLayout->insertWidget(tail, toolsToggle);
    ui->verticalLayout->insertWidget(tail + 1, toolsPanel);

    ui->displayModeComboBox->addItem(QStringLiteral("表面"), 0);
    ui->displayModeComboBox->addItem(QStringLiteral("表面 + 单元边线"), 1);
    ui->displayModeComboBox->addItem(QStringLiteral("线框"), 2);

    m_gridLineStrengthSpinBox = new QSpinBox(ui->visibilityGroupBox);
    m_gridLineStrengthSpinBox->setRange(0, 100);
    m_gridLineStrengthSpinBox->setSuffix(QStringLiteral(" %"));
    auto* gridLineRow = new QHBoxLayout;
    gridLineRow->setContentsMargins(0, 0, 0, 0);
    auto* gridLineLabel = new QLabel(QStringLiteral("网格线强度"), ui->visibilityGroupBox);
    gridLineLabel->setObjectName(QStringLiteral("postGridStrengthLabel"));
    gridLineRow->addWidget(gridLineLabel);
    gridLineRow->addWidget(m_gridLineStrengthSpinBox, 1);
    ui->visibilityLayout->insertLayout(2, gridLineRow);
    gridLineLabel->hide();
    m_gridLineStrengthSpinBox->hide();

    // Inline material/layer filtering replaces the modal settings dialog.
    m_filterPanel = new QWidget(ui->visibilityGroupBox);
    m_filterPanel->setObjectName(QStringLiteral("postInlineFilterPanel"));
    auto* filterLayout = new QVBoxLayout(m_filterPanel);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    filterLayout->setSpacing(4);
    auto makeFilterList = [this, filterLayout](const QString& title,
                                              const QString& name,
                                              QGroupBox*& group,
                                              QListWidget*& list) {
        group = new QGroupBox(title, m_filterPanel);
        auto* layout = new QVBoxLayout(group);
        layout->setContentsMargins(6, 5, 6, 5);
        list = new QListWidget(group);
        list->setObjectName(name);
        list->setSelectionMode(QAbstractItemView::NoSelection);
        list->setMinimumHeight(70);
        list->setMaximumHeight(150);
        layout->addWidget(list);
        filterLayout->addWidget(group);
    };
    makeFilterList(QStringLiteral("材料"), QStringLiteral("postMaterialFilterList"),
                   m_materialFilterGroup, m_materialFilterList);
    makeFilterList(QStringLiteral("分层"), QStringLiteral("postLayerFilterList"),
                   m_layerFilterGroup, m_layerFilterList);
    ui->visibilityLayout->insertWidget(
        ui->visibilityLayout->indexOf(ui->meshFilterStatusLabel), m_filterPanel);
    m_filterPanel->hide();
    ui->meshFilterButton->setText(QStringLiteral("选择材料 / 分层"));
    ui->meshFilterButton->setCheckable(true);
    connect(ui->meshFilterButton, &QPushButton::toggled, this,
            [this](bool open) {
                if (open) rebuildMeshFilterLists();
                m_filterPanel->setVisible(open);
            });
    connect(m_materialFilterList, &QListWidget::itemChanged, this,
            [this](QListWidgetItem*) {
                commitMeshFilter(m_materialFilterList, QStringLiteral("matype"));
            });
    connect(m_layerFilterList, &QListWidget::itemChanged, this,
            [this](QListWidgetItem*) {
                commitMeshFilter(m_layerFilterList, QStringLiteral("layer"));
            });

    m_reverseColorsCheckBox = new QCheckBox(QStringLiteral("反转颜色"), ui->scalarBarGroupBox);
    ui->scalarBarFormLayout->insertRow(1, m_reverseColorsCheckBox);
    // Leave visibility, palette direction and tick count immediately accessible;
    // the typographic/size controls are still available on demand.
    auto* barAdvancedToggle = new QToolButton(ui->scalarBarGroupBox);
    barAdvancedToggle->setObjectName(QStringLiteral("postScalarBarAdvancedToggle"));
    barAdvancedToggle->setText(QStringLiteral("色标详细设置"));
    barAdvancedToggle->setCheckable(true);
    CaeUi::setupDisclosureToggle(barAdvancedToggle);
    ui->scalarBarFormLayout->addRow(barAdvancedToggle);
    auto setBarDetails = [this](bool expanded) {
        for (QWidget* widget : {static_cast<QWidget*>(ui->precisionSpinBox),
                                static_cast<QWidget*>(ui->titleFontSpinBox),
                                static_cast<QWidget*>(ui->labelFontSpinBox),
                                static_cast<QWidget*>(ui->barWidthSpinBox),
                                static_cast<QWidget*>(ui->barHeightSpinBox),
                                static_cast<QWidget*>(ui->scalarBarTitleEdit),
                                static_cast<QWidget*>(ui->resetBarPositionButton)})
            ui->scalarBarFormLayout->setRowVisible(widget, expanded);
    };
    connect(barAdvancedToggle, &QToolButton::toggled, this, setBarDetails);
    setBarDetails(false);

    m_contourModeComboBox = new QComboBox(ui->contourGroupBox);
    m_contourModeComboBox->addItem(QStringLiteral("叠加云图"), 0);
    m_contourModeComboBox->addItem(QStringLiteral("黑白等值线"), 1);
    ui->contourFormLayout->insertRow(1, QStringLiteral("显示方式"), m_contourModeComboBox);

    m_scalarBarDragCallback = vtkSmartPointer<vtkCallbackCommand>::New();
    m_scalarBarDragCallback->SetClientData(this);
    m_scalarBarDragCallback->SetCallback(&PostDisplayControlWidget::scalarBarDragCallback);
    installScalarBarDragInteraction();

    // 与几何、网格等设置页共用应用主题背景，而非停靠区的系统默认底色。
    // ADS 将此页包在自动滚动区域内，因此页面本身必须有可供 QSS 精确匹配的名称。
    setObjectName(QStringLiteral("postDisplaySettingsPage"));
    setProperty("visualControlPanel", true);
    PostSettingsAppearance::apply(this);
    ui->visibilityGroupBox->setProperty("visualPanelSection", true);
    ui->rangeGroupBox->setProperty("visualPanelSection", true);

    ui->rangeMinSpinBox->setRange(-1.0e100, 1.0e100);
    ui->rangeMaxSpinBox->setRange(-1.0e100, 1.0e100);
    ui->rangeMinSpinBox->setDecimals(8);
    ui->rangeMaxSpinBox->setDecimals(8);
    ui->rangeMinSpinBox->setKeyboardTracking(false);
    ui->rangeMaxSpinBox->setKeyboardTracking(false);

    auto applySceneVisibility = [this](bool checked)
    {
        if (m_syncing)
            return;
        postSceneStyle().visible = checked;
        if (m_visualService)
        {
            m_visualService->setGroupVisible(QStringLiteral("post"), checked, false);
            m_visualService->showScalarBar(postScalarBarShouldBeVisible(), false);
            m_visualService->render();
        }
        notifyRefresh(QStringLiteral("visibility"));
    };
    connect(ui->showResultsCheckBox, &QCheckBox::toggled, this, applySceneVisibility);

    ui->brandingGroupBox->hide();

    connect(ui->displayModeComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this, gridLineLabel](int index)
            {
                const bool edges = index >= 0 &&
                    ui->displayModeComboBox->itemData(index).toInt() == 1;
                gridLineLabel->setVisible(edges);
                m_gridLineStrengthSpinBox->setVisible(edges);
                if (m_syncing || index < 0)
                    return;
                postSceneStyle().representationMode =
                    ui->displayModeComboBox->itemData(index).toInt();
                applyPostSceneRepresentation(m_visualService, false);
                notifyRefresh(QStringLiteral("representation"));
                if (m_visualService)
                    m_visualService->render();
            });

    connect(m_gridLineStrengthSpinBox, QOverload<int>::of(&QSpinBox::valueChanged),
            this, [this](int value)
            {
                if (m_syncing)
                    return;
                postSceneStyle().gridLineStrength = value;
                applyPostSceneRepresentation(m_visualService, false);
                if (m_visualService)
                    m_visualService->render();
            });

    connect(m_reverseColorsCheckBox, &QCheckBox::toggled, this, [this](bool checked)
    {
        if (m_syncing)
            return;
        postScalarBarStyle().reverseColors = checked;
        notifyRefresh(QStringLiteral("color-map"));
    });

    connect(m_contourModeComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index)
            {
                if (m_syncing || index < 0)
                    return;
                postContourStyle().monochrome =
                    m_contourModeComboBox->itemData(index).toInt() == 1;
                notifyRefresh(QStringLiteral("contour"));
            });

    connect(ui->followMeshFilterCheckBox, &QCheckBox::toggled, this, [this](bool checked)
    {
        if (m_syncing)
            return;
        postSceneStyle().followMeshFilter = checked;
        notifyRefresh(QStringLiteral("mesh-filter"));
        syncRangeControls();
    });

    connect(ui->showScalarBarCheckBox, &QCheckBox::toggled, this, [this](bool checked)
    {
        if (m_syncing)
            return;
        postScalarBarStyle().visible = checked;
        if (m_visualService)
        {
            m_visualService->showScalarBar(postScalarBarShouldBeVisible(), false);
            m_visualService->render();
        }
    });

    connect(ui->showContourCheckBox, &QCheckBox::toggled, this, [this](bool checked)
    {
        if (m_syncing)
            return;
        postContourStyle().enabled = checked;
        notifyRefresh(QStringLiteral("contour"));
    });

    connect(ui->autoRangeCheckBox, &QCheckBox::toggled, this, [this](bool automatic)
    {
        if (m_syncing)
            return;
        const PostDisplayFieldContext& context = postDisplayFieldContext();
        if (!context.valid)
            return;
        PostFieldRangeStyle& range = postFieldRangeStyle(
            context.fieldName, context.dataMinimum, context.dataMaximum);
        range.automatic = automatic;
        range.initialized = true;
        // Switching to manual freezes the range currently shown in automatic mode.
        range.minimum = context.dataMinimum;
        range.maximum = context.dataMaximum;
        syncRangeControls();
        notifyRefresh(QStringLiteral("range"));
    });

    auto commitRange = [this]()
    {
        if (m_syncing)
            return;
        const PostDisplayFieldContext& context = postDisplayFieldContext();
        if (!context.valid || ui->autoRangeCheckBox->isChecked())
            return;

        double minimum = ui->rangeMinSpinBox->value();
        double maximum = ui->rangeMaxSpinBox->value();
        if (!(maximum > minimum))
        {
            minimum = context.dataMinimum;
            maximum = context.dataMaximum;
        }

        PostFieldRangeStyle& range = postFieldRangeStyle(
            context.fieldName, context.dataMinimum, context.dataMaximum);
        range.automatic = false;
        range.initialized = true;
        range.minimum = minimum;
        range.maximum = maximum;
        syncRangeControls();
        notifyRefresh(QStringLiteral("range"));
    };
    connect(ui->rangeMinSpinBox, &QDoubleSpinBox::editingFinished, this, commitRange);
    connect(ui->rangeMaxSpinBox, &QDoubleSpinBox::editingFinished, this, commitRange);

    auto connectScalarSpin = [this](QSpinBox* spin, auto setter)
    {
        connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this, setter](int value)
                {
                    if (m_syncing)
                        return;
                    setter(value);
                    applyScalarBarAppearance();
                });
    };

    connectScalarSpin(ui->titleFontSpinBox, [](int value) { postScalarBarStyle().titleFont = value; });
    connectScalarSpin(ui->labelFontSpinBox, [](int value) { postScalarBarStyle().labelFont = value; });
    connectScalarSpin(ui->precisionSpinBox, [](int value) { postScalarBarStyle().precision = value; });
    connectScalarSpin(ui->tickCountSpinBox, [](int value) { postScalarBarStyle().tickCount = value; });
    connectScalarSpin(ui->barWidthSpinBox, [](int value) { postScalarBarStyle().widthPercent = value; });
    connectScalarSpin(ui->barHeightSpinBox, [](int value) { postScalarBarStyle().heightPercent = value; });

    connect(ui->scalarBarTitleEdit, &QLineEdit::editingFinished, this, [this]()
    {
        if (m_syncing)
            return;
        postScalarBarStyle().customTitle = ui->scalarBarTitleEdit->text().trimmed();
        applyScalarBarAppearance();
    });

    connect(ui->resetBarPositionButton, &QPushButton::clicked, this, [this]()
    {
        postScalarBarStyle().hasCustomPosition = false;
        applyScalarBarAppearance();
    });

    connect(ui->contourLevelSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int value)
            {
                if (m_syncing)
                    return;
                postContourStyle().levels = value;
                notifyRefresh(QStringLiteral("contour"));
            });
    connect(ui->contourLabelsCheckBox, &QCheckBox::toggled, this, [this](bool checked)
    {
        if (m_syncing)
            return;
        postContourStyle().labels = checked;
        ui->contourLabelFontSpinBox->setEnabled(
            checked && postDisplayFieldContext().supportsContourLabels);
        notifyRefresh(QStringLiteral("contour"));
    });
    connect(ui->contourLabelFontSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int value)
            {
                if (m_syncing)
                    return;
                postContourStyle().labelFont = value;
                notifyRefresh(QStringLiteral("contour"));
            });

    EventManager::instance().registerHandler(
        postDisplayContextChangedEvent(), this,
        [this](const QVariantMap& state)
        {
            syncRangeControls();
            // A result page renders after setting its mapper and legend together.
            applyScalarBarAppearance(state.isEmpty());
        });
    EventManager::instance().registerHandler(
        postResultFilterSourceChangedEvent(), this,
        [this](const QVariantMap&)
        {
            // Rebuild only the visible choices when results are replaced.
            // Keep the user's expanded/collapsed state unchanged.
            syncRangeControls();
        });
    EventManager::instance().registerHandler(
        PublicConstants::kEventBrandingVisibilityChanged, this,
        [this](const QVariantMap& data)
        {
            const QSignalBlocker blocker(ui->showBrandingCheckBox);
            ui->showBrandingCheckBox->setChecked(
                data.value(QStringLiteral("visible"), true).toBool());
        });

    syncFromState();
}

void PostDisplayControlWidget::refreshOptimizationProfiles()
{
    const QString project = PublicVariables::instance()
        .get(PublicConstants::kProjectDirectoryKey).toString();
    const QString keep = project == m_optimizationProject
        ? m_optimizationProfiles->currentData().toString() : QString();
    m_optimizationProject = project;
    const QSignalBlocker block(m_optimizationProfiles);
    m_optimizationProfiles->clear();
    const auto document = project.isEmpty() ? QJsonObject{} :
        loadOptimizationJson(QDir(project).filePath(QStringLiteral("optimization.json")));
    const QJsonArray profiles = document.value(QStringLiteral("profiles")).toArray();
    static const QRegularExpression validId(QStringLiteral("^[A-Za-z0-9_-]{1,80}$"));
    for (const auto& entry : profiles) {
        const auto obj = entry.toObject();
        const QString id = obj.value(QStringLiteral("id")).toString();
        if (!validId.match(id).hasMatch()) continue;
        m_optimizationProfiles->addItem(
            obj.value(QStringLiteral("name")).toString(QStringLiteral("未命名方案")), id);
    }
    // The legacy v1 project has a single study and no profile identifier.
    if (profiles.isEmpty()) {
        const QString study = safeOptimizationPath(project,
            document.value(QStringLiteral("lastStudy")).toString());
        const QString runs = safeOptimizationPath(project, QStringLiteral("optimization/runs"));
        if (!study.isEmpty() && !runs.isEmpty() &&
            study.startsWith(runs + QLatin1Char('/'), Qt::CaseInsensitive))
            m_optimizationProfiles->addItem(QStringLiteral("默认优化方案"),
                                            QStringLiteral("legacy:") + study);
    }
    const int previous = m_optimizationProfiles->findData(keep);
    if (previous >= 0) m_optimizationProfiles->setCurrentIndex(previous);
    else {
        const QString active = document.value(QStringLiteral("activeProfile")).toString();
        const int index = m_optimizationProfiles->findData(active);
        if (index >= 0) m_optimizationProfiles->setCurrentIndex(index);
    }
    refreshOptimizationTasks();
}

void PostDisplayControlWidget::refreshOptimizationTasks()
{
    const QString keep = m_optimizationTasks->currentData().toString();
    const QSignalBlocker block(m_optimizationTasks);
    m_optimizationTasks->clear();
    const QString profileId = m_optimizationProfiles->currentData().toString();
    const QString project = m_optimizationProject;
    const QString runs = safeOptimizationPath(project, QStringLiteral("optimization/runs"));
    if (profileId.startsWith(QStringLiteral("legacy:"))) {
        const QString study = profileId.mid(7);
        if (!study.isEmpty() && QFileInfo::exists(QDir(study).filePath(QStringLiteral("study.json"))))
            m_optimizationTasks->addItem(QFileInfo(study).fileName(), study);
    } else if (!runs.isEmpty() && !profileId.isEmpty()) {
        const QString home = safeOptimizationPath(project,
            QStringLiteral("optimization/runs/") + profileId);
        if (!home.isEmpty() && home.startsWith(runs + QLatin1Char('/'), Qt::CaseInsensitive)) {
            for (const auto& item : QDir(home).entryInfoList(
                     QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed)) {
                if (item.isSymLink() || item.isJunction()) continue;
                const QString study = safeOptimizationPath(home, item.fileName());
                if (study.isEmpty() || !QFileInfo::exists(QDir(study).filePath(QStringLiteral("study.json"))))
                    continue;
                const QJsonObject meta = loadOptimizationJson(QDir(study).filePath(QStringLiteral("study.json")));
                const QString date = meta.value(QStringLiteral("createdAt")).toString().left(10);
                m_optimizationTasks->addItem(
                    item.fileName() + (date.isEmpty() ? QString() : QStringLiteral(" · ") + date), study);
            }
        }
        // Older task layouts can predate the per-profile directory scheme.
        // Older runs may live directly at optimization/runs/<timestamp>.
        // Only attach explicitly owned tasks (or untagged legacy tasks when
        // this project has a single profile), never all other profiles' runs.
        const auto profileDocument = loadOptimizationJson(QDir(project).filePath(
            QStringLiteral("optimization.json")));
        const int profileCount = profileDocument.value(QStringLiteral("profiles")).toArray().size();
        for (const QFileInfo& folder : QDir(runs).entryInfoList(
                 QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed)) {
            if (folder.isSymLink() || folder.isJunction()) continue;
            const QString study = safeOptimizationPath(runs, folder.fileName());
            if (study.isEmpty() || m_optimizationTasks->findData(study) >= 0) continue;
            const QJsonObject meta = loadOptimizationJson(QDir(study).filePath(QStringLiteral("study.json")));
            if (meta.isEmpty()) continue;
            const QString owner = meta.value(QStringLiteral("profileId")).toString();
            if (owner != profileId && !(owner.isEmpty() && profileCount == 1)) continue;
            m_optimizationTasks->addItem(folder.fileName() + QStringLiteral(" · 旧任务"), study);
        }
        // Preserve access to the profile's recorded lastStudy without moving it.
        const auto document = loadOptimizationJson(QDir(project).filePath(
            QStringLiteral("optimization.json")));
        for (const auto& item : document.value(QStringLiteral("profiles")).toArray()) {
            const auto profile = item.toObject();
            if (profile.value(QStringLiteral("id")).toString() != profileId) continue;
            const QString historical = safeOptimizationPath(project,
                profile.value(QStringLiteral("lastStudy")).toString());
            if (!historical.isEmpty() &&
                historical.startsWith(runs + QLatin1Char('/'), Qt::CaseInsensitive) &&
                QFileInfo::exists(QDir(historical).filePath(QStringLiteral("study.json"))) &&
                m_optimizationTasks->findData(historical) < 0)
                m_optimizationTasks->addItem(
                    QFileInfo(historical).fileName() + QStringLiteral(" · 旧任务"), historical);
            break;
        }
    }
    const int previous = m_optimizationTasks->findData(keep);
    if (previous >= 0) m_optimizationTasks->setCurrentIndex(previous);
    refreshOptimizationEvaluations();
}

void PostDisplayControlWidget::refreshOptimizationEvaluations()
{
    const QString keep = m_optimizationEvaluations->currentData().toString();
    const QSignalBlocker block(m_optimizationEvaluations);
    m_optimizationEvaluations->clear();
    const QString study = m_optimizationTasks->currentData().toString();
    if (study.isEmpty()) {
        m_optimizationLoad->setEnabled(false);
        m_optimizationStatus->setText(m_optimizationProfiles->count() == 0
            ? QStringLiteral("当前工程没有优化方案记录。")
            : QStringLiteral("当前方案尚无已保存的优化任务。"));
        return;
    }
    const QString cases = safeOptimizationPath(study, QStringLiteral("cases"));
    const QString evalPath = QDir(study).filePath(QStringLiteral("evaluations"));
    const auto studyConfig = loadOptimizationJson(QDir(study).filePath(QStringLiteral("study.json")))
        .value(QStringLiteral("config")).toObject();
    const QString objective = studyConfig.value(QStringLiteral("objective")).toString();
    int index = 0, available = 0;
    int bestRow = -1;
    std::optional<double> bestScore;
    struct Row { QString path; QJsonObject record; };
    QVector<Row> rows;
    for (const auto& file : QDir(evalPath).entryInfoList(
             {QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
        const auto record = loadOptimizationJson(file.absoluteFilePath());
        if (record.value(QStringLiteral("status")) == QStringLiteral("completed"))
            rows.append({file.absoluteFilePath(), record});
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        const auto x = a.record.value(QStringLiteral("started")).toString();
        const auto y = b.record.value(QStringLiteral("started")).toString();
        return x == y ? a.path < b.path : x < y;
    });
    for (const Row& row : rows) {
        const auto& record = row.record;
        const QString savedPath = record.value(QStringLiteral("directory")).toString();
        const QString relativePath = record.value(QStringLiteral("relativeDirectory")).toString();
        QString directory = relativePath.isEmpty() ? QString()
            : safeOptimizationPath(study, relativePath);
        if (directory.isEmpty()) directory = safeOptimizationPath(study, savedPath);
        // Older evaluation records contain absolute paths. After moving a
        // project, recover by the exact eval-* folder name INSIDE this study;
        // never follow or load the original external absolute path.
        if (directory.isEmpty() && !cases.isEmpty()) {
            const QString basename = QFileInfo(savedPath).fileName();
            if (basename.startsWith(QStringLiteral("eval-")) &&
                !basename.contains(QLatin1Char('/')) &&
                !basename.contains(QLatin1Char('\\')))
                directory = safeOptimizationPath(cases, basename);
        }
        const bool safeCase = !cases.isEmpty() && !directory.isEmpty() &&
            directory.startsWith(cases + QLatin1Char('/'), Qt::CaseInsensitive) &&
            QFileInfo::exists(QDir(directory).filePath(QStringLiteral("case.yaml")));
        const bool hasField = safeCase &&
            record.value(QStringLiteral("fieldResults")) != QStringLiteral("removed") &&
            !OptimizationFieldResults::sourceDirectory(directory, QStringLiteral("T")).isEmpty();
        const auto metric = record.value(QStringLiteral("metrics")).toObject().value(objective);
        const QString value = metric.isDouble()
            ? QStringLiteral(" · %1=%2").arg(objective).arg(metric.toDouble(), 0, 'g', 7)
            : QString();
        const QString label = QStringLiteral("评价 %1%2%3")
            .arg(++index).arg(value, hasField ? QString() : QStringLiteral(" · 仅指标（无云图）"));
        m_optimizationEvaluations->addItem(label, safeCase ? directory : QString());
        m_optimizationEvaluations->setItemData(index - 1, hasField, Qt::UserRole + 1);
        if (hasField) ++available;
        const auto score = OptimizationResultCatalog::singleObjectiveScore(record, studyConfig);
        if (score && (!bestScore || *score < *bestScore)) {
            bestRow = index - 1;
            bestScore = score;
        }
    }
    if (bestRow >= 0)
        m_optimizationEvaluations->setItemText(bestRow,
            QStringLiteral("★ 最优 · ") + m_optimizationEvaluations->itemText(bestRow));
    const int previous = m_optimizationEvaluations->findData(keep);
    if (previous >= 0) m_optimizationEvaluations->setCurrentIndex(previous);
    else if (bestRow >= 0 && m_optimizationEvaluations->itemData(bestRow, Qt::UserRole + 1).toBool())
        m_optimizationEvaluations->setCurrentIndex(bestRow);
    else {
        for (int i = 0; i < m_optimizationEvaluations->count(); ++i) {
            if (m_optimizationEvaluations->itemData(i, Qt::UserRole + 1).toBool()) {
                m_optimizationEvaluations->setCurrentIndex(i);
                break;
            }
        }
    }
    if (keep.isEmpty() || previous < 0) {
        const QString field = objective == QStringLiteral("U_max") ? QStringLiteral("U_mag")
                            : objective == QStringLiteral("p_drop") ? QStringLiteral("p")
                            : QStringLiteral("T");
        const int fieldIndex = m_optimizationField->findData(field);
        if (fieldIndex >= 0) m_optimizationField->setCurrentIndex(fieldIndex);
    }
    m_optimizationStatus->setText(QStringLiteral("本任务共 %1 次成功评价，%2 次保留云图。"
        "选择评价与物理量后点击“加载云图”。仅指标的记录仍可在优化结果中查看参数和目标值。")
        .arg(index).arg(available));
    syncOptimizationLoadState();
}

void PostDisplayControlWidget::syncOptimizationLoadState()
{
    const bool hasAny = m_optimizationEvaluations->currentData(Qt::UserRole + 1).toBool();
    const QString caseDir = m_optimizationEvaluations->currentData().toString();
    const bool available = hasAny && !caseDir.isEmpty() &&
        !OptimizationFieldResults::sourceDirectory(
            caseDir, m_optimizationField->currentData().toString()).isEmpty();
    m_optimizationLoad->setEnabled(available);
    m_optimizationLoad->setToolTip(available ? QString()
        : QStringLiteral("该评价未找到可读取的 VTK 时间序列；请检查求解输出或场结果保留策略。"));
}

void PostDisplayControlWidget::rebuildMeshFilterLists()
{
    auto update = [](QListWidget* list, QGroupBox* group, const QString& dimension) {
        if (!list || !group) return;
        const QString prefix = QStringLiteral("post.result.filter.%1").arg(dimension);
        const auto counts = PublicVariables::instance().get(prefix + QStringLiteral(".counts")).toMap();
        const auto selected = postIntSetFromString(
            PublicVariables::instance().get(prefix + QStringLiteral(".checked")).toString());
        const QSignalBlocker blocker(list);
        list->clear();
        QList<int> ids;
        ids.reserve(counts.size());
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
            bool ok = false;
            const int id = it.key().toInt(&ok);
            if (ok) ids.append(id);
        }
        std::sort(ids.begin(), ids.end());
        for (int number : ids) {
            const QString key = QString::number(number);
            auto* item = new QListWidgetItem(
                QStringLiteral("%1（%2 个单元）").arg(key).arg(counts.value(key).toLongLong()), list);
            item->setData(Qt::UserRole, number);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(selected.contains(number) ? Qt::Checked : Qt::Unchecked);
        }
        group->setVisible(list->count() > 0);
    };
    update(m_materialFilterList, m_materialFilterGroup, QStringLiteral("matype"));
    update(m_layerFilterList, m_layerFilterGroup, QStringLiteral("layer"));
}

void PostDisplayControlWidget::commitMeshFilter(QListWidget* list, const QString& dimension)
{
    if (!list || m_syncing) return;
    QSet<int> selected;
    for (int i = 0; i < list->count(); ++i) {
        const auto* item = list->item(i);
        if (item->checkState() == Qt::Checked)
            selected.insert(item->data(Qt::UserRole).toInt());
    }
    const QString key = QStringLiteral("post.result.filter.%1.checked").arg(dimension);
    PublicVariables::instance().set(
        key, postResultFilterIntSetText(selected), QStringLiteral("project_dir"));
    PublicVariables::instance().set(
        QStringLiteral("post.result.filter.custom"), true, QStringLiteral("project_dir"));
    // Checkboxes apply immediately. Enable filtering without emitting a
    // second full refresh, then notify with the actual selected values so the
    // post-processing controller can recognize subsequent changes correctly.
    if (!ui->followMeshFilterCheckBox->isChecked()) {
        const QSignalBlocker blocker(ui->followMeshFilterCheckBox);
        ui->followMeshFilterCheckBox->setChecked(true);
        postSceneStyle().followMeshFilter = true;
    }
    EventManager::instance().sendEvent(postResultFilterChangedEvent(), {
        {QStringLiteral("matype"), PublicVariables::instance().get(
            QStringLiteral("post.result.filter.matype.checked")).toString()},
        {QStringLiteral("layer"), PublicVariables::instance().get(
            QStringLiteral("post.result.filter.layer.checked")).toString()}
    });
    syncRangeControls();
}

PostDisplayControlWidget::~PostDisplayControlWidget()
{
    removeScalarBarDragInteraction();
    delete ui;
}

void PostDisplayControlWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshOptimizationProfiles();
    syncFromState();
}

void PostDisplayControlWidget::syncFromState()
{
    QScopedValueRollback<bool> guard(m_syncing, true);

    const PostScalarBarStyle& bar = postScalarBarStyle();
    const PostContourStyle& contour = postContourStyle();

    ui->showResultsCheckBox->setChecked(postSceneStyle().visible);

    const int displayModeIndex = ui->displayModeComboBox->findData(postSceneStyle().representationMode);
    ui->displayModeComboBox->setCurrentIndex(displayModeIndex >= 0 ? displayModeIndex : 0);
    const bool showGridStrength = postSceneStyle().representationMode == 1;
    if (auto* gridLabel = ui->visibilityGroupBox->findChild<QLabel*>(QStringLiteral("postGridStrengthLabel")))
        gridLabel->setVisible(showGridStrength);
    m_gridLineStrengthSpinBox->setVisible(showGridStrength);
    ui->followMeshFilterCheckBox->setChecked(postSceneStyle().followMeshFilter);
    ui->showScalarBarCheckBox->setChecked(bar.visible);
    ui->scalarBarTitleEdit->setText(bar.customTitle);
    m_reverseColorsCheckBox->setChecked(bar.reverseColors);
    m_gridLineStrengthSpinBox->setValue(postSceneStyle().gridLineStrength);
    ui->showContourCheckBox->setChecked(contour.enabled);
    const int contourModeIndex = m_contourModeComboBox->findData(contour.monochrome ? 1 : 0);
    m_contourModeComboBox->setCurrentIndex(contourModeIndex >= 0 ? contourModeIndex : 0);

    ui->titleFontSpinBox->setValue(bar.titleFont);
    ui->labelFontSpinBox->setValue(bar.labelFont);
    ui->precisionSpinBox->setValue(bar.precision);
    ui->tickCountSpinBox->setValue(bar.tickCount);
    ui->barWidthSpinBox->setValue(bar.widthPercent);
    ui->barHeightSpinBox->setValue(bar.heightPercent);

    ui->contourLevelSpinBox->setValue(contour.levels);
    ui->contourLabelsCheckBox->setChecked(contour.labels);
    ui->contourLabelFontSpinBox->setValue(contour.labelFont);

    syncRangeControls();
    if (m_visualService)
    {
        m_visualService->setGroupVisible(QStringLiteral("post"), postSceneStyle().visible, false);
        applyPostSceneRepresentation(m_visualService, false);
    }
    installScalarBarDragInteraction();
    applyScalarBarAppearance(false);
}

void PostDisplayControlWidget::syncRangeControls()
{
    QScopedValueRollback<bool> guard(m_syncing, true);

    const PostDisplayFieldContext& context = postDisplayFieldContext();
    const bool hasPartitions = !PublicVariables::instance().get(QStringLiteral("post.result.filter.matype.counts")).toMap().isEmpty()
                            || !PublicVariables::instance().get(QStringLiteral("post.result.filter.layer.counts")).toMap().isEmpty();
    // No material/layer indices: do not occupy the narrow right dock with
    // unavailable controls or a permanently disabled "filter" action.
    ui->followMeshFilterCheckBox->setVisible(hasPartitions);
    ui->meshFilterButton->setVisible(hasPartitions);
    ui->followMeshFilterCheckBox->setEnabled(hasPartitions);
    ui->meshFilterButton->setEnabled(hasPartitions);
    if (!hasPartitions && ui->meshFilterButton->isChecked())
        ui->meshFilterButton->setChecked(false);
    if (m_filterPanel && m_filterPanel->isVisible())
        rebuildMeshFilterLists();
    ui->meshFilterButton->setToolTip(hasPartitions ? QString() : QStringLiteral("当前结果没有材料或分层分区。"));
    ui->rangeGroupBox->setEnabled(context.valid);
    ui->scalarBarGroupBox->setEnabled(context.valid && context.supportsScalarBar);
    ui->showScalarBarCheckBox->setEnabled(context.valid && context.supportsScalarBar);
    ui->contourGroupBox->setEnabled(context.valid && context.supportsContours);
    ui->showContourCheckBox->setEnabled(context.valid && context.supportsContours);
    m_contourModeComboBox->setEnabled(context.valid && context.supportsContours);

    const PostMeshFilterReport& filterReport = postMeshFilterReport();
    const bool showFilterStatus = postSceneStyle().followMeshFilter &&
                                  filterReport.customFilter &&
                                  !filterReport.message.isEmpty();
    ui->meshFilterStatusLabel->setVisible(showFilterStatus);
    ui->meshFilterStatusLabel->setText(showFilterStatus ? filterReport.message : QString());

    if (!context.valid)
    {
        ui->currentFieldValueLabel->setText(QStringLiteral("未选择结果"));
        ui->rangeMinSpinBox->setValue(0.0);
        ui->rangeMaxSpinBox->setValue(1.0);
        ui->autoRangeCheckBox->setChecked(true);
        ui->rangeMinSpinBox->setEnabled(false);
        ui->rangeMaxSpinBox->setEnabled(false);
        if (m_visualService)
            m_visualService->showScalarBar(false, false);
        return;
    }

    ui->currentFieldValueLabel->setText(ResultDisplayNames::displayName(context.fieldName));
    PostFieldRangeStyle& range = postFieldRangeStyle(
        context.fieldName, context.dataMinimum, context.dataMaximum);
    ui->autoRangeCheckBox->setChecked(range.automatic);
    ui->rangeMinSpinBox->setValue(!range.automatic && range.initialized ? range.minimum : context.dataMinimum);
    ui->rangeMaxSpinBox->setValue(!range.automatic && range.initialized ? range.maximum : context.dataMaximum);
    ui->rangeMinSpinBox->setEnabled(!range.automatic);
    ui->rangeMaxSpinBox->setEnabled(!range.automatic);

    const bool labelsAvailable = context.supportsContours && context.supportsContourLabels;
    ui->contourLabelsCheckBox->setEnabled(labelsAvailable);
    ui->contourLabelFontSpinBox->setEnabled(labelsAvailable && postContourStyle().labels);
}

void PostDisplayControlWidget::applyScalarBarAppearance(bool renderNow)
{
    if (!m_visualService)
        return;
    if (vtkScalarBarActor* scalarBar = m_visualService->scalarBarActor())
    {
        applyStandardPostScalarBar(scalarBar);
        const PostDisplayFieldContext& context = postDisplayFieldContext();
        const QString automaticTitle = context.valid
                                           ? ResultDisplayNames::scalarBarName(context.fieldName)
                                           : QString();
        const QString title = resolvedPostScalarBarTitle(automaticTitle);
        scalarBar->SetTitle(title.toUtf8().constData());
        scalarBar->Modified();
    }
    m_visualService->showScalarBar(postScalarBarShouldBeVisible(), false);
    if (renderNow)
        m_visualService->render();
}

void PostDisplayControlWidget::notifyRefresh(const QString& reason)
{
    notifyPostDisplaySettingsChanged(reason);
}


void PostDisplayControlWidget::installScalarBarDragInteraction()
{
    if (!m_visualService || !m_scalarBarDragCallback || m_middlePressObserverId != 0)
        return;
    vtkRenderWindowInteractor* interactor = m_visualService->interactor();
    if (!interactor)
        return;

    constexpr float priority = 1.0f;
    m_middlePressObserverId = interactor->AddObserver(
        vtkCommand::MiddleButtonPressEvent, m_scalarBarDragCallback, priority);
    m_mouseMoveObserverId = interactor->AddObserver(
        vtkCommand::MouseMoveEvent, m_scalarBarDragCallback, priority);
    m_middleReleaseObserverId = interactor->AddObserver(
        vtkCommand::MiddleButtonReleaseEvent, m_scalarBarDragCallback, priority);
}

void PostDisplayControlWidget::removeScalarBarDragInteraction()
{
    vtkRenderWindowInteractor* interactor = m_visualService ? m_visualService->interactor() : nullptr;
    if (interactor)
    {
        if (m_middlePressObserverId != 0)
            interactor->RemoveObserver(m_middlePressObserverId);
        if (m_mouseMoveObserverId != 0)
            interactor->RemoveObserver(m_mouseMoveObserverId);
        if (m_middleReleaseObserverId != 0)
            interactor->RemoveObserver(m_middleReleaseObserverId);
    }
    m_middlePressObserverId = 0;
    m_mouseMoveObserverId = 0;
    m_middleReleaseObserverId = 0;
    m_draggingScalarBar = false;
}

void PostDisplayControlWidget::scalarBarDragCallback(vtkObject*, unsigned long eventId,
                                                       void* clientData, void*)
{
    auto* self = static_cast<PostDisplayControlWidget*>(clientData);
    if (!self || !self->m_scalarBarDragCallback)
        return;
    self->m_scalarBarDragCallback->AbortFlagOff();
    if (self->handleScalarBarDragEvent(eventId))
        self->m_scalarBarDragCallback->AbortFlagOn();
}

bool PostDisplayControlWidget::handleScalarBarDragEvent(unsigned long eventId)
{
    if (!m_visualService || !isPostViewActive())
        return false;

    vtkRenderWindowInteractor* interactor = m_visualService->interactor();
    vtkRenderWindow* renderWindow = m_visualService->renderWindow();
    vtkRenderer* renderer = m_visualService->renderer();
    vtkScalarBarActor* scalarBar = m_visualService->scalarBarActor();
    if (!interactor || !renderWindow || !renderer || !scalarBar ||
        scalarBar->GetVisibility() == 0)
    {
        m_draggingScalarBar = false;
        return false;
    }

    int* eventPosition = interactor->GetEventPosition();
    int* windowSize = renderWindow->GetSize();
    double viewport[4];
    renderer->GetViewport(viewport);
    const double viewportWidth = (viewport[2] - viewport[0]) * windowSize[0];
    const double viewportHeight = (viewport[3] - viewport[1]) * windowSize[1];
    if (viewportWidth <= 0.0 || viewportHeight <= 0.0)
        return false;

    const double localX = (eventPosition[0] - viewport[0] * windowSize[0]) / viewportWidth;
    const double localY = (eventPosition[1] - viewport[1] * windowSize[1]) / viewportHeight;
    const double* position = scalarBar->GetPosition();
    const double width = scalarBar->GetWidth();
    const double height = scalarBar->GetHeight();

    if (eventId == vtkCommand::MiddleButtonPressEvent)
    {
        constexpr double tolerance = 0.02;
        const bool hit = localX >= position[0] - tolerance &&
                         localX <= position[0] + width + tolerance &&
                         localY >= position[1] - tolerance &&
                         localY <= position[1] + height + tolerance;
        if (!hit)
            return false;
        m_draggingScalarBar = true;
        m_dragOffsetX = localX - position[0];
        m_dragOffsetY = localY - position[1];
        return true;
    }

    if (eventId == vtkCommand::MouseMoveEvent)
    {
        if (!m_draggingScalarBar)
            return false;
        const double x = qBound(0.0, localX - m_dragOffsetX, std::max(0.0, 1.0 - width));
        const double y = qBound(0.0, localY - m_dragOffsetY, std::max(0.0, 1.0 - height));
        scalarBar->SetPosition(x, y);
        PostScalarBarStyle& style = postScalarBarStyle();
        style.hasCustomPosition = true;
        style.positionX = x;
        style.positionY = y;
        scalarBar->Modified();
        renderWindow->Render();
        return true;
    }

    if (eventId == vtkCommand::MiddleButtonReleaseEvent && m_draggingScalarBar)
    {
        m_draggingScalarBar = false;
        return true;
    }
    return false;
}
