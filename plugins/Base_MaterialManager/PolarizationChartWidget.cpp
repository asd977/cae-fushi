#include "PolarizationChartWidget.h"

#include <QChart>
#include <QChartView>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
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

PolarizationChartWidget::PolarizationChartWidget(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    auto* toolbar = new QHBoxLayout;
    m_summaryLabel = new QLabel(QStringLiteral("极化曲线预览"), this);
    m_summaryLabel->setWordWrap(true);
    m_summaryLabel->setStyleSheet(QStringLiteral("color: #375368; font-weight: 600;"));
    auto* resetBtn = new QPushButton(QStringLiteral("⊙ 复位缩放"), this);
    auto* exportBtn = new QPushButton(QStringLiteral("导出图像"), this);
    toolbar->addWidget(m_summaryLabel, 1);
    toolbar->addWidget(resetBtn);
    toolbar->addWidget(exportBtn);
    layout->addLayout(toolbar);

    m_chart = new QChart;
    m_chart->setTitle(QStringLiteral("极化曲线与线性 Tafel 解析"));
    m_chart->setBackgroundBrush(QBrush(Qt::white));
    m_chart->setPlotAreaBackgroundBrush(QBrush(Qt::white));
    m_chart->setPlotAreaBackgroundVisible(true);
    m_chart->legend()->setVisible(false);
    m_chart->setMargins(QMargins(6, 6, 6, 6));

    m_chartView = new QChartView(m_chart, this);
    m_chartView->setRenderHint(QPainter::Antialiasing, true);
    m_chartView->setRubberBand(QChartView::RectangleRubberBand);
    m_chartView->setMinimumHeight(280);
    m_chartView->setStyleSheet(QStringLiteral("background: #ffffff; border: 1px solid #cad5de;"));

    // Floating crisp annotation card inside chart view (matches materials-preview.png)
    m_infoCard = new QFrame(m_chartView);
    m_infoCard->setStyleSheet(
        QStringLiteral("QFrame { background: rgba(255, 255, 255, 232); "
                       "border: 1px solid #cad5de; border-radius: 3px; }"));
    auto* cardLayout = new QVBoxLayout(m_infoCard);
    cardLayout->setContentsMargins(8, 6, 8, 6);
    m_infoCardLabel = new QLabel(m_infoCard);
    m_infoCardLabel->setTextFormat(Qt::RichText);
    m_infoCardLabel->setStyleSheet(QStringLiteral("font-size: 12px; color: #202831; background: transparent; border: none;"));
    cardLayout->addWidget(m_infoCardLabel);
    m_infoCard->move(72, 46);
    m_infoCard->hide();

    layout->addWidget(m_chartView, 1);

    connect(resetBtn, &QPushButton::clicked, this, &PolarizationChartWidget::resetZoom);
    connect(exportBtn, &QPushButton::clicked, this, &PolarizationChartWidget::exportPng);
}

void PolarizationChartWidget::clear()
{
    m_chart->removeAllSeries();
    for (auto* axis : m_chart->axes())
        m_chart->removeAxis(axis);
    m_summaryLabel->setText(QStringLiteral("暂无极化数据"));
    if (m_infoCard)
        m_infoCard->hide();
}

void PolarizationChartWidget::updateInfoCard(const PolarizationAnalysisResult& analysis, int pointCount, bool rawLinearMode)
{
    if (!m_infoCard || !m_infoCardLabel)
        return;

    if (rawLinearMode || !analysis.valid)
    {
        if (pointCount <= 0)
        {
            m_infoCard->hide();
            return;
        }
        m_infoCardLabel->setText(
            QStringLiteral("<div><b>实测极化曲线</b></div><div>数据点数: %1</div>").arg(pointCount));
        m_infoCard->adjustSize();
        m_infoCard->show();
        return;
    }

    const QString baStr = (analysis.betaAMvDec > 0 ? QStringLiteral("+") : QString()) +
                          QString::number(analysis.betaAMvDec, 'f', 1);
    const QString html = QStringLiteral(
        "<div style='line-height:1.35;'>"
        "<div style='color:#4a5b6a;'>实验数据 (%1 点)</div>"
        "<div style='color:#cf3035;'>阳极拟合 (R²=%2)</div>"
        "<div style='color:#255cca;'>阴极拟合 (R²=%3)</div>"
        "<div>E<sub>corr</sub> = <b>%4 V</b></div>"
        "<div>i<sub>corr</sub> = <b>%5 A/cm²</b></div>"
        "<div>β<sub>a</sub> = %6 mV/dec</div>"
        "<div>β<sub>c</sub> = %7 mV/dec</div>"
        "<div>Corrosion rate = <b>%8 mm/year</b></div>"
        "</div>")
                             .arg(pointCount)
                             .arg(analysis.anodicR2, 0, 'f', 4)
                             .arg(analysis.cathodicR2, 0, 'f', 4)
                             .arg(analysis.ecorrV, 0, 'f', 4)
                             .arg(analysis.icorrACm2, 0, 'e', 3)
                             .arg(baStr)
                             .arg(analysis.betaCMvDec, 0, 'f', 1)
                             .arg(analysis.corrosionRateMmYear, 0, 'f', 3);
    m_infoCardLabel->setText(html);
    m_infoCard->adjustSize();
    m_infoCard->show();
}

