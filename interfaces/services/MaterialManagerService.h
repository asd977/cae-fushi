#ifndef MATERIALMANAGERSERVICE_H
#define MATERIALMANAGERSERVICE_H

#include <QMap>
#include <QPair>
#include <QString>
#include <QVector>
#include <corrosion/CorrosionTypes.h>

class BasePage;

struct MaterialManagerService
{
    virtual ~MaterialManagerService() = default;

    virtual BasePage* getMaterialManagerWidget() = 0;

    virtual void newProject() = 0;
    virtual void closeProject() = 0;
    virtual bool saveProject() = 0;
    virtual bool loadProject() = 0;

    virtual QVector<Corrosion::MetalMaterialData> catalogMetals() const = 0;
    virtual QVector<Corrosion::MetalMaterialData> projectMetals() const = 0;
    virtual QVector<Corrosion::ElectrolyteMaterialData> projectElectrolytes() const = 0;
    virtual QVector<Corrosion::ThinFilmMaterialData> projectThinFilms() const = 0;

    virtual bool findMetal(const QString& id, Corrosion::MetalMaterialData& out) const = 0;
    virtual bool findElectrolyte(const QString& id, Corrosion::ElectrolyteMaterialData& out) const = 0;

    virtual void showMaterialManagerPage() = 0;
    virtual void showMaterialLibraryBrowser() = 0;
    virtual void createNewMaterial(Corrosion::MaterialKind kind) = 0;
    virtual void importPolarizationCurveDialog() = 0;
    virtual void previewMetalPolarization(const QString& materialId) { Q_UNUSED(materialId); }
    virtual void showMaterialDock(bool visible) { Q_UNUSED(visible); }
    virtual bool findAssignedMetalForDomain(int domainPhysId, Corrosion::MetalMaterialData& out) const
    {
        Q_UNUSED(domainPhysId);
        Q_UNUSED(out);
        return false;
    }
    virtual bool findAssignedElectrolyteForDomain(int domainPhysId, Corrosion::ElectrolyteMaterialData& out) const
    {
        Q_UNUSED(domainPhysId);
        Q_UNUSED(out);
        return false;
    }
    virtual QMap<int, QPair<QString, QString>> domainMaterialOwnership() const { return {}; }
};

#endif // MATERIALMANAGERSERVICE_H
