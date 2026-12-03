#include "ProjectTreeWidget.h"

#include <ContextMenuHub.h>
#include <PublicVariables.h>
#include <QMessageBox>
#include <EventManager.h>
#include <PublicConstants.h>
#include <ProjectOpenState.h>
#include "DashboardPage.h"
#include "ProjectTreeIcons.h"
#include <QHeaderView>
#include <services/VisualWidgetService.h>
#include <services/MeshModuleControllerService.h>
#include <services/PreProcessingService.h>
#include <QTreeWidgetItemIterator>

#include <QAbstractItemModel>
#include <QMenu>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QTimer>
#include <QFont>
#include <QHash>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QDesktopServices>
#include <QClipboard>
#include <QGuiApplication>
#include <QUrl>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariant>

#include "ui_ProjectTreeWidget.h"

namespace {
bool meshOperationBusy()
{
    bool busy = false;
    auto* service = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (auto* object = dynamic_cast<QObject*>(service))
        QMetaObject::invokeMethod(object, "isMeshOperationBusy", Qt::DirectConnection,
                                  Q_RETURN_ARG(bool, busy));
    return busy;
}
}

ProjectTreeWidget::ProjectTreeWidget(QWidget* parent)
    : QWidget(parent), ui(new Ui::ProjectTreeWidget)
{
    ui->setupUi(this);
    init();
}

ProjectTreeWidget::~ProjectTreeWidget()
{
    delete ui;
}

void ProjectTreeWidget::setStackedWidget(QStackedWidget* stackWidget)
{
    m_stackWidget = stackWidget;
    if (!m_stackWidget || !m_treeWidget)
        return;
    if (!m_emptyPage) {
        // An empty project page should stay neutral. Project creation/opening
        // actions are already available in the File menu and main toolbar.
        m_emptyPage = new QWidget(m_stackWidget);
        m_stackWidget->addWidget(m_emptyPage);
    }
    if (!m_rootNode) m_stackWidget->setCurrentWidget(m_emptyPage);

    auto* currentNode = dynamic_cast<ProjectNode*>(m_treeWidget->currentItem());
    if (currentNode)
        onCurItemChanged(currentNode, nullptr);
}

