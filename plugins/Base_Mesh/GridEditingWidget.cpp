#include "GridEditingWidget.h"

#include "ui_GridEditingWidget.h"

#include <ServiceRegistry.h>
#include <EventManager.h>
#include <GeometryDomainSelectionGroups.h>
#include <PublicVariables.h>
#include <services/PreProcessingService.h>
#include <services/VisualWidgetService.h>
#include <services/MeshModuleControllerService.h>

#include "MeshGridIO.h"
#include "MeshDisplayStyle.h"
#include "core/MeshDomainSurface.h"
#include "PickManager.h"

#include <vtkActor.h>
#include <vtkCell.h>
#include <vtkCellArray.h>
#include <vtkCellTypes.h>
#include <vtkCellData.h>
#include <vtkDataArray.h>
#include <vtkDataSet.h>
#include <vtkDataSetMapper.h>
#include <vtkDataSetSurfaceFilter.h>
#include <vtkExtractCells.h>
#include <vtkIdList.h>
#include <vtkIdTypeArray.h>
#include <vtkIntArray.h>
#include <vtkLookupTable.h>
#include <vtkMapper.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkSmartPointer.h>
#include <vtkPointData.h>
#include <vtkUnsignedCharArray.h>
#include <vtkUnstructuredGrid.h>

#include <QByteArray>
#include <QCheckBox>
#include <QPalette>
#include <QPointer>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QDebug>
#include <QThread>
#include <QTimer>
#include <QCoreApplication>
#include <QSignalBlocker>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVariant>

#include <algorithm>
#include <limits>
#include <memory>
#include <exception>