void PolarizationChartWidget::setCurveData(
    const QString& title,
    const QVector<PolarizationPoint>& rawPoints,
    const PolarizationAnalysisResult& analysis)
{
    m_chart->removeAllSeries();
    for (auto* axis : m_chart->axes())
        m_chart->removeAxis(axis);

    m_chart->setTitle(title.isEmpty() ? QStringLiteral("极化曲线") : title);

    const auto& pts = analysis.processedCurve.isEmpty() ? rawPoints : analysis.processedCurve;
    if (pts.isEmpty())
    {
        clear();
        return;
    }

    auto* expSeries = new QScatterSeries(m_chart);
    expSeries->setName(QStringLiteral("实验数据"));
    expSeries->setMarkerSize(4.2);
    expSeries->setColor(QColor(QStringLiteral("#4a5b6a")));
    expSeries->setBorderColor(QColor(QStringLiteral("#4a5b6a")));

    double xMin = 1e9, xMax = -1e9, yMin = 1e9, yMax = -1e9;
    for (const auto& pt : pts)
    {
        if (std::abs(pt.currentDensityACm2) <= 1e-20 || !std::isfinite(pt.potentialV))
            continue;
        const double lx = std::log10(std::abs(pt.currentDensityACm2));
        expSeries->append(lx, pt.potentialV);
        xMin = std::min(xMin, lx);
        xMax = std::max(xMax, lx);
        yMin = std::min(yMin, pt.potentialV);
        yMax = std::max(yMax, pt.potentialV);
    }
    m_chart->addSeries(expSeries);

    auto addLine = [&](const QString& name, const QColor& color, Qt::PenStyle style, qreal width,
                       double x0, double x1, double slope, double intercept) {
        auto* s = new QLineSeries(m_chart);
        s->setName(name);
        QPen pen(color);
        pen.setStyle(style);
        pen.setWidthF(width);
        s->setPen(pen);
        s->append(x0, slope * x0 + intercept);
        s->append(x1, slope * x1 + intercept);
        yMin = std::min({yMin, slope * x0 + intercept, slope * x1 + intercept});
        yMax = std::max({yMax, slope * x0 + intercept, slope * x1 + intercept});
        m_chart->addSeries(s);
        return s;
    };

    QVector<QAbstractSeries*> allSeries{expSeries};
    if (analysis.valid)
    {
        const double logIcorr = analysis.logIcorrACm2;
        const double leftExt = std::min(xMin, logIcorr - 1.0);
        const double rightExt = std::max(xMax, logIcorr + 0.5);
        xMin = leftExt - 0.15;
        xMax = rightExt + 0.25;

        const double ax0 = (analysis.anodicEStartV - analysis.anodicInterceptV) / analysis.anodicSlopeVDec;
        const double ax1 = (analysis.anodicEEndV - analysis.anodicInterceptV) / analysis.anodicSlopeVDec;
        allSeries.push_back(addLine(
            QStringLiteral("阳极拟合"),
            QColor(QStringLiteral("#cf3035")), Qt::SolidLine, 2.2,
            ax0, ax1, analysis.anodicSlopeVDec, analysis.anodicInterceptV));

        const double cx0 = (analysis.cathodicEStartV - analysis.cathodicInterceptV) / analysis.cathodicSlopeVDec;
        const double cx1 = (analysis.cathodicEEndV - analysis.cathodicInterceptV) / analysis.cathodicSlopeVDec;
        allSeries.push_back(addLine(
            QStringLiteral("阴极拟合"),
            QColor(QStringLiteral("#255cca")), Qt::SolidLine, 2.2,
            cx0, cx1, analysis.cathodicSlopeVDec, analysis.cathodicInterceptV));

        allSeries.push_back(addLine(
            QStringLiteral("阳极外推"), QColor(QStringLiteral("#cf3035")), Qt::DashLine, 1.2,
            logIcorr - 1.0, rightExt + 0.2, analysis.anodicSlopeVDec, analysis.anodicInterceptV));
        allSeries.push_back(addLine(
            QStringLiteral("阴极外推"), QColor(QStringLiteral("#255cca")), Qt::DashLine, 1.2,
            logIcorr - 1.0, rightExt + 0.2, analysis.cathodicSlopeVDec, analysis.cathodicInterceptV));

        auto* corrPt = new QScatterSeries(m_chart);
        corrPt->setName(QStringLiteral("Ecorr"));
        corrPt->setMarkerSize(10.0);
        corrPt->setColor(Qt::transparent);
        corrPt->setBorderColor(QColor(QStringLiteral("#a64122")));
        corrPt->append(logIcorr, analysis.ecorrV);
        m_chart->addSeries(corrPt);
        allSeries.push_back(corrPt);

        m_summaryLabel->setText(
            QStringLiteral("%1 · Ecorr=%2 V | icorr=%3 A/cm² | βa=+%4 mV/dec | βc=%5 mV/dec | %6 mm/year")
                .arg(title)
                .arg(analysis.ecorrV, 0, 'f', 4)
                .arg(analysis.icorrACm2, 0, 'e', 3)
                .arg(analysis.betaAMvDec, 0, 'f', 1)
                .arg(analysis.betaCMvDec, 0, 'f', 1)
                .arg(analysis.corrosionRateMmYear, 0, 'f', 3));
    }
    else
    {
        m_summaryLabel->setText(analysis.warning.isEmpty()
                                    ? QStringLiteral("%1 · 已加载 %2 个数据点").arg(title).arg(pts.size())
                                    : analysis.warning);
    }

    auto* axisX = new QValueAxis(m_chart);
    axisX->setTitleText(QStringLiteral("log₁₀ |i| (A/cm²)"));
    axisX->setGridLineColor(QColor(QStringLiteral("#e3e9ee")));
    axisX->setLinePenColor(QColor(QStringLiteral("#738391")));
    auto* axisY = new QValueAxis(m_chart);
    axisY->setTitleText(QStringLiteral("电位 E (V)"));
    axisY->setGridLineColor(QColor(QStringLiteral("#e3e9ee")));
    axisY->setLinePenColor(QColor(QStringLiteral("#738391")));

    if (xMin < xMax)
        axisX->setRange(xMin, xMax);
    if (yMin < yMax)
    {
        const double pad = 0.05 * std::max(yMax - yMin, 1e-6);
        axisY->setRange(yMin - pad, yMax + pad);
    }

    m_chart->addAxis(axisX, Qt::AlignBottom);
    m_chart->addAxis(axisY, Qt::AlignLeft);
    for (auto* s : allSeries)
    {
        s->attachAxis(axisX);
        s->attachAxis(axisY);
    }

    updateInfoCard(analysis, pts.size(), false);
}

