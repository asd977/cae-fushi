#include "CurvePlotWidget.h"

#include <QApplication>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPalette>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "qcustomplot.h"

CurvePlotWidget::CurvePlotWidget(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(6);

    auto* controls = new QHBoxLayout;
    controls->setSpacing(8);
    auto* title = new QLabel(QStringLiteral("计算过程曲线"), this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    auto* reset = new QPushButton(QStringLiteral("适应数据"), this);
    auto* exportPng = new QPushButton(QStringLiteral("导出图片"), this);
    reset->setToolTip(QStringLiteral("恢复显示完整数据范围"));
    exportPng->setToolTip(QStringLiteral("保存当前图表为 PNG 图片"));
    controls->addWidget(title);
    controls->addStretch();
    controls->addWidget(reset);
    controls->addWidget(exportPng);
    layout->addLayout(controls);

    m_plot = new QCustomPlot(this);
    m_plot->setObjectName(QStringLiteral("postProcessCurvePlot"));
    m_plot->setMinimumHeight(260);
    m_plot->legend->setVisible(false);
    m_plot->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom | QCP::iSelectPlottables);
    m_plot->setNoAntialiasingOnDrag(true);
    m_plot->axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    m_plot->axisRect()->setRangeZoom(Qt::Horizontal | Qt::Vertical);
    m_plot->xAxis->setLabel(QStringLiteral("折减系数"));
    m_plot->yAxis->setLabel(QStringLiteral("数值"));
    for (int i = 0; i < 4; ++i)
        m_plot->addGraph();

    const QColor seriesColors[] = {
        QColor(35, 118, 188), QColor(226, 125, 40),
        QColor(44, 157, 112), QColor(202, 61, 75)
    };
    const QString seriesNames[] = {
        QStringLiteral("FOS"), QStringLiteral("PTOT"),
        QStringLiteral("MAX UR"), QStringLiteral("LOOP")
    };
    for (int i = 0; i < 4; ++i) {
        m_plot->graph(i)->setName(seriesNames[i]);
        m_plot->graph(i)->setPen(QPen(seriesColors[i], 2.1));
        m_plot->graph(i)->setLineStyle(QCPGraph::lsLine);
    }
    layout->addWidget(m_plot, 1);

    m_statusLabel = new QLabel(QStringLiteral("滚轮缩放 · 左键拖动平移 · 双击复位"), this);
    m_statusLabel->setProperty("secondary", true);
    layout->addWidget(m_statusLabel);

    connect(reset, &QPushButton::clicked, this, [this] { resetView(); });
    connect(m_plot, &QCustomPlot::mouseDoubleClick, this,
            [this](QMouseEvent*) { resetView(); });
    connect(m_plot, &QCustomPlot::mouseMove, this, [this](QMouseEvent* event) {
        if (m_points.isEmpty()) return;
        const double x = m_plot->xAxis->pixelToCoord(event->pos().x());
        const double y = m_plot->yAxis->pixelToCoord(event->pos().y());
        m_statusLabel->setText(QStringLiteral("X：%1   Y：%2   |   滚轮缩放 · 拖动平移 · 双击复位")
            .arg(QString::number(x, 'g', 6), QString::number(y, 'g', 6)));
    });
    connect(exportPng, &QPushButton::clicked, this, [this] {
        if (m_points.isEmpty()) return;
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("导出计算曲线"),
            QStringLiteral("calculation-curve.png"), QStringLiteral("PNG 图片 (*.png)"));
        if (path.isEmpty()) return;
        const bool success = m_plot->savePng(path, 1600, 900);
        m_statusLabel->setText(success
            ? QStringLiteral("已导出：%1").arg(path)
            : QStringLiteral("图片导出失败，请检查文件路径及写入权限。"));
    });
    updatePlotPalette();
}

