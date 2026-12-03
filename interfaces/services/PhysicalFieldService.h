#ifndef PHYSICALFIELDSERVICE_H
#define PHYSICALFIELDSERVICE_H

#include <QVector>
#include <corrosion/CorrosionTypes.h>

class BasePage;

struct PhysicalFieldService
{
    virtual ~PhysicalFieldService() = default;

    virtual BasePage* getPhysicalFiledSettingWidget() = 0;
    virtual void newProject() = 0;
    virtual bool saveProject() = 0;
    virtual bool loadProject() = 0;
    virtual void closeProject() = 0;

    virtual Corrosion::EnvironmentConfig environmentConfig() const = 0;
    virtual QVector<Corrosion::ElectrolyteDomainAssignment> electrolyteDomains() const = 0;
    virtual QVector<Corrosion::BoundaryCondition> boundaryConditions() const = 0;

    virtual void openPhysicsPage() = 0;
    virtual void openBoundaryPage() = 0;
    virtual void refreshFromMeshAndMaterials() = 0;
    virtual void addBoundaryNode(Corrosion::BoundaryType type) { Q_UNUSED(type); }
};

#endif // PHYSICALFIELDSERVICE_H