void ProjectTreeWidget::init()
{
    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);

    m_projectTabs = new QTabBar(this);
    m_projectTabs->setObjectName(QStringLiteral("openedProjectTabs"));
    m_projectTabs->setExpanding(false);
    m_projectTabs->setMovable(false);
    m_projectTabs->setTabsClosable(true);
    m_projectTabs->setUsesScrollButtons(true);
    m_projectTabs->setElideMode(Qt::ElideMiddle);
    m_projectTabs->setDocumentMode(true);
    m_projectTabs->hide();
    m_layout->addWidget(m_projectTabs);
    connect(m_projectTabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0) emit projectTabActivated(m_projectTabs->tabData(index).toString());
    });
    connect(m_projectTabs, &QTabBar::tabCloseRequested, this, [this](int index) {
        if (index >= 0) emit projectTabCloseRequested(m_projectTabs->tabData(index).toString());
    });

    m_treeWidget = new QTreeWidget(this);
    m_layout->addWidget(m_treeWidget, 1);

    applyTreeTheme();
    // QTreeWidget owns a separate viewport: receive right-clicks on the tree,
    // not only context-menu events delivered to the outer ProjectTreeWidget.
    m_treeWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_treeWidget, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) {
        auto* node = dynamic_cast<ProjectNode*>(m_treeWidget->itemAt(pos));
        if (!node) return;
        if (!node->isSelected()) m_treeWidget->setCurrentItem(node);
        QVariantMap ctx;
        ctx.insert(QStringLiteral("uuid"), node->data(0, ProjectNode::RoleUuid).toString());
        ctx.insert(QStringLiteral("module"), node->data(0, ProjectNode::RoleModule).toString());
        ctx.insert(QStringLiteral("kind"), node->data(0, ProjectNode::RoleKind).toString());
        ctx.insert(QStringLiteral("name"), node->text(0));
        QMenu menu(m_treeWidget);
        ContextMenuHub::instance().buildMenu(QStringLiteral("project_tree.node"), &menu, ctx);
        const QString kind = ctx.value(QStringLiteral("kind")).toString();
        const QString module = ctx.value(QStringLiteral("module")).toString();
        const QStringList removableKinds{QStringLiteral("SmeshTet"), QStringLiteral("SmeshSweep"),
            QStringLiteral("SmeshPartition"), QStringLiteral("BoundaryLayer"),
            QStringLiteral("VolumeControl"), QStringLiteral("FaceControl"), QStringLiteral("EdgeControl")};
        if (module == QStringLiteral("Mesh") && node->parent() && node->childCount() == 0 &&
            removableKinds.contains(kind)) {
            if (!menu.isEmpty()) menu.addSeparator();
            QAction* remove = menu.addAction(QStringLiteral("删除节点"));
            remove->setEnabled(!meshOperationBusy());
            connect(remove, &QAction::triggered, this, [this, node]() {
                if (meshOperationBusy()) return;
                if (QMessageBox::question(this, QStringLiteral("删除网格节点"),
                    QStringLiteral("确定删除“%1”及其设置吗？").arg(node->text(0))) != QMessageBox::Yes)
                    return;
                if (meshOperationBusy()) return;
                // Leave/save the editor before removing its task. beforeUnload
                // otherwise writes the deleted settings straight back again.
                auto* parent = node->parent();
                m_treeWidget->setCurrentItem(parent);
                if (m_treeWidget->currentItem() != parent) return;
                const QString uuid = node->data(0, ProjectNode::RoleUuid).toString();
                auto* service = ServiceRegistry::instance().getService<MeshModuleControllerService>();
                auto* object = dynamic_cast<QObject*>(service);
                bool cleared = false;
                if (!object || !QMetaObject::invokeMethod(object, "clearMeshNodeSettings", Qt::DirectConnection,
                        Q_RETURN_ARG(bool, cleared), Q_ARG(QString, uuid)) || !cleared) return;
                deletePage(node);
                QMetaObject::invokeMethod(object, "refreshMeshUiState", Qt::DirectConnection);
            });
        }
        if (!menu.isEmpty()) menu.exec(m_treeWidget->viewport()->mapToGlobal(pos));
    });
    connect(m_treeWidget, &QTreeWidget::currentItemChanged, this,
            &ProjectTreeWidget::onCurItemChanged);
    connect(m_treeWidget->model(), &QAbstractItemModel::modelAboutToBeReset, this,
            [this]
            {
                m_expandTreePending = true;
                m_pendingExpansions.clear();
                if (m_dashboardPage)
                    m_dashboardPage->setNode(nullptr);
            });
    connect(m_treeWidget->model(), &QAbstractItemModel::rowsAboutToBeRemoved, this,
            [this](const QModelIndex& parent, int first, int last)
            {
                if (!m_dashboardPage || !m_dashboardPage->node() || !m_treeWidget)
                    return;

                for (int row = first; row <= last; ++row)
                {
                    QTreeWidgetItem* removedRoot = m_treeWidget->itemFromIndex(
                        m_treeWidget->model()->index(row, 0, parent));
                    for (QTreeWidgetItem* item = m_dashboardPage->node(); item;
                         item = item->parent())
                    {
                        if (item == removedRoot)
                        {
                            // ProjectNode 不是 QObject，删除前断开通用页的非 owning 指针。
                            m_dashboardPage->setNode(nullptr);
                            return;
                        }
                    }
                }
            });
    connect(m_treeWidget->model(), &QAbstractItemModel::rowsInserted, this,
            [this](const QModelIndex& parent, int first, int last)
            {
                // Presentation-only stable reordering must not expand a tree
                // branch the user previously collapsed.
                if (m_applyingPresentation) return;
                m_iconsNeedRefresh = true;
                for (int row = first; row <= last; ++row)
                    m_pendingExpansions.insert(QPersistentModelIndex(
                        m_treeWidget->model()->index(row, 0, parent)));
                scheduleTreePresentationRefresh();
                if (!m_dashboardPage || !m_treeWidget)
                    return;
                auto* currentNode = dynamic_cast<ProjectNode*>(m_treeWidget->currentItem());
                if (currentNode && !currentNode->getPage() && !m_dashboardPage->node())
                    m_dashboardPage->setNode(currentNode);
                else if (m_dashboardPage->node())
                    m_dashboardPage->scheduleRefresh();
            });
    connect(m_treeWidget->model(), &QAbstractItemModel::rowsRemoved, this,
            [this]
            {
                if (m_applyingPresentation) return;
                scheduleTreePresentationRefresh();
                if (!m_dashboardPage || !m_treeWidget)
                    return;
                auto* currentNode = dynamic_cast<ProjectNode*>(m_treeWidget->currentItem());
                if (currentNode && !currentNode->getPage() && !m_dashboardPage->node())
                    m_dashboardPage->setNode(currentNode);
                else if (m_dashboardPage->node())
                    m_dashboardPage->scheduleRefresh();
            });
    connect(m_treeWidget->model(), &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles)
            {
                if (!m_applyingPresentation)
                {
                    if (roles.isEmpty() || roles.contains(ProjectNode::RoleKind) ||
                        roles.contains(ProjectNode::RoleModule) ||
                        roles.contains(Qt::DecorationRole)) m_iconsNeedRefresh = true;
                    scheduleTreePresentationRefresh();
                }
                if (m_dashboardPage && m_dashboardPage->node())
                    m_dashboardPage->scheduleRefresh();
            });
}

