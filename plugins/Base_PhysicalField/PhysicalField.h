#pragma once

#include "CorrosionBoundaryNodeTypes.h"
#include <services/PhysicalFieldService.h>

#include <QMap>
#include <QObject>
#include <QPointer>
#include <QVector>

class ProjectNode;

namespace Corrosion
{
class CorrosionBoundaryNodePage;
class CorrosionBoundaryOverviewPage;
class CorrosionPhysicsPage;
class EnvironmentCurveChartWidget;
}

class PhysicalField : public QObject, public PhysicalFieldService
{
    Q_OBJECT
public:
    PhysicalField();
    ~PhysicalField() override = default;

    BasePage* getPhysicalFiledSettingWidget() override;
    void newProject() override;
    bool saveProject() override;
    bool loadProject() override;
    void closeProject() override;

    Corrosion::EnvironmentConfig environmentConfig() const override;
    QVector<Corrosion::ElectrolyteDomainAssignment> electrolyteDomains() const override;
    QVector<Corrosion::BoundaryCondition> boundaryConditions() const override;

    void openPhysicsPage() override;
    void openBoundaryPage() override;
    void refreshFromMeshAndMaterials() override;
    void addBoundaryNode(Corrosion::BoundaryType type) override;

private:
    void initDocks();
    void initTreeMenu();
    void createTreeNodes();
    void createBoundaryChildTreeNode(const Corrosion::BoundaryNodeData& data, bool activate);
    void onNodeApplied(const Corrosion::BoundaryNodeData& updated);
    void renameBoundaryNode(const QString& nodeId);
    void cloneBoundaryNode(const QString& nodeId);
    void deleteBoundaryNode(const QString& nodeId);
    ProjectNode* findBoundaryChildNode(const QString& nodeId) const;
    void refreshAllBoundaryOwnershipAndOverview();
    void logOutput(const QString& text, bool isWarning = false) const;

    ProjectNode* m_rootNode = nullptr;
    ProjectNode* m_physicsNode = nullptr;
    ProjectNode* m_boundaryRootNode = nullptr;

    QPointer<Corrosion::CorrosionPhysicsPage> m_physicsPage;
    QPointer<Corrosion::CorrosionBoundaryOverviewPage> m_boundaryOverviewPage;
    QPointer<Corrosion::EnvironmentCurveChartWidget> m_envChart;

    QVector<Corrosion::BoundaryNodeData> m_boundaryNodes;
    QMap<QString, QPointer<Corrosion::CorrosionBoundaryNodePage>> m_boundaryPages;
};
