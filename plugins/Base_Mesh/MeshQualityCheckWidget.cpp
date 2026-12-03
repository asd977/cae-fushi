#include "MeshQualityCheckWidget.h"
#include "ui_MeshQualityCheckWidget.h"
#include "core/MeshQualityWorker.h"
#include "core/MeshWorkerBase.h"
#include <QMessageBox>
#include <QTableWidgetItem>
#include <QHeaderView>
#include <ServiceRegistry.h>
#include <services/MeshModuleControllerService.h>
#include <services/PreProcessingService.h>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>
#include <vtkUnsignedCharArray.h>
#include <vtkCellType.h>
#include <QLabel>
#include <QLocale>
#include <QMap>
#include "MeshInspectionDialog.h"
#include "MeshQualityChart.h"
#include <QDialog>
#include <QScrollArea>
#include <QCheckBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QPushButton>
#include <QSaveFile>
#include <PublicConstants.h>
#include <PublicVariables.h>

namespace {
bool meshIsStale()
{
    auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    auto* object = dynamic_cast<QObject*>(mesh);
    bool stale = false;
    if (object) QMetaObject::invokeMethod(object, "meshResultStale", Qt::DirectConnection, Q_RETURN_ARG(bool, stale));
    return stale;
}
}


MeshQualityCheckWidget::MeshQualityCheckWidget(QWidget* parent) :
	BasePage("MeshQualityCheckWidget"), ui(new Ui::MeshQualityCheckWidget)
{
	ui->setupUi(this);
	qRegisterMetaType<MetricResults>("MetricResults");
	initTable();
    auto* tools=new QWidget(this);auto* row=new QGridLayout(tools);row->setContentsMargins(0,0,0,0);
    row->setHorizontalSpacing(6);row->setVerticalSpacing(6);
    auto* exportButton=new QPushButton(QStringLiteral("导出质量报告…"),tools);
    auto* chartButton=new QPushButton(QStringLiteral("统计图…"),tools);
    auto* locate=new QPushButton(QStringLiteral("定位选中指标的问题"),tools);
    auto* clear=new QPushButton(QStringLiteral("清除定位"),tools);
    auto* inspect=new QPushButton(QStringLiteral("节点/单元查询…"),tools);
    m_isolate=new QCheckBox(QStringLiteral("仅显示问题单元"),tools);
    auto* toolLayout=new QVBoxLayout;toolLayout->setContentsMargins(0,0,0,0);
    row->addWidget(exportButton,0,0);row->addWidget(chartButton,0,1);
    row->addWidget(inspect,1,0,1,2);
    row->setColumnStretch(0,1);row->setColumnStretch(1,1);
    auto* second=new QHBoxLayout;second->addWidget(locate);second->addWidget(clear);second->addStretch();
    toolLayout->addWidget(tools);toolLayout->addLayout(second);toolLayout->addWidget(m_isolate);
    ui->verticalLayout->insertLayout(1,toolLayout);
    ui->tableWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(exportButton,&QPushButton::clicked,this,&MeshQualityCheckWidget::exportReport);
    connect(chartButton,&QPushButton::clicked,this,[this]{
        if(!resultsCurrent()){QMessageBox::information(this,QStringLiteral("质量统计"),QStringLiteral("请先对当前网格完成质量检查。"));return;}
        auto* dialog=new QDialog(this);dialog->setAttribute(Qt::WA_DeleteOnClose);dialog->setWindowTitle(QStringLiteral("网格质量统计"));dialog->resize(800,620);auto* layout=new QVBoxLayout(dialog);
        auto* scroll=new QScrollArea(dialog);auto* chart=new MeshQualityChart(m_results,scroll);scroll->setWidgetResizable(true);scroll->setWidget(chart);layout->addWidget(scroll);
        chart->selectMetric=[this](int row){ui->tableWidget->selectRow(row);ui->tableWidget->scrollToItem(ui->tableWidget->item(row,0));};dialog->show();
    });
    connect(locate,&QPushButton::clicked,this,&MeshQualityCheckWidget::locateProblems);
    connect(clear,&QPushButton::clicked,this,[this]{m_overlay.clear();});
    connect(ui->tableWidget,&QTableWidget::cellDoubleClicked,this,[this](int,int){locateProblems();});
    connect(inspect,&QPushButton::clicked,this,[this]{
        if(!m_inspector){m_inspector=new MeshInspectionDialog(this);m_inspector->setAttribute(Qt::WA_DeleteOnClose);}
        m_inspector->show();m_inspector->raise();m_inspector->activateWindow();
    });
    m_meshCountSummary = new QLabel(this);
    m_meshCountSummary->setObjectName(QStringLiteral("meshCountSummary"));
    m_meshCountSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_meshCountSummary->setWordWrap(true);
    m_meshCountSummary->hide();
    ui->verticalLayout->insertWidget(1, m_meshCountSummary);
    m_cadComparisonSummary = new QLabel(this);
    m_cadComparisonSummary->setObjectName(QStringLiteral("meshCadComparisonSummary"));
    m_cadComparisonSummary->setWordWrap(true);
    m_cadComparisonSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_cadComparisonSummary->hide();
    ui->verticalLayout->insertWidget(2, m_cadComparisonSummary);
}

