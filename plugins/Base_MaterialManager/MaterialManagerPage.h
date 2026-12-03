#pragma once

#include <BasePage.h>
#include <corrosion/CorrosionTypes.h>

class QComboBox;
class QLineEdit;
class QListWidget;
class QLabel;
class QPushButton;
class QTableWidget;

namespace Corrosion
{

class CorrosionMaterialStore;
class PolarizationChartWidget;

class MaterialManagerPage : public BasePage
{
    Q_OBJECT
public:
    explicit MaterialManagerPage(CorrosionMaterialStore* store, QWidget* parent = nullptr);

    void beforeLoad() override;
    void beforeUnload() override;
    void refreshLists();
    void focusCatalogSearch();

signals:
    void addCatalogMetalRequested(const QString& catalogId);
    void addCatalogElectrolyteRequested(const QString& catalogId);
    void createNewMaterialRequested(Corrosion::MaterialKind kind);
    void removeProjectMaterialRequested(const QString& id);

private slots:
    void onSearchOrCategoryChanged();
    void onCatalogSelectionChanged();
    void onAddSelectedToProject();
    void onRemoveProjectMaterial();

private:
    CorrosionMaterialStore* m_store = nullptr;

    QLineEdit* m_searchEdit = nullptr;
    QComboBox* m_categoryCombo = nullptr;
    QListWidget* m_catalogList = nullptr;
    QLabel* m_catalogInfoLabel = nullptr;
    PolarizationChartWidget* m_previewChart = nullptr;
    QListWidget* m_projectList = nullptr;
    QTableWidget* m_domainTable = nullptr;
};

} // namespace Corrosion
