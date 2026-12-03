#ifndef PROJECTMANAGER_H
#define PROJECTMANAGER_H

#include <EventManager.h>
#include <PublicConstants.h>
#include <ServiceRegistry.h>
#include <services/OutputService.h>
#include <services/ProjectManagerService.h>
#include <services/UiFrameService.h>

#include <QCoreApplication>
#include <QDir>
#include <QObject>
#include <QVariantMap>
#include <QStringList>
#include <QMap>
#include <QElapsedTimer>

#include "ProjectTreeWidget.h"
#include "SettingWidget.h"
// #include <JlCompress.h>
#include <QFileDialog>
#include <QStatusBar>
#include <QMovie>

#include "ProjectSetupDialog.h"
#include "qsettings.h"

class ProjectManagerWidget;
class QTimer;
class QEvent;
class ProjectManager : public QObject, public ProjectManagerService
{
	Q_OBJECT
public:
	ProjectManager();
	~ProjectManager();
	/**
	 * @brief 是否有工程
	 */
	bool isHaveProject();
	void addTreeItem(ProjectNode* node);
	void setCurrentItem(ProjectNode* node) override;
	ProjectNode* findNodeByUuid(const QString& uuid) override;
	void setNodeDimmed(const QString& uuid, bool dimmed) override;
	void showSettingPage(BasePage* page) override;

	// 加载动画显示与隐藏
	void startLoadingTip(const QString& text) override;
	void stopLoadingTip(bool success, const QString& text) override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
	void newProject();
	void openProject(const QString& path = QString());
	void saveProject();
	void exportCurDatabase();
    void openProjectArchive();
	void exitProject();
	/**
	 * @brief 导入几何单击信号
	 */
	void onImportGeomAct();
	/**
	 * @brief 长方体单击信号
	 */
	void onCuboidGemoAct();
	/**
	 * @brief 球体单击信号
	 */
	void onSphereGemoAct();
	/**
	 * @brief 二维曲面网格单击信号
	 */
	void onCurvedSurfaceGridAct();
	/**
	 * @brief 三维实体网格单击信号
	 */
	void onEntityGridAct();

signals:
	/**
	 * @brief 开始加载信号
	 */
	void sigLoadingStart(const QString& tipText);
	/**
	 * @brief 结束加载信号
	 */
	void sigLoadingStop(bool success, const QString& msg);

private:
	/**
	 * @brief 链接ribbon框的信号
	 */
	void initRibbonActionConn();
    void configureAutosave();
    bool canChangeProject() const;
    bool saveBeforeProjectSwitch();
    void refreshOpenProjectTabs();
    void closeProjectTab(const QString& manifestPath);
    void unloadActiveProject();
    QStringList m_openProjectManifests;
    QMap<QString, QString> m_selectedNodeByProject;
    QTimer* m_autosaveTimer=nullptr;
    QElapsedTimer m_userActivity;
    // Auto-save should not interrupt typing, model selection or camera motion.
    static constexpr qint64 kAutosaveIdleMs = 12000;
    bool m_saveInProgress=false;
    bool m_lastSaveSucceeded=false;
    int m_backgroundOperations=0;
	/**
	 * @brief 移除文件夹
	 */
	bool removeDir(QString dirPath);
	/**
	 * @brief 创建工程的所有数据文件夹（新建工程）
	 */
	bool createProjectFilesFolder(const QString& projectPath, const QString& projectName,
		bool askOverwrite = true);
	// One project initializer shared by New Project and Open Case.
	bool createNewProjectAt(const QString& projectPath, const QString& projectName,
                           bool askOverwrite, QString* failureReason = nullptr);
	/**
	 * @brief 保存项目所有模块的数据到.smproj文件
	 * @param fileName .smproj名称
	 * @note 所有模块的保存放在此函数进行
	 */
	bool saveAllProModelData(const QString& fileName);

	bool writeProjectManifest() const;
	// Parse only. Opening a project commits these values after the previous
	// project's runtime has been completely released.
	bool readProjectManifest(const QString& manifestPath, QString* projectName,
		QVariantMap* globalValues, QString* errorMessage = nullptr) const;
	/**
	 * @brief 保存树节点信息
	 */
	void saveProjectTreeXml();
	/**
	 * @brief 得到项目保存的头路径 可用于别的模块保存大文件
	 */
	QString getProjectTempFolder() const
	{
		return m_projectTempFolder;
	};
	/**
	 * @brief 删除页面的响应函数
	 * @param uuid uuid
	 */
	void onDeletePageSig(const QString& uuid);

private:
	ProjectTreeWidget* m_projectTreeWidget;
	SettingWidget* m_settingWidget;
	UiFrameService* m_uiFrameService;
	OutputService* m_outputService = nullptr;
	QString m_projectName = "";       // 项目名称
	QString m_projectPath = "";       // 项目路径
	QString m_projectEnginePath = ""; // 项目工程路径
	QString m_projectTempFolder;      // 项目所有文件保存的路径

	ProjectNode* m_rootNode = nullptr;

	// 状态栏相关组件
	QLabel* m_loadingGifLabel = nullptr;    // GIF动画控件
	QLabel* m_loadingTextLabel = nullptr;    // 文字提示
	QMovie* m_loadingMovie = nullptr;       // GIF动图播放器
	QStatusBar* m_statusBar = nullptr;
};

#endif // PROJECTMANAGER_H
