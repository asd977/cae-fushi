#ifndef DASHBOARDPAGE_H
#define DASHBOARDPAGE_H

#include <QWidget>

class QAction;
class QFormLayout;
class QGridLayout;
class QGroupBox;
class QLabel;
class QComboBox;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QToolButton;
class ProjectNode;

/**
 * @brief 无参数页节点的通用管理页。
 *
 * 页面由 ProjectTreeWidget 持有，不挂到 ProjectNode::BasePage。这样几何根和
 * STEP 装配分组仍然只是结构节点，不会被几何序列化逻辑误判为几何叶节点。
 */
class DashboardPage final : public QWidget
{
    Q_OBJECT

  public:
    explicit DashboardPage(QWidget* parent = nullptr);

    void setNode(ProjectNode* node);
    void scheduleRefresh();
    ProjectNode* node() const
    {
        return m_node;
    }

  private:
    void refreshPage();
    void rebuildActions();
    void rebuildChildren();
    void clearActionButtons();
    void appendMenuActions(QMenu* menu, const QString& prefix = QString());
    void appendActionButton(QAction* action, const QString& text);
    void appendLocalAction(const QString& text, const QString& eventName);
    void applyChildFilter(const QString& text);
    QString resolveNodeModule() const;
    QString nodeTypeText() const;
    QString nodeDescription() const;

    ProjectNode* m_node = nullptr;
    QLabel* m_titleLabel = nullptr;
    QLabel* m_descriptionLabel = nullptr;
    QLabel* m_typeValueLabel = nullptr;
    QLabel* m_moduleValueLabel = nullptr;
    QLabel* m_childCountValueLabel = nullptr;
    QLabel* m_identifierCaptionLabel = nullptr;
    QLabel* m_identifierValueLabel = nullptr;
    QGroupBox* m_infoGroup = nullptr;
    QGroupBox* m_unitsGroup = nullptr;
    QComboBox* m_unitChoice = nullptr;
    QToolButton* m_detailsToggle = nullptr;
    QGroupBox* m_actionsGroup = nullptr;
    QGridLayout* m_actionsLayout = nullptr;
    QMenu* m_actionMenu = nullptr;
    QGroupBox* m_childrenGroup = nullptr;
    QLineEdit* m_childFilterEdit = nullptr;
    QListWidget* m_childrenList = nullptr;
    QLabel* m_placeholderLabel = nullptr;
    bool m_refreshPending = false;
};

#endif // DASHBOARDPAGE_H
