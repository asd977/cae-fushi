#include "ProjectNode.h"

#include <qdebug.h>

ProjectNode::ProjectNode(const QString& n, const QString& id, BasePage* p)
    : name(n)
{
    setText(0, n);
    setData(0, RoleUuid, id.isEmpty() ? QUuid::createUuid().toString() : id);
    setPage(p);
}

void ProjectNode::addChild(ProjectNode* child)
{
    if (!child || child->parent() == this) return;
    // Reject cycles before detaching anything from its current parent.
    for (auto* ancestor = static_cast<QTreeWidgetItem*>(this); ancestor; ancestor = ancestor->parent())
        if (ancestor == child) return;
    if (auto* previous = child->parent())
        previous->takeChild(previous->indexOfChild(child));
    else if (auto* tree = child->treeWidget())
        tree->takeTopLevelItem(tree->indexOfTopLevelItem(child));
    QTreeWidgetItem::addChild(child);
}

bool ProjectNode::removeChild(ProjectNode* child)
{
    if (!child || child->parent() != this)
    {
        return false;
    }
    QTreeWidgetItem::removeChild(child);
    return true;
}

QList<ProjectNode*> ProjectNode::getChildren() const
{
    // Qt's actual hierarchy is authoritative, including insertChild/takeChild
    // used by ordered mesh nodes and imported geometry groups. Return a snapshot
    // so deleting/reparenting children while iterating cannot invalidate it.
    QList<ProjectNode*> result;
    result.reserve(childCount());
    for (int i = 0; i < childCount(); ++i)
        if (auto* item = dynamic_cast<ProjectNode*>(child(i))) result.append(item);
    return result;
}

void ProjectNode::setPage(BasePage* basePage)
{
    page = basePage;
    if (basePage) basePage->m_uuid = getUuid();
}
