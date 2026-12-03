#include "GeometryDomainGroupsDialog.h"
#include <GeometryDomainSelectionGroups.h>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QStyleOptionViewItem>
#include <QStyle>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTreeWidget>
#include <QUuid>
#include <QVBoxLayout>

namespace {
class DomainMembersTree : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;
protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        const auto index = indexAt(event->position().toPoint());
        auto* item = itemFromIndex(index);
        // Clicking a checkbox on an existing multi-selection changes its checks,
        // without collapsing the Shift/Ctrl selection to the clicked row.
        if (event->button() == Qt::LeftButton && index.column() == 0 && item &&
            item->isSelected() && selectedItems().size() > 1 && !item->isDisabled()) {
            QStyleOptionViewItem option;
            initViewItemOption(&option);
            option.index = index;
            option.rect = visualRect(index);
            option.features |= QStyleOptionViewItem::HasCheckIndicator;
            option.checkState = item->checkState(0);
            if (style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &option, this)
                    .contains(event->position().toPoint())) {
                m_checkPress = true;
                item->setCheckState(0, item->checkState(0) == Qt::Checked ? Qt::Unchecked : Qt::Checked);
                event->accept();
                return;
            }
        }
        QTreeWidget::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (m_checkPress && event->button() == Qt::LeftButton) {
            m_checkPress = false;
            event->accept();
            return;
        }
        QTreeWidget::mouseReleaseEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Space && currentItem() && !currentItem()->isDisabled()) {
            currentItem()->setCheckState(0, currentItem()->checkState(0) == Qt::Checked
                ? Qt::Unchecked : Qt::Checked);
            event->accept();
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }
private:
    bool m_checkPress = false;
};
}

GeometryDomainGroupsDialog::GeometryDomainGroupsDialog(const QJsonArray& solids,
    const QJsonArray& groups, const QStringList& selected, QWidget* parent)
    : QDialog(parent), m_groups(groups), m_solids(solids), m_selected(selected)
{
    setWindowTitle(tr("域分组"));
    setObjectName("geometryDomainGroups");
    setWindowModality(Qt::NonModal);
    resize(760, 520);
    for (const auto& value : solids) {
        const auto solid = value.toObject();
        const auto uuid = solid.value("geometry_uuid").toString();
        if (!m_objects.contains(uuid)) m_objectOrder.append(uuid);
        m_objects[uuid] = solid.value("name").toString();
        ++m_solidCounts[uuid];
    }
    auto* layout = new QVBoxLayout(this);
    auto* split = new QSplitter(this);
    auto* left = new QWidget(split);
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    m_list = new QListWidget(left);
    m_list->setObjectName("domainGroupList");
    for (const auto& value : m_groups) m_list->addItem(value.toObject().value("name").toString());
    leftLayout->addWidget(m_list);
    auto* actions = new QHBoxLayout;
    auto* create = new QPushButton(tr("新建组"), left);
    create->setObjectName("createDomainGroup");
    auto* rename = new QPushButton(tr("重命名"), left);
    auto* remove = new QPushButton(tr("删除组"), left);
    actions->addWidget(create); actions->addWidget(rename); actions->addWidget(remove);
    leftLayout->addLayout(actions);
    auto* right = new QWidget(split);
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    m_filter = new QLineEdit(right);
    m_filter->setPlaceholderText(tr("搜索几何对象"));
    rightLayout->addWidget(m_filter);
    m_members = new DomainMembersTree(right);
    m_members->setObjectName("domainGroupMembers");
    m_members->setHeaderLabels({tr("几何对象"), tr("实体数"), tr("所属组")});
    m_members->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_members->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_members->setSelectionMode(QAbstractItemView::ExtendedSelection);
    rightLayout->addWidget(m_members);
    auto* checks = new QHBoxLayout;
    auto* check = new QPushButton(tr("勾选搜索结果"), right);
    check->setObjectName("checkFilteredDomainMembers");
    auto* uncheck = new QPushButton(tr("取消勾选搜索结果"), right);
    checks->addWidget(check); checks->addWidget(uncheck);
    rightLayout->addLayout(checks);
    split->setStretchFactor(1, 2);
    layout->addWidget(split, 1);
    auto* note = new QLabel(tr("分组用于批量设置，保留原始实体。每个对象最多属于一个组。"), this);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const auto nameForGroup = [this](const QString& initial) {
        bool ok = false;
        const auto name = QInputDialog::getText(this, tr("域分组"), tr("名称"),
            QLineEdit::Normal, initial, &ok).trimmed();
        if (!ok || name.isEmpty()) return QString();
        for (int i = 0; i < m_groups.size(); ++i)
            if (m_groups[i].toObject().value("name").toString() == name &&
                (initial.isEmpty() || i != m_list->currentRow())) {
                QMessageBox::information(this, tr("域分组"), tr("该名称已存在。"));
                return QString();
            }
        return name;
    };
    connect(create, &QPushButton::clicked, this, [this, nameForGroup] {
        const auto name = nameForGroup({});
        if (name.isEmpty()) return;
        QJsonArray members;
        const auto assigned = GeometryDomainSelectionGroups::byMember(m_groups);
        for (const auto& uuid : m_selected)
            if (m_objects.contains(uuid) && !assigned.contains(uuid)) members.append(uuid);
        m_groups.append(QJsonObject{{"uuid", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                   {"name", name}, {"members", members}});
        m_list->addItem(name);
        m_list->setCurrentRow(m_groups.size() - 1);
    });
    connect(rename, &QPushButton::clicked, this, [this, nameForGroup] {
        const int row = m_list->currentRow();
        if (row < 0) return;
        auto group = m_groups[row].toObject();
        const auto name = nameForGroup(group.value("name").toString());
        if (name.isEmpty()) return;
        group["name"] = name; m_groups[row] = group;
        m_list->currentItem()->setText(name);
        rebuildMembers();
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        const int row = m_list->currentRow();
        if (row < 0) return;
        m_groups.removeAt(row);
        delete m_list->takeItem(row);
        rebuildMembers();
    });
    connect(m_list, &QListWidget::currentRowChanged, this, [this] { rebuildMembers(); });
    connect(m_filter, &QLineEdit::textChanged, this, [this] { filterMembers(); });
    connect(m_members, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (column != 0) return;
        applyChecks(item->isSelected() ? m_members->selectedItems() : QList<QTreeWidgetItem*>{item},
                    item->checkState(0));
    });
    const auto setFiltered = [this](Qt::CheckState state) {
        QList<QTreeWidgetItem*> items;
        for (int i = 0; i < m_members->topLevelItemCount(); ++i) {
            auto* item = m_members->topLevelItem(i);
            if (!item->isHidden()) items.append(item);
        }
        applyChecks(items, state);
    };
    connect(check, &QPushButton::clicked, this, [setFiltered] { setFiltered(Qt::Checked); });
    connect(uncheck, &QPushButton::clicked, this, [setFiltered] { setFiltered(Qt::Unchecked); });
    m_list->setCurrentRow(m_groups.isEmpty() ? -1 : 0);
    rebuildMembers();
}

