#include "AnimationAviWidget.h"
#include "PostTecplotUtils.h"
#include "PostNativeResultReader.h"
#include "PostResultAutoPrepare.h"
#include "PostResultSelectionUtils.h"
#include "PostComboBoxPerformance.h"
#include "ResultDisplayNames.h"
#include <QSignalBlocker>
#include <vtkIdList.h>
#include <vtkDataSetAttributes.h>

#include <services/VisualWidgetService.h>
#include <vtkActor.h>
#include <vtkAppendFilter.h>
#include <vtkCellData.h>
#include <vtkDataArray.h>
#include <vtkDataSetSurfaceFilter.h>
#include <vtkDoubleArray.h>
#include <vtkLookupTable.h>
#include <vtkMultiBlockDataSet.h>
#include <vtkPointData.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkRenderWindow.h>
#include <vtkScalarBarActor.h>
#include <vtkTecplotReader.h>
#include <vtkUnstructuredGrid.h>
#include <vtkWindowToImageFilter.h>

#include <QDebug>
#include <QDir>
#include <QFileDialog>
#include <QMessageBox>
#include <QRegularExpression>

#include "PostVisualUtils.h"
#include "ui_AnimationAviWidget.h"
// #include <vtkAVIWriter.h>
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <vtkPoints.h>
#include <vtkProperty.h>

#include <algorithm>
#include <cmath>
#include <thread>
#include <QMutexLocker>
#include <QDateTime>

namespace {
vtkSmartPointer<vtkUnstructuredGrid> readAnimationFrame(const QString& file, bool boundary)
{
    vtkSmartPointer<vtkUnstructuredGrid> grid;
    if(QFileInfo(file).isDir())
        grid=PostNativeResultReader::readSurfaceFrame(file,boundary
            ? PostNativeResultReader::SurfaceFieldSource::Boundary
            : PostNativeResultReader::SurfaceFieldSource::InternalCells);
    else {
        const auto path=boundary && QFileInfo(file).fileName()==QStringLiteral("internal.vtu")
            ? QFileInfo(file).dir().filePath(QStringLiteral("boundary.vtm")) : file;
        grid=PostTecplotUtils::readGrid(path);
    }
    if(grid)for(auto* fields:{static_cast<vtkDataSetAttributes*>(grid->GetPointData()),
                              static_cast<vtkDataSetAttributes*>(grid->GetCellData())}) {
        auto* velocity=fields->GetArray("U");
        if(!velocity || velocity->GetNumberOfComponents()!=3 || fields->GetArray("U_mag"))continue;
        auto magnitude=vtkSmartPointer<vtkDoubleArray>::New();magnitude->SetName("U_mag");
        magnitude->SetNumberOfTuples(velocity->GetNumberOfTuples());
        for(vtkIdType i=0;i<velocity->GetNumberOfTuples();++i) {
            double v[3];velocity->GetTuple(i,v);magnitude->SetValue(i,std::hypot(v[0],v[1],v[2]));
        }
        fields->AddArray(magnitude);
    }
    return grid;
}
int frameCacheCost(const QString& path, vtkUnstructuredGrid* grid)
{
    // Native frames share immutable mesh topology in the native reader's
    // separate bounded cache; account for each frame's own result arrays.
    const unsigned long size=QFileInfo(path).isDir()
        ? grid->GetPointData()->GetActualMemorySize()+grid->GetCellData()->GetActualMemorySize()
        : grid->GetActualMemorySize();
    return qMax(1,int(size));
}
}

AnimationAviWidget::AnimationAviWidget(VisualWidgetService* postProcessingWidget, QWidget* parent)
    : ui(new Ui::AnimationAviWidget), BasePage(PublicConstants::kPagePostProcessAnimation),
      m_visualService(postProcessingWidget)
{
    ui->setupUi(this);

    ui->fpsSpin->setRange(1.0, 60.0);
    ui->fpsSpin->setSingleStep(1.0);
    ui->fpsSpin->setValue(10.0);
    ui->loopCheckBox->setChecked(true);
    ui->fixRangeCheckBox->setChecked(true);
    ui->interpCheckBox->setChecked(false);
    ui->interpCountSpin->setRange(1, 60);
    ui->interpCountSpin->setValue(8);
    ui->interpCountSpin->setEnabled(false);
    ui->interpCountSpin->setToolTip(tr("每两个结果步之间增加的过渡帧数，仅用于显示。"));
    connect(ui->interpCheckBox, &QCheckBox::toggled, ui->interpCountSpin, &QWidget::setEnabled);

    connect(&m_timer, &QTimer::timeout, this, &AnimationAviWidget::onTick);
    m_loadPoll.setInterval(20);
    connect(&m_loadPoll, &QTimer::timeout, this, &AnimationAviWidget::pollBackgroundLoad);

    for (auto combo : {ui->analysisComboBox, ui->rangeComboBox, ui->resultComboBox, ui->scalarComboBox}) configurePostResultCombo(combo);
    ui->analysisComboBox->addItem(tr("当前计算"));
    ui->rangeComboBox->addItem(tr("全部结果步"));
    ui->rangeLabel->setText(tr("结果区域"));
    connect(ui->analysisComboBox, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_active) return;
        m_savedState = saveJson();
        m_savedState.remove("resultDir");
        m_savedState["frame"] = 0;
        on_loadPushButton_clicked();
    });
    connect(ui->rangeComboBox, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_active) return;
        m_savedState = saveJson();
        m_savedState["frame"] = 0;
        on_loadPushButton_clicked();
    });
    ui->resultComboBox->addItem(tr("流体内部场（外表面）"), false);
    ui->resultComboBox->addItem(tr("边界场（壁面、入口和出口）"), true);
    ui->resultComboBox->setToolTip(tr("内部场显示贴近外表面的流体单元值；边界场显示实际边界值，静止壁面的速度为零。"));
    connect(ui->resultComboBox, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_active) return;
        m_savedState = saveJson();
        on_loadPushButton_clicked();
    });
    ui->showExcavatedCheckBox->hide();
    ui->statusLabel->setText(tr("等待载入计算结果"));
    ui->playPauseButton->setEnabled(false);
    ui->prevButton->setEnabled(false);
    ui->nextButton->setEnabled(false);
    ui->frameSlider->setEnabled(false);
    EventManager::instance().registerHandler(postDisplaySettingsChangedEvent(), this, [this](const QVariantMap&) {
        if (m_active && m_grid) on_scalarComboBox_currentIndexChanged(0);
    });
}

