#include "MeshModuleController.h"
#include "MeshSingleMeshingWidget.h"
#include "ui_MeshSingleMeshingWidget.h"

#include <QDir>
#include <QCoreApplication>
#include <QFileInfo>
#include <QMessageBox>
#include <QLabel>
#include <QMetaObject>
#include <algorithm>
#include <QFileDialog>
#include <QRegularExpressionValidator>
#include <QDesktopServices>

#include "services/MeshModuleControllerService.h"
#include "services/PreProcessingService.h"
#include "services/VisualWidgetService.h"
#include "core/ServiceRegistry.h"
#include "PublicConstants.h"
#include "PublicVariables.h"
#include "core/MeshSingleWorker.h"

#include <vtkUnstructuredGridReader.h>
#include <vtkUnstructuredGrid.h>
#include <vtkDataSetMapper.h>
#include <vtkActor.h>
#include <vtkProperty.h>


MeshSingleMeshingWidget::MeshSingleMeshingWidget(QWidget* parent)
	: BasePage("MeshSingleMeshingWidget"), ui(new Ui::MeshSingleMeshingWidget)
{
	ui->setupUi(this);
	auto* previewHint = new QLabel(tr("快速预览所选几何体的网格，用于检查几何和尺寸效果；不会替换当前正式网格。预览方法与正式网格方法可能不同。"), this);
	previewHint->setWordWrap(true);
	previewHint->setStyleSheet(QStringLiteral("color: palette(mid);"));
	ui->verticalLayout->insertWidget(1, previewHint);
	qRegisterMetaType<MeshCacheMap>("MeshCacheMap");
	initCombos();

	auto* entityCombo = qobject_cast<CustomComboBox*>(ui->cmbEntity);
	if (entityCombo)
	{
		connect(entityCombo, &CustomComboBox::itemHovered, this, [this](const int& row) {
			const int id = ui->cmbEntity->itemData(row).toInt();
			if (id <= 0)
			{
				clearHighlight();
				return;
			}
			if (auto* svc = ServiceRegistry::instance().getService<PreProcessingService>())
				svc->highlightEntities(3, QList<int>{id}, true);
			});

		connect(entityCombo, &CustomComboBox::dropdownClosed, this, [this]() {
			if (auto* svc = ServiceRegistry::instance().getService<PreProcessingService>())
				svc->clearEntityHoverHighlight();
			//onSelectionChanged();
			});
	}

	auto planChanged = [this]() { if (!m_previewOnly) notifyMeshPlanChanged(tr("区域网格预览设置已修改")); };
	connect(ui->cmbElemType, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [planChanged](int) { planChanged(); });
	connect(ui->cmbAlgo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [planChanged](int) { planChanged(); });
	connect(ui->dsMin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [planChanged](double) { planChanged(); });
	connect(ui->dsMax, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [planChanged](double) { planChanged(); });
	connect(ui->dsFactor, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [planChanged](double) { planChanged(); });
	connect(ui->spSmooth, QOverload<int>::of(&QSpinBox::valueChanged), this, [planChanged](int) { planChanged(); });
	connect(ui->dsTol, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [planChanged](double) { planChanged(); });
	connect(ui->chkFix, &QCheckBox::toggled, this, [planChanged](bool) { planChanged(); });
	connect(ui->chkConformal, &QCheckBox::toggled, this, [planChanged](bool) { planChanged(); });
	connect(ui->editVolumeIds, &QLineEdit::textChanged, this, [planChanged](const QString&) { planChanged(); });
}

void MeshSingleMeshingWidget::notifyMeshPlanChanged(const QString& reason)
{
	if (m_previewOnly || m_meshTaskUuid.isEmpty()) return;
	auto* svc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
	if (!svc) return;
	if (auto* obj = dynamic_cast<QObject*>(svc))
	{
		QMetaObject::invokeMethod(obj, "markMeshControlsChangedForPlan", Qt::DirectConnection,
			Q_ARG(QString, m_meshTaskUuid),
			Q_ARG(QString, reason.trimmed().isEmpty() ? tr("区域网格预览设置已修改") : reason));
	}
}

void MeshSingleMeshingWidget::setMeshTaskIdentity(const QString& kind, const QString& uuid, const QString& displayName)
{
    m_meshTaskKind = kind.trimmed();
    m_meshTaskUuid = uuid.trimmed();
    m_meshTaskName = displayName.trimmed();
    setProperty("meshTaskKind", m_meshTaskKind);
    setProperty("meshTaskUuid", m_meshTaskUuid);
}

void MeshSingleMeshingWidget::generateMesh()
{
    onGenerate();
}

