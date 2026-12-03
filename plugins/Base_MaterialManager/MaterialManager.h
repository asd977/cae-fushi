#pragma once

#include <services/MaterialManagerService.h>
#include <QObject>
#include <QPointer>

class ProjectNode;

namespace Corrosion
{
class CorrosionMaterialStore;
class MaterialLibraryDockWidget;
class MaterialManagerPage;
class MetalMaterialPage;
class PolarizationChartWidget;
}

class MaterialManager : public QObject, public MaterialManagerService
{
    Q_OBJECT
public:
    MaterialManager();
    ~MaterialManager() override;

    BasePage* getMaterialManagerWidget() override;

    void newProject() override;
    void closeProject() override;
    bool saveProject() override;
    bool loadProject() override;

    QVector<Corrosion::MetalMaterialData> catalogMetals() const override;
    QVector<Corrosion::MetalMaterialData> projectMetals() const override;
    QVector<Corrosion::ElectrolyteMaterialData> projectElectrolytes() const override;
    QVector<Corrosion::ThinFilmMaterialData> projectThinFilms() const override;

    bool findMetal(const QString& id, Corrosion::MetalMaterialData& out) const override;
    bool findElectrolyte(const QString& id, Corrosion::ElectrolyteMaterialData& out) const override;
    bool findAssignedMetalForDomain(int domainPhysId, Corrosion::MetalMaterialData& out) const override;
    bool findAssignedElectrolyteForDomain(int domainPhysId, Corrosion::ElectrolyteMaterialData& out) const override;
    QMap<int, QPair<QString, QString>> domainMaterialOwnership() const override;

    void showMaterialManagerPage() override;
    void showMaterialLibraryBrowser() override;
    void createNewMaterial(Corrosion::MaterialKind kind) override;
    void importPolarizationCurveDialog() override;
    void previewMetalPolarization(const QString& materialId) override;
    void showMaterialDock(bool visible) override;

private:
    void initDocks();
    void initTreeMenu();
    void rebuildMaterialTree();
    void addMetalNode(const Corrosion::MetalMaterialData& metal, bool activate = false);
    void addElectrolyteNode(const Corrosion::ElectrolyteMaterialData& elec, bool activate = false);
    void addThinFilmNode(const Corrosion::ThinFilmMaterialData& film, bool activate = false);
    void showCatalogMetalPreview(const QString& catalogId);
    void addCatalogMetalToProject(const QString& catalogId);
    void addCatalogElectrolyteToProject(const QString& catalogId);
    void showChartForMetal(const Corrosion::MetalMaterialData& metal, bool linearRawMode = false);
    ProjectNode* findChildNodeById(const QString& id) const;
    bool isCatalogMetalInProject(const QString& catalogName) const;
    void renameMaterialNode(const QString& id);
    void deleteMaterialNode(const QString& id);
    void cloneMetalNode(const Corrosion::MetalMaterialData& source);
    void onDomainAssignmentUpdated(const QString& materialId, const QVector<int>& domainIds);
    void syncAllPagesDomainState();
    void notifyMaterialsChanged();

    Corrosion::CorrosionMaterialStore* m_store = nullptr;
    ProjectNode* m_rootNode = nullptr;
    QPointer<Corrosion::MaterialManagerPage> m_managerPage;
    QPointer<Corrosion::MetalMaterialPage> m_catalogPreviewPage;
    QPointer<Corrosion::MaterialLibraryDockWidget> m_libraryDock;
    QPointer<Corrosion::PolarizationChartWidget> m_polChart;
    QString m_previewCatalogId;
};