AnimationAviWidget::~AnimationAviWidget()
{
    if (m_cancelLoad) m_cancelLoad->store(true);
    m_loadPoll.stop();
    beforeUnload();
    delete ui;
}

void AnimationAviWidget::beforeLoad()
{
    setProperty("postDisplayActive", true);
    m_active = true;
    showPostProcessingOnly(m_visualService, false);
    if ((m_grid || m_loadingFrames) && !m_resultSignature.isEmpty() && resultSignature() == m_resultSignature) {
        if (m_grid && m_actor) {
            m_actor->SetVisibility(true);
            addActorByService(m_visualService, postActorId(getUuid(), QStringLiteral("animation")), m_actor, QStringLiteral("动画结果"), false);
            on_scalarComboBox_currentIndexChanged(0);
            renderNow();
        }
        return;
    }
    on_loadPushButton_clicked();
}

void AnimationAviWidget::beforeUnload()
{
    const bool wasActive = m_active;
    setProperty("postDisplayActive", false);
    m_active = false;
    if (m_grid) m_savedState = saveJson();
    stopTimer();
    if (m_actor)
        removeActorByService(m_visualService, postActorId(getUuid(), QStringLiteral("animation")), false);
    if (wasActive) {
        clearPostDisplayContext();
        setPostViewActive(false);
        if (m_visualService) {
            m_visualService->showScalarBar(false, false);
            m_visualService->render();
        }
    }
}

void AnimationAviWidget::scanFrames()
{
    m_frames.clear();
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    if (project.isEmpty()) return;
    const auto groups = PostResultAutoPrepare::resultGroups(project);
    const auto preferredAnalysis = m_savedState.value("analysisKey").toString(
        ui->analysisComboBox->currentData().toString());
    const auto preferredSource = m_savedState.value("resultDir").toString(
        ui->rangeComboBox->currentData().toString());
    PostResultSelectionUtils::populateAnalysisCombo(ui->analysisComboBox, groups, preferredAnalysis);
    PostResultSelectionUtils::populateStageCombo(ui->rangeComboBox, groups,
        ui->analysisComboBox->currentData().toString(),
        PostResultSelectionUtils::absoluteSourcePath(project, preferredSource));
    const auto source = ui->rangeComboBox->currentData().toString();
    if (!source.isEmpty()) {
        const auto files = PostResultAutoPrepare::resultFiles(project, source, true);
        QString kind;
        for (const auto& file : files) if (file.kind == QStringLiteral("flow")) { kind=file.kind; break; }
        if (kind.isEmpty() && !files.isEmpty()) kind=files.first().kind;
        QSet<QString> seen;
        for (const auto& file : files) {
            if (file.kind != kind || file.frameKey.isEmpty() || !std::isfinite(file.frameValue)
                || seen.contains(file.frameKey)) continue;
            FrameItem frame; frame.time=file.frameValue; frame.order=file.frameOrder;
            frame.filePath=file.filePath; frame.label=file.frameLabel;
            m_frames.append(frame); seen.insert(file.frameKey);
        }
        if (!m_frames.isEmpty()) {
            std::stable_sort(m_frames.begin(),m_frames.end(),[](const auto& a,const auto& b){return a.time<b.time;});
            m_dataPath=source;
            return;
        }
        // A selected case without results must not play a different case's legacy files.
        m_dataPath=source;
        return;
    }
    for (const QString& relative : {QStringLiteral("结果"), QStringLiteral("输入/算例"),
         QStringLiteral("Base_Solver/ThorSwanCase"), QStringLiteral("Base_PostProcessing/ThorSwan"), QStringLiteral("data")})
    {
        QDir dir(QDir(project).filePath(relative));
        QVector<FrameItem> frames;
        for (const QFileInfo& info : dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot))
        {
            FrameItem frame;
            bool numeric = false;
            frame.time = info.fileName().toDouble(&numeric);
            if (info.isDir()) {
                if (!numeric || !std::isfinite(frame.time) || !QDir(info.absoluteFilePath()).exists("U") ||
                    !QDir(info.absoluteFilePath()).exists("p")) continue;
            } else {
                const QString ext = info.suffix().toLower();
                if (ext != "vtk" && ext != "vtu" && ext != "vtp" && ext != "vtm" && ext != "dat" && ext != "txt") continue;
                auto match = QRegularExpression(R"((\d+(?:\.\d+)?)(?!.*\d))").match(info.completeBaseName());
                if (!match.hasMatch()) continue;
                frame.time = match.captured(1).toDouble();
            }
            frame.filePath = info.absoluteFilePath();
            frames.push_back(frame);
        }
        if (frames.isEmpty()) continue;
        // A lone initial state must not hide an available calculated sequence.
        if (frames.size() == 1 && frames.first().time == 0 && relative != QStringLiteral("data")) continue;
        m_frames = frames;
        m_dataPath = dir.absolutePath();
        std::sort(m_frames.begin(), m_frames.end(), [](const FrameItem& a, const FrameItem& b) {
            return a.time == b.time ? a.filePath < b.filePath : a.time < b.time;
        });
        return;
    }
}

