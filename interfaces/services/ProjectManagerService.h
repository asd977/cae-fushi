#pragma once

class QString;
class ProjectNode;
class BasePage;
struct ProjectManagerService
{
    virtual ~ProjectManagerService()
    {
    }

    virtual void addTreeItem(ProjectNode* node) = 0;
    virtual void setCurrentItem(ProjectNode* node) = 0;
    virtual ProjectNode* findNodeByUuid(const QString& uuid) = 0;
    virtual void setNodeDimmed(const QString& uuid, bool dimmed) = 0;

    /**
     * @brief 将指定设置页直接显示到右侧“设置”面板（不创建树节点）
     */
    virtual void showSettingPage(BasePage* page) = 0;

    // 加载动画显示与隐藏
    virtual void startLoadingTip(const QString& text) = 0;
    virtual void stopLoadingTip(bool success, const QString& text) = 0;
};
