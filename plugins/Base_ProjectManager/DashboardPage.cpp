#include "DashboardPage.h"

#include <ContextMenuHub.h>
#include <EventManager.h>
#include <ProjectNode.h>
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <ProjectLengthUnit.h>
#include <QComboBox>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QDesktopServices>
#include <QUrl>

#include <QAction>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace
{
constexpr int kActionColumnCount = 2;
constexpr int kFilterVisibilityThreshold = 8;
constexpr int kRoleDashboardNode = Qt::UserRole + 1;

QString readableKind(const QString& kind)
{
    static const QHash<QString, QString> labels{
        {"AnalysisRoot", QObject::tr("仿真分析")},
        {"CaseMaterials", QObject::tr("材料")}, {"CasePhysics", QObject::tr("物理模型")},
        {"CasePowerSource", QObject::tr("功率源")}, {"CaseBoundaries", QObject::tr("边界条件")},
        {"CaseNumerics", QObject::tr("数值方法")}, {"CaseInitialField", QObject::tr("初始场")},
        {"SolveControl", QObject::tr("求解控制")}, {"SmeshTet", QObject::tr("区域网格")},
        {"SmeshSweep", QObject::tr("扫掠")}, {"SmeshPartition", QObject::tr("扫掠分块")},
        {"BoundaryLayer", QObject::tr("边界层")},
        {"MeshEdit", QObject::tr("网格显示")}, {"MeshQuality", QObject::tr("质量检查")}
    };
    if (labels.contains(kind)) return labels.value(kind);
    if (kind == QStringLiteral("GeometryRoot"))
        return QObject::tr("几何模型");
    if (kind == QStringLiteral("MeshRoot"))
        return QObject::tr("网格设置");
    if (kind == QStringLiteral("PostProcessingRoot"))
        return QObject::tr("结果管理");
    if (kind == QStringLiteral("material_root") || kind == QStringLiteral("material_assignment"))
        return QObject::tr("材料设置");
    if (kind == QStringLiteral("physical_field_root"))
        return QObject::tr("物理场设置");
    if (kind == QStringLiteral("Sketch2D"))
        return QObject::tr("二维草图");
    if (kind == QStringLiteral("ImportGeometry"))
        return QObject::tr("导入几何");
    if (kind == QStringLiteral("StepImportPart"))
        return QObject::tr("导入零件");
    if (kind == QStringLiteral("GeometryGroup"))
        return QObject::tr("几何分组");
    if (kind == QStringLiteral("GeometryInputRef"))
        return QObject::tr("引用几何");
    if (kind == QStringLiteral("SplitPart"))
        return QObject::tr("分割子体");
    if (kind == QStringLiteral("SlopeLimitEquilibriumResult"))
        return QObject::tr("边坡稳定结果");
    if (kind == QStringLiteral("CaveBlockStabilityResult"))
        return QObject::tr("洞室稳定结果");
    if (kind == QStringLiteral("StepAssemblyGroup"))
        return QObject::tr("导入装配分组");
    if (kind == QStringLiteral("GeometryInputGroup"))
        return QObject::tr("输入对象分组");
    if (kind.endsWith(QStringLiteral("Root"), Qt::CaseInsensitive) ||
        kind.endsWith(QStringLiteral("_root"), Qt::CaseInsensitive))
        return QObject::tr("模块");
    return kind;
}

QString readableModule(const QString& module)
{
    if (module == QStringLiteral("Geometry"))
        return QObject::tr("几何");
    if (module == QStringLiteral("Mesh"))
        return QObject::tr("网格");
    if (module == QStringLiteral("Material"))
        return QObject::tr("材料");
    if (module == QStringLiteral("PhysicalField"))
        return QObject::tr("物理场");
    if (module == QStringLiteral("Solver"))
        return QObject::tr("求解器");
    if (module == QStringLiteral("PostProcessing"))
        return QObject::tr("后处理");
    return module;
}
} // namespace