vtkSmartPointer<vtkUnstructuredGrid> AnimationAviWidget::loadGridFromFile(const QString& file)
{
    if (auto cached = m_frameCache.object(file)) return *cached;
    auto grid = readAnimationFrame(file,ui->resultComboBox->currentData().toBool());
    if (grid && grid->GetNumberOfCells() > 0) {
        int cost = frameCacheCost(file,grid);
        m_frameCache.insert(file, new vtkSmartPointer<vtkUnstructuredGrid>(grid), cost);
    }
    return grid;
}

bool AnimationAviWidget::loadFrame(int index)
{
    if (index < 0 || index >= m_frames.size())
        return false;
    auto grid = loadGridFromFile(m_frames[index].filePath);
    if (!grid || grid->GetNumberOfCells() == 0) return false;
    m_grid = grid;
    m_currentIndex = index;
    m_subStep = 0;
    buildPipelineIfNeeded();

    // 应用色标（内部通过预提取表面缓存更新 vtkPolyDataMapper，避免每帧重算 3D 表面）
    if (ui->scalarComboBox->count() > 0)
    {
        const QString s = ui->scalarComboBox->currentData().toString();
        double range[2]{0, 1};
        if (m_hasFixedRange)
        {
            range[0] = m_fixedRange[0];
            range[1] = m_fixedRange[1];
        }
        else if (auto arr = (m_grid->GetPointData()->GetArray(s.toUtf8().data()) ? m_grid->GetPointData()->GetArray(s.toUtf8().data()) : m_grid->GetCellData()->GetArray(s.toUtf8().data())))
        {
            arr->GetRange(range);
        }
        applyScalarAndLUT(s, range);
    }

    ui->frameSlider->blockSignals(true);
    ui->frameSlider->setValue(index);
    ui->frameSlider->blockSignals(false);

    updateFrameLabel();
    renderNow();
    return true;
}

void AnimationAviWidget::fillScalarComboFromCurrentGrid()
{
    QString prev = m_savedState.value("scalar").toString(ui->scalarComboBox->currentData().toString());
    if(prev.isEmpty())prev=PostResultSelectionUtils::sharedResultSelection().fieldName;
    ui->scalarComboBox->blockSignals(true);
    ui->scalarComboBox->clear();

    if (m_grid)
    {
        auto pd = m_grid->GetPointData();
        for (int i = 0; i < pd->GetNumberOfArrays(); ++i)
            if (const char* n = pd->GetArrayName(i))
                if (pd->GetArray(i) && pd->GetArray(i)->GetNumberOfComponents() == 1)
                    ui->scalarComboBox->addItem(ResultDisplayNames::displayName(QString::fromUtf8(n)), QString::fromUtf8(n));
    }

    if (m_grid) {
        auto cd = m_grid->GetCellData();
        for (int i = 0; i < cd->GetNumberOfArrays(); ++i)
            if (const char* n = cd->GetArrayName(i))
                if (cd->GetArray(i) && cd->GetArray(i)->GetNumberOfComponents() == 1 &&
                    ui->scalarComboBox->findData(QString::fromUtf8(n)) < 0)
                    ui->scalarComboBox->addItem(ResultDisplayNames::displayName(QString::fromUtf8(n)), QString::fromUtf8(n));
    }
    int keep = ui->scalarComboBox->findData(prev);
    if (keep < 0) keep = ui->scalarComboBox->findData(QStringLiteral("U_mag"));
    if (keep >= 0)
        ui->scalarComboBox->setCurrentIndex(keep);
    else if (ui->scalarComboBox->count() > 0)
        ui->scalarComboBox->setCurrentIndex(0);

    ui->scalarComboBox->blockSignals(false);
}

bool AnimationAviWidget::computeGlobalRange(const QString& scalar, double outRange[2])
{
    auto it = m_globalRanges.constFind(scalar);
    if (it == m_globalRanges.constEnd()) return false;
    outRange[0] = it.value().first;
    outRange[1] = it.value().second;
    return true;
}

namespace
{
vtkSmartPointer<vtkPolyData> extractAnimationSurface(vtkUnstructuredGrid* grid)
{
    if (!grid || grid->GetNumberOfCells() == 0)
        return nullptr;
    auto surfaceFilter = vtkSmartPointer<vtkDataSetSurfaceFilter>::New();
    surfaceFilter->SetInputData(grid);
    surfaceFilter->Update();
    auto poly = vtkSmartPointer<vtkPolyData>::New();
    poly->ShallowCopy(surfaceFilter->GetOutput());
    return poly;
}
} // namespace

