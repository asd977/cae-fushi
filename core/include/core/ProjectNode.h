#ifndef PROJECTNODE_H
#define PROJECTNODE_H
#include <qmetatype.h>
#include <qobject.h>

#include <QStackedWidget>
#include <QTreeWidget>
#include <QPointer>

#include "BasePage.h"

class CORE_EXPORT ProjectNode : public QTreeWidgetItem
{
  public:
    ProjectNode(const QString& n, const QString& id = QUuid::createUuid().toString(),
                BasePage* p = nullptr);
    ~ProjectNode()
    {
    }

    enum DataRole
    {
        RoleUuid = Qt::UserRole + 100,
        RoleModule = Qt::UserRole + 101, // group
        RoleKind = Qt::UserRole + 102,   // kind
        RoleDimmed = Qt::UserRole + 103, // 几何节点显示/灰置状态
        RoleCustomTitle = Qt::UserRole + 104
    };

    /**
     * @brief 添加或移动子节点，以 Qt 树结构为准
     */
    void addChild(ProjectNode* child);
    /**
     * @brief 移除当前节点的子节点
     * @child 子节点指针
     */
    bool removeChild(ProjectNode* child);
    /**
     * @brief 获取所有的子节点
     */
    QList<ProjectNode*> getChildren() const;

    /**
     * @brief 获取节点名称
     */
    QString getName() const
    {
        return name;
    }
    /**
     * @brief 获取uuid
     */
    QString getUuid() const
    {
        return data(0, RoleUuid).toString();
    }
    /**
     * @brief 获取节点页面
     */
    BasePage* getPage() const
    {
        return page.data();
    }
    /**
     * @brief 获取节点页面
     */
    void setPage(BasePage* basePage);

    /**
     * @brief 设置节点名称
     */
    void setName(const QString& _name)
    {
        name = _name;
    };

  private:
    QString name;
    QPointer<BasePage> page;
};

Q_DECLARE_METATYPE(ProjectNode*)

#endif // PROJECTNODE_H
