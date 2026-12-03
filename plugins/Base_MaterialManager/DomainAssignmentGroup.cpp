#include "DomainAssignmentGroup.h"

#include <ServiceRegistry.h>
#include <services/MeshModuleControllerService.h>

#include <QAbstractItemView>
#include <QColor>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>

#include <algorithm>

namespace Corrosion
{

DomainAssignmentGroup::DomainAssignmentGroup(QWidget* parent)
    : QGroupBox(QStringLiteral("适用计算域（三维体域点选 / 已分配列表）"), parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(6);

    m_hintLabel = new QLabel(
        QStringLiteral("开启“3D 视口点选体域”后直接在 3D 视口点击体域添加/移除，或通过下拉列表添加。"),
        this);
    m_hintLabel->setWordWrap(true);
    m_hintLabel->setStyleSheet(QStringLiteral("color: #526675; font-size: 12px;"));
    layout->addWidget(m_hintLabel);

    auto* pickBar = new QHBoxLayout;
    m_pick3dBtn = new QPushButton(QStringLiteral("3D 视口点选体域"), this);
    m_pick3dBtn->setCheckable(true);
    m_pick3dBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: #ffffff; border: 1px solid #215b95; color: #215b95; font-weight: 600; padding: 4px 10px; border-radius: 3px; }"
        "QPushButton:checked { background: #215b95; color: #ffffff; }"));
    m_refreshBtn = new QPushButton(QStringLiteral("刷新体域"), this);
    m_highlightBtn = new QPushButton(QStringLiteral("高亮已分配域"), this);
    pickBar->addWidget(m_pick3dBtn);
    pickBar->addStretch(1);
    pickBar->addWidget(m_refreshBtn);
    pickBar->addWidget(m_highlightBtn);
    layout->addLayout(pickBar);

    auto* candRow = new QHBoxLayout;
    m_candidateCombo = new QComboBox(this);
    auto* addBtn = new QPushButton(QStringLiteral("＋ 添加"), this);
    candRow->addWidget(new QLabel(QStringLiteral("候选体域:"), this));
    candRow->addWidget(m_candidateCombo, 1);
    candRow->addWidget(addBtn);
    layout->addLayout(candRow);

    m_list = new QListWidget(this);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setMinimumHeight(78);
    m_list->setMaximumHeight(130);
    layout->addWidget(m_list);

    auto* bottomRow = new QHBoxLayout;
    auto* removeBtn = new QPushButton(QStringLiteral("移除选中域"), this);
    auto* clearBtn = new QPushButton(QStringLiteral("清空"), this);
    bottomRow->addWidget(removeBtn);
    bottomRow->addWidget(clearBtn);
    bottomRow->addStretch(1);
    layout->addLayout(bottomRow);

    connect(m_pick3dBtn, &QPushButton::toggled, this, &DomainAssignmentGroup::onViewportPickToggled);
    connect(m_candidateCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updating || !m_candidateCombo)
            return;
        const int physId = m_candidateCombo->currentData().toInt();
        if (physId > 0)
        {
            if (auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>())
                mesh->highlightBoundaryTag(3, physId);
        }
    });
    connect(addBtn, &QPushButton::clicked, this, &DomainAssignmentGroup::onAddCandidateClicked);
    connect(removeBtn, &QPushButton::clicked, this, &DomainAssignmentGroup::onRemoveSelectedClicked);
    connect(clearBtn, &QPushButton::clicked, this, &DomainAssignmentGroup::onClearDomainsClicked);
    connect(m_list, &QListWidget::itemClicked, this, &DomainAssignmentGroup::onItemClicked);
    connect(m_refreshBtn, &QPushButton::clicked, this, &DomainAssignmentGroup::refreshMeshDomains);
    connect(m_highlightBtn, &QPushButton::clicked, this, &DomainAssignmentGroup::highlightAssigned);

    refreshMeshDomains();
}

void DomainAssignmentGroup::setMaterialIdentity(const QString& materialId)
{
    if (m_selfId == materialId)
        return;
    m_selfId = materialId;
    rebuildList();
}

void DomainAssignmentGroup::setAssignedDomains(const QVector<int>& domainIds)
{
    m_assignedIds = domainIds;
    std::sort(m_assignedIds.begin(), m_assignedIds.end());
    m_assignedIds.erase(std::unique(m_assignedIds.begin(), m_assignedIds.end()), m_assignedIds.end());
    rebuildList();
}

QVector<int> DomainAssignmentGroup::assignedDomains() const
{
    return m_assignedIds;
}

void DomainAssignmentGroup::setOwnershipMap(const QMap<int, QPair<QString, QString>>& ownership)
{
    m_ownership = ownership;
    rebuildList();
}

void DomainAssignmentGroup::refreshMeshDomains()
{
    rebuildList();
}