vtkSmartPointer<vtkPolyData> AnimationAviWidget::surfaceForGrid(const QString& key,
                                                                vtkUnstructuredGrid* grid)
{
    if (!grid || grid->GetNumberOfCells() == 0)
        return nullptr;
    auto filtered = postFilteredResultGrid(grid);
    if (!filtered || filtered->GetNumberOfCells() == 0)
        return nullptr;
    // 只有未触发额外拓扑筛选时复用背景线程预提取的表面缓存；筛选开启时实时提取。
    const bool unfiltered = (filtered.GetPointer() == grid);
    if (unfiltered && !key.isEmpty())
    {
        auto it = m_surfaceCache.constFind(key);
        if (it != m_surfaceCache.cend() && it.value())
            return it.value();
        auto poly = extractAnimationSurface(grid);
        if (poly)
            m_surfaceCache.insert(key, poly);
        return poly;
    }
    return extractAnimationSurface(filtered);
}

void AnimationAviWidget::applyScalarAndLUT(const QString& scalar, const double range[2],
                                         vtkUnstructuredGrid* displaySource,
                                         vtkPolyData* surfaceOverride)
{
    if (!m_active || !m_visualService || !m_mapper) return;
    vtkSmartPointer<vtkPolyData> surface = surfaceOverride;
    if (!surface)
    {
        vtkUnstructuredGrid* src = displaySource ? displaySource : m_grid.GetPointer();
        const QString key = (!displaySource && m_currentIndex >= 0 && m_currentIndex < m_frames.size())
                                ? m_frames[m_currentIndex].filePath : QString();
        surface = surfaceForGrid(key, src);
    }
    if (!surface || surface->GetNumberOfCells() == 0) {
        m_actor->SetVisibility(false);
        clearPostDisplayContext();
        m_visualService->showScalarBar(false, false);
        return;
    }
    m_actor->SetVisibility(postSceneStyle().visible);
    m_mapper->SetInputData(surface);
    publishPostDisplayContext(scalar, range[0], range[1], false, false, true);
    double minimum=range[0], maximum=range[1];
    resolvePostDisplayRange(scalar, range[0], range[1], minimum, maximum);
    if (minimum == maximum) { minimum -= 1e-9; maximum += 1e-9; }
    auto scalarBar = m_visualService->scalarBarActor();
    auto lut = scalarBar ? vtkLookupTable::SafeDownCast(scalarBar->GetLookupTable()) : nullptr;
    vtkSmartPointer<vtkLookupTable> owned;
    if (!lut) {
        owned = vtkSmartPointer<vtkLookupTable>::New(); lut=owned;
        if (scalarBar) scalarBar->SetLookupTable(lut);
    }
    applyPostFieldLookupTable(lut, scalar, minimum, maximum);
    m_mapper->SetLookupTable(lut);
    if (surface->GetPointData()->GetArray(scalar.toUtf8().constData()))
        m_mapper->SetScalarModeToUsePointFieldData();
    else m_mapper->SetScalarModeToUseCellFieldData();
    m_mapper->ScalarVisibilityOn();
    m_mapper->SelectColorArray(scalar.toUtf8().constData());
    m_mapper->SetScalarRange(minimum, maximum);
    applyPostActorRepresentation(m_actor);
    if (scalarBar) {
        applyStandardPostScalarBar(m_visualService, ResultDisplayNames::scalarBarName(scalar));
        m_visualService->showScalarBar(postScalarBarShouldBeVisible(), false);
    }
}

void AnimationAviWidget::buildPipelineIfNeeded()
{
    if (m_mapper)
        return;
    m_mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    m_actor = vtkSmartPointer<vtkActor>::New();
    m_actor->SetMapper(m_mapper);
    m_actor->GetProperty()->SetRepresentationToSurface();
    // Attach only after a frame has supplied the required mapper input.
    m_actor->SetVisibility(false);
}

void AnimationAviWidget::updateFrameLabel()
{
    QString base = QString("%1 / %2").arg(m_currentIndex + 1).arg(m_frames.size());
    if (m_frames.isEmpty()) return;
    QString fn = m_frames[m_currentIndex].label;
    if(fn.isEmpty())fn=tr("结果步 %1").arg(m_frames[m_currentIndex].time, 0, 'g', 10);
    if (ui->interpCheckBox->isChecked() && ui->interpCountSpin->value() > 0)
    {
        base += QString("  (子步 %1/%2)").arg(m_subStep).arg(ui->interpCountSpin->value());
    }
    ui->frameLabel->setText(base + "  " + fn);
}

void AnimationAviWidget::renderNow()
{
    if (!m_active || !m_visualService) return;
    if (auto rw = m_visualService->renderWindow())
        rw->Render();
}

void AnimationAviWidget::startTimer()
{
    if (m_loadingFrames || m_frames.size() < 2 || !m_grid) return;
    if (m_currentIndex == m_frames.size() - 1) loadFrame(0);
    const double fps = ui->fpsSpin->value();
    int intervalMs = int(std::round(1000.0 / std::max(1.0, fps)));
    m_timer.start(intervalMs);
    m_isPlaying = true;
    ui->playPauseButton->setText("暂停");
    ui->statusLabel->setText(tr("正在播放"));
}
void AnimationAviWidget::stopTimer()
{
    m_timer.stop();
    m_isPlaying = false;
    ui->playPauseButton->setText("播放");
    if (!m_loadingFrames && m_grid) ui->statusLabel->setText(tr("已暂停"));
}

