#pragma once

#include <corrosion/CorrosionTypes.h>
#include <QWidget>

class QChart;
class QChartView;
class QLabel;

namespace Corrosion
{

class EnvironmentCurveChartWidget : public QWidget
{
    Q_OBJECT
public:
    explicit EnvironmentCurveChartWidget(QWidget* parent = nullptr);

    void setSeriesData(
        const QString& title,
        const QString& unitLabel,
        const TimeSeriesCurve& curve);

    void clear();

public slots:
    void resetZoom();
    void exportPng();

private:
    QChart* m_chart = nullptr;
    QChartView* m_chartView = nullptr;
    QLabel* m_summaryLabel = nullptr;
};

} // namespace Corrosion