void ProjectTreeWidget::applyTreeTheme()
{
    if (!m_treeWidget)
    {
        return;
    }

    m_treeWidget->setIndentation(18);
    m_treeWidget->setObjectName("projectTreeWidget");
    m_treeWidget->setColumnCount(1);
    m_treeWidget->header()->setVisible(false);
    //    m_treeWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    m_treeWidget->setSelectionMode(QAbstractItemView::SingleSelection);
    m_treeWidget->setExpandsOnDoubleClick(true);
    m_treeWidget->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_treeWidget->setAnimated(false);
    m_treeWidget->setIconSize(QSize(18, 18));
    m_treeWidget->setRootIsDecorated(true);
    m_treeWidget->setItemsExpandable(true);
    // 模型树需要接受键盘焦点，才能使用方向键、多选以及编辑快捷键。
    m_treeWidget->setFocusPolicy(Qt::StrongFocus);
    m_treeWidget->setHeaderLabel(QStringLiteral("对象名称"));
}
void ProjectTreeWidget::setOpenProjects(const QStringList& manifests, const QString& activeManifest)
{
    if (!m_projectTabs) return;
    const QSignalBlocker blocked(m_projectTabs);
    while (m_projectTabs->count() > 0) m_projectTabs->removeTab(0);
    int selected = -1;
    for (const QString& manifest : manifests) {
        const QFileInfo file(manifest);
        const int index = m_projectTabs->addTab(file.completeBaseName());
        m_projectTabs->setTabData(index, manifest);
        m_projectTabs->setTabToolTip(index, QDir::toNativeSeparators(manifest));
        if (manifest == activeManifest) selected = index;
    }
    m_projectTabs->setVisible(!manifests.isEmpty());
    if (selected >= 0) m_projectTabs->setCurrentIndex(selected);
}

void ProjectTreeWidget::clearProjectTree()
{
    if (!m_treeWidget) return;
    const QSignalBlocker blocked(m_treeWidget);
    m_treeWidget->setCurrentItem(nullptr);
    if (m_dashboardPage) m_dashboardPage->setNode(nullptr);
    m_rootNode = nullptr;
    m_treeWidget->clear();
    nodeMap.clear();
    m_pendingExpansions.clear();
    m_presentationRefreshPending = false;
    if (m_stackWidget && m_emptyPage) m_stackWidget->setCurrentWidget(m_emptyPage);
}

void ProjectTreeWidget::buildDefaultProjectTree(const QString& projectName)
{
    const QSignalBlocker treeBlocker(m_treeWidget);

    if (auto* currentNode = dynamic_cast<ProjectNode*>(m_treeWidget ? m_treeWidget->currentItem() : nullptr))
    {
        if (BasePage* page = currentNode->getPage())
        {
            page->beforeUnload();
        }
    }

    if (m_dashboardPage)
        m_dashboardPage->setNode(nullptr);
    m_rootNode = nullptr;

    if (m_treeWidget)
        m_treeWidget->setCurrentItem(nullptr);
    m_treeWidget->clear();
    nodeMap.clear();

    m_rootNode = new ProjectNode(projectName);
    m_rootNode->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    m_rootNode->setData(0, Qt::UserRole, QVariant::fromValue(m_rootNode));
    m_treeWidget->addTopLevelItem(m_rootNode);
    m_rootNode->setExpanded(true);
    m_treeWidget->setCurrentItem(m_rootNode);
    scheduleTreePresentationRefresh();
}

