#pragma once

#include <services/SolverService.h>
#include "MfemCorrosionSolver.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <atomic>

class ProjectNode;
class QThread;

namespace Corrosion
{
class SolverSettingPage;
}

class Solver : public QObject, public SolverService
{
    Q_OBJECT
public:
    Solver();
    ~Solver() override;

    void newProject() override;
    bool saveProject() override;
    bool loadProject() override;
    void closeProject() override;
    void openSolverPage() override;
    void runSolve() override;
    void stopSolve() override;
    bool isRunning() const override;

private slots:
    void onCheckSetup();
    void onWorkerLog(const QString& text);
    void onWorkerProgress(int step, int totalSteps, double relResidual);
    void onWorkerFinished();

private:
    void createTreeNode();
    bool prepareSolveConfig(Corrosion::MfemSolveConfig& outConfig,
                            QString& outCaseDir,
                            QString* errMsg);
    bool writeResultMetadata(const QString& caseDir,
                             const Corrosion::MfemSolveConfig& config,
                             const Corrosion::MfemSolveResult& result,
                             QString* errMsg) const;
    void openPostResult(bool vectorMode, const QString& preferredField);
    void appendOutputLog(const QString& msg) const;

    ProjectNode* m_solverNode = nullptr;
    QPointer<Corrosion::SolverSettingPage> m_page;

    QThread* m_workerThread = nullptr;
    std::atomic<bool> m_cancelFlag{false};
    bool m_running = false;

    QString m_activeCaseDir;
    QString m_lastSuccessCaseDir;
    Corrosion::MfemSolveConfig m_activeConfig;
    Corrosion::MfemSolveResult m_lastResult;
};