bool AnimationAviWidget::canInterpolateBetween(int i, int j) const
{
    if (i < 0 || j < 0 || i >= m_frames.size() || j >= m_frames.size())
        return false;
    auto* self = const_cast<AnimationAviWidget*>(this);
    auto g0 = self->loadGridFromFile(m_frames[i].filePath);
    auto g1 = self->loadGridFromFile(m_frames[j].filePath);
    if (!g0 || !g1)
        return false;
    auto s0 = self->surfaceForGrid(m_frames[i].filePath, g0);
    auto s1 = self->surfaceForGrid(m_frames[j].filePath, g1);
    return s0 && s1 &&
           s0->GetNumberOfPoints() == s1->GetNumberOfPoints() &&
           s0->GetNumberOfPolys() == s1->GetNumberOfPolys() &&
           s0->GetNumberOfCells() == s1->GetNumberOfCells();
}

vtkSmartPointer<vtkPolyData> AnimationAviWidget::interpolateSurfaces(
    vtkPolyData* s0, vtkPolyData* s1, const QString& scalar, double alpha) const
{
    if (!s0 || !s1) return nullptr;
    auto out = vtkSmartPointer<vtkPolyData>::New();
    out->ShallowCopy(s0);

    // 仅插值表面点坐标和当前显示的标量数组，避免每子步 DeepCopy 百万级三维体网格。
    const vtkIdType npts = s0->GetNumberOfPoints();
    auto pts = vtkSmartPointer<vtkPoints>::New();
    pts->SetNumberOfPoints(npts);
    double p0[3], p1[3], p[3];
    for (vtkIdType i = 0; i < npts; ++i)
    {
        s0->GetPoint(i, p0);
        s1->GetPoint(i, p1);
        p[0] = (1.0 - alpha) * p0[0] + alpha * p1[0];
        p[1] = (1.0 - alpha) * p0[1] + alpha * p1[1];
        p[2] = (1.0 - alpha) * p0[2] + alpha * p1[2];
        pts->SetPoint(i, p);
    }
    out->SetPoints(pts);

    const QByteArray nameUtf8 = scalar.toUtf8();
    if (auto* a0 = s0->GetPointData()->GetArray(nameUtf8.constData()))
    {
        if (auto* a1 = s1->GetPointData()->GetArray(nameUtf8.constData());
            a1 && a0->GetNumberOfTuples() == a1->GetNumberOfTuples() &&
            a0->GetNumberOfComponents() == a1->GetNumberOfComponents())
        {
            auto interp = vtkSmartPointer<vtkDoubleArray>::New();
            interp->SetName(nameUtf8.constData());
            interp->SetNumberOfComponents(a0->GetNumberOfComponents());
            interp->SetNumberOfTuples(a0->GetNumberOfTuples());
            for (vtkIdType i = 0; i < a0->GetNumberOfTuples(); ++i)
                for (int c = 0; c < a0->GetNumberOfComponents(); ++c)
                    interp->SetComponent(i, c, (1.0 - alpha) * a0->GetComponent(i, c) + alpha * a1->GetComponent(i, c));
            out->GetPointData()->AddArray(interp);
        }
    }
    else if (auto* c0 = s0->GetCellData()->GetArray(nameUtf8.constData()))
    {
        if (auto* c1 = s1->GetCellData()->GetArray(nameUtf8.constData());
            c1 && c0->GetNumberOfTuples() == c1->GetNumberOfTuples() &&
            c0->GetNumberOfComponents() == c1->GetNumberOfComponents())
        {
            auto interp = vtkSmartPointer<vtkDoubleArray>::New();
            interp->SetName(nameUtf8.constData());
            interp->SetNumberOfComponents(c0->GetNumberOfComponents());
            interp->SetNumberOfTuples(c0->GetNumberOfTuples());
            for (vtkIdType i = 0; i < c0->GetNumberOfTuples(); ++i)
                for (int c = 0; c < c0->GetNumberOfComponents(); ++c)
                    interp->SetComponent(i, c, (1.0 - alpha) * c0->GetComponent(i, c) + alpha * c1->GetComponent(i, c));
            out->GetCellData()->AddArray(interp);
        }
    }
    return out;
}