MeshSingleMeshingWidget::~MeshSingleMeshingWidget()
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

void MeshSingleMeshingWidget::beforeLoad()
{
	rebuildVolumeCandidates();
}

void MeshSingleMeshingWidget::beforeUnload()
{
	clearHighlight();
}

void MeshSingleMeshingWidget::clearHighlight()
{
	if (auto* s = ServiceRegistry::instance().getService<PreProcessingService>())
	{
		s->clearEntityHighlight();
	}
}

void MeshSingleMeshingWidget::initCombos()
{
	ui->dsMin->setValue(0.5);
	ui->dsMax->setValue(5.0);
	ui->dsFactor->setValue(1.0);
	ui->dsMin->setToolTip(tr("限制自动细化时允许达到的最小网格尺寸。"));
	ui->dsMax->setToolTip(tr("控制所选几何体的目标网格尺寸。"));
	ui->dsFactor->setToolTip(tr("统一缩放当前网格尺寸。1.0 表示保持原设置。"));
	ui->spOrder->setValue(1);
	ui->spOrder->setVisible(false);
	ui->labelOrder->setVisible(false);
	ui->spSmooth->setValue(5);
	ui->dsTol->setValue(1e-4);
	ui->chkFix->setChecked(true);
	ui->chkFix->hide();
	ui->labelFix->hide();
	ui->chkConformal->setChecked(true);
	ui->chkConformal->setToolTip(tr("多个相邻几何体一起生成时，使共享界面的网格节点保持一致。通常建议开启。"));

	ui->cmbElemType->clear();
	ui->cmbElemType->addItem("四面体", 3);
	ui->cmbElemType->addItem("六面体主导", 4);
	ui->cmbElemType->setCurrentIndex(0);

	ui->cmbAlgo->clear();
	ui->cmbAlgo->addItem("Delaunay", 1);
	ui->cmbAlgo->addItem("Frontal", 4);
	ui->cmbAlgo->addItem("HXT（大模型）", 10);
	ui->cmbAlgo->setCurrentIndex(0);

	// 使用正则表达式限制输入
	// 允许数字、逗号和连字符（范围分隔符）
	QRegularExpression regex("^\\d+(-\\d+)?(,\\d+(-\\d+)?)*$"); //"^[0-9,\\-]*$"
	QRegularExpressionValidator* validator = new QRegularExpressionValidator(regex, this);
	ui->editVolumeIds->setValidator(validator);
}

void MeshSingleMeshingWidget::rebuildVolumeCandidates()
{
	ui->cmbEntity->clear();
	m_entityIds.clear();
	if (auto* svc = ServiceRegistry::instance().getService<PreProcessingService>())
	{
		m_entityIds = svc->listEntityIds(3);
	}

	for (const auto& id : m_entityIds)
	{
		ui->cmbEntity->addItem(tr("体 #%1").arg(id), id.toInt());
	}

	bool has = !m_entityIds.isEmpty();
	ui->cmbEntity->setEnabled(has);
}

void MeshSingleMeshingWidget::on_btnAppendEntity_clicked()
{
	int id = ui->cmbEntity->currentData().toInt();
	if (id <= 0) return;

	auto text = ui->editVolumeIds->text().trimmed();
	if (text.isEmpty())
	{
		ui->editVolumeIds->setText(QString::number(id));
	}
	else
	{
		QString err;
		QSet<int> currentIds;
		if (validateInput(err, currentIds))
		{
			if (!currentIds.contains(id))
			{
				ui->editVolumeIds->setText(text + "," + QString::number(id));
			}
			else
			{
				emit logMessage("[WARN]" + QString("[体 %1]已在当前选择中[%2]").arg(id).arg(text));
			}
		}
		else
		{
			emit logMessage("[WARN]" + err);;
		}
	}
}

bool MeshSingleMeshingWidget::validateInput(QString& err, QSet<int>& currentIds) const
{
	bool isSucc = false;
	auto text = ui->editVolumeIds->text().trimmed();
	if (text.isEmpty())
	{
		err = tr("请先选择至少一个几何体。");
		isSucc = false;
	}
	else
	{
		ui->editVolumeIds->setText(text);
		isSucc = MeshWorkerBase::parseEntityIds(text, currentIds, err);
	}

	if (isSucc)
	{
		for (int id : currentIds)
		{
			if (!m_entityIds.contains(QString::number(id)))
			{
				err = QString("所选几何体 %1 已不存在，请重新选择。").arg(QString::number(id));
				isSucc = false;
				break;
			}
		}
	}
	return isSucc;
}

void MeshSingleMeshingWidget::on_editVolumeIds_textChanged(const QString& text)
{
	
}