void GeometryDomainGroupsDialog::rebuildMembers()
{
    const QSignalBlocker blocker(m_members);
    m_members->clear();
    const int row = m_list->currentRow();
    const auto current = row >= 0 ? m_groups[row].toObject() : QJsonObject{};
    const auto byMember = GeometryDomainSelectionGroups::byMember(m_groups);
    auto objects = m_objects;
    auto order = m_objectOrder;
    for (auto it = byMember.cbegin(); it != byMember.cend(); ++it)
        if (!objects.contains(it.key())) {
            objects.insert(it.key(), tr("已删除对象：%1").arg(it.key()));
            order.append(it.key());
        }
    for (const auto& uuid : order) {
        auto* item = new QTreeWidgetItem(m_members);
        item->setText(0, objects.value(uuid)); item->setText(1, QString::number(m_solidCounts.value(uuid)));
        item->setData(0, Qt::UserRole, uuid);
        const auto owner = byMember.value(uuid);
        item->setText(2, owner.value("name").toString());
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(0, !owner.isEmpty() && owner.value("uuid") == current.value("uuid")
            ? Qt::Checked : Qt::Unchecked);
        item->setDisabled(row < 0 || (!owner.isEmpty() && owner.value("uuid") != current.value("uuid")));
    }
    filterMembers();
    refreshHighlight();
}

void GeometryDomainGroupsDialog::setSolids(const QJsonArray& solids)
{
    if (m_solids == solids) return;
    m_solids = solids;
    m_objects.clear(); m_objectOrder.clear(); m_solidCounts.clear();
    for (const auto& value : solids) {
        const auto solid = value.toObject();
        const auto uuid = solid.value("geometry_uuid").toString();
        if (!m_objects.contains(uuid)) m_objectOrder.append(uuid);
        m_objects[uuid] = solid.value("name").toString();
        ++m_solidCounts[uuid];
    }
    rebuildMembers();
}

void GeometryDomainGroupsDialog::filterMembers()
{
    for (int i = 0; i < m_members->topLevelItemCount(); ++i) {
        auto* item = m_members->topLevelItem(i);
        item->setHidden(!item->text(0).contains(m_filter->text().trimmed(), Qt::CaseInsensitive));
    }
}

void GeometryDomainGroupsDialog::applyChecks(const QList<QTreeWidgetItem*>& items, Qt::CheckState state)
{
    const int row = m_list->currentRow();
    if (row < 0) return;
    const QSignalBlocker blocker(m_members);
    for (auto* item : items) {
        if (item->isHidden() || item->isDisabled()) continue;
        item->setCheckState(0, state);
        item->setText(2, state == Qt::Checked ? m_list->currentItem()->text() : QString());
    }
    auto group = m_groups[row].toObject();
    QJsonArray members;
    for (int i = 0; i < m_members->topLevelItemCount(); ++i) {
        const auto* item = m_members->topLevelItem(i);
        if (item->checkState(0) == Qt::Checked)
            members.append(item->data(0, Qt::UserRole).toString());
    }
    group["members"] = members;
    m_groups[row] = group;
    refreshHighlight();
}

void GeometryDomainGroupsDialog::refreshHighlight()
{
    QStringList uuids;
    for (int i = 0; i < m_members->topLevelItemCount(); ++i) {
        const auto* item = m_members->topLevelItem(i);
        const auto uuid = item->data(0, Qt::UserRole).toString();
        if (item->checkState(0) == Qt::Checked && m_objects.contains(uuid)) uuids.append(uuid);
    }
    emit highlightObjects(uuids);
}
