#include "MaterialManager.h"
#include "CorrosionMaterialStore.h"
#include "ElectrolyteMaterialPage.h"
#include "MaterialLibraryDockWidget.h"
#include "MaterialManagerPage.h"
#include "MetalMaterialPage.h"
#include "PolarizationAnalyzer.h"
#include "PolarizationChartWidget.h"
#include "ThinFilmMaterialPage.h"

#include <ContextMenuHub.h>
#include <EventManager.h>
#include <ProjectNode.h>
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <ServiceRegistry.h>
#include <services/ProjectManagerService.h>
#include <services/UiFrameService.h>

#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QTreeWidget>
#include <QUuid>

#include <algorithm>
#include <cmath>

using namespace Corrosion;

MaterialManager::MaterialManager()
    : m_store(new CorrosionMaterialStore)
{
    ServiceRegistry::instance().registerService<MaterialManagerService>(this);

    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionMaterialManage, this,
        [this](const QVariantMap&) { showMaterialManagerPage(); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionMaterialLibrary, this,
        [this](const QVariantMap&) { showMaterialLibraryBrowser(); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionNewMetal, this,
        [this](const QVariantMap&) { createNewMaterial(MaterialKind::Metal); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionNewElectrolyte, this,
        [this](const QVariantMap&) { createNewMaterial(MaterialKind::Electrolyte); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionNewThinFilm, this,
        [this](const QVariantMap&) { createNewMaterial(MaterialKind::ThinFilm); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionImportPolarization, this,
        [this](const QVariantMap&) { importPolarizationCurveDialog(); });
    EventManager::instance().registerHandler(
        PublicConstants::kEventMeshUiStateChanged, this,
        [this](const QVariantMap&) {
            if (m_managerPage)
                m_managerPage->refreshLists();
            syncAllPagesDomainState();
        });

    initDocks();
    initTreeMenu();
}

MaterialManager::~MaterialManager()
{
    if (m_catalogPreviewPage)
    {
        delete m_catalogPreviewPage;
        m_catalogPreviewPage = nullptr;
    }
    delete m_store;
}

void MaterialManager::initDocks()
{
    auto* ui = ServiceRegistry::instance().getService<UiFrameService>();
    if (!ui)
        return;

    m_libraryDock = new MaterialLibraryDockWidget(m_store);
    ui->addWidget(m_libraryDock, QStringLiteral("材料"));

    m_polChart = new PolarizationChartWidget;
    ui->addWidgetForTabwidget(m_polChart, QStringLiteral("极化曲线"));

    connect(m_libraryDock, &MaterialLibraryDockWidget::catalogMetalSelected,
            this, &MaterialManager::showCatalogMetalPreview);
    connect(m_libraryDock, &MaterialLibraryDockWidget::catalogMetalAddRequested,
            this, &MaterialManager::addCatalogMetalToProject);
    connect(m_libraryDock, &MaterialLibraryDockWidget::projectMetalSelected,
            this, [this](const QString& projectId) {
        if (auto* node = findChildNodeById(projectId))
        {
            if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
                pm->setCurrentItem(node);
        }
    });
    connect(m_libraryDock, &MaterialLibraryDockWidget::catalogElectrolyteSelected,
            this, &MaterialManager::addCatalogElectrolyteToProject);
    connect(m_libraryDock, &MaterialLibraryDockWidget::newCustomMetalRequested,
            this, [this]() { createNewMaterial(MaterialKind::Metal); });
    connect(m_libraryDock, &MaterialLibraryDockWidget::newElectrolyteRequested,
            this, [this]() { createNewMaterial(MaterialKind::Electrolyte); });
    connect(m_libraryDock, &MaterialLibraryDockWidget::newThinFilmRequested,
            this, [this]() { createNewMaterial(MaterialKind::ThinFilm); });
}

void MaterialManager::initTreeMenu()
{
    ContextMenuHub::instance().registerProvider(
        QStringLiteral("project_tree.node"), this,
        [this](QMenu* menu, const QVariantMap& ctx) {
            const QString uuid = ctx.value(QStringLiteral("uuid")).toString();
            const QString kind = ctx.value(QStringLiteral("kind")).toString();
            if (kind == QStringLiteral("material_root"))
            {
                ContextMenuHub::addAction(menu, this, QStringLiteral("打开材料库面板"),
                                          [this] { showMaterialLibraryBrowser(); });
                ContextMenuHub::addSeparator(menu);
                ContextMenuHub::addAction(menu, this, QStringLiteral("新建自定义金属材料"),
                                          [this] { createNewMaterial(MaterialKind::Metal); });
                ContextMenuHub::addAction(menu, this, QStringLiteral("新建电解液材料"),
                                          [this] { createNewMaterial(MaterialKind::Electrolyte); });
                ContextMenuHub::addAction(menu, this, QStringLiteral("新建大气薄液膜"),
                                          [this] { createNewMaterial(MaterialKind::ThinFilm); });
                ContextMenuHub::addAction(menu, this, QStringLiteral("导入极化曲线..."),
                                          [this] { importPolarizationCurveDialog(); });
                return;
            }

            ContextMenuHub::addAction(menu, this, QStringLiteral("重命名"),
                                      [this, uuid] { renameMaterialNode(uuid); });
            if (kind == QStringLiteral("MaterialMetal"))
            {
                ContextMenuHub::addAction(menu, this, QStringLiteral("复制为自定义副本"),
                                          [this, uuid] {
                    MetalMaterialData m;
                    if (m_store->findMetal(uuid, m))
                        cloneMetalNode(m);
                });
            }
            ContextMenuHub::addSeparator(menu);
            ContextMenuHub::addAction(menu, this, QStringLiteral("从工程删除"),
                                      [this, uuid] { deleteMaterialNode(uuid); });
        },
        70,
        [](const QVariantMap& ctx) -> bool {
            return ctx.value(QStringLiteral("module")).toString() == QStringLiteral("Material");
        });
}

BasePage* MaterialManager::getMaterialManagerWidget()
{
    return m_managerPage.data();
}

void MaterialManager::newProject()
{
    m_store->resetProjectToDefaults();
    rebuildMaterialTree();
    if (m_libraryDock)
        m_libraryDock->refreshLibrary();
    notifyMaterialsChanged();
}

void MaterialManager::closeProject()
{
    m_rootNode = nullptr;
    m_managerPage = nullptr;
    m_previewCatalogId.clear();
    m_store->resetProjectToDefaults();
    if (m_libraryDock)
        m_libraryDock->refreshLibrary();
    if (m_polChart)
        m_polChart->clear();
}

bool MaterialManager::saveProject()
{
    const QString projectDir = PublicVariables::instance()
                                   .get(PublicConstants::kProjectDirectoryKey).toString();
    if (projectDir.isEmpty())
        return true;

    if (m_rootNode)
    {
        for (ProjectNode* child : m_rootNode->getChildren())
        {
            if (auto* mp = qobject_cast<MetalMaterialPage*>(child->getPage()))
                m_store->upsertProjectMetal(mp->materialData());
            else if (auto* ep = qobject_cast<ElectrolyteMaterialPage*>(child->getPage()))
                m_store->upsertProjectElectrolyte(ep->electrolyteData());
            else if (auto* fp = qobject_cast<ThinFilmMaterialPage*>(child->getPage()))
                m_store->upsertProjectThinFilm(fp->thinFilmData());
        }
    }

    return m_store->saveToProjectDir(projectDir);
}

bool MaterialManager::loadProject()
{
    const QString projectDir = PublicVariables::instance()
                                   .get(PublicConstants::kProjectDirectoryKey).toString();
    if (projectDir.isEmpty())
    {
        newProject();
        return true;
    }
    const bool ok = m_store->loadFromProjectDir(projectDir);
    rebuildMaterialTree();
    if (m_libraryDock)
        m_libraryDock->refreshLibrary();
    notifyMaterialsChanged();
    return ok;
}

QVector<MetalMaterialData> MaterialManager::catalogMetals() const
{
    return m_store->catalogMetals();
}

QVector<MetalMaterialData> MaterialManager::projectMetals() const
{
    return m_store->projectMetals();
}

QVector<ElectrolyteMaterialData> MaterialManager::projectElectrolytes() const
{
    return m_store->projectElectrolytes();
}

QVector<ThinFilmMaterialData> MaterialManager::projectThinFilms() const
{
    return m_store->projectThinFilms();
}

bool MaterialManager::findMetal(const QString& id, MetalMaterialData& out) const
{
    return m_store->findMetal(id, out);
}

bool MaterialManager::findElectrolyte(const QString& id, ElectrolyteMaterialData& out) const
{
    return m_store->findElectrolyte(id, out);
}

bool MaterialManager::findAssignedMetalForDomain(int domainPhysId, MetalMaterialData& out) const
{
    return m_store->findAssignedMetalForDomain(domainPhysId, out);
}

bool MaterialManager::findAssignedElectrolyteForDomain(int domainPhysId, ElectrolyteMaterialData& out) const
{
    return m_store->findAssignedElectrolyteForDomain(domainPhysId, out);
}

QMap<int, QPair<QString, QString>> MaterialManager::domainMaterialOwnership() const
{
    return m_store->domainMaterialOwnership();
}

bool MaterialManager::isCatalogMetalInProject(const QString& catalogName) const
{
    for (const auto& pm : m_store->projectMetals())
    {
        if (!pm.custom && pm.name == catalogName)
            return true;
    }
    return false;
}

void MaterialManager::showChartForMetal(const MetalMaterialData& metal, bool linearRawMode)
{
    if (!m_polChart)
        return;

    if (linearRawMode)
    {
        m_polChart->setRawCurvePreview(
            QStringLiteral("%1 · 极化曲线").arg(metal.name), metal.rawPoints);
    }
    else
    {
        PolarizationAnalysisResult ar = metal.analysisResult;
        if (!ar.valid && metal.rawPoints.size() >= 12)
        {
            ar = PolarizationAnalyzer::analyzeLinear(
                metal.rawPoints, metal.analysisParams,
                metal.molarMassGMol, metal.densityGCm3, metal.electrons);
        }
        m_polChart->setCurveData(
            QStringLiteral("%1 · 极化曲线").arg(metal.name), metal.rawPoints, ar);
    }

    if (auto* ui = ServiceRegistry::instance().getService<UiFrameService>())
        ui->setWidgetVisible(m_polChart, true);
}

void MaterialManager::previewMetalPolarization(const QString& materialId)
{
    MetalMaterialData m;
    if (m_store->findMetal(materialId, m) && !m.rawPoints.isEmpty())
    {
        showChartForMetal(m, false);
        return;
    }
    if (m_store->ensureCatalogMetalLoaded(materialId, m) && !m.rawPoints.isEmpty())
        showChartForMetal(m, false);
}

void MaterialManager::showMaterialDock(bool visible)
{
    if (auto* ui = ServiceRegistry::instance().getService<UiFrameService>())
    {
        if (m_libraryDock)
            ui->setWidgetVisible(m_libraryDock, visible);
    }
}

void MaterialManager::showCatalogMetalPreview(const QString& catalogId)
{
    MetalMaterialData m;
    if (!m_store->ensureCatalogMetalLoaded(catalogId, m))
        return;

    m_previewCatalogId = catalogId;
    if (!m_catalogPreviewPage)
    {
        m_catalogPreviewPage = new MetalMaterialPage(m);
        connect(m_catalogPreviewPage, &MetalMaterialPage::polarizationPreviewRequested,
                this, [this](const MetalMaterialData& data) { showChartForMetal(data, false); });
        connect(m_catalogPreviewPage, &MetalMaterialPage::addToProjectRequested,
                this, &MaterialManager::addCatalogMetalToProject);
        connect(m_catalogPreviewPage, &MetalMaterialPage::cloneAsCustomRequested,
                this, &MaterialManager::cloneMetalNode);
    }
    else
    {
        m_catalogPreviewPage->setMaterialData(m);
    }

    m_catalogPreviewPage->setCatalogPreviewMode(true, isCatalogMetalInProject(m.name));
    if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
        pm->showSettingPage(m_catalogPreviewPage);
    showChartForMetal(m, false);
}

void MaterialManager::addCatalogMetalToProject(const QString& catalogId)
{
    if (!m_rootNode)
    {
        QMessageBox::information(nullptr, QStringLiteral("提示"), QStringLiteral("请先新建或打开工程。"));
        return;
    }

    MetalMaterialData m;
    if (!m_store->ensureCatalogMetalLoaded(catalogId, m))
        return;
    if (isCatalogMetalInProject(m.name))
    {
        if (m_catalogPreviewPage)
            m_catalogPreviewPage->setCatalogPreviewMode(true, true);
        return;
    }

    m.id = QStringLiteral("metal-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    m.custom = false;
    m_store->upsertProjectMetal(m);
    addMetalNode(m, true);
    if (m_managerPage)
        m_managerPage->refreshLists();
    if (m_libraryDock)
        m_libraryDock->refreshLibrary();
    if (m_catalogPreviewPage && m_previewCatalogId == catalogId)
        m_catalogPreviewPage->setCatalogPreviewMode(true, true);
    notifyMaterialsChanged();
}

void MaterialManager::addCatalogElectrolyteToProject(const QString& catalogId)
{
    if (!m_rootNode)
    {
        QMessageBox::information(nullptr, QStringLiteral("提示"), QStringLiteral("请先新建或打开工程。"));
        return;
    }
    ElectrolyteMaterialData e;
    if (!m_store->findElectrolyte(catalogId, e))
        return;
    e.id = QStringLiteral("elec-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    m_store->upsertProjectElectrolyte(e);
    addElectrolyteNode(e, true);
    if (m_managerPage)
        m_managerPage->refreshLists();
    if (m_libraryDock)
        m_libraryDock->refreshLibrary();
    notifyMaterialsChanged();
}

void MaterialManager::rebuildMaterialTree()
{
    auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>();
    if (!pm)
        return;

    m_managerPage = new MaterialManagerPage(m_store);
    connect(m_managerPage, &MaterialManagerPage::addCatalogMetalRequested,
            this, &MaterialManager::addCatalogMetalToProject);
    connect(m_managerPage, &MaterialManagerPage::addCatalogElectrolyteRequested,
            this, &MaterialManager::addCatalogElectrolyteToProject);
    connect(m_managerPage, &MaterialManagerPage::createNewMaterialRequested,
            this, &MaterialManager::createNewMaterial);
    connect(m_managerPage, &MaterialManagerPage::removeProjectMaterialRequested,
            this, &MaterialManager::deleteMaterialNode);

    m_rootNode = new ProjectNode(QStringLiteral("材料"), QUuid::createUuid().toString(), m_managerPage);
    m_rootNode->setData(0, ProjectNode::RoleModule, QStringLiteral("Material"));
    m_rootNode->setData(0, ProjectNode::RoleKind, QStringLiteral("material_root"));
    pm->addTreeItem(m_rootNode);

    for (const auto& m : m_store->projectMetals())
        addMetalNode(m, false);
    for (const auto& e : m_store->projectElectrolytes())
        addElectrolyteNode(e, false);
    for (const auto& f : m_store->projectThinFilms())
        addThinFilmNode(f, false);
    syncAllPagesDomainState();
}

void MaterialManager::addMetalNode(const MetalMaterialData& metal, bool activate)
{
    if (!m_rootNode)
        return;
    auto* page = new MetalMaterialPage(metal);
    page->setCatalogPreviewMode(false, true);
    page->refreshDomainAssignments(m_store->domainMaterialOwnership());
    auto* node = new ProjectNode(metal.name, metal.id, page);
    node->setData(0, ProjectNode::RoleModule, QStringLiteral("Material"));
    node->setData(0, ProjectNode::RoleKind, QStringLiteral("MaterialMetal"));
    m_rootNode->addChild(node);

    connect(page, &MetalMaterialPage::polarizationPreviewRequested,
            this, [this](const MetalMaterialData& data) { showChartForMetal(data, false); });
    connect(page, &MetalMaterialPage::materialChanged, this, [this, node](const MetalMaterialData& updated) {
        m_store->upsertProjectMetal(updated);
        node->setText(0, updated.name);
        node->setName(updated.name);
        if (m_managerPage) m_managerPage->refreshLists();
        if (m_libraryDock) m_libraryDock->refreshLibrary();
        syncAllPagesDomainState();
        notifyMaterialsChanged();
    });
    connect(page, &MetalMaterialPage::domainAssignmentChanged,
            this, &MaterialManager::onDomainAssignmentUpdated);

    if (activate)
    {
        if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
            pm->setCurrentItem(node);
        showChartForMetal(metal, false);
    }
}

void MaterialManager::addElectrolyteNode(const ElectrolyteMaterialData& elec, bool activate)
{
    if (!m_rootNode)
        return;
    auto* page = new ElectrolyteMaterialPage(elec);
    page->refreshDomainAssignments(m_store->domainMaterialOwnership());
    auto* node = new ProjectNode(elec.name, elec.id, page);
    node->setData(0, ProjectNode::RoleModule, QStringLiteral("Material"));
    node->setData(0, ProjectNode::RoleKind, QStringLiteral("MaterialElectrolyte"));
    m_rootNode->addChild(node);

    connect(page, &ElectrolyteMaterialPage::electrolyteChanged, this, [this, node](const ElectrolyteMaterialData& updated) {
        m_store->upsertProjectElectrolyte(updated);
        node->setText(0, updated.name);
        node->setName(updated.name);
        if (m_managerPage) m_managerPage->refreshLists();
        syncAllPagesDomainState();
        notifyMaterialsChanged();
    });
    connect(page, &ElectrolyteMaterialPage::domainAssignmentChanged,
            this, &MaterialManager::onDomainAssignmentUpdated);

    if (activate)
    {
        if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
            pm->setCurrentItem(node);
    }
}

void MaterialManager::addThinFilmNode(const ThinFilmMaterialData& film, bool activate)
{
    if (!m_rootNode)
        return;
    auto* page = new ThinFilmMaterialPage(film);
    page->refreshDomainAssignments(m_store->domainMaterialOwnership());
    auto* node = new ProjectNode(film.name, film.id, page);
    node->setData(0, ProjectNode::RoleModule, QStringLiteral("Material"));
    node->setData(0, ProjectNode::RoleKind, QStringLiteral("MaterialThinFilm"));
    m_rootNode->addChild(node);

    connect(page, &ThinFilmMaterialPage::thinFilmChanged, this, [this, node](const ThinFilmMaterialData& updated) {
        m_store->upsertProjectThinFilm(updated);
        node->setText(0, updated.name);
        node->setName(updated.name);
        if (m_managerPage) m_managerPage->refreshLists();
        syncAllPagesDomainState();
        notifyMaterialsChanged();
    });
    connect(page, &ThinFilmMaterialPage::domainAssignmentChanged,
            this, &MaterialManager::onDomainAssignmentUpdated);

    if (activate)
    {
        if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
            pm->setCurrentItem(node);
    }
}

ProjectNode* MaterialManager::findChildNodeById(const QString& id) const
{
    if (!m_rootNode)
        return nullptr;
    for (ProjectNode* child : m_rootNode->getChildren())
    {
        if (child && child->data(0, ProjectNode::RoleUuid).toString() == id)
            return child;
    }
    return nullptr;
}

void MaterialManager::renameMaterialNode(const QString& id)
{
    ProjectNode* node = findChildNodeById(id);
    if (!node)
        return;
    bool ok = false;
    const QString next = QInputDialog::getText(nullptr, QStringLiteral("重命名材料"),
                                               QStringLiteral("新名称:"), QLineEdit::Normal,
                                               node->text(0), &ok).trimmed();
    if (!ok || next.isEmpty() || next == node->text(0))
        return;

    MetalMaterialData m;
    if (m_store->findMetal(id, m))
    {
        m.name = next;
        m_store->upsertProjectMetal(m);
        if (auto* mp = qobject_cast<MetalMaterialPage*>(node->getPage()))
            mp->setMaterialData(m);
    }
    ElectrolyteMaterialData e;
    if (m_store->findElectrolyte(id, e))
    {
        e.name = next;
        m_store->upsertProjectElectrolyte(e);
        if (auto* ep = qobject_cast<ElectrolyteMaterialPage*>(node->getPage()))
            ep->setElectrolyteData(e);
    }
    ThinFilmMaterialData f;
    if (m_store->findThinFilm(id, f))
    {
        f.name = next;
        m_store->upsertProjectThinFilm(f);
        if (auto* fp = qobject_cast<ThinFilmMaterialPage*>(node->getPage()))
            fp->setThinFilmData(f);
    }

    node->setText(0, next);
    node->setName(next);
    if (m_managerPage) m_managerPage->refreshLists();
    if (m_libraryDock) m_libraryDock->refreshLibrary();
    notifyMaterialsChanged();
}

void MaterialManager::deleteMaterialNode(const QString& id)
{
    if (!m_rootNode || !m_store->removeProjectMaterial(id))
        return;

    ProjectNode* node = findChildNodeById(id);
    if (node)
    {
        if (auto* tree = node->treeWidget(); tree && tree->currentItem() == node)
        {
            if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
                pm->setCurrentItem(m_rootNode);
        }
        if (BasePage* page = node->getPage())
        {
            if (!page->hasDeferredLoadJson())
                page->beforeUnload();
            page->deleteLater();
            node->setPage(nullptr);
        }
        m_rootNode->removeChild(node);
        delete node;
    }

    if (m_managerPage) m_managerPage->refreshLists();
    if (m_libraryDock) m_libraryDock->refreshLibrary();
    notifyMaterialsChanged();
}

void MaterialManager::cloneMetalNode(const MetalMaterialData& source)
{
    if (!m_rootNode)
    {
        QMessageBox::information(nullptr, QStringLiteral("提示"), QStringLiteral("请先新建或打开工程。"));
        return;
    }
    MetalMaterialData m = source;
    m.id = QStringLiteral("metal-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    m.name = QStringLiteral("%1_副本").arg(source.name);
    m.category = QStringLiteral("自定义材料");
    m.custom = true;
    m_store->upsertProjectMetal(m);
    addMetalNode(m, true);
    if (m_managerPage) m_managerPage->refreshLists();
    if (m_libraryDock) m_libraryDock->refreshLibrary();
    notifyMaterialsChanged();
}

void MaterialManager::showMaterialManagerPage()
{
    if (!m_rootNode)
        return;
    if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
        pm->setCurrentItem(m_rootNode);
    showMaterialDock(true);
}

void MaterialManager::showMaterialLibraryBrowser()
{
    showMaterialManagerPage();
    showMaterialDock(true);
    if (m_libraryDock)
        m_libraryDock->focusSearch();
    if (m_managerPage)
        m_managerPage->focusCatalogSearch();
}

void MaterialManager::createNewMaterial(MaterialKind kind)
{
    if (!m_rootNode)
    {
        QMessageBox::information(nullptr, QStringLiteral("提示"), QStringLiteral("请先新建或打开工程。"));
        return;
    }

    if (kind == MaterialKind::Metal)
    {
        MetalMaterialData m;
        m.id = QStringLiteral("metal-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        m.name = QStringLiteral("自定义金属_%1").arg(m_store->projectMetals().size() + 1);
        m.category = QStringLiteral("自定义材料");
        m.custom = true;
        m_store->upsertProjectMetal(m);
        addMetalNode(m, true);
    }
    else if (kind == MaterialKind::Electrolyte)
    {
        ElectrolyteMaterialData e;
        e.id = QStringLiteral("elec-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        e.name = QStringLiteral("自定义电解液_%1").arg(m_store->projectElectrolytes().size() + 1);
        e.custom = true;
        m_store->upsertProjectElectrolyte(e);
        addElectrolyteNode(e, true);
    }
    else
    {
        ThinFilmMaterialData f;
        f.id = QStringLiteral("film-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        f.name = QStringLiteral("大气液膜_%1").arg(m_store->projectThinFilms().size() + 1);
        f.regionName = QStringLiteral("海洋大气环境");
        m_store->upsertProjectThinFilm(f);
        addThinFilmNode(f, true);
    }
    if (m_managerPage) m_managerPage->refreshLists();
    if (m_libraryDock) m_libraryDock->refreshLibrary();
    notifyMaterialsChanged();
}

void MaterialManager::importPolarizationCurveDialog()
{
    if (!m_rootNode)
    {
        QMessageBox::information(nullptr, QStringLiteral("提示"), QStringLiteral("请先新建或打开工程。"));
        return;
    }

    const QString path = QFileDialog::getOpenFileName(
        nullptr, QStringLiteral("导入极化曲线创建金属材料"), QString(),
        QStringLiteral("极化数据 (*.txt *.csv *.dat);;所有文件 (*.*)"));
    if (path.isEmpty())
        return;

    QString err;
    const auto curves = PolarizationAnalyzer::loadCurvesFromFile(
        path, QStringLiteral("potential-current"), 1.0, &err);
    if (curves.isEmpty())
    {
        QMessageBox::warning(nullptr, QStringLiteral("导入失败"), err);
        return;
    }

    MetalMaterialData m;
    m.id = QStringLiteral("metal-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    m.name = QFileInfo(path).completeBaseName();
    m.category = QStringLiteral("自定义材料");
    m.custom = true;
    m.curveFile = path;
    m.rawPoints = curves.first().points;
    m.kineticMode = ElectrodeKineticModel::PolarizationCurve;
    m.analysisResult = PolarizationAnalyzer::analyzeLinear(
        m.rawPoints, m.analysisParams, m.molarMassGMol, m.densityGCm3, m.electrons);
    if (m.analysisResult.valid)
    {
        m.eeqV = m.analysisResult.ecorrV;
        m.i0ACm2 = m.analysisResult.icorrACm2;
        m.betaAVDec = std::max(1e-3, std::abs(m.analysisResult.betaAMvDec) * 1e-3);
        m.betaCVDec = std::max(1e-3, std::abs(m.analysisResult.betaCMvDec) * 1e-3);
    }
    m_store->upsertProjectMetal(m);
    addMetalNode(m, true);
    if (m_managerPage) m_managerPage->refreshLists();
    if (m_libraryDock) m_libraryDock->refreshLibrary();
    notifyMaterialsChanged();
}

void MaterialManager::onDomainAssignmentUpdated(const QString& materialId, const QVector<int>& domainIds)
{
    m_store->assignDomainsToMaterial(materialId, domainIds);
    syncAllPagesDomainState();
    if (m_managerPage)
        m_managerPage->refreshLists();
    notifyMaterialsChanged();
}

void MaterialManager::syncAllPagesDomainState()
{
    if (!m_rootNode)
        return;
    const auto ownership = m_store->domainMaterialOwnership();
    for (ProjectNode* child : m_rootNode->getChildren())
    {
        if (!child)
            continue;
        const QString id = child->data(0, ProjectNode::RoleUuid).toString();
        if (auto* mp = qobject_cast<MetalMaterialPage*>(child->getPage()))
        {
            MetalMaterialData m;
            if (m_store->findMetal(id, m) && mp->materialData().assignedDomainIds != m.assignedDomainIds)
                mp->setMaterialData(m);
            mp->refreshDomainAssignments(ownership);
        }
        else if (auto* ep = qobject_cast<ElectrolyteMaterialPage*>(child->getPage()))
        {
            ElectrolyteMaterialData e;
            if (m_store->findElectrolyte(id, e) && ep->electrolyteData().assignedDomainIds != e.assignedDomainIds)
                ep->setElectrolyteData(e);
            ep->refreshDomainAssignments(ownership);
        }
        else if (auto* fp = qobject_cast<ThinFilmMaterialPage*>(child->getPage()))
        {
            for (const auto& f : m_store->projectThinFilms())
            {
                if (f.id == id)
                {
                    if (fp->thinFilmData().assignedDomainIds != f.assignedDomainIds)
                        fp->setThinFilmData(f);
                    break;
                }
            }
            fp->refreshDomainAssignments(ownership);
        }
    }
}

void MaterialManager::notifyMaterialsChanged()
{
    EventManager::instance().sendEvent(PublicConstants::kEventCorrosionMaterialsChanged);
}
