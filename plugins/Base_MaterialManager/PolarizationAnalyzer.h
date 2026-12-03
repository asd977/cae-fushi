#pragma once

#include <corrosion/CorrosionTypes.h>
#include <QMap>
#include <QString>
#include <QVector>

namespace Corrosion
{

struct ParsedCurveEntry
{
    QString name;
    QVector<PolarizationPoint> points;
    QString potentialUnit = QStringLiteral("V");
    QString currentUnit = QStringLiteral("A/cm²");
    QString detectionMethod;
    double detectionConfidence = 1.0;
};

class PolarizationAnalyzer
{
public:
    static QVector<ParsedCurveEntry> loadCurvesFromFile(
        const QString& filePath,
        const QString& defaultOrder = QStringLiteral("potential-current"),
        double electrodeAreaCm2 = 1.0,
        QString* errorMsg = nullptr);

    static QVector<PolarizationPoint> preprocessPoints(
        const QVector<PolarizationPoint>& rawPoints,
        int maxPoints = 450,
        QString* errorMsg = nullptr);

    static PolarizationAnalysisResult analyzeLinear(
        const QVector<PolarizationPoint>& rawPoints,
        const PolarizationAnalysisParams& params,
        double molarMassGMol = 55.9,
        double densityGCm3 = 7.9,
        double electrons = 3.0);

    static double computeFaradayCorrosionRateMmYear(
        double icorrACm2,
        double molarMassGMol,
        double densityGCm3,
        double electrons);

    // Evaluates experimental polarization curve j(E) in SI (A/m^2) at E = phiM - phiE.
    // curveV_AM2 must be sorted ascending by E (V).
    static void evaluateCurveCurrentSI(
        double electrodePotentialV,
        const QVector<QPair<double, double>>& curveV_AM2,
        double& outJAM2,
        double& outDjDE);
};

} // namespace Corrosion
