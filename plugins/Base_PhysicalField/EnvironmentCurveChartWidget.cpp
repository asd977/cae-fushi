#include "EnvironmentCurveChartWidget.h"

#include <QChart>
#include <QChartView>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineSeries>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScatterSeries>
#include <QVBoxLayout>
#include <QValueAxis>

#include <algorithm>
#include <cmath>

namespace Corrosion
{

EnvironmentCurveChartWidget::EnvironmentCurveChartWidget(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    auto* toolbar = new QHBoxLayout;
    m_summaryLabel = new QLabel(QStringLiteral("环境时间序列曲线预览"), this);
    m_summaryLabel->setWordWrap(true);
    m_summaryLabel->setStyleSheet(QStringLiteral("color: #375368; font-weight: 600;"));
    auto* resetBtn = new QPushButton(QStringLiteral("⊙ 复位缩放"), this);
    auto* exportBtn = new QPushButton(QStringLiteral("导出图像"), this);
    toolbar->addWidget(m_summaryLabel, 1);
    toolbar->addWidget(resetBtn);
    toolbar->addWidget(exportBtn);
    layout->addLayout(toolbar);

    m_chart = new QChart;
    m_chart->setTitle(QStringLiteral("环境输入时间序列"));
    m_chart->setBackgroundBrush(QBrush(Qt::white));
    m_chart->setPlotAreaBackgroundBrush(QBrush(Qt::white));
    m_chart->setPlotAreaBackgroundVisible(true);
    m_chart->legend()->setVisible(false);
    m_chart->setMargins(QMargins(6, 6, 6, 6));

    m_chartView = new QChartView(m_chart, this);
    m_chartView->setRenderHint(QPainter::Antialiasing, true);
    m_chartView->setRubberBand(QChartView::RectangleRubberBand);
    m_chartView->setStyleSheet(QStringLiteral("background: #ffffff; border: 1px solid #cad5de;"));
    layout->addWidget(m_chartView, 1);

    connect(resetBtn, &QPushButton::clicked, this, &EnvironmentCurveChartWidget::resetZoom);
    connect(exportBtn, &QPushButton::clicked, this, &EnvironmentCurveChartWidget::exportPng);
}

void EnvironmentCurveChartWidget::clear()
{
    m_chart->removeAllSeries();
    for (auto* axis : m_chart->axes())
        m_chart->removeAxis(axis);
    m_summaryLabel->setText(QStringLiteral("暂无环境序列数据"));
}

void EnvironmentCurveChartWidget::setSeriesData(
    const QString& title,
    const QString& unitLabel,
    const TimeSeriesCurve& curve)
{
    m_chart->removeAllSeries();
    for (auto* axis : m_chart->axes())
        m_chart->removeAxis(axis);

    if (curve.points.isEmpty())
    {
        clear();
        return;
    }

    const QString interpText = (curve.interpolation == QLatin1String("previous"))
        ? QStringLiteral("阶梯保持")
        : QStringLiteral("线性插值");
    m_chart->setTitle(QStringLiteral("%1（%2）").arg(title, interpText));

    auto* lineSeries = new QLineSeries(m_chart);
    QPen pen(QColor(QStringLiteral("#1767a7")));
    pen.setWidthF(2.0);
    lineSeries->setPen(pen);

    auto* ptSeries = new QScatterSeries(m_chart);
    ptSeries->setMarkerSize(5.0);
    ptSeries->setColor(QColor(QStringLiteral("#1767a7")));
    ptSeries->setBorderColor(QColor(QStringLiteral("#1767a7")));

    double tMin = 1e30, tMax = -1e30, vMin = 1e30, vMax = -1e30;
    const bool stepPrev = (curve.interpolation == QLatin1String("previous"));
    for (int i = 0; i < curve.points.size(); ++i)
    {
        const double t = curve.points[i].first;
        const double v = curve.points[i].second;
        if (!std::isfinite(t) || !std::isfinite(v))
            continue;
        if (stepPrev && i > 0)
            lineSeries->append(t, curve.points[i - 1].second);
        lineSeries->append(t, v);
        if (curve.points.size() <= 400)
            ptSeries->append(t, v);
        tMin = std::min(tMin, t);
        tMax = std::max(tMax, t);
        vMin = std::min(vMin, v);
        vMax = std::max(vMax, v);
    }
    m_chart->addSeries(lineSeries);
    if (ptSeries->count() > 0)
        m_chart->addSeries(ptSeries);

    auto* axisX = new QValueAxis(m_chart);
    axisX->setTitleText(QStringLiteral("时间（%1）").arg(curve.timeUnit));
    axisX->setGridLineColor(QColor(QStringLiteral("#dce4ec")));
    auto* axisY = new QValueAxis(m_chart);
    axisY->setTitleText(unitLabel.isEmpty() ? title : QStringLiteral("%1（%2）").arg(title, unitLabel));
    axisY->setGridLineColor(QColor(QStringLiteral("#dce4ec")));

    if (tMin < tMax)
        axisX->setRange(tMin, tMax);
    const double pad = (vMax > vMin) ? 0.12 * (vMax - vMin) : std::max(std::abs(vMin) * 0.1, 1.0);
    axisY->setRange(vMin - pad, vMax + pad);

    m_chart->addAxis(axisX, Qt::AlignBottom);
    m_chart->addAxis(axisY, Qt::AlignLeft);
    lineSeries->attachAxis(axisX);
    lineSeries->attachAxis(axisY);
    if (ptSeries->count() > 0)
    {
        ptSeries->attachAxis(axisX);
        ptSeries->attachAxis(axisY);
    }

    m_summaryLabel->setText(QStringLiteral("%1 · 来源：%2 · 共 %3 点 · 范围 [%4, %5]")
                                .arg(title)
                                .arg(curve.fileName.isEmpty() ? QStringLiteral("内置/手动") : curve.fileName)
                                .arg(curve.points.size())
                                .arg(vMin, 0, 'g', 4)
                                .arg(vMax, 0, 'g', 4));
}

void EnvironmentCurveChartWidget::resetZoom()
{
    m_chart->zoomReset();
}

void EnvironmentCurveChartWidget::exportPng()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出环境曲线图"), QStringLiteral("environment_curve.png"),
        QStringLiteral("PNG 图像 (*.png)"));
    if (path.isEmpty())
        return;
    if (!m_chartView->grab().save(path, "PNG"))
        QMessageBox::warning(this, QStringLiteral("导出失败"), QStringLiteral("无法保存图像到：%1").arg(path));
}

} // namespace Corrosion