DashboardPage::DashboardPage(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("dashboardPage"));
    setAttribute(Qt::WA_StyledBackground, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    auto* scrollArea = new QScrollArea(this);
    scrollArea->setObjectName(QStringLiteral("dashboardScrollArea"));
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    mainLayout->addWidget(scrollArea);

    auto* content = new QWidget(scrollArea);
    content->setObjectName(QStringLiteral("dashboardScrollContainer"));
    content->setAttribute(Qt::WA_StyledBackground, true);
    scrollArea->setWidget(content);

    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(12, 12, 12, 12);
    contentLayout->setSpacing(10);

    m_titleLabel = new QLabel(content);
    m_titleLabel->setObjectName(QStringLiteral("pageNameLabel"));
    m_titleLabel->setWordWrap(true);
    contentLayout->addWidget(m_titleLabel);

    m_descriptionLabel = new QLabel(content);
    m_descriptionLabel->setObjectName(QStringLiteral("dashboardDescriptionLabel"));
    m_descriptionLabel->setWordWrap(true);
    m_descriptionLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    contentLayout->addWidget(m_descriptionLabel);

    auto* infoGroup = new QGroupBox(tr("详细信息"), content);
    m_infoGroup = infoGroup;
    auto* infoLayout = new QFormLayout(infoGroup);
    infoLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    infoLayout->setLabelAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_typeValueLabel = new QLabel(infoGroup);
    m_moduleValueLabel = new QLabel(infoGroup);
    m_childCountValueLabel = new QLabel(infoGroup);
    m_identifierCaptionLabel = new QLabel(tr("标识"), infoGroup);
    m_identifierValueLabel = new QLabel(infoGroup);
    m_identifierValueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_identifierValueLabel->setWordWrap(true);
    infoLayout->addRow(tr("类型"), m_typeValueLabel);
    infoLayout->addRow(tr("所属模块"), m_moduleValueLabel);
    infoLayout->addRow(tr("直接子项"), m_childCountValueLabel);
    infoLayout->addRow(m_identifierCaptionLabel, m_identifierValueLabel);
    infoGroup->hide();

    // New projects use metres; only legacy projects with a different stored
    // coordinate unit need this compatibility control.
    m_unitsGroup = new QGroupBox(tr("长度单位"), content);
    auto* unitsLayout = new QVBoxLayout(m_unitsGroup);
    m_unitChoice = new QComboBox(m_unitsGroup);
    m_unitChoice->setObjectName(QStringLiteral("projectCadLengthUnit"));
    m_unitChoice->setToolTip(tr("仅调整现有坐标的长度单位解释，不会自动缩放几何或网格。新工程默认使用米。"));
    m_unitChoice->addItem(tr("未指定（需确认）"), QStringLiteral("unknown"));
    m_unitChoice->addItem(tr("毫米 (mm)"), QStringLiteral("mm"));
    m_unitChoice->addItem(tr("米 (m)"), QStringLiteral("m"));
    m_unitChoice->addItem(tr("厘米 (cm)"), QStringLiteral("cm"));
    m_unitChoice->addItem(tr("微米 (µm)"), QStringLiteral("um"));
    unitsLayout->addWidget(m_unitChoice);
    contentLayout->addWidget(m_unitsGroup);
    connect(m_unitChoice, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!m_node || m_node->parent()) return;
        const QString next = m_unitChoice->currentData().toString();
        const QString before = ProjectLengthUnit::current();
        if (next == before) return;
        const auto choice = QMessageBox::question(this, tr("修改长度单位"),
            tr("此操作仅修改工程已有坐标的单位解释，"
               "不会自动缩放几何、网格或历史计算数据。\n"
               "原单位：%1\n改为：%2\n"
               "如果原几何不是按米创建，直接改成米会导致实际尺寸错误。"
               "建议备份工程后确认尺寸，并重新导出网格。是否继续？")
                .arg(before, next), QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (choice != QMessageBox::Yes || !ProjectLengthUnit::setCurrent(next)) {
            const QSignalBlocker blocker(m_unitChoice);
            m_unitChoice->setCurrentIndex(m_unitChoice->findData(before));
            return;
        }
        EventManager::instance().sendEvent(
            PublicConstants::kEventProjectLengthUnitChanged,
            {{QStringLiteral("unit"), next}});
    });

    m_actionsGroup = new QGroupBox(tr("快速操作"), content);
    m_actionsLayout = new QGridLayout(m_actionsGroup);
    m_actionsLayout->setContentsMargins(9, 9, 9, 9);
    m_actionsLayout->setHorizontalSpacing(6);
    m_actionsLayout->setVerticalSpacing(6);
    m_actionsLayout->setColumnStretch(0, 1);
    m_actionsLayout->setColumnStretch(1, 1);

    m_childrenGroup = new QGroupBox(tr("子项"), content);
    auto* childrenLayout = new QVBoxLayout(m_childrenGroup);
    childrenLayout->setContentsMargins(9, 9, 9, 9);
    childrenLayout->setSpacing(6);

    m_childFilterEdit = new QLineEdit(m_childrenGroup);
    m_childFilterEdit->setClearButtonEnabled(true);
    m_childFilterEdit->setPlaceholderText(tr("筛选子项…"));
    childrenLayout->addWidget(m_childFilterEdit);

    m_placeholderLabel = new QLabel(m_childrenGroup);
    m_placeholderLabel->setWordWrap(true);
    childrenLayout->addWidget(m_placeholderLabel);

    m_childrenList = new QListWidget(m_childrenGroup);
    m_childrenList->setAlternatingRowColors(true);
    m_childrenList->setSelectionMode(QAbstractItemView::SingleSelection);
    childrenLayout->addWidget(m_childrenList);
    contentLayout->addWidget(m_childrenGroup);
    contentLayout->addWidget(m_actionsGroup);
    m_detailsToggle = new QToolButton(content);
    m_detailsToggle->setText(tr("详细信息"));
    m_detailsToggle->setCheckable(true);
    m_detailsToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_detailsToggle->setArrowType(Qt::RightArrow);
    connect(m_detailsToggle, &QToolButton::toggled, this, [this](bool expanded) {
        m_infoGroup->setVisible(expanded);
        m_detailsToggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    });
    contentLayout->addWidget(m_detailsToggle);
    contentLayout->addWidget(infoGroup);
    contentLayout->addStretch();

    connect(m_childFilterEdit, &QLineEdit::textChanged, this,
            &DashboardPage::applyChildFilter);
    const auto navigate = [this](QListWidgetItem* item)
            {
                if (!item || !m_node || !m_node->treeWidget())
                    return;
                auto* childNode = item->data(kRoleDashboardNode).value<ProjectNode*>();
                if (!childNode)
                    return;
                // Navigation may clear this dashboard's node synchronously.
                QTreeWidget* tree = m_node->treeWidget();
                tree->setCurrentItem(childNode);
                tree->scrollToItem(childNode);
            };
    connect(m_childrenList, &QListWidget::itemClicked, this, navigate);
    connect(m_childrenList, &QListWidget::itemActivated, this, navigate);

    setNode(nullptr);
}

