#include "PhysicalField.h"
#include "CorrosionBoundaryNodePage.h"
#include "CorrosionBoundaryOverviewPage.h"
#include "CorrosionPhysicsPage.h"
#include "EnvironmentCurveChartWidget.h"

#include <ContextMenuHub.h>
#include <EventManager.h>
#include <ProjectNode.h>
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <ServiceRegistry.h>
#include <services/MaterialManagerService.h>
#include <services/MeshModuleControllerService.h>
#include <services/OutputService.h>
#include <services/ProjectManagerService.h>
#include <services/UiFrameService.h>

#include <QDir>
#include <QFile>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QTreeWidget>
#include <QUuid>

using namespace Corrosion;

namespace
{
QJsonObject envToJson(const EnvironmentConfig& e)
{
    QJsonObject obj;
    obj[QStringLiteral("mode")] = static_cast<int>(e.mode);
    obj[QStringLiteral("useTimeSeries")] = e.useTimeSeries;
    obj[QStringLiteral("conductivitySm")] = e.conductivitySm;
    obj[QStringLiteral("dissolvedOxygenMgL")] = e.dissolvedOxygenMgL;
    obj[QStringLiteral("salinityPpt")] = e.salinityPpt;
    obj[QStringLiteral("ph")] = e.ph;
    obj[QStringLiteral("temperatureC")] = e.temperatureC;
    obj[QStringLiteral("pressureKpa")] = e.pressureKpa;
    obj[QStringLiteral("humidityPct")] = e.humidityPct;
    obj[QStringLiteral("saltFallMg100Cm2")] = e.saltFallMg100Cm2;

    QJsonArray serArr;
    for (const auto& s : e.series)
    {
        QJsonObject so;
        so[QStringLiteral("fieldKey")] = s.fieldKey;
        so[QStringLiteral("fileName")] = s.fileName;
        so[QStringLiteral("timeUnit")] = s.timeUnit;
        so[QStringLiteral("interpolation")] = s.interpolation;
        QJsonArray pts;
        for (const auto& pt : s.points)
            pts.append(QJsonArray{pt.first, pt.second});
        so[QStringLiteral("points")] = pts;
        serArr.append(so);
    }
    obj[QStringLiteral("series")] = serArr;
    return obj;
}

EnvironmentConfig envFromJson(const QJsonObject& obj)
{
    EnvironmentConfig e;
    e.mode = static_cast<EnvironmentMode>(obj[QStringLiteral("mode")].toInt(0));
    e.useTimeSeries = obj[QStringLiteral("useTimeSeries")].toBool(false);
    e.conductivitySm = obj[QStringLiteral("conductivitySm")].toDouble(5.0);
    e.dissolvedOxygenMgL = obj[QStringLiteral("dissolvedOxygenMgL")].toDouble(6.0);
    e.salinityPpt = obj[QStringLiteral("salinityPpt")].toDouble(35.0);
    e.ph = obj[QStringLiteral("ph")].toDouble(7.2);
    e.temperatureC = obj[QStringLiteral("temperatureC")].toDouble(25.0);
    e.pressureKpa = obj[QStringLiteral("pressureKpa")].toDouble(101.325);
    e.humidityPct = obj[QStringLiteral("humidityPct")].toDouble(65.0);
    e.saltFallMg100Cm2 = obj[QStringLiteral("saltFallMg100Cm2")].toDouble(43.0);

    for (const auto& sv : obj[QStringLiteral("series")].toArray())
    {
        const QJsonObject so = sv.toObject();
        TimeSeriesCurve s;
        s.fieldKey = so[QStringLiteral("fieldKey")].toString();
        s.fileName = so[QStringLiteral("fileName")].toString();
        s.timeUnit = so[QStringLiteral("timeUnit")].toString(QStringLiteral("小时"));
        s.interpolation = so[QStringLiteral("interpolation")].toString(QStringLiteral("linear"));
        for (const auto& pv : so[QStringLiteral("points")].toArray())
        {
            const QJsonArray arr = pv.toArray();
            if (arr.size() >= 2)
                s.points.push_back({arr[0].toDouble(), arr[1].toDouble()});
        }
        e.series.push_back(s);
    }
    return e;
}

QJsonObject bcParamsToJson(const BoundaryCondition& bc)
{
    QJsonObject obj;
    obj[QStringLiteral("type")] = static_cast<int>(bc.type);
    obj[QStringLiteral("inheritFromDomainMaterial")] = bc.inheritFromDomainMaterial;
    obj[QStringLiteral("kineticModel")] = static_cast<int>(bc.kineticModel);
    obj[QStringLiteral("materialId")] = bc.materialId;
    obj[QStringLiteral("phiMetalV")] = bc.phiMetalV;
    obj[QStringLiteral("eeqV")] = bc.eeqV;
    obj[QStringLiteral("useAnodicTafel")] = bc.useAnodicTafel;
    obj[QStringLiteral("betaAVDec")] = bc.betaAVDec;
    obj[QStringLiteral("i0AAM2")] = bc.i0AAM2;
    obj[QStringLiteral("useCathodicTafel")] = bc.useCathodicTafel;
    obj[QStringLiteral("betaCVDec")] = bc.betaCVDec;
    obj[QStringLiteral("i0CAM2")] = bc.i0CAM2;
    obj[QStringLiteral("i0BvAM2")] = bc.i0BvAM2;
    obj[QStringLiteral("alphaA")] = bc.alphaA;
    obj[QStringLiteral("alphaC")] = bc.alphaC;
    obj[QStringLiteral("temperatureK")] = bc.temperatureK;
    obj[QStringLiteral("fixedPotentialV")] = bc.fixedPotentialV;
    obj[QStringLiteral("potentialReference")] = bc.potentialReference;
    obj[QStringLiteral("impressedCurrentIsTotal")] = bc.impressedCurrentIsTotal;
    obj[QStringLiteral("impressedCurrentDensityAM2")] = bc.impressedCurrentDensityAM2;
    obj[QStringLiteral("impressedTotalCurrentA")] = bc.impressedTotalCurrentA;
    obj[QStringLiteral("molarMassGMol")] = bc.molarMassGMol;
    obj[QStringLiteral("densityGCm3")] = bc.densityGCm3;
    obj[QStringLiteral("electrons")] = bc.electrons;
    QJsonArray curveArr;
    for (const auto& pt : bc.curvePointsV_AM2)
        curveArr.append(QJsonArray{pt.first, pt.second});
    obj[QStringLiteral("curvePointsV_AM2")] = curveArr;
    return obj;
}

BoundaryCondition bcParamsFromJson(const QJsonObject& obj)
{
    BoundaryCondition bc;
    bc.physId = obj[QStringLiteral("physId")].toInt(-1);
    bc.name = obj[QStringLiteral("name")].toString();
    bc.type = static_cast<BoundaryType>(obj[QStringLiteral("type")].toInt(4));
    bc.inheritFromDomainMaterial = obj[QStringLiteral("inheritFromDomainMaterial")].toBool(true);
    bc.kineticModel = static_cast<ElectrodeKineticModel>(obj[QStringLiteral("kineticModel")].toInt(1));
    bc.materialId = obj[QStringLiteral("materialId")].toString();
    bc.phiMetalV = obj[QStringLiteral("phiMetalV")].toDouble(0.0);
    bc.eeqV = obj[QStringLiteral("eeqV")].toDouble(0.0);
    bc.useAnodicTafel = obj[QStringLiteral("useAnodicTafel")].toBool(true);
    bc.betaAVDec = obj[QStringLiteral("betaAVDec")].toDouble(0.08);
    bc.i0AAM2 = obj[QStringLiteral("i0AAM2")].toDouble(1.0);
    bc.useCathodicTafel = obj[QStringLiteral("useCathodicTafel")].toBool(true);
    bc.betaCVDec = obj[QStringLiteral("betaCVDec")].toDouble(0.10);
    bc.i0CAM2 = obj[QStringLiteral("i0CAM2")].toDouble(1.0);
    bc.i0BvAM2 = obj[QStringLiteral("i0BvAM2")].toDouble(1.0);
    bc.alphaA = obj[QStringLiteral("alphaA")].toDouble(0.5);
    bc.alphaC = obj[QStringLiteral("alphaC")].toDouble(0.5);
    bc.temperatureK = obj[QStringLiteral("temperatureK")].toDouble(298.15);
    bc.fixedPotentialV = obj[QStringLiteral("fixedPotentialV")].toDouble(0.0);
    bc.potentialReference = obj[QStringLiteral("potentialReference")].toString(QStringLiteral("SHE"));
    bc.impressedCurrentIsTotal = obj[QStringLiteral("impressedCurrentIsTotal")].toBool(false);
    bc.impressedCurrentDensityAM2 = obj[QStringLiteral("impressedCurrentDensityAM2")].toDouble(0.0);
    bc.impressedTotalCurrentA = obj[QStringLiteral("impressedTotalCurrentA")].toDouble(0.0);
    bc.molarMassGMol = obj[QStringLiteral("molarMassGMol")].toDouble(55.9);
    bc.densityGCm3 = obj[QStringLiteral("densityGCm3")].toDouble(7.85);
    bc.electrons = obj[QStringLiteral("electrons")].toDouble(2.0);
    for (const auto& pv : obj[QStringLiteral("curvePointsV_AM2")].toArray())
    {
        const QJsonArray arr = pv.toArray();
        if (arr.size() >= 2)
            bc.curvePointsV_AM2.push_back({arr[0].toDouble(), arr[1].toDouble()});
    }
    return bc;
}
} // namespace