void PolarizationChartWidget::setRawCurvePreview(
    const QString& title,
    const QVector<PolarizationPoint>& rawPoints)
{
    m_chart->removeAllSeries();
    for (auto* axis : m_chart->axes())
        m_chart->removeAxis(axis);

    m_chart->setTitle(title.isEmpty() ? QStringLiteral("极化曲线边界预览") : title);
    if (rawPoints.isEmpty())
    {
        clear();
        return;
    }

    auto* line = new QLineSeries(m_chart);
    line->setName(QStringLiteral("实测极化曲线"));
    QPen pen(QColor(QStringLiteral("#215b95")));
    pen.setWidthF(2.0);
    line->setPen(pen);

    double xMin = 1e9, xMax = -1e9, yMin = 1e9, yMax = -1e9;
    for (const auto& pt : rawPoints)
    {
        if (!std::isfinite(pt.currentDensityACm2) || !std::isfinite(pt.potentialV))
            continue;
        line->append(pt.currentDensityACm2, pt.potentialV);
        xMin = std::min(xMin, pt.currentDensityACm2);
        xMax = std::max(xMax, pt.currentDensityACm2);
        yMin = std::min(yMin, pt.potentialV);
        yMax = std::max(yMax, pt.potentialV);
    }
    m_chart->addSeries(line);

    auto* axisX = new QValueAxis(m_chart);
    axisX->setTitleText(QStringLiteral("电流密度 i (A/cm²)"));
    axisX->setGridLineColor(QColor(QStringLiteral("#e3e9ee")));
    auto* axisY = new QValueAxis(m_chart);
    axisY->setTitleText(QStringLiteral("电位 E (V)"));
    axisY->setGridLineColor(QColor(QStringLiteral("#e3e9ee")));
    if (xMin < xMax)
    {
        const double px = 0.05 * (xMax - xMin);
        axisX->setRange(xMin - px, xMax + px);
    }
    if (yMin < yMax)
    {
        const double py = 0.05 * (yMax - yMin);
        axisY->setRange(yMin - py, yMax + py);
    }
    m_chart->addAxis(axisX, Qt::AlignBottom);
    m_chart->addAxis(axisY, Qt::AlignLeft);
    line->attachAxis(axisX);
    line->attachAxis(axisY);

    m_summaryLabel->setText(QStringLiteral("%1 · 极化数据点数: %2").arg(title).arg(rawPoints.size()));
    updateInfoCard(PolarizationAnalysisResult{}, rawPoints.size(), true);
}

void PolarizationChartWidget::resetZoom()
{
    m_chart->zoomReset();
}

void PolarizationChartWidget::exportPng()
{
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出极化曲线图"), QStringLiteral("polarization_curve.png"),
        QStringLiteral("PNG 图像 (*.png)"));
    if (path.isEmpty())
        return;
    if (!m_chartView->grab().save(path, "PNG"))
        QMessageBox::warning(this, QStringLiteral("导出失败"), QStringLiteral("无法保存图像到：%1").arg(path));
}

} // namespace Corrosion