MeshQualityCheckWidget::~MeshQualityCheckWidget()
{
	if (m_thread)
	{
		m_thread->quit();
		m_thread->wait();
		delete m_thread;
		m_thread = nullptr;
	}
	delete ui;
}

void MeshQualityCheckWidget::beforeLoad()
{
    ui->btnCheck->setEnabled(!meshIsStale());
    m_meshCountSummary->clear();
    m_meshCountSummary->hide();
    m_cadComparisonSummary->hide();
}

void MeshQualityCheckWidget::on_btnMeshCount_clicked()
{
    auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    vtkSmartPointer<vtkUnstructuredGrid> grid = mesh ? mesh->getVtkUnstructuredGrid() : nullptr;
    if (!grid || grid->GetNumberOfCells()==0) {
        m_meshCountSummary->setText(QStringLiteral("当前没有网格。"));
        m_meshCountSummary->show();
        return;
    }
    // Count the compact VTK type array; no cell objects, copy, mesher or quality worker.
    QMap<int, qlonglong> counts;
    auto* types = grid->GetCellTypesArray();
    if (types && types->GetNumberOfValues()==grid->GetNumberOfCells()) {
        const auto* values=types->GetPointer(0);
        for(vtkIdType i=0;i<grid->GetNumberOfCells();++i) ++counts[values[i]];
    }
    const QMap<int, QString> names{{VTK_TETRA,QStringLiteral("四面体")},
        {VTK_HEXAHEDRON,QStringLiteral("六面体")},{VTK_WEDGE,QStringLiteral("三棱柱")},
        {VTK_PYRAMID,QStringLiteral("金字塔")},{VTK_TRIANGLE,QStringLiteral("三角形")},
        {VTK_QUAD,QStringLiteral("四边形")},{VTK_LINE,QStringLiteral("线段")},
        {VTK_VERTEX,QStringLiteral("顶点单元")},{VTK_POLYHEDRON,QStringLiteral("多面体")}};
    const QLocale locale;
    QStringList lines{QStringLiteral("节点数：%1").arg(locale.toString(qlonglong(grid->GetNumberOfPoints()))),
        QStringLiteral("单元数：%1").arg(locale.toString(qlonglong(grid->GetNumberOfCells())))};
    QVariantMap detail;
    for(auto it=counts.cbegin();it!=counts.cend();++it) {
        lines.append(QStringLiteral("%1：%2").arg(names.value(it.key(),QStringLiteral("类型 %1").arg(it.key())),locale.toString(it.value())));
        detail[QString::number(it.key())]=it.value();
    }
    m_meshCountSummary->setProperty("nodeCount",qlonglong(grid->GetNumberOfPoints()));
    m_meshCountSummary->setProperty("cellCount",qlonglong(grid->GetNumberOfCells()));
    m_meshCountSummary->setProperty("cellTypeCounts",detail);
    m_meshCountSummary->setText(lines.join(QLatin1Char('\n')));
    m_meshCountSummary->show();
}

void MeshQualityCheckWidget::beforeUnload()
{
    m_overlay.clear();
    if(m_inspector)m_inspector->close();
}

void MeshQualityCheckWidget::initTable()
{
	ui->tableWidget->clear();
	ui->tableWidget->setRowCount(0);
	ui->tableWidget->setColumnCount(headers.size());
	ui->tableWidget->setHorizontalHeaderLabels(headers);

	ui->tableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	ui->tableWidget->verticalHeader()->setVisible(false); // 隐藏行号表头
	ui->tableWidget->setEditTriggers(QAbstractItemView::NoEditTriggers); // 单元格数据不可编辑
}