namespace
{
static const QString kImportedMeshSurfacePropId = QStringLiteral("mesh.imported.surface");
static const QString kImportedMeshLinePropId = QStringLiteral("mesh.imported.line");

static const QString kCategoryCellType = QStringLiteral("CELL_TYPE");
static const QString kCategoryDomain = QStringLiteral("REGION_ID");

static const QString kGlobalFilterCustomKey = QStringLiteral("mesh.display.filter.custom");
static const QString kGlobalFilterCellTypeKey = QStringLiteral("mesh.display.filter.celltype.checked");
static const QString kGlobalFilterDomainKey = QStringLiteral("mesh.display.filter.domain.checked");

constexpr int kRoleCategory = Qt::UserRole + 1;
constexpr int kRoleValue = Qt::UserRole + 2;
constexpr int kRoleIsGroup = Qt::UserRole + 3;
constexpr int kRoleDomainIds = Qt::UserRole + 4;

static int tuple1i(vtkDataArray* array, vtkIdType tupleId, int defaultValue = 0)
{
    if (!array || tupleId < 0 || tupleId >= array->GetNumberOfTuples())
        return defaultValue;
    return static_cast<int>(array->GetTuple1(tupleId));
}

static QColor categoricalColor(int value)
{
    if (value == 0)
        return QColor::fromRgbF(0.78, 0.78, 0.78);

    const int hue = ((value * 47) % 360 + 360) % 360;
    return QColor::fromHsv(hue, 170, 220);
}

static QSet<int> mapKeysToSet(const QMap<int, int>& map)
{
    QSet<int> values;
    for (auto it = map.constBegin(); it != map.constEnd(); ++it)
        values.insert(it.key());
    return values;
}

static bool setEquals(const QSet<int>& a, const QSet<int>& b)
{
    if (a.size() != b.size())
        return false;

    for (int value : a)
    {
        if (!b.contains(value))
            return false;
    }
    return true;
}

static QString intSetToString(const QSet<int>& values)
{
    QList<int> list = values.values();
    std::sort(list.begin(), list.end());

    QStringList parts;
    for (int value : list)
        parts << QString::number(value);
    return parts.join(QStringLiteral(","));
}

static QSet<int> intSetFromString(const QString& text)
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

static bool globalFilterIsCustom()
{
    return PublicVariables::instance().get(kGlobalFilterCustomKey).toBool();
}

static QSet<int> globalCheckedValues(const QString& category)
{
    QString key;
    if (category == kCategoryCellType)
        key = kGlobalFilterCellTypeKey;
    else if (category == kCategoryDomain)
        key = kGlobalFilterDomainKey;
    return key.isEmpty() ? QSet<int>{}
                         : intSetFromString(PublicVariables::instance().get(key).toString());
}

static bool hasGlobalCheckedValues(const QString& category)
{
    QString key;
    if (category == kCategoryCellType)
        key = kGlobalFilterCellTypeKey;
    else if (category == kCategoryDomain)
        key = kGlobalFilterDomainKey;
    return !key.isEmpty() && PublicVariables::instance().get(key).isValid();
}

static void setGlobalValue(const QString& key, const QVariant& value)
{
    PublicVariables::instance().set(key, value, QStringLiteral("project_dir"));
}

static vtkSmartPointer<vtkUnstructuredGrid> copyWithFullCellIds(vtkUnstructuredGrid* grid)
{
    auto out = vtkSmartPointer<vtkUnstructuredGrid>::New();
    if (!grid)
        return out;

    out->ShallowCopy(grid);

           // 关键：筛选抽取后 cellId/pointId 会变成本地编号。
           // PickManager 需要通过 vtkOriginalCellIds / vtkOriginalPointIds 回到完整网格编号。
    auto fullCellIds = vtkSmartPointer<vtkIdTypeArray>::New();
    fullCellIds->SetName("vtkOriginalCellIds");
    fullCellIds->SetNumberOfComponents(1);
    fullCellIds->SetNumberOfTuples(grid->GetNumberOfCells());
    for (vtkIdType cid = 0; cid < grid->GetNumberOfCells(); ++cid)
        fullCellIds->SetValue(cid, cid);

    if (auto* cd = out->GetCellData())
    {
        cd->RemoveArray("vtkOriginalCellIds");
        cd->AddArray(fullCellIds);
    }

    auto fullPointIds = vtkSmartPointer<vtkIdTypeArray>::New();
    fullPointIds->SetName("vtkOriginalPointIds");
    fullPointIds->SetNumberOfComponents(1);
    fullPointIds->SetNumberOfTuples(grid->GetNumberOfPoints());
    for (vtkIdType pid = 0; pid < grid->GetNumberOfPoints(); ++pid)
        fullPointIds->SetValue(pid, pid);

    if (auto* pd = out->GetPointData())
    {
        pd->RemoveArray("vtkOriginalPointIds");
        pd->AddArray(fullPointIds);
    }

    return out;
}

static int viewCellDimension(vtkUnstructuredGrid* grid, vtkIdType cellId)
{
    vtkCell* cell = (grid && cellId >= 0 && cellId < grid->GetNumberOfCells())
    ? grid->GetCell(cellId)
    : nullptr;
    return cell ? cell->GetCellDimension() : -1;
}

static vtkIdType originalCellIdOf(vtkDataSet* grid, vtkIdType cellId)
{
    if (!grid || cellId < 0 || cellId >= grid->GetNumberOfCells())
        return cellId;

    auto* arr = grid->GetCellData() ? grid->GetCellData()->GetArray("vtkOriginalCellIds") : nullptr;
    if (arr && cellId < arr->GetNumberOfTuples())
        return static_cast<vtkIdType>(arr->GetTuple1(cellId));
    return cellId;
}

static vtkIdType originalPointIdOf(vtkDataSet* grid, vtkIdType pointId)
{
    if (!grid || pointId < 0 || pointId >= grid->GetNumberOfPoints())
        return pointId;

    auto* arr = grid->GetPointData() ? grid->GetPointData()->GetArray("vtkOriginalPointIds") : nullptr;
    if (arr && pointId < arr->GetNumberOfTuples())
        return static_cast<vtkIdType>(arr->GetTuple1(pointId));
    return pointId;
}

static int cellIntValue(vtkDataSet* grid, vtkIdType cellId, const char* arrayName)
{
    auto* arr = (grid && grid->GetCellData()) ? grid->GetCellData()->GetArray(arrayName) : nullptr;
    if (!arr || cellId < 0 || cellId >= arr->GetNumberOfTuples())
        return 0;
    return static_cast<int>(arr->GetTuple1(cellId));
}

static QByteArray facePointKey(vtkIdList* pointIds)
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

struct ViewFaceRef
{
    vtkIdType cellId = -1;          // 筛选后 surfaceSource 的本地 cell id
    vtkIdType originalCellId = -1;  // 完整网格 cell id
    int originalFaceId = 15;        // 3D 单元局部面 id；2D 单元整体面固定为 15
    QVector<vtkIdType> pointIds;    // surfaceSource 的本地点 id，用于 polydata 组面
};



static void addViewSurfaceFace(vtkPolyData* out,
                               vtkCellArray* polys,
                               vtkIdTypeArray* originalCellIds,
                               vtkIdTypeArray* originalFaceIds,
                               vtkCellData* sourceCellData,
                               const ViewFaceRef& face)
{
    if (!out || !polys || !originalCellIds || !originalFaceIds || face.pointIds.size() < 3)
        return;

    auto ids = vtkSmartPointer<vtkIdList>::New();
    ids->SetNumberOfIds(face.pointIds.size());
    for (int i = 0; i < face.pointIds.size(); ++i)
        ids->SetId(i, face.pointIds[i]);

    const vtkIdType newCellId = polys->GetNumberOfCells();
    polys->InsertNextCell(ids);

    if (sourceCellData && out->GetCellData())
        out->GetCellData()->CopyData(sourceCellData, face.cellId, newCellId);

    originalCellIds->InsertNextValue(face.originalCellId);
    originalFaceIds->InsertNextValue(face.originalFaceId);
}

static vtkSmartPointer<vtkPolyData> buildMappedViewSurface(vtkUnstructuredGrid* grid)
{
    if (auto surface = MeshDomainSurface::build(grid)) return surface;
    auto out = vtkSmartPointer<vtkPolyData>::New();
    if (!grid || grid->GetNumberOfCells() <= 0 || !grid->GetPoints())
        return out;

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
    for (vtkIdType pid = 0; pid < grid->GetNumberOfPoints(); ++pid)
        originalPointIds->SetValue(pid, originalPointIdOf(grid, pid));

    auto originalCellIds = vtkSmartPointer<vtkIdTypeArray>::New();
    originalCellIds->SetName("vtkOriginalCellIds");
    originalCellIds->SetNumberOfComponents(1);

    auto originalFaceIds = vtkSmartPointer<vtkIdTypeArray>::New();
    originalFaceIds->SetName("vtkOriginalFaceIds");
    originalFaceIds->SetNumberOfComponents(1);

    QHash<QByteArray, QVector<ViewFaceRef>> faceMap;
    faceMap.reserve(static_cast<int>(grid->GetNumberOfCells() * 3));

    const vtkIdType nCells = grid->GetNumberOfCells();
    for (vtkIdType cid = 0; cid < nCells; ++cid)
    {
        const int dim = viewCellDimension(grid, cid);
        vtkCell* cell = grid->GetCell(cid);
        if (!cell)
            continue;

        ViewFaceRef ref;
        ref.cellId = cid;
        ref.originalCellId = originalCellIdOf(grid, cid);

        if (dim == 2)
        {
            ref.originalFaceId = 15;
            vtkIdList* pids = cell->GetPointIds();
            if (!pids || pids->GetNumberOfIds() < 3)
                continue;

            ref.pointIds.reserve(static_cast<int>(pids->GetNumberOfIds()));
            for (vtkIdType i = 0; i < pids->GetNumberOfIds(); ++i)
                ref.pointIds.push_back(pids->GetId(i));

            addViewSurfaceFace(out, polys, originalCellIds, originalFaceIds, srcCellData, ref);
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

            ViewFaceRef one = ref;
            one.originalFaceId = fi;
            one.pointIds.reserve(static_cast<int>(pids->GetNumberOfIds()));
            for (vtkIdType i = 0; i < pids->GetNumberOfIds(); ++i)
                one.pointIds.push_back(pids->GetId(i));

            faceMap[facePointKey(pids)].push_back(one);
        }
    }

    for (auto it = faceMap.constBegin(); it != faceMap.constEnd(); ++it)
    {
        const QVector<ViewFaceRef>& owners = it.value();
        if (owners.isEmpty())
            continue;

        if (owners.size() == 1)
        {
            addViewSurfaceFace(out, polys, originalCellIds, originalFaceIds, srcCellData, owners[0]);
            continue;
        }
        auto* regions = grid->GetCellData()->GetArray("RegionId");
        bool domainInterface = false;
        if (regions)
            for (int i=1;i<owners.size();++i)
                domainInterface |= regions->GetTuple1(owners[i].cellId) != regions->GetTuple1(owners[0].cellId);
        if (domainInterface)
            addViewSurfaceFace(out,polys,originalCellIds,originalFaceIds,srcCellData,owners[0]);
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
        out->GetCellData()->AddArray(originalCellIds);
        out->GetCellData()->AddArray(originalFaceIds);
    }

    out->Modified();
    return out;
}
} // namespace