bool CurvePlotWidget::loadDataFromTraceFile(const QString& filePath, const QString& xField,
                                            const QSet<QString>& yFields, QString* errMsg)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errMsg) *errMsg = QStringLiteral("打开 TRACE 文件失败：%1").arg(filePath);
        return false;
    }

    const QRegularExpression pattern(
        "ISTEP=\\s*(\\d+)\\s+FOS=\\s*([+-]?\\d*\\.?\\d+(?:[Ee][+-]?\\d+)?)\\s+ptot=\\s*([+-]?\\d*\\.?\\d+(?:[Ee][+-]?\\d+)?)\\s+MAX\\s+UR=\\s*([+-]?\\d*\\.?\\d+(?:[Ee][+-]?\\d+)?)\\s+LOOP=\\s*(\\d+)");

    QVector<TracePoint> parsed;
    while (!file.atEnd()) {
        const QString line = QString::fromLocal8Bit(file.readLine()).trimmed();
        if (line.isEmpty()) continue;
        const QRegularExpressionMatch match = pattern.match(line);
        if (!match.hasMatch()) continue;
        TracePoint point;
        point.istep = match.captured(1).toInt();
        point.fos = match.captured(2).toDouble();
        point.ptot = match.captured(3).toDouble();
        point.maxUr = match.captured(4).toDouble();
        point.loop = match.captured(5).toDouble();
        parsed.push_back(point);
    }
    if (parsed.isEmpty()) {
        if (errMsg) *errMsg = QStringLiteral("TRACE 文件没有可解析数据：%1").arg(filePath);
        return false;
    }
    const bool hasField = yFields.contains(QStringLiteral("FOS")) ||
                          yFields.contains(QStringLiteral("PTOT")) ||
                          yFields.contains(QStringLiteral("MAX UR")) ||
                          yFields.contains(QStringLiteral("LOOP"));
    if (!hasField) {
        if (errMsg) *errMsg = QStringLiteral("至少选择一条纵轴曲线");
        return false;
    }
    m_tracePath = filePath;
    m_points = parsed;
    renderPlot(xField, yFields);
    if (errMsg) errMsg->clear();
    return true;
}

void CurvePlotWidget::renderPlot(const QString& xField, const QSet<QString>& yFields)
{
    QVector<double> x, fos, ptot, maxUr, loop;
    x.reserve(m_points.size());
    fos.reserve(m_points.size());
    ptot.reserve(m_points.size());
    maxUr.reserve(m_points.size());
    loop.reserve(m_points.size());

    for (const TracePoint& point : qAsConst(m_points)) {
        // FOS used to fall through to ISTEP, so selecting "折减系数" silently
        // drew the wrong horizontal axis. Always use the chosen source field.
        x.push_back(xField == QLatin1String("FOS") ? point.fos
                    : xField == QLatin1String("LOOP") ? point.loop : point.istep);
        fos.push_back(point.fos);
        ptot.push_back(point.ptot);
        maxUr.push_back(point.maxUr);
        loop.push_back(point.loop);
    }
    m_plot->xAxis->setLabel(xField == QLatin1String("FOS") ? QStringLiteral("折减系数")
        : xField == QLatin1String("LOOP") ? QStringLiteral("迭代次数")
        : QStringLiteral("计算步"));
    m_plot->yAxis->setLabel(QStringLiteral("数值"));
    const QVector<QVector<double>> values{fos, ptot, maxUr, loop};
    const QString fields[] = {QStringLiteral("FOS"), QStringLiteral("PTOT"),
                              QStringLiteral("MAX UR"), QStringLiteral("LOOP")};
    for (int i = 0; i < 4; ++i) {
        m_plot->graph(i)->setVisible(yFields.contains(fields[i]));
        m_plot->graph(i)->setData(x, values[i]);
    }
    m_plot->legend->setVisible(yFields.contains(QStringLiteral("__SHOW_LEGEND__")));
    // Only visible series must affect the y range. QCustomPlot's true flag
    // here means onlyVisiblePlottables (not onlyEnlarge).
    resetView();
    m_statusLabel->setText(QStringLiteral("%1 条记录 · 滚轮缩放 · 拖动平移 · 双击复位")
                               .arg(m_points.size()));
}

void CurvePlotWidget::resetView()
{
    if (m_points.isEmpty()) return;
    m_plot->rescaleAxes(true);
    const QCPRange range = m_plot->xAxis->range();
    if (range.size() <= 0) m_plot->xAxis->setRange(range.center() - 0.5,
                                                  range.center() + 0.5);
    m_plot->replot();
}

void CurvePlotWidget::updatePlotPalette()
{
    if (!m_plot) return;
    const QColor paper = palette().color(QPalette::Base);
    const QColor ink = palette().color(QPalette::Text);
    const QColor subtle = palette().color(QPalette::Mid);
    m_plot->setBackground(QBrush(paper));
    m_plot->axisRect()->setBackground(QBrush(paper));
    m_plot->legend->setBrush(QBrush(paper));
    m_plot->legend->setTextColor(ink);
    m_plot->legend->setBorderPen(QPen(subtle, 1));
    for (QCPAxis* axis : {m_plot->xAxis, m_plot->yAxis}) {
        axis->setLabelColor(ink);
        axis->setTickLabelColor(ink);
        axis->setBasePen(QPen(subtle, 1));
        axis->setTickPen(QPen(subtle, 1));
        axis->setSubTickPen(QPen(subtle, 1));
        axis->grid()->setPen(QPen(subtle, 1, Qt::DotLine));
        axis->grid()->setSubGridVisible(false);
    }
    m_plot->replot();
}

void CurvePlotWidget::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
        updatePlotPalette();
}