void AnimationAviWidget::onTick()
{
    const bool doInterp = ui->interpCheckBox->isChecked() && (ui->interpCountSpin->value() > 0);
    const int N = ui->interpCountSpin->value();

    int nextIndex = m_currentIndex + 1;
    if (nextIndex >= m_frames.size())
    {
        if (ui->loopCheckBox->isChecked())
            nextIndex = 0;
        else
        {
            stopTimer();
            return;
        }
    }

    if (doInterp && canInterpolateBetween(m_currentIndex, nextIndex))
    {
        if (m_subStep < N)
        {
            const double alpha = double(m_subStep + 1) / double(N + 1);
            const QString s = ui->scalarComboBox->count() > 0
                                  ? ui->scalarComboBox->currentData().toString() : QString();
            auto g0 = loadGridFromFile(m_frames[m_currentIndex].filePath);
            auto g1 = loadGridFromFile(m_frames[nextIndex].filePath);
            auto s0 = surfaceForGrid(m_frames[m_currentIndex].filePath, g0);
            auto s1 = surfaceForGrid(m_frames[nextIndex].filePath, g1);
            auto sI = interpolateSurfaces(s0, s1, s, alpha);
            if (sI)
            {
                if (!s.isEmpty())
                {
                    double range[2]{0, 1};
                    if (m_hasFixedRange)
                    {
                        range[0] = m_fixedRange[0];
                        range[1] = m_fixedRange[1];
                    }
                    else if (auto* arr = sI->GetPointData()->GetArray(s.toUtf8().constData())
                                             ? sI->GetPointData()->GetArray(s.toUtf8().constData())
                                             : sI->GetCellData()->GetArray(s.toUtf8().constData()))
                    {
                        arr->GetRange(range);
                    }
                    applyScalarAndLUT(s, range, nullptr, sI);
                }
                else
                {
                    m_mapper->SetInputData(sI);
                }
                m_subStep++;
                updateFrameLabel();
                renderNow();
                return;
            }
        }
    }

    // 走到这里：进入下一原始帧
    if (!loadFrame(nextIndex)) {
        stopTimer();
        ui->frameLabel->setText(tr("无法读取下一帧，请重新加载结果。"));
    }
}

void AnimationAviWidget::on_playPauseButton_clicked()
{
    qDebug() << "m_isPlaying " << m_isPlaying;
    if (m_isPlaying)
        stopTimer();
    else
        startTimer();
}
void AnimationAviWidget::on_prevButton_clicked()
{
    stopTimer();
    int prev = m_currentIndex - 1;
    if (prev < 0)
        prev = ui->loopCheckBox->isChecked() ? (m_frames.size() - 1) : 0;
    loadFrame(prev);
}
void AnimationAviWidget::on_nextButton_clicked()
{
    stopTimer();
    int next = m_currentIndex + 1;
    if (next >= m_frames.size())
        next = ui->loopCheckBox->isChecked() ? 0 : (m_frames.size() - 1);
    loadFrame(next);
}
void AnimationAviWidget::on_frameSlider_valueChanged(int v)
{
    stopTimer();
    loadFrame(v);
}
void AnimationAviWidget::on_fpsSpin_valueChanged(double)
{
    if (m_isPlaying)
        startTimer(); // 重置 interval
}
void AnimationAviWidget::on_loopCheckBox_toggled(bool)
{
}

void AnimationAviWidget::on_scalarComboBox_currentIndexChanged(int)
{
    if (!m_grid || ui->scalarComboBox->count() == 0)
        return;
    m_hasFixedRange = false;
    const QString s = ui->scalarComboBox->currentData().toString();
    m_savedState["scalar"] = s;

    if (ui->fixRangeCheckBox->isChecked())
    {
        double r[2];
        if (computeGlobalRange(s, r))
        {
            m_fixedRange[0] = r[0];
            m_fixedRange[1] = r[1];
            m_hasFixedRange = true;
            applyScalarAndLUT(s, m_fixedRange);
        }
    }
    if (!m_hasFixedRange)
    {
        double r[2]{0, 1};
        if (auto arr = (m_grid->GetPointData()->GetArray(s.toUtf8().data()) ? m_grid->GetPointData()->GetArray(s.toUtf8().data()) : m_grid->GetCellData()->GetArray(s.toUtf8().data())))
            arr->GetRange(r);
        applyScalarAndLUT(s, r);
    }
    renderNow();
}
void AnimationAviWidget::on_fixRangeCheckBox_toggled(bool)
{
    on_scalarComboBox_currentIndexChanged(0);
}

bool AnimationAviWidget::exportAVI(const QString&, double)
{
    return false;
}

void AnimationAviWidget::on_saveAviButton_clicked()
{
    QMessageBox::information(this, tr("动画"), tr("当前版本暂不支持视频导出。"));
}