GridEditingWidget::GridEditingWidget(QWidget* parent)
    : BasePage("GridEditingWidget"), ui(new Ui::GridEditingWidget)
{
    Q_UNUSED(parent);

    ui->setupUi(this);
    // Use the same Base surface as the global settings dock; embedded native
    // Qt widgets otherwise paint their own Window-role gray background.
    setObjectName(QStringLiteral("meshDisplayRightPanel"));
    setBackgroundRole(QPalette::Base);
    setAutoFillBackground(true);
    setAttribute(Qt::WA_StyledBackground, true);
    ui->widgetDisplayControl->setBackgroundRole(QPalette::Base);
    ui->widgetDisplayControl->setAutoFillBackground(true);
    ui->widgetDisplayControl->setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral(
        "QWidget#meshDisplayRightPanel, QWidget#widgetDisplayControl "
        "{ background-color: palette(base); }"));
    // The Dock tab already provides the name.
    ui->pageNameLabel->hide();
    ui->sectionTitleButton->hide();
    ui->checkBoxAutoApply->setChecked(false);
    ui->checkBoxAutoApply->setToolTip(
        QStringLiteral("勾选后在筛选树中切换复选框将自动刷新网格显示。"));
    m_autoApplyTimer = new QTimer(this);
    m_autoApplyTimer->setSingleShot(true);
    m_autoApplyTimer->setInterval(0);
    connect(m_autoApplyTimer, &QTimer::timeout, this, &GridEditingWidget::applyFilterFromTree);
    connect(ui->checkBoxAutoApply, &QCheckBox::toggled, this, [this](bool checked) {
        if (checked) m_autoApplyTimer->start();
        else m_autoApplyTimer->stop();
    });
    m_visualWidgetService = ServiceRegistry::instance().getService<VisualWidgetService>();

    QPointer<GridEditingWidget> self(this);
    EventManager::instance().registerHandler(
        GeometryDomainSelectionGroups::ChangedEvent,
        [self](const QVariantMap&) {
            if (!self || !self->m_fullGrid) return;
            self->buildFilterTreeFromGrid();
            if (self->m_colorMode == ColorMode::Domain)
                self->applyColorMode();
        });

    if (ui->comboBoxColorMode)
    {
        ui->comboBoxColorMode->clear();
        ui->comboBoxColorMode->addItem(QStringLiteral("默认颜色"), static_cast<int>(ColorMode::None));
        ui->comboBoxColorMode->addItem(QStringLiteral("按单元拓扑类型"), static_cast<int>(ColorMode::CellType));
        ui->comboBoxColorMode->addItem(QStringLiteral("按体域分组"), static_cast<int>(ColorMode::Domain));
        ui->comboBoxColorMode->setCurrentIndex(0);
    }


    if (ui->checkBoxAutoApply)
    {
        ui->checkBoxAutoApply->setChecked(false);
    }

    if (ui->treeWidgetFilterValues)
    {
        ui->treeWidgetFilterValues->setColumnCount(2);
        ui->treeWidgetFilterValues->setHeaderLabels(QStringList()
                                                    << QStringLiteral("筛选项")
                                                    << QStringLiteral("数量"));
        ui->treeWidgetFilterValues->setRootIsDecorated(true);
        ui->treeWidgetFilterValues->setAlternatingRowColors(true);
        connect(ui->treeWidgetFilterValues,
                &QTreeWidget::itemChanged,
                this,
                &GridEditingWidget::onFilterTreeItemChanged);
    }

}

GridEditingWidget::~GridEditingWidget()
{
    clearData();
    delete ui;
}

void GridEditingWidget::clearData()
{
    for(const auto& cancelled:m_filterCancellations)cancelled->store(true);
    ++m_filterGeneration;
    m_filterRequestPending = false;
    if(m_autoApplyTimer)m_autoApplyTimer->stop();
    setProperty("mesh.display.pending",false);
    ui->pushButtonApplyFilter->setText(QStringLiteral("应用筛选"));
    m_cachedViews.clear();
    m_appliedFilterKey.clear();
    m_sourceGrid = nullptr;
    m_sourceMTime = 0;
    m_fullGrid = nullptr;
    m_viewSurface = nullptr;
    m_viewLineGrid = nullptr;
    m_sourceName.clear();

    m_allCellTypes.clear();
    m_filterCellTypes.clear();
    m_allDomains.clear();
    m_filterDomains.clear();
    m_domainColorIds.clear();
    m_domainGroupingValid = true;
    m_colorMode = ColorMode::None;

    m_surfaceActor = nullptr;
    m_lineActor = nullptr;
    m_surfaceMapper = nullptr;
    m_lineMapper = nullptr;

    m_updatingFilterTree = false;
}