void MeshQualityCheckWidget::onCheck()
{
	if (m_thread && m_thread->isRunning())
	{
		emit logMessage(QStringLiteral("[WARN]当前页面已有网格任务正在执行。"));
		return;
	}

	auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>();
	vtkUnstructuredGrid* currentGrid = meshService ? meshService->getVtkUnstructuredGrid() : nullptr;
	if (!currentGrid || currentGrid->GetNumberOfCells() <= 0)
	{
		QMessageBox::warning(this, QStringLiteral("质量检查"), QStringLiteral("当前没有可检查的网格，请先生成或导入网格。"));
		return;
	}

    if (meshIsStale()) {
        QMessageBox::warning(this, QStringLiteral("质量检查"), QStringLiteral("网格设置已修改，请重新生成后再检查质量。"));
        return;
    }

	// Worker runs on another thread. Freeze the current user-visible grid so an
	// edit/import operation cannot change the data halfway through quality checks.
	auto snapshot = vtkSmartPointer<vtkUnstructuredGrid>::New();
	snapshot->DeepCopy(currentGrid);
    m_overlay.clear();m_results.clear();
    m_checkedSource=currentGrid;m_checkedMTime=currentGrid->GetMTime();m_checkedAt=QDateTime::currentDateTime();

	m_thread = new QThread(this);
	auto* worker = new MeshQualityWorker(snapshot);
	worker->moveToThread(m_thread);
	emit sigLoadingStart("正在检查网格质量...");

	connect(m_thread, &QThread::started, worker, &MeshQualityWorker::runCheck);
	connect(worker, &MeshQualityWorker::log, this, [this](const QString& s) { emit logMessage(s); });

	connect(worker, &MeshQualityWorker::checkFinished, this, [this](bool success, const QString& summaryReport, const MetricResults& ret) {
		if (m_thread)
		{
			m_thread->quit();
		}

		// 显示结果
		renderCheckResults(ret);
        // Only display CAD comparison after an explicit check and only when
        // current project geometry exists. Imported meshes without CAD don't
        // have a physically meaningful geometric reference.
        m_cadComparisonSummary->hide();
        auto* cad = ServiceRegistry::instance().getService<PreProcessingService>();
        auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
        auto* meshObject = dynamic_cast<QObject*>(mesh);
        if (success && cad && !cad->listEntityIds(3).isEmpty() && meshObject) {
            QVariantMap audit;
            if (QMetaObject::invokeMethod(meshObject, "cadVolumeAudit", Qt::DirectConnection,
                                          Q_RETURN_ARG(QVariantMap, audit)) && !audit.isEmpty()) {
                bool percentOk = false;
                const double percent = audit.value(QStringLiteral("worst_percent")).toDouble(&percentOk);
                if (percentOk && percent >= 0.0) {
                    m_cadComparisonSummary->setText(
                        QStringLiteral("几何对照（最大体积差异）：%1%  ·  分块体 %2。该值来自当前网格生成时的几何对照，仅供质量检查参考。")
                        .arg(QString::number(percent, 'f', 2))
                        .arg(audit.value(QStringLiteral("worst_partition_solid")).toInt()));
                    m_cadComparisonSummary->show();
                }
            }
        }
		if (!success)
		{
			emit logMessage(QStringLiteral("[质量检查] ") + summaryReport);
			if (ret.empty())
				QMessageBox::critical(this, "质量检查", "质量检查未能完成。详细信息可在输出窗口查看。");
			else
				QMessageBox::warning(this, "质量检查", "部分网格单元暂时无法完成质量检查。已显示可用结果，详细信息可在输出窗口查看。");
		}

		// 恢复按钮状态
		ui->btnCheck->setEnabled(true);
		emit sigLoadingStop(success, summaryReport);
		});

	connect(m_thread, &QThread::finished, worker, &QObject::deleteLater);
	QThread* const finishedThread = m_thread;
	connect(finishedThread, &QThread::finished, this, [this, finishedThread]() {
		if (m_thread == finishedThread)
			m_thread = nullptr;
		finishedThread->deleteLater();
	});
	ui->btnCheck->setEnabled(false);
	m_thread->start();
}

void MeshQualityCheckWidget::on_btnCheck_clicked()
{
	if (m_thread && m_thread->isRunning())
	{
		QMessageBox::information(this, "质量检查", "质量检查正在进行，请稍候。");
		return;
	}
	onCheck();
}

