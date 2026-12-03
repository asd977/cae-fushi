#pragma once
#include <QWidget>
#include <BasePage.h>
#include <QThread>
#include "MeshQualityAll.h"
#include "MeshInspectionOverlay.h"
#include <QDateTime>
#include <QPointer>
#include <vtkSmartPointer.h>
class vtkUnstructuredGrid;
class QCheckBox;
class QDialog;


namespace Ui
{
	class MeshQualityCheckWidget;
}
class QLabel;

class MeshQualityCheckWidget : public BasePage
{
	Q_OBJECT

public:
	MeshQualityCheckWidget(QWidget* parent = nullptr);
	~MeshQualityCheckWidget();

	void beforeLoad();
	void beforeUnload();

signals:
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
	void onCheck();
	void on_btnCheck_clicked();
    void on_btnMeshCount_clicked();

private:
	void initTable();
	void renderCheckResults(const std::vector<MetricResult>& results);
    bool resultsCurrent() const;
    void exportReport();
    void locateProblems();

private:
	Ui::MeshQualityCheckWidget* ui;
	QThread* m_thread = nullptr;
    QLabel* m_meshCountSummary = nullptr;
    QLabel* m_cadComparisonSummary = nullptr;
    MetricResults m_results;
    vtkSmartPointer<vtkUnstructuredGrid> m_checkedSource;
    unsigned long m_checkedMTime=0;
    QDateTime m_checkedAt;
    QCheckBox* m_isolate = nullptr;
    QPointer<QDialog> m_inspector;
    MeshInspectionOverlay m_overlay{QStringLiteral("mesh.inspection.quality")};

	const QStringList headers = {
		"序号",
		"检查项",
		"最小值",
		"最大值",
		"平均值",
		"判断标准",
		"不合格项数",
		"状态" };
};
