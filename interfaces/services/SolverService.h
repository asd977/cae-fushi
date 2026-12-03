#ifndef SOLVERSERVICE_H
#define SOLVERSERVICE_H

struct SolverService
{
    virtual ~SolverService() = default;

    virtual void newProject() = 0;
    virtual bool saveProject() = 0;
    virtual bool loadProject() = 0;
    virtual void closeProject() = 0;

    virtual void openSolverPage() = 0;
    virtual void runSolve() = 0;
    virtual void stopSolve() = 0;
    virtual bool isRunning() const = 0;
};

#endif // SOLVERSERVICE_H