void DashboardPage::setNode(ProjectNode* node)
{
    m_detailsToggle->setChecked(false);
    m_node = node;
    refreshPage();
}

void DashboardPage::scheduleRefresh()
{
    if (m_refreshPending)
        return;
    m_refreshPending = true;
    QTimer::singleShot(0, this,
                       [this]
                       {
                           m_refreshPending = false;
                           refreshPage();
                       });
}

void DashboardPage::refreshPage()
{
    if (!m_node)
    {
        m_titleLabel->setText(tr("项目导航"));
        m_descriptionLabel->setText(tr("请选择模型树中的节点。"));
        m_typeValueLabel->clear();
        m_moduleValueLabel->clear();
        m_childCountValueLabel->clear();
        m_identifierCaptionLabel->hide();
        m_identifierValueLabel->hide();
        clearActionButtons();
        m_actionsGroup->hide();
        m_childrenGroup->hide();
        m_unitsGroup->hide();
        m_detailsToggle->hide();
        return;
    }

    // Parentless project root, not Geometry/Mesh child pages.
    const bool isProjectRoot = m_node->parent() == nullptr;
    // The standard metre project should not expose a redundant unit selector.
    // Legacy projects keep a visible compatibility control, without changing
    // their original geometry/mesh values behind the user's back.
    m_unitsGroup->setVisible(isProjectRoot && ProjectLengthUnit::current() != QStringLiteral("m"));
    if (isProjectRoot) {
        const QSignalBlocker blocker(m_unitChoice);
        const int i = m_unitChoice->findData(ProjectLengthUnit::current());
        m_unitChoice->setCurrentIndex(i >= 0 ? i : 0);
    }
    m_titleLabel->setText(m_node->text(0));
    m_detailsToggle->show();
    m_descriptionLabel->setText(nodeDescription());
    m_typeValueLabel->setText(nodeTypeText());

    const QString module = resolveNodeModule();
    m_moduleValueLabel->setText(module.isEmpty() ? tr("工程") : readableModule(module));
    m_childCountValueLabel->setText(QString::number(m_node->childCount()));

    const QString identifier = m_node->data(0, ProjectNode::RoleUuid).toString();
    const bool hasIdentifier = !identifier.isEmpty();
    m_identifierCaptionLabel->setVisible(hasIdentifier);
    m_identifierValueLabel->setVisible(hasIdentifier);
    m_identifierValueLabel->setText(identifier);

    rebuildActions();
    rebuildChildren();
}