void ProjectTreeWidget::onCurItemChanged(QTreeWidgetItem* current, QTreeWidgetItem* previous)
{
    // Geometry history entries are lightweight view references, not project
    // editor pages. Selecting one must not unload the current editor or
    // replace it with a dashboard.
    if (auto* clicked = dynamic_cast<ProjectNode*>(current))
    {
        const QString kind = clicked->data(0, ProjectNode::RoleKind).toString();
        if (kind == QStringLiteral("GeometryInputRef") ||
            kind == QStringLiteral("GeometryHistoryPlaceholder"))
            return;
    }
    BasePage* prevPage = nullptr;
    if (previous)
    {
        auto* prevNode = dynamic_cast<ProjectNode*>(previous);
        if (prevNode)
            prevPage = prevNode->getPage();
    }

    auto* node = dynamic_cast<ProjectNode*>(current);
    BasePage* page = node ? node->getPage() : nullptr;
    // COMSOL-like materials: the parent has its own registry page and child
    // nodes use the shared material-detail page. Do not assign that same page
    // to every child: project tree deletion owns node pages.
    if (!page && node && node->data(0, ProjectNode::RoleKind) == QStringLiteral("CaseMaterialInstance")) {
        if(auto* parent=dynamic_cast<ProjectNode*>(node->parent())) {
            if(auto* overview=parent->getPage())
                page=qobject_cast<BasePage*>(overview->property("material.detailPage").value<QObject*>());
        }
    }
    if (m_stackWidget)
        prevPage = qobject_cast<BasePage*>(m_stackWidget->currentWidget());
    if (prevPage && prevPage != page && !prevPage->canLeave())
    {
        const QSignalBlocker blocker(m_treeWidget);
        m_treeWidget->setCurrentItem(previous);
        return;
    }
    if (prevPage && prevPage != page)
        prevPage->beforeUnload();

    if (!current || !node)
        return;

    // Broadcast the semantic tree selection. Modules can derive their active
    // task/plan from UUID + kind without ProjectManager depending on them.
    {
        QVariantMap selection;
        selection[QStringLiteral("uuid")] = node->data(0, ProjectNode::RoleUuid).toString();
        selection[QStringLiteral("module")] = resolveNodeModule(node);
        selection[QStringLiteral("kind")] = node->data(0, ProjectNode::RoleKind).toString();
        selection[QStringLiteral("name")] = node->text(0);
        EventManager::instance().sendEvent(PublicConstants::kEventProjectTreeSelectionChanged, selection);
    }
    scheduleTreePresentationRefresh();

    // 旧页面已完成拾取和预览清理后，再切换场景可见性。
    ensureSceneVisibleForCurrentNode(current);

    if (!page)
    {
        if (m_stackWidget)
        {
            if (!m_dashboardPage)
            {
                m_dashboardPage = new DashboardPage(m_stackWidget);
                m_stackWidget->addWidget(m_dashboardPage);
            }
            m_dashboardPage->setNode(node);
            m_stackWidget->setCurrentWidget(m_dashboardPage);
        }
        return;
    }

    if (m_dashboardPage)
        m_dashboardPage->setNode(nullptr);

    // 2. 获取并配置新页面
    QWidget* widget = page->getWidget();
    if (!widget || !m_stackWidget)
        return;

    // 关键修正：确保新页面具有拉伸属性
    if (widget->sizePolicy().verticalPolicy() != QSizePolicy::Expanding)
    {
        widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    }

    if (m_stackWidget->indexOf(widget) == -1)
    {
        m_stackWidget->addWidget(widget);
    }

    m_stackWidget->setCurrentWidget(widget);

    // 3. 强制更新 UI 几何结构
    widget->updateGeometry();

    const bool switchedToDifferentPage = (prevPage != page);
    if (switchedToDifferentPage)
    {
        page->applyDeferredLoadJson();
        page->beforeLoad();
    }
}

QTreeWidgetItem* ProjectTreeWidget::projectRootItem() const
{
    // Root may be supplied either by buildDefaultProjectTree or by a project
    // reload. The visible tree is authoritative if the cached pointer is null.
    if (m_rootNode)
        return m_rootNode;
    return m_treeWidget && m_treeWidget->topLevelItemCount() > 0
        ? m_treeWidget->topLevelItem(0) : nullptr;
}