void DomainAssignmentGroup::rebuildList()
{
    m_updating = true;
    m_list->clear();

    QMap<int, MeshTagSet> domMap;
    auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    const auto domains = mesh ? mesh->domainTagSets() : QVector<MeshTagSet>{};
    for (const auto& dom : domains)
        domMap.insert(dom.key.id, dom);

    if (m_candidateCombo)
    {
        const int prevId = m_candidateCombo->currentData().toInt();
        m_candidateCombo->clear();
        m_candidateCombo->addItem(QStringLiteral("请选择或点选三维计算体域..."), -1);
        for (const auto& dom : domains)
        {
            const int physId = dom.key.id;
            const qsizetype count = dom.cellIds.isEmpty() ? dom.faceKeys.size() : dom.cellIds.size();
            const QString baseName = dom.name.trimmed().isEmpty()
                ? QStringLiteral("Domain_%1").arg(physId)
                : dom.name.trimmed();

            QString text = QStringLiteral("Tag %1 · %2 (%3 单元)")
                               .arg(physId)
                               .arg(baseName)
                               .arg(count);
            const auto ownerIt = m_ownership.constFind(physId);
            if (ownerIt != m_ownership.constEnd()
                && !ownerIt.value().first.isEmpty()
                && ownerIt.value().first != m_selfId)
            {
                text += QStringLiteral(" [当前归属: %1]").arg(ownerIt.value().second);
            }
            m_candidateCombo->addItem(text, physId);
        }
        const int idx = m_candidateCombo->findData(prevId);
        m_candidateCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    for (int id : m_assignedIds)
    {
        QString text;
        if (domMap.contains(id))
        {
            const auto& dom = domMap[id];
            const qsizetype count = dom.cellIds.isEmpty() ? dom.faceKeys.size() : dom.cellIds.size();
            const QString baseName = dom.name.trimmed().isEmpty()
                ? QStringLiteral("Domain_%1").arg(id)
                : dom.name.trimmed();
            text = QStringLiteral("Tag %1 · %2 (%3 单元)").arg(id).arg(baseName).arg(count);
        }
        else
        {
            text = QStringLiteral("体域 Tag %1 (等待网格加载)").arg(id);
        }
        auto* item = new QListWidgetItem(text, m_list);
        item->setData(Qt::UserRole, id);
    }

    if (m_list->count() == 0)
    {
        auto* emptyItem = new QListWidgetItem(
            QStringLiteral("暂未分配计算域（点击“3D 视口点选体域”或在上方下拉添加）"), m_list);
        emptyItem->setFlags(Qt::NoItemFlags);
        emptyItem->setForeground(QColor(QStringLiteral("#7a8694")));
    }

    m_updating = false;
}

void DomainAssignmentGroup::emitDomainsUpdated()
{
    std::sort(m_assignedIds.begin(), m_assignedIds.end());
    m_assignedIds.erase(std::unique(m_assignedIds.begin(), m_assignedIds.end()), m_assignedIds.end());
    rebuildList();
    highlightAssigned();
    emit domainsChanged(m_assignedIds);
}

void DomainAssignmentGroup::startViewportPick()
{
    auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (!mesh)
        return;
    if (m_pick3dBtn)
    {
        m_pick3dBtn->blockSignals(true);
        m_pick3dBtn->setChecked(true);
        m_pick3dBtn->blockSignals(false);
    }
    QPointer<DomainAssignmentGroup> guard(this);
    mesh->beginInteractiveTagPick(3, [guard](int physId) {
        if (guard)
            guard->onViewportDomainPicked(physId);
    }, false);
}

void DomainAssignmentGroup::stopViewportPick()
{
    if (m_pick3dBtn)
    {
        m_pick3dBtn->blockSignals(true);
        m_pick3dBtn->setChecked(false);
        m_pick3dBtn->blockSignals(false);
    }
    if (auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        mesh->endInteractiveTagPick();
}

void DomainAssignmentGroup::onViewportPickToggled(bool checked)
{
    if (checked)
        startViewportPick();
    else if (auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        mesh->endInteractiveTagPick();
}

void DomainAssignmentGroup::onViewportDomainPicked(int physId)
{
    if (physId <= 0)
        return;
    if (m_assignedIds.contains(physId))
        m_assignedIds.removeAll(physId);
    else
        m_assignedIds.push_back(physId);
    emitDomainsUpdated();
}

void DomainAssignmentGroup::onAddCandidateClicked()
{
    if (!m_candidateCombo)
        return;
    const int physId = m_candidateCombo->currentData().toInt();
    if (physId <= 0)
        return;
    if (!m_assignedIds.contains(physId))
    {
        m_assignedIds.push_back(physId);
        emitDomainsUpdated();
    }
    else
    {
        highlightAssigned();
    }
}

void DomainAssignmentGroup::onRemoveSelectedClicked()
{
    auto* cur = m_list->currentItem();
    if (!cur || !(cur->flags() & Qt::ItemIsSelectable))
        return;
    const int physId = cur->data(Qt::UserRole).toInt();
    m_assignedIds.removeAll(physId);
    emitDomainsUpdated();
}

void DomainAssignmentGroup::onClearDomainsClicked()
{
    if (m_assignedIds.isEmpty())
        return;
    m_assignedIds.clear();
    emitDomainsUpdated();
}

void DomainAssignmentGroup::onItemClicked(QListWidgetItem* item)
{
    if (!item || !(item->flags() & Qt::ItemIsSelectable))
        return;
    const int physId = item->data(Qt::UserRole).toInt();
    if (auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        mesh->highlightBoundaryTag(3, physId);
}

void DomainAssignmentGroup::highlightAssigned() const
{
    auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (!mesh)
        return;
    if (!m_assignedIds.isEmpty())
        mesh->highlightBoundaryTags(3, m_assignedIds);
    else
        mesh->highlightBoundaryTag(3, -1);
}

void DomainAssignmentGroup::clearHighlight() const
{
    if (auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        mesh->highlightBoundaryTag(3, -1);
}

} // namespace Corrosion