Params MeshSingleMeshingWidget::collectParams() const
{
	Params p;
	p.meshPlanUuid = m_meshTaskUuid;
	p.meshMode = MeshMode::SingleEntity;
	p.dimension = 3; // 所选区域预览当前只针对三维体
	p.elemType = ui->cmbElemType->currentData().toInt();
	p.lenMin = ui->dsMin->value();
	p.lenMax = ui->dsMax->value();
	p.sizeFactor = ui->dsFactor->value();
	p.elementOrder = 1; // OpenFOAM polyMesh固定为一阶拓扑
	p.algorithm = ui->cmbAlgo->currentData().toInt();
	p.smoothing = ui->spSmooth->value();
	p.fixShape = ui->chkFix->isChecked();
	p.tolerance = ui->dsTol->value();

	auto idSet = MeshWorkerBase::parseIdSet(ui->editVolumeIds->text().trimmed());
	p.singleUiIdList = QVector<int>(idSet.begin(), idSet.end());
	p.enableConformalMesh = ui->chkConformal->isChecked();
	return p;
}

void MeshSingleMeshingWidget::onGenerate()
{
	PreProcessingService* service = ServiceRegistry::instance().getService<PreProcessingService>();
	if (!service)
	{
		QMessageBox::warning(this, "局部网格预览", "当前无法读取几何模型，请确认几何已正常加载。");
		return;
	}
    Params p = collectParams();
    p.nativeCad = service->nativeCadSnapshot();
    p.inputStepPath.clear();
    emit logMessage(QStringLiteral("几何源：CAE 原生 OCC 拓扑"));
    PublicVariables::instance().set(PublicConstants::kMeshDimension, p.dimension, "mesh");

	if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
	{
		p.edgeRules = meshSvc->edgeControlRules();
		p.faceRules = meshSvc->faceControlRules();
		p.volumeRules = meshSvc->volumeControlRules();

		auto keepOwned = [this](const auto& rule)
		{
			// V8.8: planUuid is the authoritative owner. Legacy fields are only
			// used when loading older projects that have not been migrated yet.
			if (!m_meshTaskUuid.isEmpty() && !rule.planUuid.isEmpty())
				return rule.planUuid == m_meshTaskUuid;
			if (!m_meshTaskUuid.isEmpty() && !rule.ownerTaskUuid.isEmpty())
				return rule.ownerTaskUuid == m_meshTaskUuid;
			if (rule.ownerTaskKind.isEmpty())
				return m_meshTaskKind == QStringLiteral("MeshRoot");
			return rule.ownerTaskKind == m_meshTaskKind;
		};
		p.edgeRules.erase(std::remove_if(p.edgeRules.begin(), p.edgeRules.end(),
			[&](const EdgeControlRule& r) { return !keepOwned(r); }), p.edgeRules.end());
		p.faceRules.erase(std::remove_if(p.faceRules.begin(), p.faceRules.end(),
			[&](const FaceControlRule& r) { return !keepOwned(r); }), p.faceRules.end());
		p.volumeRules.erase(std::remove_if(p.volumeRules.begin(), p.volumeRules.end(),
			[&](const VolumeControlRule& r) { return !keepOwned(r); }), p.volumeRules.end());
		emit logMessage(QString("读取局部控制：边%1 面%2 体%3")
			.arg(p.edgeRules.size())
			.arg(p.faceRules.size())
			.arg(p.volumeRules.size()));
	}


	if (p.lenMin > p.lenMax)
	{
		QMessageBox::warning(this, "局部网格预览", "自适应尺寸下限不能大于自适应尺寸上限。");
		return;
	}
	if (!p.nativeCad || p.nativeCad->shape.IsNull())
	{
		QMessageBox::warning(this, "局部网格预览", "无法准备几何数据，请确认模型已正确生成。");
		return;
	}
	if (!QDir().mkpath(MeshWorkerBase::tempDirPath()))
	{
		QMessageBox::warning(this, "局部网格预览",
			"无法准备网格计算目录，请检查磁盘空间和目录权限。详细信息可在输出窗口查看。");
		emit logMessage("[ERROR]无法创建网格计算临时目录：" + MeshWorkerBase::tempDirPath());
		return;
	}
	emit logMessage("准备临时目录：" + MeshWorkerBase::tempDirPath());

	if (m_thread && m_thread->isRunning())
	{
		emit logMessage(QStringLiteral("[提示] 当前正在生成网格，请稍候。"));
		return;
	}

    QSet<int> selectedVolumes(p.singleUiIdList.begin(), p.singleUiIdList.end());
    if (!m_previewOnly) for (const auto& item : m_persistentMeshCache) selectedVolumes.insert(item.first);
    QJsonArray solids;
    for (const auto& value : service->entityBindings(3))
        if (selectedVolumes.contains(value.toObject().value("id").toInt())) solids.append(value);
    const QJsonObject geometryBindings{{"solids", solids}, {"faces", service->entityBindings(2)}};

	m_thread = new QThread(this);
	auto* worker = new MeshSingleWorker(p);
	const QString runDir = m_previewOnly
		? QDir(MeshWorkerBase::tempDirPath()).filePath(QStringLiteral("localTrial"))
		: MeshWorkerBase::tempDirPath();
	QDir().mkpath(runDir);
	worker->m_tempDirPath = runDir;
	worker->m_tempStepPath = QDir(runDir).filePath(QStringLiteral("model.step"));
	worker->m_tempMshPath = QDir(runDir).filePath(QStringLiteral("mesh.msh"));
	worker->m_tempVtkPath = QDir(runDir).filePath(QStringLiteral("mesh.vtk"));
	worker->m_tempNasPath = QDir(runDir).filePath(QStringLiteral("mesh.nas"));
	worker->moveToThread(m_thread);
	// A local trial always represents the current selection only. Do not carry
	// bodies from an earlier trial into the next preview.
	worker->setHistoryCache(m_previewOnly ? MeshCacheMap{} : m_persistentMeshCache);
	emit sigLoadingStart("正在生成网格预览...");

	connect(m_thread, &QThread::started, worker, &MeshSingleWorker::run);
	connect(worker, &MeshSingleWorker::log, this, [this](const QString& s) { emit logMessage(s); });

	connect(worker, &MeshSingleWorker::finishedOKWithCache, this, [this, geometryBindings](const QString& msh, const QString& vtk, const QString& nas, MeshCacheMap updatedCache) {
		Q_UNUSED(msh);
		Q_UNUSED(nas);
		MeshModuleControllerService* service = ServiceRegistry::instance().getService<MeshModuleControllerService>();
		bool shown = true;
		if (service)
		{
			if (m_previewOnly)
			{
				if (auto* obj = dynamic_cast<QObject*>(service))
					shown = QMetaObject::invokeMethod(obj, "showLocalTrialMesh", Qt::DirectConnection, Q_ARG(QString, vtk));
			}
			else
			{
				if (auto* obj = dynamic_cast<QObject*>(service))
					QMetaObject::invokeMethod(obj, "prepareMeshResultForPlan", Qt::DirectConnection, Q_ARG(QString, m_meshTaskUuid));
				QString err;
				shown = service->importCurrentGmshMesh(&err);
                if (shown) if (auto* controller = dynamic_cast<MeshModuleController*>(service)) controller->setGeneratedGeometryBindings(geometryBindings);
				if (!shown) emit logMessage(QString("[ERROR]网格显示失败：%1").arg(err));
			}
		}
		if (!shown)
			QMessageBox::warning(this, tr("局部网格预览"), tr("网格已生成，但暂时无法显示。请查看输出窗口中的详细信息。"));

		if (m_thread) m_thread->quit();
		if (!m_previewOnly) m_persistentMeshCache = updatedCache;
		ui->generateButton->setEnabled(true);
		emit sigLoadingStop(true, tr("网格预览完成"));
		});
	connect(worker, &MeshSingleWorker::finishedFail, this, [this](const QString& err) {
		emit logMessage("[ERROR]网格预览失败：" + err);
		QMessageBox::critical(this, "局部网格预览",
			"网格生成失败。请检查所选几何体、网格尺寸和算法设置。详细信息可在输出窗口查看。");
		if (m_thread)
		{
			m_thread->quit();
		}

		// 恢复按钮状态
		ui->generateButton->setEnabled(true);
		emit sigLoadingStop(false, "网格预览失败");
		});

	connect(m_thread, &QThread::finished, worker, &QObject::deleteLater);
	QThread* const finishedThread = m_thread;
	connect(finishedThread, &QThread::finished, this, [this, finishedThread]() {
		if (m_thread == finishedThread)
			m_thread = nullptr;
		finishedThread->deleteLater();
	});
	ui->generateButton->setEnabled(false);
	m_thread->start();
}

void MeshSingleMeshingWidget::on_generateButton_clicked()
{
	QString err;
	QSet<int> currentIds;
	if (!validateInput(err, currentIds))
	{
		emit logMessage("[WARN]" + err);;
		return;
	}

	if (m_thread && m_thread->isRunning())
	{
		QMessageBox::information(this, "局部网格预览", "当前正在生成网格，请稍候。");
		return;
	}
	onGenerate();
}