void ProjectTreeWidget::refreshTreePresentation()
{
    if (!m_treeWidget || m_applyingPresentation)
        return;
    m_applyingPresentation = true;
    // All module roots share one tree. Decorate only after identity changes.
    if (QTreeWidgetItem* root = projectRootItem())
    {
        // Block itemChanged observers while decorating: icon updates must not
        // be interpreted as geometry edits or page changes by other modules.
        const QSignalBlocker blocker(m_treeWidget);
        // Project roots are registered by independent plugins. Their arrival order
        // differs between new/open project, so normalize it after each insertion.
        // Sort only first-level module nodes; never reorder user-owned objects.
        auto moduleRank = [](QTreeWidgetItem* item) -> int {
            const QString kind = item->data(0, ProjectNode::RoleKind).toString();
            const QString module = item->data(0, ProjectNode::RoleModule).toString();
            if (kind == QLatin1String("OptimizationRoot") || module == QLatin1String("Optimization")) return 60;
            if (kind == QLatin1String("CaseMaterials")) return 30;
            if (kind == QLatin1String("CaseBoundaries")) return 40;
            if (module == QLatin1String("Geometry")) return 10;
            if (module == QLatin1String("Mesh")) return 20;
            if (module == QLatin1String("Material")) return 30;
            if (module == QLatin1String("PhysicalField") || module == QLatin1String("PreProcessing")) return 40;
            if (module == QLatin1String("TmsrExt") || module == QLatin1String("Solver")) return 50;
            if (module == QLatin1String("PostProcessing")) return 70;
            return 80; // Unknown plugin roots retain their mutual order.
        };
        // Moving a root can temporarily clear the current selection. Preserve
        // the user's selection and expanded state while restoring module order.
        QTreeWidgetItem* activeItem = m_treeWidget->currentItem();
        const QSignalBlocker selectionBlocker(m_treeWidget->selectionModel());
        // Stable insertion sort; only move when needed to preserve expansion,
        // selection and identity of every ProjectNode and its attached page.
        for (int i = 1; i < root->childCount(); ++i) {
            QTreeWidgetItem* node = root->child(i);
            const int rank = moduleRank(node);
            int to = i;
            while (to > 0 && moduleRank(root->child(to - 1)) > rank) --to;
            if (to != i) {
                const bool wasExpanded = node->isExpanded();
                root->insertChild(to, root->takeChild(i));
                node->setExpanded(wasExpanded);
            }
        }
        if (activeItem && m_treeWidget->currentItem() != activeItem)
            m_treeWidget->setCurrentItem(activeItem);
        if (m_iconsNeedRefresh) {
            const QIcon projectIcon = ProjectTreeIcons::icon(QStringLiteral("tree-project"));
            if (root->icon(0).cacheKey() != projectIcon.cacheKey()) root->setIcon(0, projectIcon);
            QList<QTreeWidgetItem*> pending;
            for (int i = 0; i < root->childCount(); ++i) pending.append(root->child(i));
            while (!pending.isEmpty()) {
                auto* item = pending.takeLast();
                const QString module = resolveNodeModule(item);
                // Analysis icons contain live ready/running/error badges. Leave
                // those intact; provide the shared symbols for undecorated nodes.
                if (module != QStringLiteral("TmsrExt") ||
                    item->icon(0).pixmap(18, 18).isNull()) {
                    const auto desired = ProjectTreeIcons::icon(ProjectTreeIcons::symbol(
                        module, item->data(0, ProjectNode::RoleKind).toString(), item->parent() == root));
                    if (!desired.isNull() &&
                        item->icon(0).cacheKey() != desired.cacheKey())
                        item->setIcon(0, desired);
                }
                QFont font = item->font(0);
                const bool bold = item->parent() == root;
                if (font.bold() != bold) { font.setBold(bold); item->setFont(0, font); }
                for (int i = 0; i < item->childCount(); ++i) pending.append(item->child(i));
            }
            m_iconsNeedRefresh = false;
        }
        for (int i = 0; i < root->childCount(); ++i) {
            auto* moduleRoot = root->child(i);
            if (moduleRoot->isHidden()) moduleRoot->setHidden(false);
        }
        // Expand once after inserting/restoring nodes. A status update must
        // not undo a later manual collapse or activate any settings pages.
        if (m_expandTreePending) {
            m_treeWidget->expandAll();
            // Geometry history is shown as source references under final CAD
            // features. Keep those branches closed after the initial global
            // expandAll: the first view must show the current model, not the
            // entire historical construction graph.
            QList<QTreeWidgetItem*> pendingGeometry;
            for (int i = 0; i < root->childCount(); ++i)
                pendingGeometry.append(root->child(i));
            while (!pendingGeometry.isEmpty()) {
                auto* item = pendingGeometry.takeLast();
                bool hasHistoryReferences = false;
                for (int i = 0; i < item->childCount(); ++i) {
                    auto* child = item->child(i);
                    if (child->data(0, ProjectNode::RoleKind).toString() ==
                        QStringLiteral("GeometryInputRef")) {
                        hasHistoryReferences = true;
                        child->setExpanded(false);
                    }
                    else
                        pendingGeometry.append(child);
                }
                if (hasHistoryReferences)
                    item->setExpanded(false);
            }
            m_expandTreePending = false;
        } else {
            for (const auto& index : m_pendingExpansions) {
                if (!index.isValid()) continue;
                bool covered = false;
                for (auto ancestor = index.parent(); ancestor.isValid(); ancestor = ancestor.parent())
                    if (m_pendingExpansions.contains(QPersistentModelIndex(ancestor))) { covered = true; break; }
                if (covered) continue;
                auto* item = m_treeWidget->itemFromIndex(index);
                if (!item) continue;
                for (auto* ancestor = item->parent(); ancestor; ancestor = ancestor->parent())
                    ancestor->setExpanded(true);
                QList<QTreeWidgetItem*> added{item};
                while (!added.isEmpty()) {
                    auto* child = added.takeLast();
                    child->setExpanded(true);
                    for (int i = 0; i < child->childCount(); ++i) added.append(child->child(i));
                }
            }
        }
        m_pendingExpansions.clear();
    }
    m_applyingPresentation = false;
}

