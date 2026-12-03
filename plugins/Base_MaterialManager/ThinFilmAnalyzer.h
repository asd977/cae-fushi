#pragma once

#include <corrosion/CorrosionTypes.h>
#include <QString>
#include <QVector>

namespace Corrosion
{

class ThinFilmAnalyzer
{
public:
    static QVector<QPair<double, double>> loadTimeSeriesTxt(
        const QString& filePath,
        QString* errorMsg = nullptr);

    static double interpolateSeries(
        const QVector<QPair<double, double>>& series,
        double timeValue,
        bool stepPrevious = false);

    // Parses 5 atmospheric time-series files (temperature C, relative humidity 0..1 or 0..100,
    // pH, pressure kPa, salt deposition) and computes thin-film electrochemical parameters.
    static ThinFilmMaterialData analyzeFromSeries(
        const QString& name,
        const QString& regionName,
        const QVector<QPair<double, double>>& tempSeries,
        const QVector<QPair<double, double>>& rhSeries,
        const QVector<QPair<double, double>>& phSeries,
        const QVector<QPair<double, double>>& pressureSeries,
        const QVector<QPair<double, double>>& saltSeries,
        double naclMolL = 0.1);
};

} // namespace Corrosion
