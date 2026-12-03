#include "CorrosionBoundaryOverviewPage.h"

#include <ServiceRegistry.h>
#include <services/MeshModuleControllerService.h>

#include <QAbstractItemView>
#include <QGroupBox>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>

namespace Corrosion
{

CorrosionBoundaryOverviewPage::CorrosionBoundaryOverviewPage(QWidget* parent)
    : BasePage(QStringLiteral("CorrosionBoundaryOverviewPage"))
{
    if (parent)
        setParent(parent);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("边界条件（节点式管理）"), this);
    title->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: bold; color: #202831;"));
    auto* hint = new QLabel(
        QStringLiteral("每个边界子节点对应一种独立的电化学边界类型，并可绑定一个或多个三维网格边界面组。"), this);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #526675;"));
    root->addWidget(title);
    root->addWidget(hint);

    // 5 Typed quick-add buttons
    auto* addBox = new QGroupBox(QStringLiteral("新增边界条件节点"), this);
    auto* addGrid = new QGridLayout(addBox);
    addGrid->setSpacing(6);

    auto makeAddBtn = [&](const QString& text, const QString& tip, BoundaryType type, int r, int c) {
        auto* btn = new QPushButton(text, addBox);
        btn->setToolTip(tip);
        const QColor col = boundaryTypeBadgeColor(type);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: #ffffff; border: 1px solid %1; color: %1; font-weight: 600; padding: 6px 10px; border-radius: 3px; }"
            "QPushButton:hover { background: #e9f2fb; }").arg(col.name()));
        connect(btn, &QPushButton::clicked, this, [this, type]() {
            emit addBoundaryNodeRequested(type);
        });
        addGrid->addWidget(btn, r, c);
    };

    makeAddBtn(QStringLiteral("＋ 电极表面"), QStringLiteral("Tafel / Butler-Volmer / 材料实测极化曲线"),
               BoundaryType::ElectrodeSurface, 0, 0);
    makeAddBtn(QStringLiteral("＋ 接地 (φ=0)"), QStringLiteral("固定电位 φ = 0 V"),
               BoundaryType::Ground, 0, 1);
    makeAddBtn(QStringLiteral("＋ 电极电位"), QStringLiteral("指定固定电解液电位与参比基准"),
               BoundaryType::FixedPotential, 0, 2);
    makeAddBtn(QStringLiteral("＋ 阴保电流"), QStringLiteral("外加阴极保护电流密度或总电流"),
               BoundaryType::ImpressedCurrent, 1, 0);
    makeAddBtn(QStringLiteral("＋ 绝缘边界"), QStringLiteral("零法向通量自然绝缘 (J·n = 0)"),
               BoundaryType::Insulation, 1, 1);
    root->addWidget(addBox);

    // Summary table
    auto* sumBox = new QGroupBox(QStringLiteral("当前已配置边界节点（双击跳转编辑）"), this);
    auto* sumLayout = new QVBoxLayout(sumBox);
    m_table = new QTableWidget(0, 4, sumBox);
    m_table->setHorizontalHeaderLabels({
        QStringLiteral("节点名称"),
        QStringLiteral("边界类型"),
        QStringLiteral("绑定面组"),
        QStringLiteral("关键参数")
    });
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    sumLayout->addWidget(m_table, 1);
    root->addWidget(sumBox, 1);

    m_coverageLabel = new QLabel(this);
    m_coverageLabel->setWordWrap(true);
    m_coverageLabel->setStyleSheet(QStringLiteral(
        "QLabel { background: #f5f7fa; border: 1px solid #dcdfe6; border-radius: 3px; padding: 7px 9px; color: #375368; }"));
    root->addWidget(m_coverageLabel);

    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row >= 0 && row < m_rowNodeIds.size())
            emit activateBoundaryNodeRequested(m_rowNodeIds[row]);
    });
    auto highlightRow = [this](int row) {
        auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        if (!meshSvc)
            return;
        if (row >= 0 && row < m_rowPhysIds.size() && !m_rowPhysIds[row].isEmpty())
            meshSvc->highlightBoundaryTags(2, m_rowPhysIds[row]);
        else
            meshSvc->highlightBoundaryTag(2, -1);
    };
    connect(m_table, &QTableWidget::cellClicked, this, [highlightRow](int row, int) {
        highlightRow(row);
    });
    connect(m_table, &QTableWidget::currentCellChanged, this, [highlightRow](int row, int, int, int) {
        highlightRow(row);
    });
}

void CorrosionBoundaryOverviewPage::beforeLoad()
{
    if (m_table && m_table->currentRow() >= 0 && m_table->currentRow() < m_rowPhysIds.size())
    {
        if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
            meshSvc->highlightBoundaryTags(2, m_rowPhysIds[m_table->currentRow()]);
    }
}

void CorrosionBoundaryOverviewPage::beforeUnload()
{
    if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        meshSvc->highlightBoundaryTag(2, -1);
}

void CorrosionBoundaryOverviewPage::refreshSummary(const QVector<BoundaryNodeData>& nodes)
{
    m_table->setRowCount(0);
    m_rowNodeIds.clear();
    m_rowPhysIds.clear();

    QSet<int> assignedTags;
    for (const auto& n : nodes)
    {
        const int r = m_table->rowCount();
        m_table->insertRow(r);
        m_rowNodeIds.push_back(n.id);
        m_rowPhysIds.push_back(n.physIds);

        m_table->setItem(r, 0, new QTableWidgetItem(n.name));
        auto* typeItem = new QTableWidgetItem(boundaryTypeLabel(n.type));
        typeItem->setForeground(boundaryTypeBadgeColor(n.type));
        QFont f = typeItem->font();
        f.setBold(true);
        typeItem->setFont(f);
        m_table->setItem(r, 1, typeItem);

        QStringList tagStrs;
        for (int pid : n.physIds)
        {
            assignedTags.insert(pid);
            tagStrs << QString::number(pid);
        }
        m_table->setItem(r, 2, new QTableWidgetItem(tagStrs.isEmpty() ? QStringLiteral("未绑定") : tagStrs.join(QStringLiteral(", "))));
        m_table->setItem(r, 3, new QTableWidgetItem(boundaryParamSummary(n)));
    }

    auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (!meshSvc)
    {
        m_coverageLabel->setText(QStringLiteral("当前已配置 %1 个边界节点（未连接网格服务）。").arg(nodes.size()));
        return;
    }

    const auto bdrTags = meshSvc->boundaryTagSets(2);
    QStringList unassigned;
    for (const auto& t : bdrTags)
    {
        if (!assignedTags.contains(t.key.id))
            unassigned << QStringLiteral("%1 (%2)").arg(t.key.id).arg(t.name);
    }

    if (bdrTags.isEmpty())
    {
        m_coverageLabel->setText(QStringLiteral("网格中尚未发现三维边界面组。生成或导入网格后，可在各边界节点内通过 3D 视口点选对应边界面。"));
    }
    else if (unassigned.isEmpty())
    {
        m_coverageLabel->setText(QStringLiteral("全部 %1 个网格边界面组均已分配边界条件。").arg(bdrTags.size()));
    }
    else
    {
        m_coverageLabel->setText(
            QStringLiteral("共有 %1 个网格边界面组；以下未分配面组将在求解时自动按“绝缘”处理：%2")
                .arg(bdrTags.size())
                .arg(unassigned.join(QStringLiteral("、"))));
    }
}

} // namespace Corrosion