void ProjectTreeWidget::finalizeProjectTreePresentation()
{
    // A previously queued refresh must not run again after the loading dialog
    // has closed. Other modules may still legitimately schedule later refreshes.
    m_presentationRefreshPending = false;
    m_iconsNeedRefresh = true;
    refreshTreePresentation();
}

void ProjectTreeWidget::scheduleTreePresentationRefresh()
{
    if (m_presentationRefreshPending)
        return;
    m_presentationRefreshPending = true;
    // Node identities are often assigned after insertion; defer presentation
    // until they are complete, without loading pages or changing selection.
    QTimer::singleShot(0, this, [this]() {
        if (!m_presentationRefreshPending)
            return; // Already flushed at the end of project restoration.
        m_presentationRefreshPending = false;
        refreshTreePresentation();
    });
}

QString ProjectTreeWidget::resolveNodeModule(QTreeWidgetItem* node) const
{
    QTreeWidgetItem* cur = node;
    while (cur)
    {
        const QString module = cur->data(0, ProjectNode::RoleModule).toString();
        if (!module.isEmpty())
        {
            return module;
        }
        cur = cur->parent();
    }
    return QString();
}

void ProjectTreeWidget::ensureSceneVisibleForCurrentNode(QTreeWidgetItem* current)
{
    auto* vis = ServiceRegistry::instance().getService<VisualWidgetService>();
    if (!vis || !current)
    {
        return;
    }

    // The project root is a navigation dashboard, not a meshing page.
    // After opening a saved project the mesh loader may have restored its
    // surface/wire actors. Do not expose that technical mesh (or temporary
    // meshing overlays) merely because the project root is selected.
    // Keep the actors in memory: selecting the Mesh node can show them again
    // without rebuilding a million-cell grid.
    if (current == projectRootItem())
    {
        vis->setGroupVisible(QStringLiteral("网格"), false, false);
        vis->setVisible(QStringLiteral("mesh.grouping.range.preview"), false, false);
        vis->setVisible(QStringLiteral("mesh.localTrial.preview"), false, false);
        auto* cad = ServiceRegistry::instance().getService<PreProcessingService>();
        const bool hasCadSolids = cad && !cad->entityBindings(3).isEmpty();
        vis->setGroupVisible(QStringLiteral("Geometry"), hasCadSolids, false);
        if (!hasCadSolids)
        {
            vis->setGroupVisible(QStringLiteral("网格"), true, false);
            vis->setVisible("mesh.global.surf", true, false);
            vis->setVisible("mesh.imported.surface", true, false);
            vis->setVisible("mesh.global.wire", true, false);
            vis->setVisible("mesh.imported.line", true, false);
        }
        vis->render();
        return;
    }

    const QString module = resolveNodeModule(current);
    // Materials use the CAD view when verified CAD solids exist. For imported
    // mesh-only projects there is no CAD actor to pick, so keep the engineering
    // mesh visible and use the material page's mesh-domain picker instead.
    if (module == QStringLiteral("Material"))
    {
        auto* cad = ServiceRegistry::instance().getService<PreProcessingService>();
        const bool hasCadSolids = cad && !cad->entityBindings(3).isEmpty();
        const bool hasEngineeringMesh =
            vis->getProp("mesh.global.surf") != nullptr ||
            vis->getProp("mesh.imported.surface") != nullptr ||
            vis->getProp("mesh.global.wire") != nullptr ||
            vis->getProp("mesh.imported.line") != nullptr;
        const bool showMesh = hasEngineeringMesh;
        const bool showGeometry = !showMesh && hasCadSolids;
        vis->setGroupVisible(QStringLiteral("Geometry"), showGeometry, false);
        vis->setGroupVisible(QStringLiteral("网格"), showMesh, false);
        if (showMesh)
        {
            vis->setVisible("mesh.global.surf", true, false);
            vis->setVisible("mesh.imported.surface", true, false);
            vis->setVisible("mesh.global.wire", true, false);
            vis->setVisible("mesh.imported.line", true, false);
        }
        vis->render();
        return;
    }
    if (module == "Geometry")
    {
        auto* cad = ServiceRegistry::instance().getService<PreProcessingService>();
        const bool hasCadSolids = cad && !cad->entityBindings(3).isEmpty();
        // A new parameter node has no shape yet. Keep its geometry group open
        // so the first generated actor (including sketches) can become visible
        // without requiring another tree selection.
        vis->setGroupVisible(QStringLiteral("Geometry"), true, false);
        // An imported mesh project may contain a geometry tree root but no
        // actual CAD. Do not blank the entire viewport when selecting it.
        vis->setGroupVisible(QStringLiteral("网格"), !hasCadSolids, false);
        vis->setVisible("mesh.global.surf", !hasCadSolids, false);
        vis->setVisible("mesh.global.wire", !hasCadSolids, false);
        vis->setVisible("mesh.imported.surface", !hasCadSolids, false);
        vis->setVisible("mesh.imported.line", !hasCadSolids, false);
        vis->render();
    }
    else if (module == "Mesh")
    {
        if (auto* node = dynamic_cast<ProjectNode*>(current))
            if (auto* page = node->getPage(); page && page->property("mesh.ownsScene").toBool())
                return; // Settings pages own geometry/result switching and selection.
        const bool hasMeshActors = vis->getProp("mesh.global.surf") != nullptr ||
                                   vis->getProp("mesh.global.wire") != nullptr ||
                                   vis->getProp("mesh.imported.surface") != nullptr ||
                                   vis->getProp("mesh.imported.line") != nullptr;

        if (hasMeshActors)
        {
            // 切到网格节点且存在网格结果时：隐藏几何，仅显示网格结果。
            vis->setGroupVisible("Geometry", false, false);
            vis->setGroupVisible("网格", true, false);
            vis->setVisible("mesh.global.surf", true, false);
            vis->setVisible("mesh.global.wire", true, false);
            vis->setVisible("mesh.imported.surface", true, false);
            vis->setVisible("mesh.imported.line", true, false);
        }
        else
        {
            // 还没有任何网格结果时，保留几何显示，避免“切到网格页面模型消失”。
            vis->setGroupVisible("Geometry", true, false);
        }
        vis->render();
    }
    else if (module == "PostProcessing")
    {
        // 后处理页面不强制显示网格，避免遮挡后处理结果。
        vis->setVisible("mesh.global.surf", false, false);
        vis->setVisible("mesh.global.wire", false, false);
        vis->setVisible("mesh.imported.surface", false, false);
        vis->setVisible("mesh.imported.line", false, false);
        vis->render();
    }
    else
    {
        // 非几何模块默认优先显示网格（若有网格），否则回退显示几何。
        const bool hasMeshActors = vis->getProp("mesh.global.surf") != nullptr ||
                                   vis->getProp("mesh.global.wire") != nullptr ||
                                   vis->getProp("mesh.imported.surface") != nullptr ||
                                   vis->getProp("mesh.imported.line") != nullptr;
        if (hasMeshActors)
        {
            vis->setGroupVisible("Geometry", false, false);
            vis->setGroupVisible("网格", true, false);
            vis->setVisible("mesh.global.surf", true, false);
            vis->setVisible("mesh.global.wire", true, false);
            vis->setVisible("mesh.imported.surface", true, false);
            vis->setVisible("mesh.imported.line", true, false);
        }
        else
        {
            vis->setGroupVisible("Geometry", true, false);
        }
        vis->render();
    }
}

