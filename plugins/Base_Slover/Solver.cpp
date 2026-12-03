#include "Solver.h"
#include "SolverSettingPage.h"

#include <EventManager.h>
#include <ProjectNode.h>
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <ServiceRegistry.h>
#include <services/MeshModuleControllerService.h>
#include <services/OutputService.h>
#include <services/PhysicalFieldService.h>
#include <services/PostProcessingService.h>
#include <services/ProjectManagerService.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QSaveFile>
#include <QThread>
#include <QUuid>

using namespace Corrosion;

namespace
{

class MfemWorkerThread final : public QThread
{
public:
    MfemWorkerThread(MfemSolveConfig cfg,
                     std::atomic<bool>* cancelFlag,
                     Solver* owner,
                     QObject* parent = nullptr)
        : QThread(parent)
        , m_config(std::move(cfg))
        , m_cancelFlag(cancelFlag)
        , m_owner(owner)
    {
    }

    const MfemSolveResult& result() const { return m_result; }

protected:
    void run() override
    {
        auto logCb = [this](const QString& msg) {
            if (m_owner)
                QMetaObject::invokeMethod(m_owner, "onWorkerLog", Qt::QueuedConnection, Q_ARG(QString, msg));
        };
        auto progCb = [this](int step, int totalSteps, double relResidual) {
            if (m_owner)
            {
                QMetaObject::invokeMethod(m_owner, "onWorkerProgress", Qt::QueuedConnection,
                                          Q_ARG(int, step), Q_ARG(int, totalSteps), Q_ARG(double, relResidual));
            }
        };
        m_result = MfemCorrosionSolver::solve(m_config, m_cancelFlag, logCb, progCb);
    }

private:
    MfemSolveConfig m_config;
    std::atomic<bool>* m_cancelFlag = nullptr;
    Solver* m_owner = nullptr;
    MfemSolveResult m_result;
};

} // namespace

Solver::Solver()
{
    ServiceRegistry::instance().registerService<SolverService>(this);

    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionSolverSetup, this,
        [this](const QVariantMap&) { openSolverPage(); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionRunSolve, this,
        [this](const QVariantMap&) { runSolve(); });
    EventManager::instance().registerHandler(
        PublicConstants::kActionCorrosionStopSolve, this,
        [this](const QVariantMap&) { stopSolve(); });
}

Solver::~Solver()
{
    stopSolve();
    if (m_workerThread)
    {
        m_workerThread->wait();
        delete m_workerThread;
        m_workerThread = nullptr;
    }
}

void Solver::createTreeNode()
{
    auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>();
    if (!pm)
        return;

    m_page = new SolverSettingPage;
    connect(m_page, &SolverSettingPage::checkSetupRequested, this, &Solver::onCheckSetup);
    connect(m_page, &SolverSettingPage::runSolveRequested, this, &Solver::runSolve);
    connect(m_page, &SolverSettingPage::stopSolveRequested, this, &Solver::stopSolve);
    connect(m_page, &SolverSettingPage::viewContourRequested, this, [this]() {
        openPostResult(false, QStringLiteral("phil"));
    });
    connect(m_page, &SolverSettingPage::viewVectorRequested, this, [this]() {
        openPostResult(true, QStringLiteral("J"));
    });

    m_solverNode = new ProjectNode(QStringLiteral("求解器"), QUuid::createUuid().toString(), m_page);
    m_solverNode->setData(0, ProjectNode::RoleModule, QStringLiteral("Solver"));
    m_solverNode->setData(0, ProjectNode::RoleKind, QStringLiteral("CorrosionSolver"));
    pm->addTreeItem(m_solverNode);
}

void Solver::newProject()
{
    stopSolve();
    m_activeCaseDir.clear();
    m_lastSuccessCaseDir.clear();
    m_lastResult = MfemSolveResult{};
    createTreeNode();
}

