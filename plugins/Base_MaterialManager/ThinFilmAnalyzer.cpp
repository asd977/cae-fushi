#include "ThinFilmAnalyzer.h"

#include <QFile>
#include <QRegularExpression>
#include <QTextStream>

#include <algorithm>
#include <cmath>

namespace Corrosion
{
namespace
{
constexpr double kFaradayCMol = 96485.33212;
constexpr double kGasConstant = 8.31446;

double sanitizeRh(double rawRh)
{
    // Environment files may give 0..1 (e.g. 0.92888) or 0..100 (e.g. 92.8).
    if (rawRh > 1.05)
        rawRh *= 0.01;
    return std::clamp(rawRh, 0.01, 0.999);
}

double computeFilmThicknessM(double rh)
{
    // Empirical multilayer adsorption + capillary condensation thin-film thickness (m):
    // Dry (<0.60): ~1e-8 m; Damp (0.60..0.80): ~1e-7..1e-6 m; Wet (>=0.80): ~1e-5..1e-4 m
    if (rh < 0.60)
        return 1.0e-8 * std::exp(3.0 * rh);
    if (rh < 0.80)
        return 1.0e-7 * std::pow(10.0, (rh - 0.60) / 0.20);
    return 1.0e-6 * std::pow(100.0, (rh - 0.80) / 0.20);
}

double computeO2DiffusivityM2S(double tempC)
{
    const double tk = std::max(240.0, tempC + 273.15);
    // Stokes-Einstein / Arrhenius calibrated to 2.1e-9 m^2/s at 298.15 K
    return 2.1e-9 * std::exp(-1850.0 * (1.0 / tk - 1.0 / 298.15));
}

double computeThinFilmConductivitySm(double tempC, double rh, double naclMolL, double saltDep)
{
    if (rh < 0.45)
        return 1e-6;
    const double tk = std::max(240.0, tempC + 273.15);
    const double tempFactor = 1.0 + 0.021 * (tk - 298.15);
    // Molar conductivity ~ 10.5 S*m^2/kmol -> ~10.5 S/m per mol/L NaCl, scaled by salt factor and RH connectivity
    const double effectiveMolL = std::max(0.01, naclMolL * (0.5 + 0.5 * std::clamp(saltDep / 43.0, 0.1, 5.0)));
    const double wetness = std::clamp((rh - 0.45) / 0.55, 0.02, 1.0);
    return std::max(1e-4, 10.5 * effectiveMolL * tempFactor * wetness);
}
} // namespace

QVector<QPair<double, double>> ThinFilmAnalyzer::loadTimeSeriesTxt(
    const QString& filePath,
    QString* errorMsg)
{
    if (errorMsg)
        errorMsg->clear();
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorMsg)
            *errorMsg = QStringLiteral("无法打开环境数据文件：%1").arg(filePath);
        return {};
    }

    QVector<QPair<double, double>> pts;
    QTextStream in(&file);
    in.setEncoding(QStringConverter::Utf8);
    static const QRegularExpression ws(QStringLiteral("[\\s,;\\t]+"));
    bool firstRow = true;
    while (!in.atEnd())
    {
        QString line = in.readLine();
        if (firstRow && !line.isEmpty() && line.at(0) == QChar(0xFEFF))
            line.remove(0, 1);
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QStringList parts = line.split(ws, Qt::SkipEmptyParts);
        if (parts.size() < 2)
            continue;
        bool okT = false, okV = false;
        const double t = parts[0].toDouble(&okT);
        const double v = parts[1].toDouble(&okV);
        if (okT && okV && std::isfinite(t) && std::isfinite(v))
            pts.push_back({t, v});
        firstRow = false;
    }

    if (pts.isEmpty() && errorMsg)
        *errorMsg = QStringLiteral("文件中未解析到有效时间序列数据：%1").arg(filePath);
    return pts;
}

