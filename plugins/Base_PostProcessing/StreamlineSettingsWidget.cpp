#include "StreamlineSettingsWidget.h"
#include "PostComboBoxPerformance.h"
#include "PostResultAutoPrepare.h"
#include "PostResultSelectionUtils.h"
#include "PostSettingsAppearance.h"
#include "PostTecplotUtils.h"
#include "PostVisualUtils.h"
#include "ResultDisplayNames.h"
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QSizePolicy>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>
#include <vtkActor.h>
#include <vtkCallbackCommand.h>
#include <vtkCell.h>
#include <vtkCellData.h>
#include <vtkCellDataToPointData.h>
#include <vtkCommand.h>
#include <vtkDataArray.h>
#include <vtkDataObject.h>
#include <vtkDoubleArray.h>
#include <vtkLookupTable.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRungeKutta45.h>
#include <vtkScalarBarActor.h>
#include <vtkStreamTracer.h>
#include <vtkUnstructuredGrid.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

StreamlineSettingsWidget::StreamlineSettingsWidget(VisualWidgetService* service)
    : BasePage(QStringLiteral("streamline")), m_service(service)
{
    PostSettingsAppearance::apply(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(9, 9, 9, 9);
    layout->setSpacing(8);
    layout->setAlignment(Qt::AlignTop);

    // Keep the column responsive to the dock width. Qt::AlignLeft on the
    // outer addWidget() would constrain it to sizeHint() even when the dock
    // has substantially more horizontal room.
    auto* column = new QWidget(this);
    column->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->setSpacing(8);
    m_editor = new QWidget(column);
    m_editor->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* sections = new QVBoxLayout(m_editor);
    sections->setContentsMargins(0, 0, 0, 0);
    sections->setSpacing(8);

    // Three compact sections rather than a single wide form. In particular,
    // the three coordinate editors must never sit beside one another in a dock.
    auto* resultBox = new QGroupBox(QStringLiteral("结果"), m_editor);
    auto* resultForm = new QFormLayout(resultBox);
    resultForm->setRowWrapPolicy(QFormLayout::WrapLongRows);
    resultForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    resultForm->setHorizontalSpacing(8);
    resultForm->setVerticalSpacing(6);
    sections->addWidget(resultBox);

    m_analysisCombo = new QComboBox(resultBox);
    m_stageCombo = new QComboBox(resultBox);
    m_timeCombo = new QComboBox(resultBox);
    m_stepCombo = new QComboBox(resultBox);
    for (auto* combo : {m_analysisCombo, m_stageCombo, m_timeCombo, m_stepCombo}) {
        configurePostResultCombo(combo);
        combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    resultForm->addRow(QStringLiteral("计算分析"), m_analysisCombo);
    resultForm->addRow(QStringLiteral("计算区域"), m_stageCombo);
    resultForm->addRow(QStringLiteral("时间步"), m_timeCombo);
    resultForm->addRow(QStringLiteral("结果文件"), m_stepCombo);

    auto* parameterBox = new QGroupBox(QStringLiteral("流线参数"), m_editor);
    m_parameterForm = new QFormLayout(parameterBox);
    m_parameterForm->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_parameterForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_parameterForm->setHorizontalSpacing(8);
    m_parameterForm->setVerticalSpacing(6);
    sections->addWidget(parameterBox);

    m_count = new QSpinBox(parameterBox);
    m_count->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_count->setRange(1, 500);
    m_count->setValue(30);
    m_parameterForm->addRow(QStringLiteral("流线数量"), m_count);

    m_width = new QDoubleSpinBox(parameterBox);
    m_width->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_width->setRange(0.5, 10);
    m_width->setDecimals(1);
    m_width->setSingleStep(0.5);
    m_width->setValue(2);
    m_parameterForm->addRow(QStringLiteral("线宽"), m_width);

    m_vector = new QComboBox(parameterBox);
    m_vector->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_parameterForm->addRow(QStringLiteral("速度向量"), m_vector);
    const QStringList axes{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    for (int i = 0; i < 3; ++i) {
        m_components[i] = new QComboBox(parameterBox);
        m_components[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_parameterForm->addRow(QStringLiteral("速度分量 %1").arg(axes[i]), m_components[i]);
    }

    m_direction = new QComboBox(parameterBox);
    m_direction->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_direction->addItems({QStringLiteral("顺流"), QStringLiteral("逆流"),
                           QStringLiteral("双向")});
    m_direction->setCurrentIndex(2);
    m_parameterForm->addRow(QStringLiteral("积分方向"), m_direction);

    m_steps = new QSpinBox(parameterBox);
    m_steps->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_steps->setRange(1, 100000);
    m_steps->setValue(2000);
    m_parameterForm->addRow(QStringLiteral("最大积分步数"), m_steps);

    m_length = new QDoubleSpinBox(parameterBox);
    m_length->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_length->setRange(0, 1e12);
    m_length->setDecimals(6);
    m_length->setSpecialValueText(QStringLiteral("自动"));
    m_parameterForm->addRow(QStringLiteral("流线长度（m）"), m_length);

    auto* seedBox = new QGroupBox(QStringLiteral("起点设置"), m_editor);
    m_seedForm = new QFormLayout(seedBox);
    m_seedForm->setRowWrapPolicy(QFormLayout::WrapLongRows);
    m_seedForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_seedForm->setHorizontalSpacing(8);
    m_seedForm->setVerticalSpacing(6);
    sections->addWidget(seedBox);

    m_seedMode = new QComboBox(seedBox);
    m_seedMode->addItems({QStringLiteral("自动"), QStringLiteral("点"),
                          QStringLiteral("线"), QStringLiteral("平面")});
    m_seedMode->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_seedForm->addRow(QStringLiteral("起点方式"), m_seedMode);

    for (int p = 0; p < 3; ++p) {
        auto* host = new QWidget(seedBox);
        host->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto* coordinates = new QFormLayout(host);
        coordinates->setContentsMargins(0, 0, 0, 0);
        coordinates->setHorizontalSpacing(8);
        coordinates->setVerticalSpacing(3);
        coordinates->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        coordinates->setRowWrapPolicy(QFormLayout::WrapLongRows);
        for (int i = 0; i < 3; ++i) {
            auto* spin = new QDoubleSpinBox(host);
            spin->setDecimals(6);
            spin->setRange(-1e12, 1e12);
            spin->setKeyboardTracking(false);
            spin->setToolTip(axes[i] + QStringLiteral("（m）"));
            spin->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            m_positions[p][i] = spin;
            // One axis per row: no three-column minimum-width explosion.
            coordinates->addRow(axes[i], spin);
            connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                    [this](double) {
                        if (!m_updatingControls) {
                            m_savedCoordinates = true;
                            m_coordinatesInitialized = true;
                        }
                    });
        }
        m_positionRows[p] = host;
        m_seedForm->addRow(QStringList{QStringLiteral("起点坐标"),
                                       QStringLiteral("线端点"),
                                       QStringLiteral("平面端点")}[p], host);
    }

    columnLayout->addWidget(m_editor);
    connect(m_seedMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { updateSeedInputs(); });
    connect(m_vector, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { updateComponentRowsVisibility(); });
    updateSeedInputs();
    updateComponentRowsVisibility();

    auto* buttons = new QHBoxLayout;
    m_generate = new QPushButton(QStringLiteral("重新生成"), column);
    m_stop = new QPushButton(QStringLiteral("停止"), column);
    m_stop->setEnabled(false);
    buttons->addWidget(m_generate);
    buttons->addWidget(m_stop);
    columnLayout->addLayout(buttons);
    m_status = new QLabel(column);
    m_status->setWordWrap(true);
    columnLayout->addWidget(m_status);
    // The dock provides the width; only the vertical position is top-aligned.
    // Do not use Qt::AlignLeft here: it silently disables horizontal filling.
    layout->addWidget(column, 0, Qt::AlignTop);
    layout->addStretch();

    connect(m_generate, &QPushButton::clicked, this, [this] { generate(); });
    connect(m_stop, &QPushButton::clicked, this, [this] { if (m_cancel) m_cancel->store(true); });
    connect(m_analysisCombo, QOverload<int>::of(&QComboBox::activated), this,
            [this](int) { onAnalysisChanged(); });
    connect(m_stageCombo, QOverload<int>::of(&QComboBox::activated), this,
            [this](int) { onStageChanged(); });
    connect(m_timeCombo, QOverload<int>::of(&QComboBox::activated), this,
            [this](int) { onTimeChanged(); });
    connect(m_stepCombo, QOverload<int>::of(&QComboBox::activated), this,
            [this](int) { onStepChanged(); });
    connect(m_width, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double) { if (m_lines && m_active) display(); });
    EventManager::instance().registerHandler(postDisplaySettingsChangedEvent(), this,
        [this](const QVariantMap&) { if (m_active && m_lines) display(); });
}

StreamlineSettingsWidget::~StreamlineSettingsWidget()
{
    if (m_cancel) m_cancel->store(true);
    if (m_thread) {
        m_thread->quit();
        m_thread->wait();
        delete m_thread;
    }
    if (m_service)
        removeActorByService(m_service, postActorId(getUuid(), QStringLiteral("streamline")), false);
}

void StreamlineSettingsWidget::busy(bool working)
{
    m_editor->setEnabled(!working);
    m_generate->setEnabled(!working);
    m_stop->setEnabled(working);
}

void StreamlineSettingsWidget::updateSeedInputs()
{
    const int mode = m_seedMode->currentIndex();
    auto* form = m_seedForm;
    const bool visible[3] = {mode != 0, mode >= 2, mode == 3};
    m_count->setEnabled(mode != 1);
    for (int i = 0; i < 3; ++i) {
        m_positionRows[i]->setVisible(visible[i]);
        if (auto* label = form->labelForField(m_positionRows[i]))
            label->setVisible(visible[i]);
    }
}

void StreamlineSettingsWidget::updateComponentRowsVisibility()
{
    const bool manualComponents = m_vector->currentData().toString().isEmpty();
    auto* form = m_parameterForm;
    for (auto* combo : m_components) {
        combo->setVisible(manualComponents);
        if (auto* label = form->labelForField(combo))
            label->setVisible(manualComponents);
    }
}

QString StreamlineSettingsWidget::currentFilePath() const
{
    return m_stepCombo ? m_stepCombo->currentData().toString() : QString();
}

void StreamlineSettingsWidget::refreshResultGroups()
{
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    const QVector<PostResultAutoPrepare::ResultGroup> groups =
        PostResultAutoPrepare::resultGroups(project);

    QString preferredDir = m_preferredResultDir;
    QString preferredAnalysis = m_preferredAnalysis;
    if (preferredDir.isEmpty() && !m_preferredFile.isEmpty()) {
        for (const auto& group : groups) {
            const auto files = PostResultAutoPrepare::resultFiles(project, group.sourcePath, true);
            for (const auto& file : files) {
                if (QDir::cleanPath(file.filePath).compare(
                        QDir::cleanPath(m_preferredFile), Qt::CaseInsensitive) == 0) {
                    preferredDir = group.sourcePath;
                    preferredAnalysis = group.analysisKey;
                    if (m_preferredTimeKey.isEmpty())
                        m_preferredTimeKey = file.frameKey;
                    break;
                }
            }
            if (!preferredDir.isEmpty()) break;
        }
    }
    if (preferredAnalysis.isEmpty() && !preferredDir.isEmpty())
        preferredAnalysis = PostResultSelectionUtils::analysisKeyForSource(groups, preferredDir);

    PostResultSelectionUtils::populateAnalysisCombo(m_analysisCombo, groups, preferredAnalysis);
    const QString selectedAnalysis = PostResultSelectionUtils::selectedAnalysisKey(m_analysisCombo);
    PostResultSelectionUtils::populateStageCombo(m_stageCombo, groups, selectedAnalysis, preferredDir);

    // 流线需要速度场：若当前默认选到固体区或全部区域（公共字段），
    // 且同一分析下存在流体区，则自动切换到流体区。
    const QString currentDir = m_stageCombo->currentData().toString();
    bool currentLacksVelocity = false;
    QString fluidDir;
    for (const auto& group : groups) {
        if (!selectedAnalysis.isEmpty() && group.analysisKey != selectedAnalysis)
            continue;
        if (group.regionType == QLatin1String("fluid") && fluidDir.isEmpty())
            fluidDir = group.sourcePath;
        if (QDir::cleanPath(group.sourcePath).compare(
                QDir::cleanPath(currentDir), Qt::CaseInsensitive) == 0 &&
            (group.regionType == QLatin1String("solid") ||
             group.stageName.contains(QStringLiteral("全部区域")))) {
            currentLacksVelocity = true;
        }
    }
    if (currentLacksVelocity && !fluidDir.isEmpty()) {
        const int idx = m_stageCombo->findData(fluidDir);
        if (idx >= 0) {
            const QSignalBlocker blocker(m_stageCombo);
            m_stageCombo->setCurrentIndex(idx);
        }
    }

    const QString stageDir = m_stageCombo->currentData().toString();
    PostResultSelectionUtils::populateTimeCombo(m_timeCombo, project, stageDir, m_preferredTimeKey, true);
    PostResultSelectionUtils::populateResultCombo(
        m_stepCombo, project, stageDir,
        PostResultSelectionUtils::selectedFrameKey(m_timeCombo),
        m_preferredFile, true);
}

void StreamlineSettingsWidget::onAnalysisChanged()
{
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    const QVector<PostResultAutoPrepare::ResultGroup> groups =
        PostResultAutoPrepare::resultGroups(project);
    const QString selectedAnalysis = PostResultSelectionUtils::selectedAnalysisKey(m_analysisCombo);
    PostResultSelectionUtils::populateStageCombo(m_stageCombo, groups, selectedAnalysis, QString());

    // 切换分析时也优先落到该分析的流体区。
    QString fluidDir;
    for (const auto& group : groups) {
        if (group.analysisKey == selectedAnalysis && group.regionType == QLatin1String("fluid")) {
            fluidDir = group.sourcePath;
            break;
        }
    }
    if (!fluidDir.isEmpty()) {
        const int idx = m_stageCombo->findData(fluidDir);
        if (idx >= 0) {
            const QSignalBlocker blocker(m_stageCombo);
            m_stageCombo->setCurrentIndex(idx);
        }
    }
    onStageChanged();
}

void StreamlineSettingsWidget::onStageChanged()
{
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    const QString stageDir = m_stageCombo->currentData().toString();
    const QString previousTime = PostResultSelectionUtils::selectedFrameKey(m_timeCombo);
    PostResultSelectionUtils::populateTimeCombo(m_timeCombo, project, stageDir, previousTime, true);
    onTimeChanged();
}

void StreamlineSettingsWidget::onTimeChanged()
{
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    const QString stageDir = m_stageCombo->currentData().toString();
    const QString previousName = m_stepCombo->currentText();
    PostResultSelectionUtils::populateResultCombo(
        m_stepCombo, project, stageDir,
        PostResultSelectionUtils::selectedFrameKey(m_timeCombo),
        QString(), true);
    const int sameName = m_stepCombo->findText(previousName);
    if (sameName >= 0) {
        const QSignalBlocker blocker(m_stepCombo);
        m_stepCombo->setCurrentIndex(sameName);
    }
    onStepChanged();
}

void StreamlineSettingsWidget::onStepChanged()
{
    PostResultSelectionUtils::rememberBasicSelection(m_analysisCombo, m_stageCombo, m_timeCombo, m_stepCombo);
    m_preferredAnalysis = PostResultSelectionUtils::selectedAnalysisKey(m_analysisCombo);
    m_preferredResultDir = m_stageCombo->currentData().toString();
    m_preferredTimeKey = PostResultSelectionUtils::selectedFrameKey(m_timeCombo);
    m_preferredFile = currentFilePath();
    m_grid = nullptr;
    m_lines = nullptr;
    m_loadedFile.clear();
    m_loadedFileSize = -1;
    m_regenerateOnLoad = true;
    if (m_service) {
        removeActorByService(m_service, postActorId(getUuid(), QStringLiteral("streamline")), false);
        m_service->showScalarBar(false, false);
        m_service->render();
    }
    loadData();
}

void StreamlineSettingsWidget::beforeLoad()
{
    m_active = true;
    setProperty("postDisplayActive", true);
    showPostProcessingOnly(m_service, false);
    refreshResultGroups();
    const QString current = currentFilePath();
    const QFileInfo currentInfo(current);
    const bool changedOnDisk = m_grid && !current.isEmpty() &&
        (currentInfo.size() != m_loadedFileSize ||
         currentInfo.lastModified() != m_loadedFileModified);
    if (m_loadedFile != current || changedOnDisk) {
        m_grid = nullptr;
        m_lines = nullptr;
        m_loadedFile.clear();
    }
    if (m_lines) {
        display();
    } else if (!m_thread && !current.isEmpty()) {
        m_regenerateOnLoad = true;
        if (m_grid) generate();
        else loadData();
    } else if (current.isEmpty()) {
        m_status->setText(QStringLiteral("没有找到计算结果。请先完成仿真分析。"));
    }
    if (m_service) m_service->render();
}

void StreamlineSettingsWidget::beforeUnload()
{
    m_active = false;
    setProperty("postDisplayActive", false);
    if (m_cancel) m_cancel->store(true);
    if (m_service) {
        removeActorByService(m_service, postActorId(getUuid(), QStringLiteral("streamline")), false);
        m_service->showScalarBar(false, false);
    }
    setPostViewActive(false);
}

void StreamlineSettingsWidget::loadData()
{
    if (m_thread) return;
    const QString file = currentFilePath();
    if (file.isEmpty()) {
        m_status->setText(QStringLiteral("没有可读取的结果文件。"));
        return;
    }
    busy(true);
    m_status->setText(QStringLiteral("正在读取速度场…"));
    m_cancel = std::make_shared<std::atomic_bool>(false);
    struct Result {
        vtkSmartPointer<vtkUnstructuredGrid> grid;
        QString error;
    };
    auto result = std::make_shared<Result>();
    const auto cancel = m_cancel;
    m_thread = QThread::create([file, result, cancel] {
        auto grid = PostTecplotUtils::readGrid(file, &result->error);
        if (!grid || cancel->load()) return;
        // 流体求解器（如 OpenFOAM）在窄流道中常将壁面节点速度置零，
        // 优先由单元中心速度插值到节点，保证窄流道内部具有连续非零速度场。
        if (grid->GetCellData()->GetNumberOfArrays() > 0) {
            auto convert = vtkSmartPointer<vtkCellDataToPointData>::New();
            convert->SetInputData(grid);
            convert->PassCellDataOn();
            convert->Update();
            result->grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
            result->grid->ShallowCopy(convert->GetOutput());
        } else {
            result->grid = grid;
        }
    });
    QThread* thread = m_thread;
    connect(thread, &QThread::finished, this, [this, thread, result, file, cancel] {
        if (m_thread == thread) m_thread = nullptr;
        thread->deleteLater();
        busy(false);
        if (cancel->load()) {
            m_status->setText(QStringLiteral("已停止。"));
            return;
        }
        if (!result->grid) {
            m_status->setText(result->error.isEmpty() ? QStringLiteral("读取结果失败。") : result->error);
            return;
        }
        m_grid = result->grid;
        m_loadedFile = file;
        const QFileInfo fileInfo(file);
        m_loadedFileSize = fileInfo.size();
        m_loadedFileModified = fileInfo.lastModified();
        m_preferredFile = file;

        const QSignalBlocker vb(m_vector);
        m_vector->clear();
        m_vector->addItem(QStringLiteral("由 X/Y/Z 分量组装"), QString());
        for (auto* combo : m_components) combo->clear();
        m_components[2]->addItem(QStringLiteral("0（二维结果）"), QStringLiteral("__zero"));

        auto* data = m_grid->GetPointData();
        for (int i = 0; i < data->GetNumberOfArrays(); ++i) {
            auto* array = data->GetArray(i);
            if (!array || !array->GetName()) continue;
            const QString name = QString::fromUtf8(array->GetName());
            if (ResultDisplayNames::isInternalField(name)) continue;
            const QString label = ResultDisplayNames::displayName(name);
            if (array->GetNumberOfComponents() == 2 || array->GetNumberOfComponents() == 3)
                m_vector->addItem(label, name);
            if (array->GetNumberOfComponents() == 1)
                for (auto* combo : m_components) combo->addItem(label, name);
        }

        auto findVector = [this](const QStringList& names) {
            for (const auto& name : names)
                for (int i = 1; i < m_vector->count(); ++i)
                    if (!name.isEmpty() && ResultDisplayNames::keyOf(m_vector->itemData(i).toString()) ==
                        ResultDisplayNames::keyOf(name)) return i;
            return -1;
        };
        const int selectedVector = findVector({m_preferredVector, QStringLiteral("U"),
            QStringLiteral("velocity"), QStringLiteral("Velocity"), QStringLiteral("vel"),
            QStringLiteral("V")});
        m_vector->setCurrentIndex(selectedVector >= 0 ? selectedVector : 0);
        updateComponentRowsVisibility();

        const QStringList defaultNames[3] = {
            {QStringLiteral("U_x"), QStringLiteral("Ux"), QStringLiteral("u_x"),
             QStringLiteral("velocity_x"), QStringLiteral("vx"), QStringLiteral("U")},
            {QStringLiteral("U_y"), QStringLiteral("Uy"), QStringLiteral("u_y"),
             QStringLiteral("velocity_y"), QStringLiteral("vy"), QStringLiteral("V")},
            {QStringLiteral("U_z"), QStringLiteral("Uz"), QStringLiteral("u_z"),
             QStringLiteral("velocity_z"), QStringLiteral("vz"), QStringLiteral("W")}
        };
        for (int axis = 0; axis < 3; ++axis) {
            QStringList names;
            if (!m_preferredComponents.value(axis).isEmpty())
                names.append(m_preferredComponents.value(axis));
            names.append(defaultNames[axis]);
            int selected = -1;
            for (const auto& name : names) {
                for (int i = 0; i < m_components[axis]->count(); ++i) {
                    if (ResultDisplayNames::keyOf(m_components[axis]->itemData(i).toString()) ==
                        ResultDisplayNames::keyOf(name)) {
                        selected = i;
                        break;
                    }
                }
                if (selected >= 0) break;
            }
            if (axis == 2 && selected < 0) selected = 0;
            m_components[axis]->setCurrentIndex(selected);
        }

        const bool hasVector = !m_vector->currentData().toString().isEmpty();
        const bool hasComponents = m_components[0]->currentIndex() >= 0 &&
            m_components[1]->currentIndex() >= 0 && m_components[2]->currentIndex() >= 0;
        if (!hasVector && !hasComponents) {
            m_status->setText(QStringLiteral("当前区域没有速度场（请切换到流体区）。"));
            m_regenerateOnLoad = false;
            return;
        }
        if (!m_savedCoordinates) {
            m_updatingControls = true;
            // 从实际有流速的体单元中心采样默认起点/线/面端点，避免非长方体几何的包围盒坐标落在计算域外。
            std::vector<std::array<double, 3>> fluidCenters;
            const QString vecName = m_vector->currentData().toString();
            vtkDataArray* vecArr = vecName.isEmpty() ? nullptr
                : m_grid->GetPointData()->GetArray(vecName.toUtf8().constData());
            const vtkIdType nCells = m_grid->GetNumberOfCells();
            const vtkIdType stride = std::max<vtkIdType>(1, (nCells + 3999) / 4000);
            fluidCenters.reserve(static_cast<size_t>(std::min<vtkIdType>(nCells, 4000)));
            for (vtkIdType ci = 0; ci < nCells; ci += stride) {
                auto* cell = m_grid->GetCell(ci);
                if (!cell || cell->GetCellDimension() < 2) continue;
                const vtkIdType n = cell->GetNumberOfPoints();
                if (n <= 0) continue;
                std::array<double, 3> c{{0, 0, 0}};
                double spd = 0.0;
                for (vtkIdType j = 0; j < n; ++j) {
                    const vtkIdType pid = cell->GetPointId(j);
                    double xyz[3];
                    m_grid->GetPoint(pid, xyz);
                    for (int a = 0; a < 3; ++a) c[a] += xyz[a];
                    if (vecArr && vecArr->GetNumberOfComponents() >= 2) {
                        const double vx = vecArr->GetComponent(pid, 0);
                        const double vy = vecArr->GetComponent(pid, 1);
                        const double vz = vecArr->GetNumberOfComponents() >= 3 ? vecArr->GetComponent(pid, 2) : 0.0;
                        spd += std::hypot(std::hypot(vx, vy), vz);
                    }
                }
                for (int a = 0; a < 3; ++a) c[a] /= n;
                if (!vecArr || spd > 1e-12 * n)
                    fluidCenters.push_back(c);
            }
            if (fluidCenters.size() >= 3) {
                const auto& p0 = fluidCenters[fluidCenters.size() / 4];
                const auto& p1 = fluidCenters[(fluidCenters.size() * 3) / 4];
                const auto& p2 = fluidCenters[fluidCenters.size() / 2];
                for (int i = 0; i < 3; ++i) {
                    m_positions[0][i]->setValue(p0[i]);
                    m_positions[1][i]->setValue(p1[i]);
                    m_positions[2][i]->setValue(p2[i]);
                }
            } else {
                double bounds[6];
                m_grid->GetBounds(bounds);
                for (int i = 0; i < 3; ++i) {
                    const double lo = bounds[2 * i], span = bounds[2 * i + 1] - lo;
                    m_positions[0][i]->setValue(lo + span * 0.25);
                    m_positions[1][i]->setValue(lo + span * (i == 1 ? 0.75 : 0.25));
                    m_positions[2][i]->setValue(lo + span * (i == 2 ? 0.75 : 0.25));
                }
            }
            m_coordinatesInitialized = true;
            m_updatingControls = false;
        }
        m_status->clear();
        if (m_regenerateOnLoad && m_active) {
            m_regenerateOnLoad = false;
            generate();
        }
    });
    thread->start();
}

void StreamlineSettingsWidget::generate()
{
    if (m_thread) return;
    m_lines = nullptr;
    if (m_service) {
        removeActorByService(m_service, postActorId(getUuid(), QStringLiteral("streamline")), false);
        m_service->render();
    }
    if (!m_grid || m_loadedFile != currentFilePath()) {
        m_regenerateOnLoad = true;
        loadData();
        return;
    }
    const QString vectorName = m_vector->currentData().toString();
    QStringList components;
    for (auto* combo : m_components) components << combo->currentData().toString();
    if (vectorName.isEmpty() &&
        (components[0].isEmpty() || components[1].isEmpty() || components[2].isEmpty() ||
         components[0] == components[1] || components[0] == components[2] || components[1] == components[2])) {
        m_status->setText(QStringLiteral("当前区域没有可用的速度向量或速度分量。"));
        return;
    }
    std::array<std::array<double, 3>, 3> p;
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i)
            p[j][i] = m_positions[j][i]->value();
    const int mode = m_seedMode->currentIndex();
    const int count = mode == 1 ? 1 : m_count->value();
    const int direction = m_direction->currentIndex();
    const int steps = m_steps->value();
    const double length = m_length->value();
    struct Result {
        vtkSmartPointer<vtkPolyData> lines;
        QString error;
    };
    auto result = std::make_shared<Result>();
    auto source = m_grid;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    auto cancel = m_cancel;
    busy(true);
    m_status->setText(QStringLiteral("正在积分流线…"));
    m_thread = QThread::create([=] {
        auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
        grid->ShallowCopy(source);
        auto velocity = vtkSmartPointer<vtkDoubleArray>::New();
        velocity->SetName("__TMSR_velocity");
        velocity->SetNumberOfComponents(3);
        velocity->SetNumberOfTuples(grid->GetNumberOfPoints());
        auto speed = vtkSmartPointer<vtkDoubleArray>::New();
        speed->SetName("__TMSR_speed");
        speed->SetNumberOfTuples(grid->GetNumberOfPoints());
        auto* data = grid->GetPointData();
        auto* vector = vectorName.isEmpty() ? nullptr : data->GetArray(vectorName.toUtf8().constData());
        std::array<vtkDataArray*, 3> scalars{};
        for (int c = 0; c < 3; ++c)
            if (components[c] != QStringLiteral("__zero"))
                scalars[c] = data->GetArray(components[c].toUtf8().constData());
        if ((!vector && !vectorName.isEmpty()) ||
            (!vector && (!scalars[0] || !scalars[1] || (!scalars[2] && components[2] != QStringLiteral("__zero"))))) {
            result->error = QStringLiteral("结果中缺少选定的速度场。");
            return;
        }
        double maxSpeed = 0.0;
        for (vtkIdType i = 0; i < grid->GetNumberOfPoints(); ++i) {
            if ((i % 4096) == 0 && cancel->load()) return;
            double v[3];
            for (int c = 0; c < 3; ++c) {
                v[c] = vector
                    ? (c < vector->GetNumberOfComponents() ? vector->GetComponent(i, c) : 0.0)
                    : (scalars[c] ? scalars[c]->GetComponent(i, 0) : 0.0);
                if (!std::isfinite(v[c])) {
                    result->error = QStringLiteral("速度场包含非有限数值，请检查结果。");
                    return;
                }
            }
            const double mag = std::hypot(std::hypot(v[0], v[1]), v[2]);
            if (mag > maxSpeed) maxSpeed = mag;
            velocity->SetTuple(i, v);
            speed->SetValue(i, mag);
        }
        data->AddArray(velocity);
        data->SetActiveVectors("__TMSR_velocity");
        data->AddArray(speed);

        auto points = vtkSmartPointer<vtkPoints>::New();
        if (mode == 0) {
            struct Candidate { std::array<double, 3> center; double speed; };
            std::vector<Candidate> allCandidates;
            std::vector<Candidate> activeCandidates;
            const vtkIdType cells = grid->GetNumberOfCells();
            const vtkIdType stride = std::max<vtkIdType>(1, (cells + 29999) / 30000);
            allCandidates.reserve(static_cast<size_t>(std::min<vtkIdType>(cells, 30000)));
            const double activeThreshold = std::max(1e-14, maxSpeed * 1e-4);
            for (vtkIdType ci = 0; ci < cells; ci += stride) {
                if ((ci % 4096) == 0 && cancel->load()) return;
                auto* cell = grid->GetCell(ci);
                if (!cell || cell->GetCellDimension() < 2) continue;
                const vtkIdType n = cell->GetNumberOfPoints();
                if (n <= 0) continue;
                std::array<double, 3> center{{0, 0, 0}};
                double meanSpeed = 0.0;
                for (vtkIdType j = 0; j < n; ++j) {
                    const vtkIdType id = cell->GetPointId(j);
                    double xyz[3];
                    grid->GetPoint(id, xyz);
                    for (int a = 0; a < 3; ++a) center[a] += xyz[a];
                    meanSpeed += speed->GetValue(id);
                }
                for (int a = 0; a < 3; ++a) center[a] /= n;
                meanSpeed /= n;
                if (meanSpeed > 1e-14) {
                    allCandidates.push_back({center, meanSpeed});
                    if (meanSpeed > activeThreshold)
                        activeCandidates.push_back({center, meanSpeed});
                }
            }
            const auto& pool = activeCandidates.empty() ? allCandidates : activeCandidates;
            if (pool.empty()) {
                result->error = QStringLiteral("未找到有流速的体单元，无法自动布置流线起点。请检查速度场。");
                return;
            }
            const int used = std::min(count, static_cast<int>(pool.size()));
            for (int i = 0; i < used; ++i) {
                const size_t index = std::min(pool.size() - 1,
                    static_cast<size_t>((static_cast<double>(i) + 0.5) * pool.size() / used));
                points->InsertNextPoint(pool[index].center.data());
            }
        } else {
            const int side = std::max(2, int(std::ceil(std::sqrt(count))));
            for (int i = 0; i < count; ++i) {
                const double u = mode == 1 ? 0 : mode == 2
                    ? (count > 1 ? double(i) / (count - 1) : 0)
                    : double(i % side) / (side - 1);
                const double v = mode == 3 ? double(i / side) / (side - 1) : 0;
                double q[3];
                for (int a = 0; a < 3; ++a)
                    q[a] = p[0][a] + u * (p[1][a] - p[0][a]) + v * (p[2][a] - p[0][a]);
                points->InsertNextPoint(q);
            }
        }

        auto seeds = vtkSmartPointer<vtkPolyData>::New();
        seeds->SetPoints(points);
        double b[6];
        grid->GetBounds(b);
        const double diagonal = std::hypot(std::hypot(b[1] - b[0], b[3] - b[2]), b[5] - b[4]);

        auto tracer = vtkSmartPointer<vtkStreamTracer>::New();
        tracer->SetInputData(grid);
        tracer->SetSourceData(seeds);
        tracer->SetInputArrayToProcess(0, 0, 0, vtkDataObject::FIELD_ASSOCIATION_POINTS, "__TMSR_velocity");
        // 多流道/非凸非结构网格必须使用 CellLocator 定位器，避免默认点定位器在薄壁处失配。
        tracer->SetInterpolatorTypeToCellLocator();
        tracer->SetIntegratorTypeToRungeKutta45();
        tracer->SetIntegrationStepUnit(vtkStreamTracer::CELL_LENGTH_UNIT);
        tracer->SetInitialIntegrationStep(0.2);
        tracer->SetMinimumIntegrationStep(0.01);
        tracer->SetMaximumIntegrationStep(0.5);
        tracer->SetMaximumPropagation(length > 0 ? length : std::max(diagonal * 3.0, 1e-9));
        tracer->SetMaximumNumberOfSteps(steps);
        tracer->SetComputeVorticity(false);
        if (direction == 1) tracer->SetIntegrationDirectionToBackward();
        else if (direction == 2) tracer->SetIntegrationDirectionToBoth();
        else tracer->SetIntegrationDirectionToForward();

        auto progress = vtkSmartPointer<vtkCallbackCommand>::New();
        progress->SetClientData(cancel.get());
        progress->SetCallback([](vtkObject* caller, unsigned long, void* pointer, void*) {
            if (static_cast<std::atomic_bool*>(pointer)->load())
                vtkStreamTracer::SafeDownCast(caller)->SetAbortExecute(1);
        });
        tracer->AddObserver(vtkCommand::ProgressEvent, progress);
        tracer->Update();
        if (cancel->load()) return;

        result->lines = vtkSmartPointer<vtkPolyData>::New();
        result->lines->DeepCopy(tracer->GetOutput());
        if (result->lines->GetNumberOfLines() == 0)
            result->error = QStringLiteral("未生成流线：请检查起点方式（建议使用“自动”）或起点坐标是否位于流体域内。");
    });

    auto* thread = m_thread;
    connect(thread, &QThread::finished, this, [this, thread, result, cancel] {
        if (m_thread == thread) m_thread = nullptr;
        thread->deleteLater();
        busy(false);
        if (cancel->load()) {
            m_status->setText(QStringLiteral("已停止。"));
            return;
        }
        if (!result->error.isEmpty()) {
            m_status->setText(result->error);
            return;
        }
        m_lines = result->lines;
        if (m_active) display();
        m_status->setText(QStringLiteral("已生成 %1 条流线。").arg(m_lines->GetNumberOfLines()));
    });
    thread->start();
}

void StreamlineSettingsWidget::display()
{
    if (!m_service || !m_lines) return;
    auto* speed = m_lines->GetPointData()->GetArray("__TMSR_speed");
    if (!speed) return;
    double range[2];
    speed->GetRange(range);
    double minimum = range[0], maximum = range[1];
    resolvePostDisplayRange(QStringLiteral("U_mag"), range[0], range[1], minimum, maximum);
    if (!(maximum > minimum)) {
        const double center = std::isfinite(minimum) ? minimum : 0.0;
        const double delta = std::max(std::abs(center) * 1e-6, 1e-9);
        minimum = center - delta;
        maximum = center + delta;
    }

    auto mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    mapper->SetInputData(m_lines);
    mapper->ScalarVisibilityOn();
    mapper->SetScalarModeToUsePointFieldData();
    mapper->SelectColorArray("__TMSR_speed");
    mapper->SetColorModeToMapScalars();

    if (vtkSmartPointer<vtkScalarBarActor> scalarBar = m_service->scalarBarActor()) {
        vtkLookupTable* lut = vtkLookupTable::SafeDownCast(scalarBar->GetLookupTable());
        if (!lut) {
            auto created = vtkSmartPointer<vtkLookupTable>::New();
            created->Build();
            lut = created;
            scalarBar->SetLookupTable(lut);
        }
        applyPostFieldLookupTable(lut, QStringLiteral("U_mag"), minimum, maximum);
        mapper->SetLookupTable(lut);
        mapper->UseLookupTableScalarRangeOn();
        applyStandardPostScalarBar(scalarBar);
        const QString title = resolvedPostScalarBarTitle(QStringLiteral("速度 |U|（m/s）"));
        scalarBar->SetTitle(title.toUtf8().constData());
        scalarBar->Modified();
        m_service->showScalarBar(postScalarBarShouldBeVisible(), false);
    } else {
        auto lut = vtkSmartPointer<vtkLookupTable>::New();
        applyPostFieldLookupTable(lut, QStringLiteral("U_mag"), minimum, maximum);
        mapper->SetLookupTable(lut);
        mapper->SetScalarRange(minimum, maximum);
        m_service->setLookupTable(lut, false, false);
        m_service->setScalarBarTitle(QStringLiteral("速度 |U|（m/s）"), false);
        m_service->showScalarBar(postScalarBarShouldBeVisible(), false);
    }

    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->GetProperty()->SetLineWidth(m_width->value());
    actor->GetProperty()->SetRenderLinesAsTubes(true);
    showPostProcessingOnly(m_service, false);
    addActorByService(m_service, postActorId(getUuid(), QStringLiteral("streamline")),
                      actor, QStringLiteral("流线"), false);
    publishPostDisplayContext(QStringLiteral("U_mag"), range[0], range[1], true, false);
    m_service->render();
}

QJsonObject StreamlineSettingsWidget::saveJson()
{
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    QJsonObject state;
    const QString selected = currentFilePath();
    const QString file = selected.isEmpty() ? m_preferredFile : selected;
    state["analysisKey"] = m_analysisCombo->count()
        ? PostResultSelectionUtils::selectedAnalysisKey(m_analysisCombo) : m_preferredAnalysis;
    const QString stageDir = m_stageCombo->count()
        ? m_stageCombo->currentData().toString() : m_preferredResultDir;
    state["resultDir"] = stageDir.isEmpty() ? QString() : QDir(project).relativeFilePath(stageDir);
    state["resultTime"] = m_timeCombo->count()
        ? PostResultSelectionUtils::selectedFrameKey(m_timeCombo) : m_preferredTimeKey;
    state["file"] = file.isEmpty() ? QString() : QDir(project).relativeFilePath(file);
    state["vector"] = m_vector->count() ? m_vector->currentData().toString() : m_preferredVector;
    state["generated"] = bool(m_lines) || m_regenerateOnLoad;
    QJsonArray components;
    for (int i = 0; i < 3; ++i)
        components.append(m_components[i]->count()
            ? m_components[i]->currentData().toString() : m_preferredComponents.value(i));
    state["components"] = components;
    QJsonArray positions;
    for (const auto& point : m_positions) {
        QJsonArray pt;
        for (auto* coordinate : point) pt.append(coordinate->value());
        positions.append(pt);
    }
    state["positions"] = positions;
    state["coordinatesInitialized"] = m_coordinatesInitialized || m_savedCoordinates;
    state["seedMode"] = m_seedMode->currentIndex();
    state["seedModeVersion"] = 2;
    state["count"] = m_count->value();
    state["direction"] = m_direction->currentIndex();
    state["steps"] = m_steps->value();
    state["length"] = m_length->value();
    state["width"] = m_width->value();
    return state;
}

void StreamlineSettingsWidget::loadJson(const QJsonObject& state)
{
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    m_preferredAnalysis = state.value("analysisKey").toString();
    const QString dir = state.value("resultDir").toString();
    m_preferredResultDir = dir.isEmpty() ? QString() : QDir(project).absoluteFilePath(dir);
    m_preferredTimeKey = state.value("resultTime").toString();
    const QString file = state.value("file").toString();
    m_preferredFile = file.isEmpty() ? QString() : QDir(project).absoluteFilePath(file);
    m_preferredVector = state.value("vector").toString();
    m_preferredComponents.clear();
    for (const auto& v : state.value("components").toArray())
        m_preferredComponents << v.toString();

    m_updatingControls = true;
    const auto points = state.value("positions").toArray();
    bool hasValidPoints = points.size() == 3;
    bool allZero = true;
    if (hasValidPoints) {
        for (int j = 0; j < 3; ++j) {
            const auto pt = points[j].toArray();
            if (pt.size() != 3) { hasValidPoints = false; break; }
            for (int i = 0; i < 3; ++i) {
                const double val = pt[i].toDouble();
                if (std::abs(val) > 1e-12) allZero = false;
                m_positions[j][i]->setValue(val);
            }
        }
    }
    const bool explicitlyInitialized = state.contains("coordinatesInitialized")
        ? state.value("coordinatesInitialized").toBool()
        : !allZero;
    const bool previouslyGenerated = state.value("generated").toBool();
    m_savedCoordinates = hasValidPoints && explicitlyInitialized && previouslyGenerated;
    m_coordinatesInitialized = m_savedCoordinates;

    const int seed = state.value("seedMode").toInt(-1);
    m_seedMode->setCurrentIndex(state.value("seedModeVersion").toInt() >= 2
        ? qBound(0, seed, 3) : (seed < 0 ? 0 : qBound(1, seed + 1, 3)));
    updateSeedInputs();
    m_count->setValue(state.value("count").toInt(30));
    m_direction->setCurrentIndex(qBound(0, state.value("direction").toInt(2), 2));
    m_steps->setValue(state.value("steps").toInt(2000));
    m_length->setValue(state.value("length").toDouble());
    m_width->setValue(state.value("width").toDouble(2));
    m_updatingControls = false;

    m_grid = nullptr;
    m_lines = nullptr;
    m_loadedFile.clear();
    m_loadedFileSize = -1;
    m_regenerateOnLoad = state.value("generated").toBool();
}