PhysicalField::PhysicalField()
{
    ServiceRegistry::instance().registerService<PhysicalFieldService>(this);

    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionPhysicsSetup, this,
        [this](const QVariantMap&) { openPhysicsPage(); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionBoundarySetup, this,
        [this](const QVariantMap&) { openBoundaryPage(); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionAddBcElectrode, this,
        [this](const QVariantMap&) { addBoundaryNode(BoundaryType::ElectrodeSurface); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionAddBcGround, this,
        [this](const QVariantMap&) { addBoundaryNode(BoundaryType::Ground); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionAddBcPotential, this,
        [this](const QVariantMap&) { addBoundaryNode(BoundaryType::FixedPotential); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionAddBcImpressedCurrent, this,
        [this](const QVariantMap&) { addBoundaryNode(BoundaryType::ImpressedCurrent); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionAddBcInsulation, this,
        [this](const QVariantMap&) { addBoundaryNode(BoundaryType::Insulation); });

    EventManager::instance().registerHandler(
        PublicConstants::kEventCorrosionMaterialsChanged, this,
        [this](const QVariantMap&) { refreshFromMeshAndMaterials(); });
    EventManager::instance().registerHandler(
        PublicConstants::kEventMeshUiStateChanged, this,
        [this](const QVariantMap&) { refreshFromMeshAndMaterials(); });

    initDocks();
    initTreeMenu();
}

void PhysicalField::initDocks()
{
    auto* ui = ServiceRegistry::instance().getService<UiFrameService>();
    if (!ui)
        return;

    m_envChart = new EnvironmentCurveChartWidget;
    ui->addWidgetForTabwidget(m_envChart, QStringLiteral("环境曲线"));
}

void PhysicalField::initTreeMenu()
{
    ContextMenuHub::instance().registerProvider(
        QStringLiteral("project_tree.node"), this,
        [this](QMenu* menu, const QVariantMap& ctx) {
            const QString uuid = ctx.value(QStringLiteral("uuid")).toString();
            const QString kind = ctx.value(QStringLiteral("kind")).toString();
            if (kind == QStringLiteral("physical_field_root") ||
                kind == QStringLiteral("CorrosionBoundaryRoot"))
            {
                ContextMenuHub::addAction(menu, this, QStringLiteral("新增：电极表面"),
                                          [this] { addBoundaryNode(BoundaryType::ElectrodeSurface); });
                ContextMenuHub::addAction(menu, this, QStringLiteral("新增：接地 (φ = 0 V)"),
                                          [this] { addBoundaryNode(BoundaryType::Ground); });
                ContextMenuHub::addAction(menu, this, QStringLiteral("新增：电极电位"),
                                          [this] { addBoundaryNode(BoundaryType::FixedPotential); });
                ContextMenuHub::addAction(menu, this, QStringLiteral("新增：阴保电流"),
                                          [this] { addBoundaryNode(BoundaryType::ImpressedCurrent); });
                ContextMenuHub::addAction(menu, this, QStringLiteral("新增：绝缘边界"),
                                          [this] { addBoundaryNode(BoundaryType::Insulation); });
                return;
            }

            if (kind.startsWith(QStringLiteral("CorrosionBc")))
            {
                ContextMenuHub::addAction(menu, this, QStringLiteral("重命名"),
                                          [this, uuid] { renameBoundaryNode(uuid); });
                ContextMenuHub::addAction(menu, this, QStringLiteral("复制此边界节点"),
                                          [this, uuid] { cloneBoundaryNode(uuid); });
                ContextMenuHub::addSeparator(menu);
                ContextMenuHub::addAction(menu, this, QStringLiteral("删除边界节点"),
                                          [this, uuid] { deleteBoundaryNode(uuid); });
            }
        },
        70,
        [](const QVariantMap& ctx) -> bool {
            return ctx.value(QStringLiteral("module")).toString() == QStringLiteral("PhysicalField");
        });
}

void PhysicalField::logOutput(const QString& text, bool isWarning) const
{
    if (auto* out = ServiceRegistry::instance().getService<OutputService>())
        out->outputLog(isWarning ? QStringLiteral("[警告] %1").arg(text) : text);
}

BasePage* PhysicalField::getPhysicalFiledSettingWidget()
{
    return m_physicsPage.data();
}

void PhysicalField::createTreeNodes()
{
    auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>();
    if (!pm)
        return;

    m_physicsPage = new CorrosionPhysicsPage;
    connect(m_physicsPage, &CorrosionPhysicsPage::envCurvePreviewRequested,
            this, [this](const QString& title, const QString& unitLabel, const TimeSeriesCurve& curve) {
        if (m_envChart)
        {
            m_envChart->setSeriesData(title, unitLabel, curve);
            if (auto* ui = ServiceRegistry::instance().getService<UiFrameService>())
                ui->setWidgetVisible(m_envChart, true);
        }
    });
    connect(m_physicsPage, &CorrosionPhysicsPage::statusLogged,
            this, &PhysicalField::logOutput);

    m_boundaryOverviewPage = new CorrosionBoundaryOverviewPage;
    connect(m_boundaryOverviewPage, &CorrosionBoundaryOverviewPage::addBoundaryNodeRequested,
            this, &PhysicalField::addBoundaryNode);
    connect(m_boundaryOverviewPage, &CorrosionBoundaryOverviewPage::activateBoundaryNodeRequested,
            this, [this](const QString& nodeId) {
        if (auto* child = findBoundaryChildNode(nodeId))
        {
            if (auto* pms = ServiceRegistry::instance().getService<ProjectManagerService>())
                pms->setCurrentItem(child);
        }
    });

    m_rootNode = new ProjectNode(QStringLiteral("物理场"), QUuid::createUuid().toString(), nullptr);
    m_rootNode->setData(0, ProjectNode::RoleModule, QStringLiteral("PhysicalField"));
    m_rootNode->setData(0, ProjectNode::RoleKind, QStringLiteral("physical_field_root"));
    pm->addTreeItem(m_rootNode);

    m_physicsNode = new ProjectNode(QStringLiteral("物理模型（环境与电解质）"), QUuid::createUuid().toString(), m_physicsPage);
    m_physicsNode->setData(0, ProjectNode::RoleModule, QStringLiteral("PhysicalField"));
    m_physicsNode->setData(0, ProjectNode::RoleKind, QStringLiteral("CorrosionPhysics"));
    m_rootNode->addChild(m_physicsNode);

    m_boundaryRootNode = new ProjectNode(QStringLiteral("边界条件"), QUuid::createUuid().toString(), m_boundaryOverviewPage);
    m_boundaryRootNode->setData(0, ProjectNode::RoleModule, QStringLiteral("PhysicalField"));
    m_boundaryRootNode->setData(0, ProjectNode::RoleKind, QStringLiteral("CorrosionBoundaryRoot"));
    m_rootNode->addChild(m_boundaryRootNode);
}

void PhysicalField::createBoundaryChildTreeNode(const BoundaryNodeData& data, bool activate)
{
    if (!m_boundaryRootNode)
        return;

    auto* page = new CorrosionBoundaryNodePage(data);
    m_boundaryPages[data.id] = page;

    auto* child = new ProjectNode(data.name, data.id, page);
    child->setData(0, ProjectNode::RoleModule, QStringLiteral("PhysicalField"));
    child->setData(0, ProjectNode::RoleKind, boundaryKindKey(data.type));
    m_boundaryRootNode->addChild(child);

    connect(page, &CorrosionBoundaryNodePage::applyRequested, this, &PhysicalField::onNodeApplied);
    connect(page, &CorrosionBoundaryNodePage::statusLogged, this, &PhysicalField::logOutput);

    if (activate)
    {
        m_boundaryRootNode->setExpanded(true);
        if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
            pm->setCurrentItem(child);
    }
}

void PhysicalField::addBoundaryNode(BoundaryType type)
{
    if (!m_boundaryRootNode)
        createTreeNodes();
    if (!m_boundaryRootNode)
        return;

    int countOfType = 0;
    for (const auto& n : m_boundaryNodes)
    {
        if (n.type == type)
            ++countOfType;
    }

    BoundaryNodeData node;
    node.id = QStringLiteral("bc-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    node.type = type;
    node.name = QStringLiteral("%1_%2").arg(boundaryTypeLabel(type)).arg(countOfType + 1);
    node.params.type = type;

    if (type == BoundaryType::ElectrodeSurface)
    {
        node.params.kineticModel = ElectrodeKineticModel::Tafel;
    }
    else if (type == BoundaryType::FixedPotential)
    {
        node.params.potentialReference = QStringLiteral("SHE");
    }

    m_boundaryNodes.push_back(node);
    createBoundaryChildTreeNode(node, true);
    refreshAllBoundaryOwnershipAndOverview();
    logOutput(QStringLiteral("已添加边界条件节点：%1（%2）").arg(node.name, boundaryTypeLabel(node.type)));
}

void PhysicalField::onNodeApplied(const BoundaryNodeData& updated)
{
    QSet<int> claimed;
    for (int pid : updated.physIds)
        claimed.insert(pid);

    // Update target node and enforce exclusive face ownership
    for (auto& n : m_boundaryNodes)
    {
        if (n.id == updated.id)
        {
            n = updated;
        }
        else if (!claimed.isEmpty())
        {
            QVector<int> kept;
            bool changed = false;
            for (int pid : n.physIds)
            {
                if (claimed.contains(pid))
                    changed = true;
                else
                    kept.push_back(pid);
            }
            if (changed)
            {
                n.physIds = kept;
                if (auto* otherPage = m_boundaryPages.value(n.id).data())
                    otherPage->setNodeData(n);
            }
        }
    }

    if (auto* treeNode = findBoundaryChildNode(updated.id))
    {
        treeNode->setText(0, updated.name);
        treeNode->setName(updated.name);
    }

    refreshAllBoundaryOwnershipAndOverview();
    EventManager::instance().sendEvent(PublicConstants::kEventCorrosionPhysicsChanged);
}

void PhysicalField::renameBoundaryNode(const QString& nodeId)
{
    ProjectNode* treeNode = findBoundaryChildNode(nodeId);
    if (!treeNode)
        return;
    bool ok = false;
    const QString next = QInputDialog::getText(nullptr, QStringLiteral("重命名边界条件节点"),
                                               QStringLiteral("节点名称:"), QLineEdit::Normal,
                                               treeNode->text(0), &ok).trimmed();
    if (!ok || next.isEmpty() || next == treeNode->text(0))
        return;

    for (auto& n : m_boundaryNodes)
    {
        if (n.id == nodeId)
        {
            n.name = next;
            if (auto* page = m_boundaryPages.value(nodeId).data())
                page->setNodeData(n);
            break;
        }
    }
    treeNode->setText(0, next);
    treeNode->setName(next);
    refreshAllBoundaryOwnershipAndOverview();
}

void PhysicalField::cloneBoundaryNode(const QString& nodeId)
{
    for (const auto& n : m_boundaryNodes)
    {
        if (n.id == nodeId)
        {
            BoundaryNodeData copy = n;
            copy.id = QStringLiteral("bc-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
            copy.name = QStringLiteral("%1_副本").arg(n.name);
            copy.physIds.clear(); // do not steal existing face ownership automatically
            m_boundaryNodes.push_back(copy);
            createBoundaryChildTreeNode(copy, true);
            refreshAllBoundaryOwnershipAndOverview();
            return;
        }
    }
}

void PhysicalField::deleteBoundaryNode(const QString& nodeId)
{
    if (!m_boundaryRootNode)
        return;

    ProjectNode* node = findBoundaryChildNode(nodeId);
    if (node)
    {
        if (auto* tree = node->treeWidget(); tree && tree->currentItem() == node)
        {
            if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
                pm->setCurrentItem(m_boundaryRootNode);
        }
        if (BasePage* page = node->getPage())
        {
            if (!page->hasDeferredLoadJson())
                page->beforeUnload();
            page->deleteLater();
            node->setPage(nullptr);
        }
        m_boundaryRootNode->removeChild(node);
        delete node;
    }

    m_boundaryPages.remove(nodeId);
    for (int i = m_boundaryNodes.size() - 1; i >= 0; --i)
    {
        if (m_boundaryNodes[i].id == nodeId)
            m_boundaryNodes.removeAt(i);
    }
    refreshAllBoundaryOwnershipAndOverview();
    EventManager::instance().sendEvent(PublicConstants::kEventCorrosionPhysicsChanged);
}

ProjectNode* PhysicalField::findBoundaryChildNode(const QString& nodeId) const
{
    if (!m_boundaryRootNode)
        return nullptr;
    for (ProjectNode* child : m_boundaryRootNode->getChildren())
    {
        if (child && child->data(0, ProjectNode::RoleUuid).toString() == nodeId)
            return child;
    }
    return nullptr;
}

void PhysicalField::refreshAllBoundaryOwnershipAndOverview()
{
    QMap<int, QPair<QString, QString>> owners;
    for (const auto& n : m_boundaryNodes)
    {
        for (int pid : n.physIds)
            owners[pid] = {n.id, n.name};
    }
    for (auto it = m_boundaryPages.begin(); it != m_boundaryPages.end(); ++it)
    {
        if (it.value())
            it.value()->setOwnershipMap(owners);
    }
    if (m_boundaryOverviewPage)
        m_boundaryOverviewPage->refreshSummary(m_boundaryNodes);
}

void PhysicalField::newProject()
{
    m_boundaryNodes.clear();
    m_boundaryPages.clear();
    createTreeNodes();
    refreshFromMeshAndMaterials();
}

void PhysicalField::closeProject()
{
    m_rootNode = nullptr;
    m_physicsNode = nullptr;
    m_boundaryRootNode = nullptr;
    m_physicsPage = nullptr;
    m_boundaryOverviewPage = nullptr;
    m_boundaryNodes.clear();
    m_boundaryPages.clear();
    if (m_envChart)
        m_envChart->clear();
}

bool PhysicalField::saveProject()
{
    const QString projectDir = PublicVariables::instance()
                                   .get(PublicConstants::kProjectDirectoryKey).toString();
    if (projectDir.isEmpty())
        return true;

    if (m_physicsPage)
        m_physicsPage->beforeUnload();

    for (auto& n : m_boundaryNodes)
    {
        if (auto* page = m_boundaryPages.value(n.id).data())
        {
            page->beforeUnload();
            n = page->nodeData();
        }
    }

    QJsonObject root;
    root[QStringLiteral("schema")] = 2;
    root[QStringLiteral("environment")] = envToJson(environmentConfig());

    QJsonArray domArr;
    for (const auto& d : electrolyteDomains())
    {
        QJsonObject doj;
        doj[QStringLiteral("physId")] = d.physId;
        doj[QStringLiteral("name")] = d.name;
        doj[QStringLiteral("materialId")] = d.materialId;
        doj[QStringLiteral("sigmaSm")] = d.sigmaSm;
        domArr.append(doj);
    }
    root[QStringLiteral("domains")] = domArr;

    QJsonArray nodeArr;
    for (const auto& n : m_boundaryNodes)
    {
        QJsonObject no;
        no[QStringLiteral("id")] = n.id;
        no[QStringLiteral("name")] = n.name;
        no[QStringLiteral("type")] = static_cast<int>(n.type);
        QJsonArray pidArr;
        for (int pid : n.physIds)
            pidArr.append(pid);
        no[QStringLiteral("physIds")] = pidArr;
        no[QStringLiteral("params")] = bcParamsToJson(n.params);
        nodeArr.append(no);
    }
    root[QStringLiteral("boundaryNodes")] = nodeArr;

    const QString path = QDir(projectDir).filePath(QString::fromLatin1(PublicConstants::kPhysicalFieldProjectFileName));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(bytes) != bytes.size())
    {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

bool PhysicalField::loadProject()
{
    m_boundaryNodes.clear();
    m_boundaryPages.clear();
    createTreeNodes();

    const QString projectDir = PublicVariables::instance()
                                   .get(PublicConstants::kProjectDirectoryKey).toString();
    if (projectDir.isEmpty())
    {
        refreshFromMeshAndMaterials();
        return true;
    }

    const QString path = QDir(projectDir).filePath(QString::fromLatin1(PublicConstants::kPhysicalFieldProjectFileName));
    QFile file(path);
    if (!file.exists())
    {
        refreshFromMeshAndMaterials();
        return true;
    }
    if (!file.open(QIODevice::ReadOnly))
        return false;

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return false;

    const QJsonObject root = doc.object();
    const EnvironmentConfig env = envFromJson(root[QStringLiteral("environment")].toObject());
    QVector<ElectrolyteDomainAssignment> domains;
    for (const auto& dv : root[QStringLiteral("domains")].toArray())
    {
        const QJsonObject doj = dv.toObject();
        ElectrolyteDomainAssignment d;
        d.physId = doj[QStringLiteral("physId")].toInt(-1);
        d.name = doj[QStringLiteral("name")].toString();
        d.materialId = doj[QStringLiteral("materialId")].toString();
        d.sigmaSm = doj[QStringLiteral("sigmaSm")].toDouble(5.0);
        domains.push_back(d);
    }
    if (m_physicsPage)
        m_physicsPage->setConfig(env, domains);

    if (root.contains(QStringLiteral("boundaryNodes")))
    {
        for (const auto& nv : root[QStringLiteral("boundaryNodes")].toArray())
        {
            const QJsonObject no = nv.toObject();
            BoundaryNodeData n;
            n.id = no[QStringLiteral("id")].toString();
            if (n.id.isEmpty())
                n.id = QStringLiteral("bc-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
            n.type = static_cast<BoundaryType>(no[QStringLiteral("type")].toInt(4));
            n.name = no[QStringLiteral("name")].toString(boundaryTypeLabel(n.type));
            for (const auto& pv : no[QStringLiteral("physIds")].toArray())
                n.physIds.push_back(pv.toInt());
            n.params = bcParamsFromJson(no[QStringLiteral("params")].toObject());
            n.params.type = n.type;
            m_boundaryNodes.push_back(n);
            createBoundaryChildTreeNode(n, false);
        }
    }
    else
    {
        // Legacy fallback: convert old flat "boundaries" list to individual nodes
        for (const auto& bv : root[QStringLiteral("boundaries")].toArray())
        {
            const BoundaryCondition bc = bcParamsFromJson(bv.toObject());
            BoundaryNodeData n;
            n.id = QStringLiteral("bc-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
            n.type = bc.type;
            n.name = bc.name.isEmpty() ? boundaryTypeLabel(bc.type) : bc.name;
            if (bc.physId > 0)
                n.physIds.push_back(bc.physId);
            n.params = bc;
            m_boundaryNodes.push_back(n);
            createBoundaryChildTreeNode(n, false);
        }
    }

    refreshFromMeshAndMaterials();
    return true;
}

EnvironmentConfig PhysicalField::environmentConfig() const
{
    return m_physicsPage ? m_physicsPage->environmentConfig() : EnvironmentConfig{};
}

QVector<ElectrolyteDomainAssignment> PhysicalField::electrolyteDomains() const
{
    return m_physicsPage ? m_physicsPage->electrolyteDomains() : QVector<ElectrolyteDomainAssignment>{};
}

QVector<BoundaryCondition> PhysicalField::boundaryConditions() const
{
    QMap<int, QString> tagNames;
    auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>();
    if (mesh)
    {
        for (const auto& t : mesh->boundaryTagSets(2))
            tagNames[t.key.id] = t.name;
    }

    QVector<BoundaryCondition> out;
    for (const auto& n : m_boundaryNodes)
    {
        BoundaryNodeData current = n;
        if (auto* page = m_boundaryPages.value(n.id).data())
            current = page->nodeData();

        for (int pid : current.physIds)
        {
            BoundaryCondition bc = current.params;
            bc.physId = pid;
            bc.type = current.type;
            if (bc.type == BoundaryType::ElectrodeSurface && bc.inheritFromDomainMaterial && mesh && matSvc)
            {
                for (int domId : mesh->adjacentDomainIdsForBoundaryTag(pid))
                {
                    MetalMaterialData metal;
                    if (matSvc->findAssignedMetalForDomain(domId, metal))
                    {
                        hydrateBoundaryFromMetal(bc, metal);
                        break;
                    }
                }
            }
            const QString tName = tagNames.value(pid);
            bc.name = tName.isEmpty()
                ? current.name
                : QStringLiteral("%1 (%2)").arg(current.name, tName);
            out.push_back(bc);
        }
    }
    return out;
}

void PhysicalField::openPhysicsPage()
{
    if (!m_physicsNode)
        return;
    if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
        pm->setCurrentItem(m_physicsNode);
}

void PhysicalField::openBoundaryPage()
{
    if (!m_boundaryRootNode)
        return;
    if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
        pm->setCurrentItem(m_boundaryRootNode);
}

void PhysicalField::refreshFromMeshAndMaterials()
{
    if (m_physicsPage)
        m_physicsPage->refreshMeshAndMaterials();
    for (auto it = m_boundaryPages.begin(); it != m_boundaryPages.end(); ++it)
    {
        if (it.value())
            it.value()->refreshMeshAndMaterials();
    }
    refreshAllBoundaryOwnershipAndOverview();
}