double ThinFilmAnalyzer::interpolateSeries(
    const QVector<QPair<double, double>>& series,
    double timeValue,
    bool stepPrevious)
{
    if (series.isEmpty())
        return 0.0;
    if (timeValue <= series.first().first)
        return series.first().second;
    if (timeValue >= series.last().first)
        return series.last().second;

    auto it = std::upper_bound(
        series.cbegin(), series.cend(), timeValue,
        [](double t, const QPair<double, double>& p) { return t < p.first; });
    const int idx = std::clamp(static_cast<int>(std::distance(series.cbegin(), it)) - 1,
                               0,
                               static_cast<int>(series.size()) - 2);
    if (stepPrevious)
        return series[idx].second;
    const double t0 = series[idx].first;
    const double t1 = series[idx + 1].first;
    const double v0 = series[idx].second;
    const double v1 = series[idx + 1].second;
    if (std::abs(t1 - t0) < 1e-15)
        return v0;
    return v0 + (timeValue - t0) / (t1 - t0) * (v1 - v0);
}

ThinFilmMaterialData ThinFilmAnalyzer::analyzeFromSeries(
    const QString& name,
    const QString& regionName,
    const QVector<QPair<double, double>>& tempSeries,
    const QVector<QPair<double, double>>& rhSeries,
    const QVector<QPair<double, double>>& phSeries,
    const QVector<QPair<double, double>>& pressureSeries,
    const QVector<QPair<double, double>>& saltSeries,
    double naclMolL)
{
    ThinFilmMaterialData data;
    data.name = name;
    data.regionName = regionName;
    data.naclMolL = naclMolL;

    const auto& base = !rhSeries.isEmpty() ? rhSeries : tempSeries;
    if (base.isEmpty())
        return data;

    double sumCond = 0.0;
    double sumThick = 0.0;
    data.points.reserve(base.size());

    for (const auto& pt : base)
    {
        const double t = pt.first;
        const double tempC = tempSeries.isEmpty() ? 25.0 : interpolateSeries(tempSeries, t);
        const double rhRaw = rhSeries.isEmpty() ? 0.65 : interpolateSeries(rhSeries, t);
        const double rh = sanitizeRh(rhRaw);
        const double ph = phSeries.isEmpty() ? 7.0 : interpolateSeries(phSeries, t);
        const double pressKpa = pressureSeries.isEmpty() ? 101.325 : interpolateSeries(pressureSeries, t);
        const double salt = saltSeries.isEmpty() ? 43.0 : interpolateSeries(saltSeries, t);

        ThinFilmPoint fp;
        fp.timeHours = t;
        fp.temperatureC = tempC;
        fp.relativeHumidity = rh;
        fp.ph = ph;
        fp.pressureKpa = pressKpa;
        fp.saltDeposition = salt;

        fp.filmThicknessM = computeFilmThicknessM(rh);
        fp.o2DiffusivityM2S = computeO2DiffusivityM2S(tempC);
        fp.conductivitySm = computeThinFilmConductivitySm(tempC, rh, naclMolL, salt);

        // Henry's law O2 concentration in mol/m^3 scaled by P/101.325 (~0.25 mol/m^3 at 25 C)
        const double cO2MolM3 = 0.25 * (pressKpa / 101.325) * std::exp(1500.0 * (1.0 / std::max(240.0, tempC + 273.15) - 1.0 / 298.15));
        const double effectiveDelta = std::max(fp.filmThicknessM, 1.0e-6);
        fp.o2LimitingCurrentAM2 = (rh < 0.55) ? 0.0 : (4.0 * kFaradayCMol * fp.o2DiffusivityM2S * cO2MolM3 / effectiveDelta);

        const double cHMolM3 = std::pow(10.0, -std::clamp(ph, 0.0, 14.0)) * 1000.0;
        const double dH = 9.31e-9 * std::exp(-1400.0 * (1.0 / std::max(240.0, tempC + 273.15) - 1.0 / 298.15));
        fp.hLimitingCurrentAM2 = (rh < 0.55) ? 0.0 : (kFaradayCMol * dH * cHMolM3 / effectiveDelta);

        if (rh < 0.60)
        {
            fp.regime = AtmosphericRegime::Dry;
            ++data.dryHours;
        }
        else if (rh < 0.80)
        {
            fp.regime = AtmosphericRegime::Damp;
            ++data.dampHours;
        }
        else
        {
            fp.regime = AtmosphericRegime::Wet;
            ++data.wetHours;
        }

        sumCond += fp.conductivitySm;
        sumThick += fp.filmThicknessM;
        data.points.push_back(fp);
    }

    if (!data.points.isEmpty())
    {
        data.meanConductivitySm = sumCond / data.points.size();
        data.meanFilmThicknessM = sumThick / data.points.size();
    }
    return data;
}

} // namespace Corrosion
