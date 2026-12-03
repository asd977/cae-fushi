#pragma once

#include <QList>
#include <QPair>
#include <QString>
#include <QVector>
#include <algorithm>
#include <cmath>

namespace Corrosion
{

enum class MaterialKind
{
    Metal,
    Electrolyte,
    ThinFilm
};

enum class ElectrodeKineticModel
{
    PrimaryFixedPotential,
    Tafel,
    ButlerVolmer,
    PolarizationCurve
};

enum class BoundaryType
{
    ElectrodeSurface,
    FixedPotential,
    Ground,
    ImpressedCurrent,
    Insulation
};

enum class EnvironmentMode
{
    Immersion,
    Atmosphere
};

enum class SolveMode
{
    PrimaryCurrent,
    SecondaryCurrent,
    QuasiSteadySeries
};

struct PolarizationPoint
{
    double potentialV = 0.0;
    double currentDensityACm2 = 0.0;
};

struct PolarizationAnalysisParams
{
    double cathodicStartOffsetV = 0.03;
    double cathodicRangeV = 0.05;
    double anodicStartOffsetV = 0.03;
    double anodicRangeV = 0.05;
    int maxPoints = 450;
    double electrodeAreaCm2 = 1.0;
    QString defaultOrder = QStringLiteral("potential-current");
};

struct PolarizationAnalysisResult
{
    bool valid = false;
    QString warning;

    double e0V = 0.0;
    double ecorrV = 0.0;
    double icorrACm2 = 0.0;
    double logIcorrACm2 = 0.0;

    // Signed Tafel slopes in mV/dec (anodic > 0, cathodic < 0)
    double betaAMvDec = 0.0;
    double betaCMvDec = 0.0;
    double rpOhmCm2 = 0.0;
    double anodicR2 = 0.0;
    double cathodicR2 = 0.0;
    double corrosionRateMmYear = 0.0;

    // Line parameters: E(V) = slope(V/dec) * log10|i(A/cm2)| + intercept(V)
    double anodicSlopeVDec = 0.0;
    double anodicInterceptV = 0.0;
    double cathodicSlopeVDec = 0.0;
    double cathodicInterceptV = 0.0;

    double anodicEStartV = 0.0;
    double anodicEEndV = 0.0;
    double cathodicEStartV = 0.0;
    double cathodicEEndV = 0.0;

    QVector<PolarizationPoint> processedCurve;
};

struct MetalMaterialData
{
    QString id;
    QString name;
    QString category;
    bool custom = false;
    QString source;

    // Physical properties
    double conductivitySm = 1.0e7;  // S/m
    double densityGCm3 = 7.85;      // g/cm^3
    double molarMassGMol = 55.9;    // g/mol
    double electrons = 2.0;         // valence / electrons transferred

    // Electrochemical kinetics defaults
    ElectrodeKineticModel kineticMode = ElectrodeKineticModel::Tafel;
    double eeqV = -0.60;            // V vs ref
    double i0ACm2 = 1.0e-5;         // A/cm^2
    double betaAVDec = 0.06;        // V/dec (positive magnitude)
    double betaCVDec = 0.12;        // V/dec (positive magnitude)
    double alphaA = 0.5;
    double alphaC = 0.5;

    QString curveFile;
    QVector<PolarizationPoint> rawPoints;
    PolarizationAnalysisParams analysisParams;
    PolarizationAnalysisResult analysisResult;
    QVector<int> assignedDomainIds;
};

struct ElectrolyteMaterialData
{
    QString id;
    QString name;
    bool custom = false;
    double densityKgM3 = 1025.0;
    double conductivitySm = 5.0;
    double salinityPpt = 35.0;
    double ph = 7.2;
    double dissolvedOxygenMgL = 6.0;
    double temperatureC = 25.0;
    QVector<int> assignedDomainIds;
};

enum class AtmosphericRegime
{
    Dry,
    Damp,
    Wet
};

struct ThinFilmPoint
{
    double timeHours = 0.0;
    double temperatureC = 25.0;
    double relativeHumidity = 0.6; // 0..1
    double ph = 7.0;
    double pressureKpa = 101.325;
    double saltDeposition = 43.0; // mg/100cm^2 or index

    double filmThicknessM = 0.0;
    double conductivitySm = 0.0;
    double o2DiffusivityM2S = 0.0;
    double hLimitingCurrentAM2 = 0.0;
    double o2LimitingCurrentAM2 = 0.0;
    AtmosphericRegime regime = AtmosphericRegime::Dry;
};

struct ThinFilmMaterialData
{
    QString id;
    QString name;
    QString regionName;
    double naclMolL = 0.1;
    int dryHours = 0;
    int dampHours = 0;
    int wetHours = 0;
    double meanConductivitySm = 0.0;
    double meanFilmThicknessM = 0.0;
    QVector<ThinFilmPoint> points;
    QVector<int> assignedDomainIds;
};

struct TimeSeriesCurve
{
    QString fieldKey;
    QString fileName;
    QString timeUnit = QStringLiteral("天");
    QString interpolation = QStringLiteral("linear");
    QVector<QPair<double, double>> points; // (time, value)
};

struct ElectrolyteDomainAssignment
{
    int physId = -1;
    QString name;
    QString materialId;
    double sigmaSm = 5.0;
};

struct BoundaryCondition
{
    int physId = -1;
    QString name;
    BoundaryType type = BoundaryType::Insulation;
    ElectrodeKineticModel kineticModel = ElectrodeKineticModel::Tafel;
    QString materialId;
    bool inheritFromDomainMaterial = true;

