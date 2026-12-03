#pragma once

#include <BasePage.h>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>
#include <vtkPolyData.h>
#include <vtkIdList.h>
#include <vtkLookupTable.h>
#include <vtkType.h>

#include <QMap>
#include <QSet>
#include <QString>
#include <QWidget>
#include <QList>
#include <atomic>
#include <memory>

namespace Ui
{
class GridEditingWidget;
}

class VisualWidgetService;
class QTreeWidgetItem;
class vtkActor;
class vtkDataSet;
class vtkMapper;
class QTimer;

class GridEditingWidget : public BasePage
{
    Q_OBJECT
  public:
    enum class ColorMode
    {
        None = 0,
        CellType = 1,
        Domain = 3
    };

    explicit GridEditingWidget(QWidget* parent = nullptr);
    ~GridEditingWidget() override;

    // 显示控制页面只修改“全局显示状态”。
    // 实际显示数据仍以 MeshModuleController 的 m_importedGrid 为唯一来源。
    void setEditableGrid(vtkUnstructuredGrid* grid, const QString& sourceName = QString());
    void clearGrid();

    void beforeLoad();
    void beforeUnload();

  signals:
    // Emitted after Base_Mesh has applied its authoritative display mask.
    void meshFilterApplied();

  private slots:
    void on_pushButtonApplyFilter_clicked();
    void on_pushButtonResetFilter_clicked();
    void on_pushButtonUncheckAll_clicked();
    void on_comboBoxColorMode_currentIndexChanged(int index);
    void on_checkBoxShowMeshEdges_toggled(bool checked);
    void onFilterTreeItemChanged(QTreeWidgetItem* item, int column);

  private:
    void clearData();

    bool cellMatchesFilter(vtkIdType cellId) const;

    void refreshMeshActors();
    void syncMeshEdgeControl();
    void buildOrUpdateViewGrid();
    void presentView();
    static vtkSmartPointer<vtkUnstructuredGrid> extractCells(vtkUnstructuredGrid* grid, const vtkSmartPointer<vtkIdList>& ids);
    void setMapperInput(vtkMapper* mapper, vtkDataSet* dataSet) const;

    QMap<int, int> collectCellIntCounts(const char* arrayName) const;
    QSet<int> collectUniqueCellInts(vtkDataSet* dataSet, const char* arrayName) const;
    QSet<int> collectVisibleCellInts(const char* arrayName) const;

    void buildFilterTreeFromGrid();
    void setFilterTreeChecked(bool checked);
    void updateParentCheckState(QTreeWidgetItem* parentItem);
    void applyFilterFromTree();
    QSet<int> checkedValuesForCategory(const QString& category) const;
    QString displayTextForFilterValue(const QString& category, int value) const;

    void applyColorMode();
    void captureViewInputs();
    QString filterKey() const;
    void cacheCurrentView(const QString& key);
    void applyScalarColor(vtkMapper* mapper,
                          vtkDataSet* dataSet,
                          const char* arrayName,
                          vtkLookupTable* lut) const;
    vtkSmartPointer<vtkLookupTable> buildLookupTable(const QSet<int>& values) const;

  private:
    Ui::GridEditingWidget* ui = nullptr;
    VisualWidgetService* m_visualWidgetService = nullptr;

    vtkSmartPointer<vtkUnstructuredGrid> m_fullGrid;     // 原始完整网格副本
    vtkSmartPointer<vtkPolyData> m_viewSurface;          // 当前全局筛选后的面/体外表面
    vtkSmartPointer<vtkUnstructuredGrid> m_viewLineGrid; // 当前全局筛选后的线单元

    QString m_sourceName;

    QSet<int> m_allCellTypes;
    QSet<int> m_filterCellTypes; // 当前勾选保留的 VTK 单元类型
    QSet<int> m_allDomains;
    QSet<int> m_filterDomains;
    // The UI groups raw RegionId values by their verified original CAD owner.
    QMap<int, int> m_domainColorIds;
    bool m_domainGroupingValid = true;

    ColorMode m_colorMode = ColorMode::None;

    vtkActor* m_surfaceActor = nullptr;
    vtkActor* m_lineActor = nullptr;
    vtkMapper* m_surfaceMapper = nullptr;
    vtkMapper* m_lineMapper = nullptr;

    bool m_updatingFilterTree = false;
    struct CachedView {
        QString key;
        vtkSmartPointer<vtkPolyData> surface;
        vtkSmartPointer<vtkUnstructuredGrid> lines;
    };
    QList<CachedView> m_cachedViews;
    QString m_appliedFilterKey;
    vtkSmartPointer<vtkUnstructuredGrid> m_sourceGrid;
    unsigned long m_sourceMTime = 0;
    QTimer* m_autoApplyTimer = nullptr;
    quint64 m_filterGeneration = 0;
    QSet<quint64> m_runningFilterGenerations;
    QList<std::shared_ptr<std::atomic_bool>> m_filterCancellations;
    bool m_filterRequestPending = false;
};
