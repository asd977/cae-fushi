#pragma once

#include <corrosion/CorrosionTypes.h>
#include <QWidget>

class QChart;
class QChartView;
class QFrame;
class QLabel;

namespace Corrosion
{

class PolarizationChartWidget : public QWidget
{
    Q_OBJECT
public:
    explicit PolarizationChartWidget(QWidget* parent = nullptr);

    void setCurveData(
        const QString& title,
        const QVector<PolarizationPoint>& rawPoints,
        const PolarizationAnalysisResult& analysis);

    // Linear E (V) vs i (A/cm^2) preview used when inspecting curve from boundary condition
    void setRawCurvePreview(
        const QString& title,
        const QVector<PolarizationPoint>& rawPoints);

    void clear();

public slots:
    void exportPng();
    void resetZoom();

private:
    void updateInfoCard(const PolarizationAnalysisResult& analysis, int pointCount, bool rawLinearMode);

    QChart* m_chart = nullptr;
    QChartView* m_chartView = nullptr;
    QLabel* m_summaryLabel = nullptr;
    QFrame* m_infoCard = nullptr;
    QLabel* m_infoCardLabel = nullptr;
};

} // namespace Corrosion