    // Metal / equilibrium potentials (V)
    double phiMetalV = 0.0;
    double eeqV = 0.0;

    // Tafel kinetics in SI (A/m^2, V/dec magnitude)
    bool useAnodicTafel = true;
    double betaAVDec = 0.08;
    double i0AAM2 = 1.0;
    bool useCathodicTafel = true;
    double betaCVDec = 0.10;
    double i0CAM2 = 1.0;

    // Butler-Volmer kinetics in SI (A/m^2)
    double i0BvAM2 = 1.0;
    double alphaA = 0.5;
    double alphaC = 0.5;
    double temperatureK = 298.15;

    // Fixed potential / impressed current
    double fixedPotentialV = 0.0;
    QString potentialReference = QStringLiteral("SHE");
    bool impressedCurrentIsTotal = false;
    double impressedCurrentDensityAM2 = 0.0;
    double impressedTotalCurrentA = 0.0;

    // Faraday postprocessing metadata (cached from assigned metal or default Fe)
    double molarMassGMol = 55.9;
    double densityGCm3 = 7.85;
    double electrons = 2.0;

    // Polarization curve data in SI: potential (V) -> current density (A/m^2)
    // Used when kineticModel == ElectrodeKineticModel::PolarizationCurve
    QVector<QPair<double, double>> curvePointsV_AM2;
};

struct EnvironmentConfig
{
    EnvironmentMode mode = EnvironmentMode::Immersion;
    bool useTimeSeries = false;

    // Immersion constants
    double conductivitySm = 5.0;
    double dissolvedOxygenMgL = 6.0;
    double salinityPpt = 35.0;
    double ph = 7.2;
    double temperatureC = 25.0;

    // Atmosphere constants
    double pressureKpa = 101.325;
    double humidityPct = 65.0;
    double saltFallMg100Cm2 = 43.0;

    // Time-series curves keyed by field id
    QVector<TimeSeriesCurve> series;
};

// Shared piecewise-linear polarization curve evaluator in SI units (V -> A/m^2).
// curveV_AM2 must be sorted ascending by electrode potential E (V).
inline void evaluatePolarizationCurveSI(
    double electrodePotentialV,
    const QVector<QPair<double, double>>& curveV_AM2,
    double& outJAM2,
    double& outDjDE)
{
    if (curveV_AM2.isEmpty())
    {
        outJAM2 = 0.0;
        outDjDE = 0.0;
        return;
    }
    if (curveV_AM2.size() == 1)
    {
        outJAM2 = curveV_AM2[0].second;
        outDjDE = 1e-3;
        return;
    }

    const int n = curveV_AM2.size();
    const double eMin = curveV_AM2.first().first;
    const double eMax = curveV_AM2.last().first;

    auto segmentSlope = [&](int idx) -> double {
        const double de = curveV_AM2[idx + 1].first - curveV_AM2[idx].first;
        if (std::abs(de) < 1e-15)
            return 1e-3;
        return (curveV_AM2[idx + 1].second - curveV_AM2[idx].second) / de;
    };

    if (electrodePotentialV <= eMin)
    {
        const double slope = std::max(1e-3, segmentSlope(0));
        outJAM2 = curveV_AM2.first().second + slope * (electrodePotentialV - eMin);
        outDjDE = slope;
        return;
    }
    if (electrodePotentialV >= eMax)
    {
        const double slope = std::max(1e-3, segmentSlope(n - 2));
        outJAM2 = curveV_AM2.last().second + slope * (electrodePotentialV - eMax);
        outDjDE = slope;
        return;
    }

    auto it = std::upper_bound(
        curveV_AM2.cbegin(), curveV_AM2.cend(), electrodePotentialV,
        [](double val, const QPair<double, double>& pt) { return val < pt.first; });
    int idx = static_cast<int>(std::distance(curveV_AM2.cbegin(), it)) - 1;
    idx = std::clamp(idx, 0, n - 2);

    const double e0 = curveV_AM2[idx].first;
    const double e1 = curveV_AM2[idx + 1].first;
    const double j0 = curveV_AM2[idx].second;
    const double j1 = curveV_AM2[idx + 1].second;
    const double de = e1 - e0;
    if (std::abs(de) < 1e-15)
    {
        outJAM2 = 0.5 * (j0 + j1);
        outDjDE = 1e-3;
        return;
    }
    const double t = (electrodePotentialV - e0) / de;
    outJAM2 = j0 + t * (j1 - j0);
    outDjDE = std::max(1e-6, (j1 - j0) / de);
}

} // namespace Corrosion