void GridEditingWidget::setEditableGrid(vtkUnstructuredGrid* grid, const QString& sourceName)
{
    // The action initializes this page before ProjectManager calls beforeLoad.
    if (grid && m_sourceGrid == grid && m_sourceMTime == grid->GetMTime()) {
        refreshMeshActors();
        syncMeshEdgeControl();
        return;
    }
    clearData();
    m_sourceName = sourceName;

           // 颜色模式只在当前网格编辑页生效，不再保存/恢复为全局状态。
    m_colorMode = ColorMode::None;
    setProperty("mesh.display.color.mode", 0);

    if (ui && ui->comboBoxColorMode)
    {
        const QSignalBlocker blocker(ui->comboBoxColorMode);
        const int idx = ui->comboBoxColorMode->findData(static_cast<int>(ColorMode::None));
        ui->comboBoxColorMode->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    if (!grid || grid->GetNumberOfCells() <= 0)
    {
        syncMeshEdgeControl();
        buildFilterTreeFromGrid();
        return;
    }

    m_fullGrid = vtkSmartPointer<vtkUnstructuredGrid>::New();
    m_fullGrid->ShallowCopy(grid);
    m_sourceGrid = grid;
    m_sourceMTime = grid->GetMTime();

    // OpenFOAM polyMesh 为保证任意多面体都可稳健导入，底层统一存成 VTK_POLYHEDRON。
    // 但这样直接按 VTK 类型筛选会把 Hex/Prism 全显示成 Polyhedron。
    // 因此若导入器提供 OpenFOAMCellFamily，则把它映射成“逻辑 VTK 拓扑”写入
    // CELL_TYPE，仅用于显示/筛选/着色；实际单元连接关系仍保持 VTK_POLYHEDRON。
    const vtkIdType numCells = m_fullGrid->GetNumberOfCells();
    auto cellType = vtkSmartPointer<vtkIntArray>::New();
    cellType->SetName("CELL_TYPE");
    cellType->SetNumberOfComponents(1);
    cellType->SetNumberOfTuples(numCells);
    int* dstTypes = cellType->GetPointer(0);
    vtkDataArray* foamFamily = m_fullGrid->GetCellData()
        ? m_fullGrid->GetCellData()->GetArray("OpenFOAMCellFamily") : nullptr;
    const bool useFoamFamily = foamFamily && foamFamily->GetNumberOfTuples() == numCells;
    if (useFoamFamily)
    {
        auto* foamInt = vtkIntArray::SafeDownCast(foamFamily);
        const int* foamPtr = foamInt ? foamInt->GetPointer(0) : nullptr;
        for (vtkIdType cid = 0; cid < numCells; ++cid)
        {
            const int f = foamPtr ? foamPtr[cid] : static_cast<int>(foamFamily->GetTuple1(cid));
            switch (f)
            {
            case 1: dstTypes[cid] = VTK_TETRA; break;
            case 2: dstTypes[cid] = VTK_PYRAMID; break;
            case 3: dstTypes[cid] = VTK_WEDGE; break;
            case 4: dstTypes[cid] = VTK_HEXAHEDRON; break;
            case 5: dstTypes[cid] = VTK_POLYHEDRON; break;
            default: dstTypes[cid] = VTK_POLYHEDRON; break;
            }
        }
    }
    else if (vtkUnsignedCharArray* rawTypes = m_fullGrid->GetCellTypesArray();
             rawTypes && rawTypes->GetNumberOfTuples() == numCells)
    {
        const unsigned char* src = rawTypes->GetPointer(0);
        for (vtkIdType cid = 0; cid < numCells; ++cid)
            dstTypes[cid] = static_cast<int>(src[cid]);
    }
    else
    {
        for (vtkIdType cid = 0; cid < numCells; ++cid)
            dstTypes[cid] = m_fullGrid->GetCellType(cid);
    }
    m_fullGrid->GetCellData()->RemoveArray("CELL_TYPE");
    m_fullGrid->GetCellData()->AddArray(cellType);

    buildFilterTreeFromGrid();
    refreshMeshActors();
    captureViewInputs();
    if(m_viewSurface)m_appliedFilterKey=filterKey();
    cacheCurrentView(filterKey());
    syncMeshEdgeControl();
}

void GridEditingWidget::clearGrid()
{
    clearData();
    syncMeshEdgeControl();

    if (ui && ui->treeWidgetFilterValues)
        ui->treeWidgetFilterValues->clear();

}

bool GridEditingWidget::cellMatchesFilter(vtkIdType cellId) const
{
    if (!m_fullGrid || cellId < 0 || cellId >= m_fullGrid->GetNumberOfCells())
        return false;
    if (!globalFilterIsCustom())
        return true;
    auto* cellData = m_fullGrid->GetCellData();
    const int cellType = tuple1i(cellData ? cellData->GetArray("CELL_TYPE") : nullptr, cellId, 0);
    const int domain = tuple1i(cellData ? cellData->GetArray("RegionId") : nullptr, cellId, 0);
    const auto allowed = [](const QSet<int>& allValues, const QSet<int>& selected, int value)
    {
        return allValues.isEmpty() || selected.contains(value);
    };
    return allowed(m_allCellTypes, m_filterCellTypes, cellType) &&
           allowed(m_allDomains, m_filterDomains, domain);
}

void GridEditingWidget::refreshMeshActors()
{
    m_surfaceActor = nullptr;
    m_lineActor = nullptr;
    m_surfaceMapper = nullptr;
    m_lineMapper = nullptr;

    if (!m_visualWidgetService)
        return;

    m_surfaceActor = vtkActor::SafeDownCast(m_visualWidgetService->getProp(kImportedMeshSurfacePropId));
    m_lineActor = vtkActor::SafeDownCast(m_visualWidgetService->getProp(kImportedMeshLinePropId));

    m_surfaceMapper = m_surfaceActor ? m_surfaceActor->GetMapper() : nullptr;
    m_lineMapper = m_lineActor ? m_lineActor->GetMapper() : nullptr;
}

void GridEditingWidget::syncMeshEdgeControl()
{
    const bool visible = MeshDisplayStyle::edgesVisible();
    const QSignalBlocker blocker(ui->checkBoxShowMeshEdges);
    ui->checkBoxShowMeshEdges->setChecked(visible);
    ui->checkBoxShowMeshEdges->setEnabled(m_fullGrid && m_surfaceActor);
    if (m_surfaceActor)
        m_surfaceActor->GetProperty()->SetEdgeVisibility(visible);
}

void GridEditingWidget::on_checkBoxShowMeshEdges_toggled(bool checked)
{
    MeshDisplayStyle::setEdgesVisible(checked);
    refreshMeshActors();
    if (m_surfaceActor)
    {
        // 只切换渲染属性，不重新抽取大网格的外表面。
        m_surfaceActor->GetProperty()->SetEdgeVisibility(checked);
        if (m_visualWidgetService)
            m_visualWidgetService->render();
    }
    emit meshFilterApplied(); // The ThorMesh patch renderer shares this control.
}

vtkSmartPointer<vtkUnstructuredGrid> GridEditingWidget::extractCells(
    vtkUnstructuredGrid* grid, const vtkSmartPointer<vtkIdList>& ids)
{
    auto out = vtkSmartPointer<vtkUnstructuredGrid>::New();
    if (!grid || !ids || ids->GetNumberOfIds() <= 0)
        return out;

    auto source = copyWithFullCellIds(grid);
    if(ids->GetNumberOfIds()==grid->GetNumberOfCells())return source;

    auto extractor = vtkSmartPointer<vtkExtractCells>::New();
    extractor->SetInputData(source);
    extractor->SetCellList(ids);
    extractor->AssumeSortedAndUniqueIdsOn();
    extractor->Update();

    out->ShallowCopy(extractor->GetOutput());
    return out;
}

void GridEditingWidget::setMapperInput(vtkMapper* mapper, vtkDataSet* dataSet) const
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

void GridEditingWidget::buildOrUpdateViewGrid()
{
    refreshMeshActors();

    if (!m_visualWidgetService || !m_fullGrid)
        return;

    const auto key = filterKey();
    if(m_viewSurface && key==m_appliedFilterKey) {
        // Enabling Auto Apply or clicking Apply with unchanged choices must
        // not redraw millions of cells or rebuild the picking structure.
        m_filterRequestPending=false;
        setProperty("mesh.display.pending",false);
        ui->pushButtonApplyFilter->setText(QStringLiteral("应用筛选"));
        return;
    }
    bool cached = false;
    for (const auto& view : m_cachedViews) if (!cached && view.key == key) {
        m_viewSurface = view.surface;
        m_viewLineGrid = view.lines;
        cached = true;
        break;
    }
    if (!cached) {
        if(m_runningFilterGenerations.contains(m_filterGeneration) || m_runningFilterGenerations.size()>=2)return;
        const auto source=m_fullGrid;
        const auto generation=m_filterGeneration;
        const bool custom=!setEquals(m_allCellTypes,m_filterCellTypes) ||
            !setEquals(m_allDomains,m_filterDomains);
        const bool byType=!m_allCellTypes.isEmpty(), byDomain=!m_allDomains.isEmpty();
        const auto types=m_filterCellTypes, domains=m_filterDomains;
        struct Result {
            vtkSmartPointer<vtkPolyData> surface;
            vtkSmartPointer<vtkUnstructuredGrid> lines;
            QString error;
        };
        auto result=std::make_shared<Result>();
        auto cancelled=std::make_shared<std::atomic_bool>(false);
        auto* thread=QThread::create([source,result,cancelled,custom,byType,byDomain,types,domains] {
            try {
                if(cancelled->load())return;
                // Each worker owns its dataset object and VTK cell scratch data.
                // Points/connectivity remain read-only shared arrays.
                auto grid=vtkSmartPointer<vtkUnstructuredGrid>::New();grid->ShallowCopy(source);
                auto surfaceIds=vtkSmartPointer<vtkIdList>::New(), lineIds=vtkSmartPointer<vtkIdList>::New();
                auto* data=grid->GetCellData();
                auto* typeArray=data->GetArray("CELL_TYPE");
                auto* domainArray=data->GetArray("RegionId");
                for(vtkIdType cid=0;cid<grid->GetNumberOfCells();++cid) {
                    if((cid & 4095)==0 && cancelled->load())return;
                    if(custom && ((byType && !types.contains(tuple1i(typeArray,cid))) ||
                                  (byDomain && !domains.contains(tuple1i(domainArray,cid)))))continue;
                    const int dim=vtkCellTypes::GetDimension(grid->GetCellType(cid));
                    if(dim>=2)surfaceIds->InsertNextId(cid);
                    else if(dim==1)lineIds->InsertNextId(cid);
                }
                if(cancelled->load())return;
                if(surfaceIds->GetNumberOfIds()>0) {
                    auto extracted=extractCells(grid,surfaceIds);
                    if(cancelled->load())return;
                    result->surface=buildMappedViewSurface(extracted);
                } else result->surface=vtkSmartPointer<vtkPolyData>::New();
                if(cancelled->load())return;
                result->lines=extractCells(grid,lineIds);
            } catch(const std::exception& error) {
                result->error=QString::fromUtf8(error.what());
            }
        });
        m_runningFilterGenerations.insert(generation);
        m_filterCancellations.append(cancelled);
        setProperty("mesh.display.workerRunning",true);
        connect(thread,&QThread::finished,thread,&QObject::deleteLater);
        connect(QCoreApplication::instance(),&QCoreApplication::aboutToQuit,thread,
            [thread]{thread->wait();},Qt::DirectConnection);
        // No worker captures this page. Destroying/closing it cannot apply an old result.
        connect(thread,&QThread::finished,this,[this,result,cancelled,source,generation,key] {
            m_runningFilterGenerations.remove(generation);
            m_filterCancellations.removeOne(cancelled);
            setProperty("mesh.display.workerRunning",!m_runningFilterGenerations.isEmpty());
            if(source!=m_fullGrid || generation!=m_filterGeneration) {
                if(m_filterRequestPending)buildOrUpdateViewGrid();
                return;
            }
            m_filterRequestPending=false;
            setProperty("mesh.display.pending",false);
            ui->pushButtonApplyFilter->setText(QStringLiteral("应用筛选"));
            if(!result->error.isEmpty() || !result->surface || !result->lines) {
                qWarning()<<QStringLiteral("网格显示更新失败：")+result->error;
                return;
            }
            m_viewSurface=result->surface;m_viewLineGrid=result->lines;
            m_appliedFilterKey=key;
            cacheCurrentView(key);
            refreshMeshActors();presentView();
        },Qt::QueuedConnection);
        thread->start();
        return;
    }
    m_filterRequestPending=false;
    setProperty("mesh.display.pending",false);
    ui->pushButtonApplyFilter->setText(QStringLiteral("应用筛选"));
    m_appliedFilterKey=key;
    presentView();
}

void GridEditingWidget::presentView()
{
    const bool custom=!setEquals(m_allCellTypes,m_filterCellTypes) ||
        !setEquals(m_allDomains,m_filterDomains);
    setGlobalValue(kGlobalFilterCustomKey,custom);
    setGlobalValue(kGlobalFilterCellTypeKey,intSetToString(m_filterCellTypes));
    setGlobalValue(kGlobalFilterDomainKey,intSetToString(m_filterDomains));

    if (m_surfaceMapper)
        setMapperInput(m_surfaceMapper, m_viewSurface);
    if (m_lineMapper)
        setMapperInput(m_lineMapper, m_viewLineGrid);

    const bool showSurface = m_viewSurface && m_viewSurface->GetNumberOfCells() > 0;
    const bool showLine = m_viewLineGrid && m_viewLineGrid->GetNumberOfCells() > 0;

    m_visualWidgetService->setVisible(kImportedMeshSurfacePropId, showSurface, false);
    m_visualWidgetService->setVisible(kImportedMeshLinePropId, showLine, false);

    syncMeshEdgeControl();
    applyColorMode();
    PickManager::instance().updateStructure();
    // Notify the ThorMesh boundary view *before* rendering: the callback
    // hides the engineering-grid actor which this method just re-enabled.
    emit meshFilterApplied();
    m_visualWidgetService->render();
}

QString GridEditingWidget::filterKey() const
{
    return intSetToString(m_filterCellTypes) + QLatin1Char('/') +
        intSetToString(m_filterDomains);
}

void GridEditingWidget::cacheCurrentView(const QString& key)
{
    if (!m_viewSurface || !m_viewLineGrid) return;
    for (const auto& view : m_cachedViews) if (view.key == key) return;
    // Bound both entry count and retained display memory. Authoritative cells
    // remain in m_fullGrid; these are derived views with original picking IDs.
    m_cachedViews.append({key,m_viewSurface,m_viewLineGrid});
    auto memory = [this] {
        unsigned long size=0;
        for(const auto& view:m_cachedViews)
            size+=view.surface->GetActualMemorySize()+view.lines->GetActualMemorySize();
        return size;
    };
    const auto allKey=intSetToString(m_allCellTypes)+QLatin1Char('/')+
        intSetToString(m_allDomains);
    while(m_cachedViews.size()>3 || (!m_cachedViews.isEmpty() && memory()>256*1024)) {
        // Prefer retaining the complete display for the common Reset action.
        const int remove=m_cachedViews.size()>1 && m_cachedViews.first().key==allKey ? 1 : 0;
        m_cachedViews.removeAt(remove);
    }
}

void GridEditingWidget::captureViewInputs()
{
    if(auto* mapper=vtkPolyDataMapper::SafeDownCast(m_surfaceMapper))
        if(auto* data=mapper->GetInput()) {
            m_viewSurface=vtkSmartPointer<vtkPolyData>::New();
            m_viewSurface->ShallowCopy(data);
        }
    if(auto* mapper=vtkDataSetMapper::SafeDownCast(m_lineMapper))
        m_viewLineGrid=vtkUnstructuredGrid::SafeDownCast(mapper->GetInput());
    if(!m_viewLineGrid)m_viewLineGrid=vtkSmartPointer<vtkUnstructuredGrid>::New();
}

QMap<int, int> GridEditingWidget::collectCellIntCounts(const char* arrayName) const
{
    QMap<int, int> counts;
    if (!m_fullGrid || !arrayName)
        return counts;

    auto* cd = m_fullGrid->GetCellData();
    auto* array = cd ? cd->GetArray(arrayName) : nullptr;
    if (!array)
        return counts;

    const vtkIdType n = array->GetNumberOfTuples();
    if (n <= 0)
        return counts;

    QHash<int, int> fastCounts;
    fastCounts.reserve(64);
    int lastValue = std::numeric_limits<int>::min();
    int* lastBucket = nullptr;
    if (auto* intArr = vtkIntArray::SafeDownCast(array))
    {
        const int* ptr = intArr->GetPointer(0);
        for (vtkIdType i = 0; i < n; ++i)
        {
            const int value = ptr[i];
            if (value != lastValue)
            {
                lastValue = value;
                lastBucket = &fastCounts[value];
            }
            ++(*lastBucket);
        }
    }
    else
    {
        for (vtkIdType i = 0; i < n; ++i)
        {
            const int value = static_cast<int>(array->GetTuple1(i));
            if (value != lastValue)
            {
                lastValue = value;
                lastBucket = &fastCounts[value];
            }
            ++(*lastBucket);
        }
    }
    for (auto it = fastCounts.cbegin(); it != fastCounts.cend(); ++it)
        counts.insert(it.key(), it.value());

    return counts;
}

QSet<int> GridEditingWidget::collectUniqueCellInts(vtkDataSet* dataSet, const char* arrayName) const
{
    QSet<int> values;
    if (!dataSet || !arrayName)
        return values;

    auto* cd = dataSet->GetCellData();
    auto* array = cd ? cd->GetArray(arrayName) : nullptr;
    if (!array)
        return values;

    const vtkIdType n = array->GetNumberOfTuples();
    int lastValue = std::numeric_limits<int>::min();
    if (auto* intArr = vtkIntArray::SafeDownCast(array))
    {
        const int* ptr = intArr->GetPointer(0);
        for (vtkIdType i = 0; i < n; ++i)
        {
            const int value = ptr[i];
            if (value != lastValue)
            {
                lastValue = value;
                values.insert(value);
            }
        }
    }
    else
    {
        for (vtkIdType i = 0; i < n; ++i)
        {
            const int value = static_cast<int>(array->GetTuple1(i));
            if (value != lastValue)
            {
                lastValue = value;
                values.insert(value);
            }
        }
    }

    return values;
}

QSet<int> GridEditingWidget::collectVisibleCellInts(const char* arrayName) const
{
    QSet<int> values = collectUniqueCellInts(m_viewSurface, arrayName);
    values.unite(collectUniqueCellInts(m_viewLineGrid, arrayName));
    return values;
}

QString GridEditingWidget::displayTextForFilterValue(const QString& category, int value) const
{
    if (category == kCategoryCellType)
    {
        switch (value)
        {
        case VTK_VERTEX: return QStringLiteral("Vertex");
        case VTK_LINE: return QStringLiteral("Line");
        case VTK_TRIANGLE: return QStringLiteral("Triangle");
        case VTK_QUAD: return QStringLiteral("Quad");
        case VTK_TETRA: return QStringLiteral("Tetra");
        case VTK_HEXAHEDRON: return QStringLiteral("Hexahedron");
        case VTK_WEDGE: return QStringLiteral("Wedge/Prism");
        case VTK_PYRAMID: return QStringLiteral("Pyramid");
        case VTK_POLYHEDRON: return QStringLiteral("Polyhedron");
        default: return QStringLiteral("VTK %1").arg(value);
        }
    }
    if (category == kCategoryDomain)
    {
        if (auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        {
            const QString name = meshService->matypePhysicalName(value, 3).trimmed();
            if (!name.isEmpty())
                return QStringLiteral("%1（%2）").arg(name).arg(value);
        }
        return QStringLiteral("体域 %1").arg(value);
    }
    return QString::number(value);
}

void GridEditingWidget::buildFilterTreeFromGrid()
{
    if (!ui || !ui->treeWidgetFilterValues)
        return;

    const QSignalBlocker blocker(ui->treeWidgetFilterValues);
    m_updatingFilterTree = true;
    ui->treeWidgetFilterValues->clear();
    m_domainColorIds.clear();
    m_domainGroupingValid = true;

    const QMap<int, int> cellTypeCounts = collectCellIntCounts("CELL_TYPE");
    const QMap<int, int> domainCounts = collectCellIntCounts("RegionId");
    m_allCellTypes = mapKeysToSet(cellTypeCounts);
    m_allDomains = mapKeysToSet(domainCounts);
    const bool customFilter = globalFilterIsCustom();
    m_filterCellTypes = customFilter && hasGlobalCheckedValues(kCategoryCellType)
        ? globalCheckedValues(kCategoryCellType) : m_allCellTypes;
    m_filterDomains = customFilter && hasGlobalCheckedValues(kCategoryDomain)
        ? globalCheckedValues(kCategoryDomain) : m_allDomains;

    const auto addGroup = [&](const QString& category, const QString& title,
                              const QMap<int, int>& counts, const QSet<int>& selected)
    {
        if (counts.isEmpty())
            return;
        auto* group = new QTreeWidgetItem(ui->treeWidgetFilterValues);
        group->setText(0, title);
        group->setText(1, QString::number(counts.size()));
        group->setData(0, kRoleCategory, category);
        group->setData(0, kRoleIsGroup, true);
        group->setFlags((group->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsUserTristate);
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
        {
            auto* child = new QTreeWidgetItem(group);
            child->setText(0, displayTextForFilterValue(category, it.key()));
            child->setText(1, QString::number(it.value()));
            child->setData(0, kRoleCategory, category);
            child->setData(0, kRoleValue, it.key());
            child->setData(0, kRoleIsGroup, false);
            child->setFlags(child->flags() | Qt::ItemIsUserCheckable);
            child->setCheckState(0, selected.contains(it.key()) ? Qt::Checked : Qt::Unchecked);
        }
        updateParentCheckState(group);
    };

    const bool openFoamTopology = m_fullGrid && m_fullGrid->GetCellData() &&
        m_fullGrid->GetCellData()->GetArray("OpenFOAMCellFamily");
    addGroup(kCategoryCellType,
             openFoamTopology ? QStringLiteral("OpenFOAM 单元拓扑") : QStringLiteral("单元拓扑类型"),
             cellTypeCounts, m_filterCellTypes);
    // CAD-enabled meshes: the filter must display the *original geometry
    // objects*, not the hundreds of RegionId values created by sweep cuts.
    // Imported meshes without CAD remain grouped by their explicit mesh zones.
    QJsonObject state;
    if (auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>()) {
        state = meshService->geometryBindingState();
        if (!state.value(QStringLiteral("solids")).toArray().isEmpty() &&
            state.value(QStringLiteral("solid_regions")).toObject().isEmpty()) {
            if (auto* bridge = dynamic_cast<QObject*>(meshService))
                QMetaObject::invokeMethod(bridge, "ensureGeometryDomainBindings",
                                          Qt::DirectConnection);
            state = meshService->geometryBindingState();
        }
    }
    const QJsonArray cadSolids = state.value(QStringLiteral("solids")).toArray();
    if (cadSolids.isEmpty()) {
        addGroup(kCategoryDomain, QStringLiteral("体域分组"),
                 domainCounts, m_filterDomains);
    } else {
        const QJsonObject links = state.value(QStringLiteral("solid_regions")).toObject();
        auto* cadService = ServiceRegistry::instance().getService<PreProcessingService>();
        const auto selectionGroups = GeometryDomainSelectionGroups::byMember(
            cadService ? cadService->domainSelectionGroups() : QJsonArray{});
        QMap<int, QString> idOwner;
        QMap<QString, QString> ownerName;
        QMap<QString, QSet<int>> ownerDomains;
        bool ambiguous = false;
        for (const QJsonValue& value : cadSolids) {
            const QJsonObject solid = value.toObject();
            const QString uuid = solid.value(QStringLiteral("geometry_uuid")).toString();
            const QString name = solid.value(QStringLiteral("name")).toString().trimmed();
            if (uuid.isEmpty() || name.isEmpty()) continue;
            QString ownerKey = uuid;
            QString displayName = name;
            const QJsonObject selection = selectionGroups.value(uuid);
            if (!selection.isEmpty()) {
                const QString selUuid = selection.value(QStringLiteral("uuid")).toString().trimmed();
                const QString selName = selection.value(QStringLiteral("name")).toString().trimmed();
                if (!selUuid.isEmpty() && !selName.isEmpty()) {
                    ownerKey = QStringLiteral("selection:") + selUuid;
                    displayName = selName;
                }
            }
            const QString solidId = QString::number(solid.value(QStringLiteral("id")).toInt());
            for (const QJsonValue& mapped : links.value(solidId).toArray()) {
                const int id = mapped.toObject().value(QStringLiteral("id")).toInt();
                if (!domainCounts.contains(id)) continue;
                if (idOwner.contains(id) && idOwner.value(id) != ownerKey) {
                    ambiguous = true;
                    break;
                }
                idOwner.insert(id, ownerKey);
                ownerName.insert(ownerKey, displayName);
                ownerDomains[ownerKey].insert(id);
            }
            if (ambiguous) break;
        }
        m_domainGroupingValid = !ambiguous &&
            idOwner.size() == domainCounts.size() && !idOwner.isEmpty();
        auto* group = new QTreeWidgetItem(ui->treeWidgetFilterValues);
        group->setText(0, QStringLiteral("体域分组"));
        group->setData(0, kRoleCategory, kCategoryDomain);
        group->setData(0, kRoleIsGroup, true);
        group->setFlags((group->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsUserTristate);
        if (!m_domainGroupingValid) {
            // Incomplete provenance is an error, not a reason to reintroduce
            // hundreds of raw mesh-partition entries into the CAD-based UI.
            group->setText(1, QStringLiteral("未关联"));
            group->setFlags(group->flags() & ~Qt::ItemIsUserCheckable);
            m_filterDomains = m_allDomains;
        } else {
            group->setText(1, QString::number(ownerDomains.size()));
            QSet<int> normalized;
            int colorId = 0;
            for (auto it = ownerDomains.cbegin(); it != ownerDomains.cend(); ++it) {
                ++colorId;
                const QSet<int>& ids = it.value();
                bool selected = false;
                int count = 0;
                QVariantList regionIds;
                QList<int> sortedIds = ids.values();
                std::sort(sortedIds.begin(), sortedIds.end());
                for (int id : sortedIds) {
                    selected = selected || m_filterDomains.contains(id);
                    count += domainCounts.value(id);
                    regionIds.append(id);
                    m_domainColorIds.insert(id, colorId);
                }
                if (selected) normalized.unite(ids);
                auto* child = new QTreeWidgetItem(group);
                child->setText(0, ownerName.value(it.key()));
                child->setText(1, QString::number(count));
                child->setData(0, kRoleCategory, kCategoryDomain);
                child->setData(0, kRoleDomainIds, regionIds);
                child->setData(0, kRoleIsGroup, false);
                child->setFlags(child->flags() | Qt::ItemIsUserCheckable);
                child->setCheckState(0, selected ? Qt::Checked : Qt::Unchecked);
            }
            m_filterDomains = normalized;
            updateParentCheckState(group);
        }
    }
    ui->treeWidgetFilterValues->expandAll();
    ui->treeWidgetFilterValues->resizeColumnToContents(0);
    m_updatingFilterTree = false;
}

void GridEditingWidget::setFilterTreeChecked(bool checked)
{
    if (!ui || !ui->treeWidgetFilterValues)
        return;

    const QSignalBlocker blocker(ui->treeWidgetFilterValues);
    m_updatingFilterTree = true;

    const Qt::CheckState state = checked ? Qt::Checked : Qt::Unchecked;

    for (int i = 0; i < ui->treeWidgetFilterValues->topLevelItemCount(); ++i)
    {
        QTreeWidgetItem* group = ui->treeWidgetFilterValues->topLevelItem(i);
        if (!group)
            continue;

        for (int c = 0; c < group->childCount(); ++c)
        {
            QTreeWidgetItem* child = group->child(c);
            if (child)
                child->setCheckState(0, state);
        }
        updateParentCheckState(group);
    }

    m_updatingFilterTree = false;
}

void GridEditingWidget::updateParentCheckState(QTreeWidgetItem* parentItem)
{
    if (!parentItem)
        return;

    int checkedCount = 0;
    int partialCount = 0;
    const int childCount = parentItem->childCount();

    for (int i = 0; i < childCount; ++i)
    {
        QTreeWidgetItem* child = parentItem->child(i);
        if (!child)
            continue;

        const Qt::CheckState state = child->checkState(0);
        if (state == Qt::Checked)
            ++checkedCount;
        else if (state == Qt::PartiallyChecked)
            ++partialCount;
    }

    if (childCount == 0 || (checkedCount == childCount && partialCount == 0))
        parentItem->setCheckState(0, Qt::Checked);
    else if (checkedCount == 0 && partialCount == 0)
        parentItem->setCheckState(0, Qt::Unchecked);
    else
        parentItem->setCheckState(0, Qt::PartiallyChecked);
}

QSet<int> GridEditingWidget::checkedValuesForCategory(const QString& category) const
{
    QSet<int> values;
    if (!ui || !ui->treeWidgetFilterValues)
        return values;

    for (int i = 0; i < ui->treeWidgetFilterValues->topLevelItemCount(); ++i)
    {
        QTreeWidgetItem* group = ui->treeWidgetFilterValues->topLevelItem(i);
        if (!group || group->data(0, kRoleCategory).toString() != category)
            continue;

        for (int c = 0; c < group->childCount(); ++c)
        {
            QTreeWidgetItem* child = group->child(c);
            if (child && child->checkState(0) == Qt::Checked) {
                const QVariant ids = child->data(0, kRoleDomainIds);
                if (category == kCategoryDomain && ids.isValid()) {
                    for (const QVariant& id : ids.toList()) values.insert(id.toInt());
                } else {
                    values.insert(child->data(0, kRoleValue).toInt());
                }
            }
        }
        break;
    }

    return values;
}

void GridEditingWidget::applyFilterFromTree()
{
    m_autoApplyTimer->stop();
    if(!m_fullGrid || !m_visualWidgetService)return;
    m_filterCellTypes = checkedValuesForCategory(kCategoryCellType);
    m_filterDomains = m_domainGroupingValid
        ? checkedValuesForCategory(kCategoryDomain) : m_allDomains;
    ++m_filterGeneration;
    for(const auto& cancelled:m_filterCancellations)cancelled->store(true);
    m_filterRequestPending=true;
    setProperty("mesh.display.pending",true);
    ui->pushButtonApplyFilter->setText(QStringLiteral("更新中…"));
    buildOrUpdateViewGrid();
}

void GridEditingWidget::onFilterTreeItemChanged(QTreeWidgetItem* item, int column)
{
    if (m_updatingFilterTree || !item || column != 0 || !ui || !ui->treeWidgetFilterValues)
        return;

    {
        const QSignalBlocker blocker(ui->treeWidgetFilterValues);
        m_updatingFilterTree = true;

        const bool isGroup = item->data(0, kRoleIsGroup).toBool();
        if (isGroup)
        {
            const Qt::CheckState state =
                (item->checkState(0) == Qt::Unchecked) ? Qt::Unchecked : Qt::Checked;

            item->setCheckState(0, state);
            for (int i = 0; i < item->childCount(); ++i)
            {
                QTreeWidgetItem* child = item->child(i);
                if (child)
                    child->setCheckState(0, state);
            }
        }
        else
        {
            updateParentCheckState(item->parent());
        }

        m_updatingFilterTree = false;
    }

    // Let Qt paint the check mark first; coalesce a burst of user clicks.
    if (ui->checkBoxAutoApply && ui->checkBoxAutoApply->isChecked())
        m_autoApplyTimer->start();
}

vtkSmartPointer<vtkLookupTable> GridEditingWidget::buildLookupTable(const QSet<int>& values) const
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
        const QColor color = values.contains(value) ? categoricalColor(value)
                                                    : QColor::fromRgbF(0.78, 0.78, 0.78);
        lut->SetTableValue(i, color.redF(), color.greenF(), color.blueF(), 1.0);
    }

    return lut;
}

void GridEditingWidget::applyScalarColor(vtkMapper* mapper,
                                         vtkDataSet* dataSet,
                                         const char* arrayName,
                                         vtkLookupTable* lut) const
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

void GridEditingWidget::applyColorMode()
{
    if (m_surfaceMapper)
        m_surfaceMapper->ScalarVisibilityOff();
    if (m_lineMapper)
        m_lineMapper->ScalarVisibilityOff();

    const char* arrayName = nullptr;
    switch (m_colorMode)
    {
    case ColorMode::CellType:
        arrayName = "CELL_TYPE";
        break;
    case ColorMode::Domain:
        arrayName = "RegionId";
        break;
    case ColorMode::None:
    default:
        return;
    }

    // The initial surface comes from the controller's existing display cache.
    // Add only the logical type scalar when needed, never extract cells again.
    if(m_colorMode==ColorMode::CellType) {
        for(vtkDataSet* view : {static_cast<vtkDataSet*>(m_viewSurface.GetPointer()),
                              static_cast<vtkDataSet*>(m_viewLineGrid.GetPointer())}) {
            if(!view || view->GetCellData()->GetArray("CELL_TYPE"))continue;
            auto* owners=view->GetCellData()->GetArray("vtkOriginalCellIds");
            auto* source=m_fullGrid ? m_fullGrid->GetCellData()->GetArray("CELL_TYPE") : nullptr;
            if(!owners || !source || owners->GetNumberOfTuples()!=view->GetNumberOfCells())continue;
            auto values=vtkSmartPointer<vtkIntArray>::New();values->SetName("CELL_TYPE");
            values->SetNumberOfValues(view->GetNumberOfCells());
            for(vtkIdType i=0;i<view->GetNumberOfCells();++i)
                values->SetValue(i,tuple1i(source,static_cast<vtkIdType>(owners->GetTuple1(i))));
            view->GetCellData()->AddArray(values);
        }
    }

    // Color by original CAD owner rather than each artificial partition ID.
    if (m_colorMode == ColorMode::Domain && !m_domainGroupingValid) return;
    if (m_colorMode == ColorMode::Domain && !m_domainColorIds.isEmpty()) {
        arrayName = "OriginalGeometryGroup";
        for (vtkDataSet* view : {static_cast<vtkDataSet*>(m_viewSurface.GetPointer()),
                                 static_cast<vtkDataSet*>(m_viewLineGrid.GetPointer())}) {
            if (!view || !view->GetCellData()) continue;
            auto* cellData = view->GetCellData();
            auto* ids = cellData->GetArray("RegionId");
            auto* originals = cellData->GetArray("vtkOriginalCellIds");
            auto* source = m_fullGrid && m_fullGrid->GetCellData()
                ? m_fullGrid->GetCellData()->GetArray("RegionId") : nullptr;
            const vtkIdType nCells = view->GetNumberOfCells();
            if ((ids && ids->GetNumberOfTuples() != nCells) ||
                (!ids && (!originals || originals->GetNumberOfTuples() != nCells ||
                          !source))) continue;
            auto values = vtkSmartPointer<vtkIntArray>::New();
            values->SetName(arrayName);
            values->SetNumberOfValues(view->GetNumberOfCells());
            for (vtkIdType i = 0; i < view->GetNumberOfCells(); ++i) {
                const int id = ids ? tuple1i(ids, i) :
                    (source ? tuple1i(source,
                        static_cast<vtkIdType>(originals->GetTuple1(i))) : 0);
                values->SetValue(i, m_domainColorIds.value(id));
            }
            cellData->RemoveArray(arrayName);
            cellData->AddArray(values);
        }
    }
    auto lut = buildLookupTable(collectVisibleCellInts(arrayName));
    if (!lut)
        return;

    applyScalarColor(m_surfaceMapper, m_viewSurface, arrayName, lut);
    applyScalarColor(m_lineMapper, m_viewLineGrid, arrayName, lut);
}

void GridEditingWidget::on_pushButtonApplyFilter_clicked()
{
    applyFilterFromTree();
}

void GridEditingWidget::on_pushButtonResetFilter_clicked()
{
    setFilterTreeChecked(true);
    applyFilterFromTree();
}

void GridEditingWidget::on_pushButtonUncheckAll_clicked()
{
    setFilterTreeChecked(false);
    applyFilterFromTree();
}

void GridEditingWidget::on_comboBoxColorMode_currentIndexChanged(int index)
{
    Q_UNUSED(index);

    if (!ui || !ui->comboBoxColorMode)
        return;

    const QVariant data = ui->comboBoxColorMode->currentData();
    m_colorMode = data.isValid() ? static_cast<ColorMode>(data.toInt()) : ColorMode::None;
    setProperty("mesh.display.color.mode", static_cast<int>(m_colorMode));
    refreshMeshActors();
    if(m_surfaceMapper && m_viewSurface)setMapperInput(m_surfaceMapper,m_viewSurface);
    if(m_lineMapper && m_viewLineGrid)setMapperInput(m_lineMapper,m_viewLineGrid);
    applyColorMode();
    if(m_visualWidgetService)m_visualWidgetService->render();
    emit meshFilterApplied();
}


void GridEditingWidget::beforeLoad()
{
    auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    vtkUnstructuredGrid* grid = meshService ? meshService->getVtkUnstructuredGrid() : nullptr;
    if (!grid || grid->GetNumberOfCells() <= 0)
    {
        clearGrid();
        return;
    }

    setEditableGrid(grid, QString());
}

void GridEditingWidget::beforeUnload()
{
    // 筛选显示仍然保留为全局状态，但颜色显示只属于网格编辑页。
    // 离开页面时只关闭 mapper 的标量着色，不恢复筛选后的 mapper 输入。
    refreshMeshActors();

    m_colorMode = ColorMode::None;
    if (ui && ui->comboBoxColorMode)
    {
        const QSignalBlocker blocker(ui->comboBoxColorMode);
        const int idx = ui->comboBoxColorMode->findData(static_cast<int>(ColorMode::None));
        ui->comboBoxColorMode->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    if (m_surfaceMapper)
    {
        m_surfaceMapper->ScalarVisibilityOff();
        m_surfaceMapper->Modified();
    }
    if (m_lineMapper)
    {
        m_lineMapper->ScalarVisibilityOff();
        m_lineMapper->Modified();
    }

    if (m_visualWidgetService)
        m_visualWidgetService->render();

    clearData();
}
