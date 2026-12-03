#ifndef POSTPROCESSINGSERVICE_H
#define POSTPROCESSINGSERVICE_H

class BasePage;
#include <QString>
struct PostProcessingService
{
    virtual ~PostProcessingService() {};

    virtual void newProject() = 0;
    virtual bool saveProject() = 0;
    virtual bool loadProject() = 0;
    virtual void closeProject() = 0;

    // 统一后处理入口：从分析案例目录读取已同步的计算结果。
    // 由 Base_PostProcessing 自行创建/选中结果节点，避免扩展模块持有另一套 VTK 场景。
    virtual bool openFlowCaseResult(const QString& caseDir, bool vectorMode,
                                    const QString& preferredField = QString()) = 0;
    // Drop cloud/vector nodes associated with a permanently deleted case.
    virtual void removeFlowCaseResults(const QString& caseDir) = 0;
    // Make results discoverable after a batch run, without stealing focus.
    virtual bool registerFlowCaseResult(const QString& caseDir, bool vectorMode,
                                        const QString& preferredField = QString()) = 0;
    // The viewed result may belong to a different case than the active solver.
    virtual QString currentFlowCaseDirectory() const { return {}; }
};

#endif // POSTPROCESSINGSERVICE_H