void DashboardPage::clearActionButtons()
{
    while (QLayoutItem* item = m_actionsLayout->takeAt(0))
    {
        if (item->widget())
        {
            item->widget()->hide();
            item->widget()->deleteLater();
        }
        delete item;
    }
    if (m_actionMenu)
        m_actionMenu->deleteLater();
    m_actionMenu = nullptr;
}

void DashboardPage::rebuildActions()
{
    clearActionButtons();

    if (!m_node)
    {
        m_actionsGroup->hide();
        return;
    }

    QVariantMap context;
    context.insert(QStringLiteral("uuid"),
                   m_node->data(0, ProjectNode::RoleUuid).toString());
    // 与模型树右键菜单使用完全相同的直接节点上下文，避免层级继承导致额外动作。
    context.insert(QStringLiteral("module"),
                   m_node->data(0, ProjectNode::RoleModule).toString());
    context.insert(QStringLiteral("kind"),
                   m_node->data(0, ProjectNode::RoleKind).toString());
    context.insert(QStringLiteral("name"), m_node->text(0));

    // 菜单必须与按钮同寿命。按钮直接触发现有 QAction，从而与右键菜单共享同一业务入口。
    m_actionMenu = new QMenu(this);
    ContextMenuHub::instance().buildMenu(QStringLiteral("project_tree.node"),
                                         m_actionMenu, context);
    appendMenuActions(m_actionMenu);

    if (!m_node->parent())
    {
        appendLocalAction(tr("保存工程"), QString::fromLatin1(PublicConstants::kActionSaveProject));
        auto* folderAction = m_actionMenu->addAction(tr("打开工程文件夹"));
        connect(folderAction, &QAction::triggered, this, []() {
            const QString path = PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
            if (!path.isEmpty())
                QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
        appendActionButton(folderAction, folderAction->text());
    }

    if (m_node->parent() && m_node->childCount() > 0)
    {
        auto* expandAction = m_actionMenu->addAction(tr("展开全部子项"));
        connect(expandAction, &QAction::triggered, this,
                [this]
                {
                    if (!m_node)
                        return;
                    QList<QTreeWidgetItem*> pending{m_node};
                    while (!pending.isEmpty())
                    {
                        QTreeWidgetItem* item = pending.takeLast();
                        item->setExpanded(true);
                        for (int i = 0; i < item->childCount(); ++i)
                            pending.push_back(item->child(i));
                    }
                });
        appendActionButton(expandAction, expandAction->text());

        auto* collapseAction = m_actionMenu->addAction(tr("折叠子项"));
        connect(collapseAction, &QAction::triggered, this,
                [this]
                {
                    if (!m_node)
                        return;
                    QList<QTreeWidgetItem*> pending;
                    for (int i = 0; i < m_node->childCount(); ++i)
                        pending.push_back(m_node->child(i));
                    while (!pending.isEmpty())
                    {
                        QTreeWidgetItem* item = pending.takeLast();
                        item->setExpanded(false);
                        for (int i = 0; i < item->childCount(); ++i)
                            pending.push_back(item->child(i));
                    }
                });
        appendActionButton(collapseAction, collapseAction->text());
    }

    m_actionsGroup->setVisible(m_actionsLayout->count() > 0);
}

void DashboardPage::appendMenuActions(QMenu* menu, const QString& prefix)
{
    if (!menu)
        return;

    for (QAction* action : menu->actions())
    {
        if (!action || action->isSeparator() || !action->isVisible())
            continue;
        if (QMenu* subMenu = action->menu())
        {
            const QString menuText = prefix.isEmpty()
                ? action->text()
                : prefix + tr(" / ") + action->text();
            auto* button = new QToolButton(m_actionsGroup);
            button->setText(menuText);
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            button->setPopupMode(QToolButton::InstantPopup);
            button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            button->setCursor(Qt::PointingHandCursor);
            button->setMenu(subMenu);
            if (!action->icon().isNull())
                button->setIcon(action->icon());
            const int index = m_actionsLayout->count();
            m_actionsLayout->addWidget(button, index / kActionColumnCount,
                                       index % kActionColumnCount);
            continue;
        }

        const QString text = prefix.isEmpty()
            ? action->text()
            : prefix + tr(" / ") + action->text();
        appendActionButton(action, text);
    }
}

void DashboardPage::appendActionButton(QAction* action, const QString& text)
{
    if (!action || text.isEmpty())
        return;

    auto* button = new QPushButton(text, m_actionsGroup);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    button->setEnabled(action->isEnabled());
    button->setCursor(Qt::PointingHandCursor);
    if (!action->icon().isNull())
        button->setIcon(action->icon());
    const QString toolTip = action->toolTip().isEmpty() ? action->statusTip() : action->toolTip();
    button->setToolTip(toolTip.isEmpty() || toolTip == action->text() ? text : toolTip);
    connect(button, &QPushButton::clicked, action, &QAction::trigger);

    const int index = m_actionsLayout->count();
    m_actionsLayout->addWidget(button, index / kActionColumnCount,
                               index % kActionColumnCount);
}

void DashboardPage::appendLocalAction(const QString& text, const QString& eventName)
{
    if (eventName.isEmpty())
        return;
    if (!m_actionMenu)
        return;

    auto* action = m_actionMenu->addAction(text);
    connect(action, &QAction::triggered, this,
            [eventName]
            {
                EventManager::instance().sendEvent(eventName);
            });
    appendActionButton(action, text);
}

void DashboardPage::rebuildChildren()
{
    m_childrenList->clear();
    m_childFilterEdit->clear();

    if (!m_node)
    {
        m_childrenGroup->hide();
        return;
    }

    const int childCount = m_node->childCount();
    m_childrenGroup->setTitle(m_node->parent() ? tr("设置与对象") : tr("工作流程"));
    m_childrenGroup->show();
    m_childFilterEdit->setVisible(childCount >= kFilterVisibilityThreshold);
    m_placeholderLabel->setVisible(childCount == 0);
    m_childrenList->setVisible(childCount > 0);
    m_placeholderLabel->setText(tr("尚未添加内容。请使用下方操作开始设置。"));

    for (int i = 0; i < childCount; ++i)
    {
        auto* childNode = dynamic_cast<ProjectNode*>(m_node->child(i));
        if (!childNode)
            continue;

        auto* item = new QListWidgetItem(childNode->icon(0), childNode->text(0));
        item->setData(kRoleDashboardNode, QVariant::fromValue(childNode));
        const QString childKind = readableKind(
            childNode->data(0, ProjectNode::RoleKind).toString());
        const QString childTip = childNode->toolTip(0);
        item->setToolTip(childTip.isEmpty() ? childKind
                                            : childKind + QStringLiteral("\n") + childTip);
        m_childrenList->addItem(item);
    }
}

void DashboardPage::applyChildFilter(const QString& text)
{
    const QString filter = text.trimmed();
    for (int i = 0; i < m_childrenList->count(); ++i)
    {
        QListWidgetItem* item = m_childrenList->item(i);
        const bool matches = filter.isEmpty() ||
            item->text().contains(filter, Qt::CaseInsensitive) ||
            item->toolTip().contains(filter, Qt::CaseInsensitive);
        item->setHidden(!matches);
    }
}

QString DashboardPage::resolveNodeModule() const
{
    QTreeWidgetItem* item = m_node;
    while (item)
    {
        const QString module = item->data(0, ProjectNode::RoleModule).toString();
        if (!module.isEmpty())
            return module;
        item = item->parent();
    }
    return QString();
}

QString DashboardPage::nodeTypeText() const
{
    if (!m_node)
        return QString();
    if (!m_node->parent())
        return tr("工程");

    const QString kind = m_node->data(0, ProjectNode::RoleKind).toString();
    const QString readable = readableKind(kind);
    if (!readable.isEmpty())
        return readable;

    const QString module = resolveNodeModule();
    return module.isEmpty() ? tr("分组") : tr("%1 分组").arg(readableModule(module));
}

QString DashboardPage::nodeDescription() const
{
    if (!m_node)
        return QString();

    const QString kind = m_node->data(0, ProjectNode::RoleKind).toString();
    if (!m_node->parent())
        return tr("从左侧对象树选择模块，也可使用工作台快速切换。");
    if (kind == QStringLiteral("GeometryRoot"))
        return tr("管理几何模型、导入 CAD，并通过快速操作创建草图、基本体和专用几何。");
    if (kind == QStringLiteral("StepAssemblyGroup"))
    {
        const QString path = m_node->toolTip(0).trimmed();
        return path.isEmpty()
            ? tr("该分组来自导入文件的装配层级。激活下方子项可查看零件参数和几何信息。")
            : tr("导入装配路径：%1\n激活下方子项可查看零件参数和几何信息。").arg(path);
    }

    const QString module = resolveNodeModule();
    if (module == QStringLiteral("Material"))
        return tr("管理工程金属、电解液与大气液膜材料，并支持极化曲线线性解析与阴/阳极参数提取。");
    if (module == QStringLiteral("Mesh"))
        return tr("设置网格算法、尺寸和局部控制，并生成网格。");
    if (module == QStringLiteral("PhysicalField"))
        return tr("配置腐蚀环境（全浸/大气）、电解质域电导率及电极/阴保/绝缘边界条件。");
    if (module == QStringLiteral("Solver"))
        return tr("基于 MFEM 4.8 求解一次/二次电流分布与准稳态历程腐蚀，计算电位与腐蚀速率。");
    if (module == QStringLiteral("PostProcessing"))
        return tr("查看当前工程的计算结果，选择结果时刻与物理量。");
    const QString tip = m_node->toolTip(0).trimmed();
    if (!tip.isEmpty() && tip != m_node->text(0))
        return tip;
    return tr("点击下方对象进入设置，或使用可用操作添加内容。");
}