void Solver::closeProject()
{
    stopSolve();
    if (m_workerThread)
    {
        m_workerThread->wait();
        delete m_workerThread;
        m_workerThread = nullptr;
    }
    m_solverNode = nullptr;
    m_page = nullptr;
    m_activeCaseDir.clear();
    m_lastSuccessCaseDir.clear();
    m_lastResult = MfemSolveResult{};
}

bool Solver::saveProject()
{
    const QString projectDir = PublicVariables::instance()
                                   .get(PublicConstants::kProjectDirectoryKey).toString();
    if (projectDir.isEmpty())
        return true;

    if (m_page)
        m_page->beforeUnload();

    QJsonObject root;
    root[QStringLiteral("schema")] = 1;
    root[QStringLiteral("solver")] = m_page ? m_page->saveJson() : QJsonObject{};
    QString savedCaseRef = m_lastSuccessCaseDir;
    if (!savedCaseRef.isEmpty() && QDir::isAbsolutePath(savedCaseRef))
        savedCaseRef = QDir(projectDir).relativeFilePath(savedCaseRef);
    root[QStringLiteral("lastSuccessCaseDir")] = QDir::fromNativeSeparators(savedCaseRef);

    const QString path = QDir(projectDir).filePath(QString::fromLatin1(PublicConstants::kSolverProjectFileName));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool Solver::loadProject()
{
    createTreeNode();

    const QString projectDir = PublicVariables::instance()
                                   .get(PublicConstants::kProjectDirectoryKey).toString();
    if (projectDir.isEmpty())
        return true;

    const QString path = QDir(projectDir).filePath(QString::fromLatin1(PublicConstants::kSolverProjectFileName));
    QFile file(path);
    if (!file.exists())
        return true;
    if (!file.open(QIODevice::ReadOnly))
        return false;

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return false;

    const QJsonObject root = doc.object();
    if (m_page)
        m_page->loadJson(root[QStringLiteral("solver")].toObject());

    QString caseRef = root[QStringLiteral("lastSuccessCaseDir")].toString().trimmed();
    QString resolvedCaseDir;
    if (!caseRef.isEmpty())
    {
        const QString cand = QDir::isAbsolutePath(caseRef)
            ? QDir::cleanPath(caseRef)
            : QDir::cleanPath(QDir(projectDir).filePath(caseRef));
        if (QFileInfo::exists(QDir(cand).filePath(QStringLiteral("corrosion_result.json"))))
            resolvedCaseDir = cand;
    }
    if (resolvedCaseDir.isEmpty())
    {
        const QString caseName = m_page ? m_page->caseName() : QStringLiteral("corrosion_case1");
        const QString fallback = QDir(projectDir).filePath(QStringLiteral("corrosion/%1").arg(caseName));
        if (QFileInfo::exists(QDir(fallback).filePath(QStringLiteral("corrosion_result.json"))))
            resolvedCaseDir = fallback;
    }
    m_lastSuccessCaseDir = resolvedCaseDir;

    if (!m_lastSuccessCaseDir.isEmpty())
    {
        QFile rf(QDir(m_lastSuccessCaseDir).filePath(QStringLiteral("corrosion_result.json")));
        if (rf.open(QIODevice::ReadOnly))
        {
            const QJsonDocument rdoc = QJsonDocument::fromJson(rf.readAll());
            if (rdoc.isObject())
            {
                const QJsonObject ro = rdoc.object();
                MfemSolveResult loaded;
                loaded.success = true;
                loaded.pvdFilePath = ro[QStringLiteral("pvdFile")].toString();
                loaded.phiMinV = ro[QStringLiteral("phiMinV")].toDouble();
                loaded.phiMaxV = ro[QStringLiteral("phiMaxV")].toDouble();
                loaded.maxCurrentDensityAM2 = ro[QStringLiteral("maxCurrentDensityAM2")].toDouble();
                loaded.maxCorrosionRateMmYear = ro[QStringLiteral("maxCorrosionRateMmYear")].toDouble();
                loaded.netCurrentBalanceA = ro[QStringLiteral("netCurrentBalanceA")].toDouble();
                loaded.newtonIterations = ro[QStringLiteral("newtonIterations")].toInt();
                loaded.finalRelativeResidual = ro[QStringLiteral("finalRelativeResidual")].toDouble();
                for (const auto& v : ro[QStringLiteral("vtuFiles")].toArray())
                    loaded.vtuFilePaths.push_back(QDir(m_lastSuccessCaseDir).filePath(v.toString()));
                for (const auto& ev : ro[QStringLiteral("electrodes")].toArray())
                {
                    const QJsonObject eo = ev.toObject();
                    ElectrodeSummary s;
                    s.physId = eo[QStringLiteral("physId")].toInt();
                    s.name = eo[QStringLiteral("name")].toString();
                    s.role = eo[QStringLiteral("role")].toString();
                    s.areaM2 = eo[QStringLiteral("areaM2")].toDouble();
                    s.totalCurrentA = eo[QStringLiteral("totalCurrentA")].toDouble();
                    s.meanCurrentDensityAM2 = eo[QStringLiteral("meanCurrentDensityAM2")].toDouble();
                    s.maxCurrentDensityAM2 = eo[QStringLiteral("maxCurrentDensityAM2")].toDouble();
                    s.meanCorrosionRateMmYear = eo[QStringLiteral("meanCorrosionRateMmYear")].toDouble();
                    s.maxCorrosionRateMmYear = eo[QStringLiteral("maxCorrosionRateMmYear")].toDouble();
                    loaded.electrodeSummaries.push_back(s);
                }
                m_lastResult = loaded;
                if (m_page)
                    m_page->displaySolveResult(m_lastResult);
            }
        }
    }
    return true;
}

void Solver::openSolverPage()
{
    if (!m_page)
        createTreeNode();
    auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>();
    if (pm)
    {
        if (m_solverNode)
            pm->setCurrentItem(m_solverNode);
        if (m_page)
            pm->showSettingPage(m_page);
    }
}

bool Solver::isRunning() const
{
    return m_running;
}

void Solver::appendOutputLog(const QString& msg) const
{
    if (auto* out = ServiceRegistry::instance().getService<OutputService>())
        out->outputLog(msg);
}

bool Solver::prepareSolveConfig(MfemSolveConfig& outConfig, QString& outCaseDir, QString* errMsg)
{
    const QString projectDir = PublicVariables::instance()
                                   .get(PublicConstants::kProjectDirectoryKey).toString().trimmed();
    if (projectDir.isEmpty())
    {
        if (errMsg) *errMsg = QStringLiteral("请先新建或打开一个工程目录。");
        return false;
    }

    auto* fieldSvc = ServiceRegistry::instance().getService<PhysicalFieldService>();
    if (!fieldSvc)
    {
        if (errMsg) *errMsg = QStringLiteral("PhysicalFieldService 服务不可用。");
        return false;
    }
    auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (!meshSvc)
    {
        if (errMsg) *errMsg = QStringLiteral("MeshModuleControllerService 服务不可用。");
        return false;
    }

    outConfig = m_page ? m_page->buildSolveConfig() : MfemSolveConfig{};
    const QString caseName = m_page ? m_page->caseName() : QStringLiteral("corrosion_case1");

    QDir projDir(projectDir);
    outCaseDir = projDir.filePath(QStringLiteral("corrosion/%1").arg(caseName));
    QDir caseDir(outCaseDir);
    if (!caseDir.exists() && !caseDir.mkpath(QStringLiteral(".")))
    {
        if (errMsg) *errMsg = QStringLiteral("无法创建算例输出目录：%1").arg(outCaseDir);
        return false;
    }
    QDir vtkDir(caseDir.filePath(QStringLiteral("VTK")));
    if (!vtkDir.exists() && !vtkDir.mkpath(QStringLiteral(".")))
    {
        if (errMsg) *errMsg = QStringLiteral("无法创建 VTK 输出目录：%1").arg(vtkDir.absolutePath());
        return false;
    }

    outConfig.outputDir = caseDir.absolutePath();
    outConfig.outputPrefix = QStringLiteral("corrosion");

    const QString exportedMeshPath = caseDir.filePath(QStringLiteral("mesh.msh"));
    QString exportErr;
    if (!meshSvc->exportCurrentGmshMesh(exportedMeshPath, &exportErr))
    {
        const QString srcPath = meshSvc->sourceMeshFilePath();
        if (!srcPath.isEmpty() && QFileInfo::exists(srcPath) &&
            srcPath.endsWith(QStringLiteral(".msh"), Qt::CaseInsensitive))
        {
            outConfig.meshFilePath = srcPath;
            appendOutputLog(QStringLiteral("[Solver] 使用源 Gmsh 网格文件：%1").arg(srcPath));
        }
        else
        {
            if (errMsg)
            {
                *errMsg = exportErr.isEmpty()
                    ? QStringLiteral("当前没有可用的有效体网格，请先生成或导入 Gmsh 网格。")
                    : QStringLiteral("导出求解网格失败：%1").arg(exportErr);
            }
            return false;
        }
    }
    else
    {
        outConfig.meshFilePath = exportedMeshPath;
    }

    QString meshValErr;
    if (!MfemCorrosionSolver::validateGmshMeshFile(outConfig.meshFilePath, &meshValErr))
    {
        if (errMsg) *errMsg = meshValErr;
        return false;
    }

    outConfig.environment = fieldSvc->environmentConfig();
    const auto domains = fieldSvc->electrolyteDomains();
    outConfig.attrSigma.clear();
    bool hasPositiveSigma = false;
    for (const auto& d : domains)
    {
        if (d.physId > 0 && d.sigmaSm > 0.0)
        {
            outConfig.attrSigma[d.physId] = d.sigmaSm;
            hasPositiveSigma = true;
        }
    }
    if (!hasPositiveSigma)
    {
        if (outConfig.environment.conductivitySm > 0.0)
        {
            // Fallback: physical tags discovered from mesh will use env conductivity inside solver
            appendOutputLog(QStringLiteral("[Solver] 未检测到逐域电导率赋值，将默认使用环境电导率 %1 S/m。")
                                .arg(outConfig.environment.conductivitySm));
        }
        else
        {
            if (errMsg) *errMsg = QStringLiteral("电解质域电导率必须大于 0 S/m。");
            return false;
        }
    }

    outConfig.boundaryConditions = fieldSvc->boundaryConditions();
    bool hasElectroactiveOrDirichlet = false;
    for (const auto& bc : outConfig.boundaryConditions)
    {
        if (bc.type == BoundaryType::ElectrodeSurface ||
            bc.type == BoundaryType::FixedPotential ||
            bc.type == BoundaryType::Ground ||
            bc.type == BoundaryType::ImpressedCurrent)
        {
            hasElectroactiveOrDirichlet = true;
            break;
        }
    }
    if (!hasElectroactiveOrDirichlet)
    {
        if (errMsg)
        {
            *errMsg = QStringLiteral("至少需要设置 1 个电极表面、固定电位、接地或外加电流边界条件。");
        }
        return false;
    }

    return true;
}

void Solver::onCheckSetup()
{
    MfemSolveConfig cfg;
    QString caseDir;
    QString errMsg;
    if (!prepareSolveConfig(cfg, caseDir, &errMsg))
    {
        appendOutputLog(QStringLiteral("[Solver] 设置检查未通过：%1").arg(errMsg));
        if (m_page)
            m_page->setInlineCheckStatus(QStringLiteral("设置检查未通过：%1").arg(errMsg), QStringLiteral("error"));
        return;
    }

    const QString okMsg = QStringLiteral("检查通过！网格：%1；电解质区域 %2 个；边界条件 %3 条。")
                              .arg(QFileInfo(cfg.meshFilePath).fileName())
                              .arg(cfg.attrSigma.size())
                              .arg(cfg.boundaryConditions.size());
    appendOutputLog(QStringLiteral("[Solver] %1").arg(okMsg));
    if (m_page)
        m_page->setInlineCheckStatus(okMsg, QStringLiteral("success"));
}

void Solver::runSolve()
{
    if (m_running)
    {
        appendOutputLog(QStringLiteral("[Solver] 求解器正在运行中。"));
        return;
    }

    openSolverPage();

    MfemSolveConfig cfg;
    QString caseDir;
    QString errMsg;
    if (!prepareSolveConfig(cfg, caseDir, &errMsg))
    {
        appendOutputLog(QStringLiteral("[Solver] 无法启动求解：%1").arg(errMsg));
        if (m_page)
            m_page->setInlineCheckStatus(QStringLiteral("无法启动求解：%1").arg(errMsg), QStringLiteral("error"));
        return;
    }

    if (m_workerThread)
    {
        m_workerThread->wait();
        delete m_workerThread;
        m_workerThread = nullptr;
    }

    m_cancelFlag.store(false);
    m_running = true;
    m_activeCaseDir = caseDir;
    m_activeConfig = cfg;

    if (m_page)
    {
        m_page->clearConvergencePlot();
        m_page->setRunningState(true);
    }

    appendOutputLog(QStringLiteral("[Solver] 开始 MFEM 电化学腐蚀求解，算例目录：%1").arg(caseDir));
    if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
        pm->startLoadingTip(QStringLiteral("正在执行 MFEM 电化学有限元求解..."));

    auto* thread = new MfemWorkerThread(cfg, &m_cancelFlag, this, this);
    connect(thread, &QThread::finished, this, &Solver::onWorkerFinished);
    m_workerThread = thread;
    thread->start();
}

void Solver::stopSolve()
{
    if (!m_running)
        return;
    m_cancelFlag.store(true);
    appendOutputLog(QStringLiteral("[Solver] 已请求中断当前求解..."));
}

void Solver::onWorkerLog(const QString& text)
{
    appendOutputLog(QStringLiteral("[MFEM] %1").arg(text));
}

void Solver::onWorkerProgress(int step, int totalSteps, double relResidual)
{
    if (m_page)
        m_page->updateProgress(step, totalSteps, relResidual);
}

bool Solver::writeResultMetadata(const QString& caseDir,
                                 const MfemSolveConfig& config,
                                 const MfemSolveResult& result,
                                 QString* errMsg) const
{
    QJsonObject root;
    root[QStringLiteral("solver")] = QStringLiteral("MFEM_ElectroCorr");
    root[QStringLiteral("caseDir")] = caseDir;
    root[QStringLiteral("mode")] = static_cast<int>(config.mode);
    root[QStringLiteral("primaryField")] = QStringLiteral("phil");
    root[QStringLiteral("vectorField")] = QStringLiteral("J");
    root[QStringLiteral("pvdFile")] = result.pvdFilePath;
    root[QStringLiteral("phiMinV")] = result.phiMinV;
    root[QStringLiteral("phiMaxV")] = result.phiMaxV;
    root[QStringLiteral("maxCurrentDensityAM2")] = result.maxCurrentDensityAM2;
    root[QStringLiteral("maxCorrosionRateMmYear")] = result.maxCorrosionRateMmYear;
    root[QStringLiteral("netCurrentBalanceA")] = result.netCurrentBalanceA;
    root[QStringLiteral("newtonIterations")] = result.newtonIterations;
    root[QStringLiteral("finalRelativeResidual")] = result.finalRelativeResidual;

    QDir dir(caseDir);
    QJsonArray vtuArr;
    for (const QString& p : result.vtuFilePaths)
        vtuArr.append(dir.relativeFilePath(p));
    root[QStringLiteral("vtuFiles")] = vtuArr;

    QJsonArray elecArr;
    for (const auto& s : result.electrodeSummaries)
    {
        QJsonObject eo;
        eo[QStringLiteral("physId")] = s.physId;
        eo[QStringLiteral("name")] = s.name;
        eo[QStringLiteral("role")] = s.role;
        eo[QStringLiteral("areaM2")] = s.areaM2;
        eo[QStringLiteral("totalCurrentA")] = s.totalCurrentA;
        eo[QStringLiteral("meanCurrentDensityAM2")] = s.meanCurrentDensityAM2;
        eo[QStringLiteral("maxCurrentDensityAM2")] = s.maxCurrentDensityAM2;
        eo[QStringLiteral("meanCorrosionRateMmYear")] = s.meanCorrosionRateMmYear;
        eo[QStringLiteral("maxCorrosionRateMmYear")] = s.maxCorrosionRateMmYear;
        elecArr.append(eo);
    }
    root[QStringLiteral("electrodes")] = elecArr;

    QSaveFile file(dir.filePath(QStringLiteral("corrosion_result.json")));
    if (!file.open(QIODevice::WriteOnly))
    {
        if (errMsg) *errMsg = QStringLiteral("无法写入 corrosion_result.json");
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit())
    {
        if (errMsg) *errMsg = QStringLiteral("提交 corrosion_result.json 失败");
        return false;
    }
    return true;
}

void Solver::onWorkerFinished()
{
    m_running = false;
    auto* thread = static_cast<MfemWorkerThread*>(m_workerThread);
    if (thread)
    {
        m_lastResult = thread->result();
        thread->deleteLater();
        m_workerThread = nullptr;
    }

    if (m_page)
    {
        m_page->setRunningState(false);
        m_page->displaySolveResult(m_lastResult);
    }

    if (auto* pm = ServiceRegistry::instance().getService<ProjectManagerService>())
    {
        pm->stopLoadingTip(m_lastResult.success,
                           m_lastResult.success
                               ? QStringLiteral("MFEM 腐蚀求解完成")
                               : QStringLiteral("MFEM 腐蚀求解失败"));
    }

    if (!m_lastResult.success)
    {
        appendOutputLog(QStringLiteral("[Solver] 求解失败：%1").arg(m_lastResult.errorMessage));
        return;
    }

    m_lastSuccessCaseDir = m_activeCaseDir;
    QString metaErr;
    if (!writeResultMetadata(m_activeCaseDir, m_activeConfig, m_lastResult, &metaErr))
        appendOutputLog(QStringLiteral("[Solver] 警告：%1").arg(metaErr));

    appendOutputLog(QStringLiteral("[Solver] 求解成功！电位范围 [%1, %2] V，最大腐蚀率 %3 mm/a，VTU 数量 %4。")
                        .arg(m_lastResult.phiMinV, 0, 'f', 4)
                        .arg(m_lastResult.phiMaxV, 0, 'f', 4)
                        .arg(m_lastResult.maxCorrosionRateMmYear, 0, 'f', 4)
                        .arg(m_lastResult.vtuFilePaths.size()));

    openPostResult(false, QStringLiteral("phil"));
}

void Solver::openPostResult(bool vectorMode, const QString& preferredField)
{
    if (m_lastSuccessCaseDir.isEmpty())
    {
        QMessageBox::information(nullptr, QStringLiteral("后处理结果"), QStringLiteral("请先成功运行一次求解计算。"));
        return;
    }
    auto* postSvc = ServiceRegistry::instance().getService<PostProcessingService>();
    if (!postSvc)
    {
        appendOutputLog(QStringLiteral("[Solver] PostProcessingService 服务不可用。"));
        return;
    }
    const bool ok = postSvc->openFlowCaseResult(m_lastSuccessCaseDir, vectorMode, preferredField);
    if (!ok)
    {
        appendOutputLog(QStringLiteral("[Solver] 打开后处理结果失败：%1").arg(m_lastSuccessCaseDir));
    }
}