void ProjectTreeWidget::deletePage(QTreeWidgetItem* item)
{
    if (!item || !m_treeWidget)
    {
        return;
    }
    auto* node = dynamic_cast<ProjectNode*>(item);
    if (!node || node->childCount() != 0)
    {
        return;
    }

    QPointer<BasePage> page = node->getPage();
    const QString uuid = node->getUuid();
    if (m_treeWidget->currentItem() == node) {
        m_treeWidget->setCurrentItem(node->parent());
        if (m_treeWidget->currentItem() == node) return;
    }

    if (QTreeWidgetItem* parentItem = item->parent())
    {
        if (auto* parentNode = dynamic_cast<ProjectNode*>(parentItem))
        {
            parentNode->removeChild(node);
        }
    }

    delete node;
    bool shared = false;
    if (page)
        for (QTreeWidgetItemIterator it(m_treeWidget); *it; ++it)
            if (auto* other = dynamic_cast<ProjectNode*>(*it))
                if (other->getPage() == page.data()) { shared = true; break; }
    if (page && !shared) {
        if (m_stackWidget) m_stackWidget->removeWidget(page->getWidget());
        delete page.data();
    }
    emit deletePageSig(uuid);
}

void ProjectTreeWidget::contextMenuEvent(QContextMenuEvent* event)
{
    if (!m_treeWidget)
        return;

    const QPoint treePos = m_treeWidget->viewport()->mapFrom(this, event->pos());
    auto* node = dynamic_cast<ProjectNode*>(m_treeWidget->itemAt(treePos));
    if (!node)
        return;

    if (!node->isSelected()) m_treeWidget->setCurrentItem(node);

    QVariantMap ctx;
    ctx["uuid"] = node->data(0, ProjectNode::RoleUuid).toString();
    ctx["module"] = node->data(0, ProjectNode::RoleModule).toString();
    ctx["kind"] = node->data(0, ProjectNode::RoleKind).toString();
    ctx["name"] = node->text(0);

    QMenu menu(this);

    static const QString kScope_ProjectTreeNode = "project_tree.node";
    // 模块扩展：同步往菜单里塞 action
    ContextMenuHub::instance().buildMenu(kScope_ProjectTreeNode, &menu, ctx);

    if (!menu.isEmpty())
        menu.exec(event->globalPos());
}

void ProjectTreeWidget::deleteProjectNode(ProjectNode* node)
{
    if (!node)
        return;
    const QSignalBlocker blocker(m_treeWidget);
    // 页面析构的时候调用此函数
    for (ProjectNode* child : node->getChildren())
    {
        deleteProjectNode(child);
    }
    if (node->getPage())
    {
        if (m_stackWidget) m_stackWidget->removeWidget(node->getPage()->getWidget());
        delete node->getPage();
    }
    if (m_dashboardPage && m_dashboardPage->node() == node) m_dashboardPage->setNode(nullptr);
    if (node == m_rootNode) m_rootNode = nullptr;
    delete node;
}

void ProjectTreeWidget::addTopLevelItem(QTreeWidgetItem* node)
{
    m_treeWidget->addTopLevelItem(node);
}

void ProjectTreeWidget::blockSignal(bool value)
{
    if (!m_treeWidget)
        return;

    if (value)
    {
        m_treeWidget->blockSignals(true);
    }
    else
    {
        m_treeWidget->blockSignals(false);
    }

}