void AnimationAviWidget::on_loadPushButton_clicked()
{
    stopTimer();
    if (m_cancelLoad) m_cancelLoad->store(true);
    m_loadPoll.stop();
    m_frameCache.clear();
    m_surfaceCache.clear();
    m_globalRanges.clear();
    m_loadingFrames = false;
    if (m_actor) {
        m_actor->SetVisibility(false);
        removeActorByService(m_visualService, postActorId(getUuid(), QStringLiteral("animation")), false);
    }
    m_grid = nullptr;
    if (m_mapper) {
        // Keep a valid pipeline even if a renderer still retains the hidden actor.
        auto emptyPoly = vtkSmartPointer<vtkPolyData>::New();
        m_mapper->SetInputData(emptyPoly);
    }
    m_hasFixedRange = false;
    scanFrames();
    m_resultSignature = resultSignature();
    const bool canChooseSource=!m_frames.isEmpty() && (QFileInfo(m_frames.first().filePath).isDir()
        || QFileInfo(m_frames.first().filePath).fileName()==QStringLiteral("internal.vtu"));
    ui->resultComboBox->setEnabled(canChooseSource);
    ui->sequenceSummaryLabel->setText(tr("共 %1 个结果步").arg(m_frames.size()));
    ui->playPauseButton->setEnabled(m_frames.size() > 1);
    ui->prevButton->setEnabled(!m_frames.isEmpty());
    ui->nextButton->setEnabled(!m_frames.isEmpty());
    ui->frameSlider->setEnabled(!m_frames.isEmpty());
    { QSignalBlocker block(ui->frameSlider); ui->frameSlider->setRange(0, qMax(0, int(m_frames.size()) - 1)); }
    if (m_frames.isEmpty()) {
        ui->scalarComboBox->clear();
        ui->statusLabel->setText(tr("未找到结果序列"));
        ui->frameLabel->setText(tr("当前工况没有可播放的结果，请检查结果工况和区域。"));
        clearPostDisplayContext();
        if(m_visualService)m_visualService->showScalarBar(false,false);
        renderNow();
        return;
    }
    m_pendingIndex = qBound(0, m_savedState.value("frame").toInt(), int(m_frames.size()) - 1);
    m_currentIndex = m_pendingIndex;
    m_loadingFrames = true;
    ui->playPauseButton->setEnabled(false);
    ui->prevButton->setEnabled(false);
    ui->nextButton->setEnabled(false);
    ui->frameSlider->setEnabled(false);
    ui->frameLabel->setText(tr("正在载入当前帧…"));
    ui->statusLabel->setText(tr("正在读取结果"));
    m_background = std::make_shared<BackgroundState>();
    const auto state = m_background;
    m_cancelLoad = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_cancelLoad;
    const auto frames = m_frames;
    const int firstIndex = m_pendingIndex;
    const bool boundary=ui->resultComboBox->currentData().toBool();
    const auto readFrame = [boundary](const QString& file) { return readAnimationFrame(file,boundary); };
    // The worker owns only values and VTK data, and never accesses the page or renderer.
    std::thread([state, cancel, frames, firstIndex, readFrame]() {
        try {
            auto first = readFrame(frames[firstIndex].filePath);
            auto display = vtkSmartPointer<vtkUnstructuredGrid>::New();
            if (first) display->DeepCopy(first);
            { QMutexLocker lock(&state->mutex); state->first = first ? display : nullptr; state->firstReady = true; }
            RangeResult result;
            unsigned long cachedKiB = 0;
            for (int n = 0; n < frames.size() && !cancel->load(); ++n) {
                const int index = (firstIndex + n) % frames.size();
                auto grid = index == firstIndex ? first : readFrame(frames[index].filePath);
                if (!grid || grid->GetNumberOfCells() == 0) continue;
                const auto size = frameCacheCost(frames[index].filePath,grid);
                if (cachedKiB + size <= 512 * 1024) {
                    result.grids.push_back(qMakePair(frames[index].filePath, grid));
                    if (auto surf = extractAnimationSurface(grid))
                        result.surfaces.push_back(qMakePair(frames[index].filePath, surf));
                    cachedKiB += size;
                }
                // Point fields take precedence over cell fields, as in the mapper.
                QMap<QString, vtkDataArray*> arrays;
                for (auto data : {static_cast<vtkDataSetAttributes*>(grid->GetCellData()),
                                  static_cast<vtkDataSetAttributes*>(grid->GetPointData())})
                    for (int a = 0; a < data->GetNumberOfArrays(); ++a) {
                        auto array = data->GetArray(a);
                        if (array && array->GetName() && array->GetNumberOfComponents() == 1)
                            arrays[QString::fromUtf8(array->GetName())] = array;
                    }
                for (auto it = arrays.constBegin(); it != arrays.constEnd(); ++it) {
                    double range[2]; it.value()->GetRange(range);
                    if (!std::isfinite(range[0]) || !std::isfinite(range[1])) continue;
                    auto existing = result.ranges.find(it.key());
                    if (existing == result.ranges.end()) result.ranges.insert(it.key(), qMakePair(range[0], range[1]));
                    else { existing.value().first = std::min(existing.value().first, range[0]);
                           existing.value().second = std::max(existing.value().second, range[1]); }
                }
            }
            { QMutexLocker lock(&state->mutex); state->result = std::move(result); state->rangeReady = true; }
        } catch (...) {
            QMutexLocker lock(&state->mutex);
            state->error = true; state->firstReady = true; state->rangeReady = true;
        }
    }).detach();
    m_loadPoll.start();
}

QString AnimationAviWidget::resultSignature() const
{
    const QString project = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    QString signature = project;
    auto append = [&signature](const QFileInfo& file) {
        signature += file.absoluteFilePath() + QString::number(file.size()) +
                     QString::number(file.lastModified().toMSecsSinceEpoch());
    };
    signature += ui->analysisComboBox->currentData().toString()
        + ui->rangeComboBox->currentData().toString() + QString::number(ui->resultComboBox->currentData().toBool());
    const auto selectedSource=ui->rangeComboBox->currentData().toString();
    if(!selectedSource.isEmpty()) {
        for(const auto& frame:PostResultAutoPrepare::resultFiles(project,selectedSource,true)) {
            append(QFileInfo(frame.filePath));
            const QDir parent=QFileInfo(frame.filePath).dir();
            append(QFileInfo(parent.filePath(QStringLiteral("boundary.vtm"))));
        }
        for(const auto& folder:{selectedSource, selectedSource+QStringLiteral("/VTK")})
            for(const auto& file:QDir(folder).entryInfoList({QStringLiteral("*.series")},QDir::Files))append(file);
    }
    // Include all candidate directories so a newly produced sequence invalidates the cache.
    for (const QString& relative : {QStringLiteral("结果"), QStringLiteral("输入/算例"),
         QStringLiteral("Base_Solver/ThorSwanCase"), QStringLiteral("Base_PostProcessing/ThorSwan"), QStringLiteral("data")}) {
        QDir dir(QDir(project).filePath(relative));
        append(QFileInfo(dir.absolutePath()));
        for (const auto& entry : dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
            append(entry);
            if (entry.isDir())
                for (const auto& file : QDir(entry.absoluteFilePath()).entryInfoList(QDir::Files)) append(file);
        }
        for (const QString& mesh : {QStringLiteral("网格"), QStringLiteral("setup/ThorMesh")})
            for (const auto& file : QDir(dir.filePath(mesh)).entryInfoList(QDir::Files)) append(file);
    }
    return signature;
}

