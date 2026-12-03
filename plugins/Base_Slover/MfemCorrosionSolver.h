#pragma once

#include <corrosion/CorrosionTypes.h>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include <atomic>

namespace Corrosion
{

struct MfemSolveConfig
{
    QString meshFilePath;
    QString outputDir;
    QString outputPrefix = QStringLiteral("corrosion");

    SolveMode mode = SolveMode::SecondaryCurrent;
    int feOrder = 1;
    int refineLevels = 0;

    double linRelTol = 1e-9;
    int linMaxIter = 2000;

    double newtonRelTol = 1e-6;
    int newtonMaxIter = 60;
    double newtonDamping = 1.0;
    bool useLineSearch = true;
    bool usePrimaryWarmStart = true;

    // domain physId -> conductivity (S/m)
    QMap<int, double> attrSigma;
    QVector<BoundaryCondition> boundaryConditions;

    // Quasi-steady environment schedule (used when mode == SolveMode::QuasiSteadySeries)
    EnvironmentConfig environment;
    double seriesDurationHours = 240.0;
    int seriesSteps = 5;
};

struct ElectrodeSummary
{
    int physId = -1;
    QString name;
    double areaM2 = 0.0;
    double totalCurrentA = 0.0;
    double meanCurrentDensityAM2 = 0.0;
    double maxCurrentDensityAM2 = 0.0;
    double meanCorrosionRateMmYear = 0.0;
    double maxCorrosionRateMmYear = 0.0;
    QString role; // "阳极(腐蚀)", "阴极(受保护)", "中性/绝缘"
};

struct MfemSolveResult
{
    bool success = false;
    QString errorMessage;
    QStringList vtuFilePaths;
    QString pvdFilePath;

    int newtonIterations = 0;
    double finalRelativeResidual = 0.0;
    double phiMinV = 0.0;
    double phiMaxV = 0.0;
    double maxCurrentDensityAM2 = 0.0;
    double maxCorrosionRateMmYear = 0.0;
    double netCurrentBalanceA = 0.0;

    QVector<double> residualHistory;
    QVector<ElectrodeSummary> electrodeSummaries;
};

class MfemCorrosionSolver
{
public:
    using LogCallback = std::function<void(const QString&)>;
    using ProgressCallback = std::function<void(int step, int totalSteps, double relResidual)>;

    static bool validateGmshMeshFile(const QString& meshPath, QString* errorMsg);

    static MfemSolveResult solve(
        const MfemSolveConfig& config,
        const std::atomic<bool>* cancelFlag = nullptr,
        const LogCallback& logCb = nullptr,
        const ProgressCallback& progressCb = nullptr);
};

} // namespace Corrosion