void MeshQualityCheckWidget::renderCheckResults(const std::vector<MetricResult>& results)
{
    m_results=results;
	ui->tableWidget->clearContents();
	ui->tableWidget->setRowCount(results.size());

	for (int row = 0; row < results.size(); ++row)
	{
		const auto& res = results[row];

		ui->tableWidget->setItem(row, 0, new QTableWidgetItem(QString::number(row + 1)));
		ui->tableWidget->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(res.name)));
		ui->tableWidget->setItem(row, 2, new QTableWidgetItem(res.minVal > 1e20 ? "-" : QString::number(res.minVal, 'g', 4)));
		ui->tableWidget->setItem(row, 3, new QTableWidgetItem(res.maxVal < -1e20 ? "-" : QString::number(res.maxVal, 'g', 4)));
		ui->tableWidget->setItem(row, 4, new QTableWidgetItem(res.minVal > 1e20 ? "-" : QString::number(res.avgVal, 'g', 4)));
		ui->tableWidget->setItem(row, 5, new QTableWidgetItem(QString::fromStdString(res.standard)));
		ui->tableWidget->setItem(row, 6, new QTableWidgetItem(QString::number(res.failedCount)));

		QTableWidgetItem* statusItem = new QTableWidgetItem(res.isPassed ? "合格" : "不合格");
		if (res.isPassed)
		{
			statusItem->setBackground(QBrush(QColor(210, 245, 210))); // 浅绿色背景
			statusItem->setForeground(QBrush(QColor(0, 100, 0)));
		}
		else
		{
			statusItem->setBackground(QBrush(QColor(255, 210, 210))); // 浅红色背景
			statusItem->setForeground(QBrush(QColor(150, 0, 0)));
		}
		ui->tableWidget->setItem(row, 7, statusItem);

		// 遍历本行所有列，统一tooltip
		int colCnt = ui->tableWidget->columnCount();
		for (int col = 0; col < colCnt; ++col)
		{
			QTableWidgetItem* cell = ui->tableWidget->item(row, col);
			if (cell)
			{
				cell->setToolTip(QString::fromStdString(res.name + " - " + res.description));
			}
		}
	}
}

bool MeshQualityCheckWidget::resultsCurrent() const
{
    auto* service=ServiceRegistry::instance().getService<MeshModuleControllerService>();
    return !m_results.empty() && !meshIsStale() && service && m_checkedSource
        && service->getVtkUnstructuredGrid().GetPointer()==m_checkedSource.GetPointer()
        && m_checkedSource->GetMTime()==m_checkedMTime;
}
void MeshQualityCheckWidget::exportReport()
{
    if(!resultsCurrent()){QMessageBox::information(this,QStringLiteral("质量报告"),QStringLiteral("请先对当前网格完成质量检查。"));return;}
    const QString path=QFileDialog::getSaveFileName(this,QStringLiteral("导出质量报告"),QStringLiteral("网格质量报告.csv"),QStringLiteral("CSV 文件 (*.csv)"));
    if(path.isEmpty())return;
    auto quote=[](QString value){value.replace('"',QStringLiteral("\"\""));return QStringLiteral("\"%1\"").arg(value);};
    QString csv=QStringLiteral("\uFEFF工程,检查时间,节点数,单元数,指标,最小值,最大值,平均值,标准,不合格数,状态,问题单元VTK编号,问题节点VTK编号\r\n");
    const QString project=PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    for(const auto& result:m_results){
        QStringList cells,points;for(auto id:result.failedCellIds)cells<<QString::number(qulonglong(id));for(auto id:result.failedPointIds)points<<QString::number(qulonglong(id));
        QStringList values{project,m_checkedAt.toString(Qt::ISODate),QString::number(m_checkedSource->GetNumberOfPoints()),QString::number(m_checkedSource->GetNumberOfCells()),QString::fromStdString(result.name),
            result.minVal>1e20?QString():QString::number(result.minVal,'g',16),result.maxVal<-1e20?QString():QString::number(result.maxVal,'g',16),result.minVal>1e20?QString():QString::number(result.avgVal,'g',16),QString::fromStdString(result.standard),QString::number(qulonglong(result.failedCount)),result.isPassed?QStringLiteral("合格"):QStringLiteral("不合格"),cells.join(' '),points.join(' ')};
        for(auto& value:values)value=quote(value);csv+=values.join(',')+QStringLiteral("\r\n");
    }
    QSaveFile file(path);const auto bytes=csv.toUtf8();
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())QMessageBox::warning(this,QStringLiteral("导出失败"),file.errorString());
}
void MeshQualityCheckWidget::locateProblems()
{
    if(!resultsCurrent()){QMessageBox::information(this,QStringLiteral("问题定位"),QStringLiteral("当前质量结果已失效，请重新检查网格。"));return;}
    const int row=ui->tableWidget->currentRow();if(row<0 || row>=int(m_results.size()))return;
    const auto& result=m_results[row];
    if(!m_overlay.show(m_checkedSource,result.failedCellIds,result.failedPointIds,m_isolate->isChecked()))
        QMessageBox::information(this,QStringLiteral("问题定位"),result.failedCount?QStringLiteral("该整体拓扑指标尚未返回可定位的局部对象编号。"):QStringLiteral("该指标没有不合格对象。"));
}