void AnimationAviWidget::pollBackgroundLoad()
{
    if (!m_background) return;
    vtkSmartPointer<vtkUnstructuredGrid> grid;
    RangeResult result;
    bool firstReady, rangeReady, error;
    {
        QMutexLocker lock(&m_background->mutex);
        firstReady = m_background->firstReady;
        rangeReady = m_background->rangeReady;
        error = m_background->error;
        if (firstReady) { grid = m_background->first; m_background->firstReady = false; }
        if (rangeReady) { result = std::move(m_background->result); m_background->rangeReady = false; }
    }
    if (firstReady) {
        if (!grid || grid->GetNumberOfCells() == 0) {
            if (m_cancelLoad) m_cancelLoad->store(true);
            m_loadingFrames = false;
            ui->frameLabel->setText(tr("结果读取失败，请检查结果文件。"));
            m_loadPoll.stop();
            return;
        }
        m_frameCache.insert(m_frames[m_pendingIndex].filePath,
            new vtkSmartPointer<vtkUnstructuredGrid>(grid), frameCacheCost(m_frames[m_pendingIndex].filePath,grid));
        m_grid = grid;
        buildPipelineIfNeeded();
        m_currentIndex = m_pendingIndex;
        m_subStep = 0;
        { QSignalBlocker block(ui->frameSlider); ui->frameSlider->setValue(m_currentIndex); }
        fillScalarComboFromCurrentGrid();
        m_actor->SetVisibility(m_active);
        if (m_active) addActorByService(m_visualService, postActorId(getUuid(), QStringLiteral("animation")), m_actor, QStringLiteral("动画结果"), false);
        on_scalarComboBox_currentIndexChanged(0);
        ui->frameLabel->setText(tr("当前帧已载入，正在准备播放和统一色标…"));
        renderNow();
    }
    if (rangeReady) {
        if (!error) {
            m_globalRanges = result.ranges;
            for (const auto& item : result.grids)
                m_frameCache.insert(item.first, new vtkSmartPointer<vtkUnstructuredGrid>(item.second),
                                    frameCacheCost(item.first,item.second));
            for (const auto& item : result.surfaces)
                m_surfaceCache.insert(item.first, item.second);
        } else { ui->frameLabel->setText(tr("部分结果读取失败，请检查结果文件。")); }
        m_loadingFrames = false;
        m_loadPoll.stop();
        ui->playPauseButton->setEnabled(m_grid && m_frames.size() > 1);
        ui->prevButton->setEnabled(bool(m_grid));
        ui->nextButton->setEnabled(bool(m_grid));
        ui->frameSlider->setEnabled(bool(m_grid));
        on_scalarComboBox_currentIndexChanged(0);
        updateFrameLabel();
        ui->statusLabel->setText(error ? tr("部分结果读取失败") : tr("已就绪"));
    }
}

QJsonObject AnimationAviWidget::saveJson()
{
    return {{"frame", m_currentIndex}, {"scalar", ui->scalarComboBox->currentData().toString()},
            {"analysisKey", ui->analysisComboBox->currentData().toString()},
            {"resultDir", ui->rangeComboBox->currentData().toString().isEmpty()?QString():QDir(
                PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString())
                    .relativeFilePath(ui->rangeComboBox->currentData().toString())},
            {"boundary_field", ui->resultComboBox->currentData().toBool()},
            {"fps", ui->fpsSpin->value()}, {"loop", ui->loopCheckBox->isChecked()},
            {"fixed_range", ui->fixRangeCheckBox->isChecked()},
            {"interpolate", ui->interpCheckBox->isChecked()}, {"interpolation_count", ui->interpCountSpin->value()}};
}

void AnimationAviWidget::loadJson(const QJsonObject& object)
{
    m_savedState = object;
    const QSignalBlocker fps(ui->fpsSpin), loop(ui->loopCheckBox), range(ui->fixRangeCheckBox), source(ui->resultComboBox);
    // Existing animation projects displayed boundary fields before this choice existed.
    ui->resultComboBox->setCurrentIndex(object.value("boundary_field").toBool(true) ? 1 : 0);
    ui->fpsSpin->setValue(object.value("fps").toDouble(10));
    ui->loopCheckBox->setChecked(object.value("loop").toBool(true));
    ui->fixRangeCheckBox->setChecked(object.value("fixed_range").toBool(true));
    ui->interpCheckBox->setChecked(object.value("interpolate").toBool(false));
    ui->interpCountSpin->setValue(qBound(1, object.value("interpolation_count").toInt(8), 60));
}
