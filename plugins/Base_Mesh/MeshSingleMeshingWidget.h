#pragma once
#include <BasePage.h>
#include <QWidget>
#include <QThread>
#include "core/MeshWorkerBase.h"
#include "MeshSingleWorker.h"


namespace Ui
{
	class MeshSingleMeshingWidget;
}

class MeshSingleMeshingWidget : public BasePage
{
	Q_OBJECT

public:
	explicit MeshSingleMeshingWidget(QWidget* parent = nullptr);
	~MeshSingleMeshingWidget();

	void beforeLoad();
	void beforeUnload();
	void setMeshTaskIdentity(const QString& kind, const QString& uuid, const QString& displayName);
	void setPreviewOnly(bool on) { m_previewOnly = on; }

public slots:
	void generateMesh();

signals:
	void meshGenerated(const QString& mshPath, const QString& vtkPath, const QString& nasPath);
	void logMessage(const QString& msg);
	/**
	 * @brief 开始加载信号
	 */
	void sigLoadingStart(const QString& tipText);
	/**
	 * @brief 结束加载信号
	 */
	void sigLoadingStop(bool success, const QString& msg);

private slots:
	void onGenerate();

	void on_btnAppendEntity_clicked();
	void on_editVolumeIds_textChanged(const QString& text);
	void on_generateButton_clicked();

private:
	void clearHighlight();
	bool validateInput(QString& err, QSet<int>& currentIds) const;
	void rebuildVolumeCandidates();
	void notifyMeshPlanChanged(const QString& reason);
	void initCombos();
	Params collectParams() const;

private:
	Ui::MeshSingleMeshingWidget* ui;
	QStringList m_entityIds;
	MeshCacheMap m_persistentMeshCache;
	QThread* m_thread = nullptr;
	QString m_meshTaskKind;
	QString m_meshTaskUuid;
	QString m_meshTaskName;
	bool m_previewOnly = false;
};
