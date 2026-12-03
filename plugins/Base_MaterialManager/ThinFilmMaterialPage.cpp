#include "ThinFilmMaterialPage.h"
#include "CorrosionMaterialStore.h"
#include "DomainAssignmentGroup.h"
#include "ThinFilmAnalyzer.h"

#include <QChart>
#include <QChartView>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLineSeries>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QValueAxis>

namespace Corrosion
{

ThinFilmMaterialPage::ThinFilmMaterialPage(const ThinFilmMaterialData& initial, QWidget* parent)
    : BasePage(QStringLiteral("ThinFilmMaterialPage"))
    , m_data(initial)
{
    Q_UNUSED(parent);
    auto* layout = new QVBoxLayout(this);

    auto* box = new QGroupBox(QStringLiteral("大气薄液膜属性与环境解析"), this);
    auto* form = new QFormLayout(box);
    m_nameEdit = new QLineEdit(box);
    m_regionEdit = new QLineEdit(box);
    m_naclSpin = new QDoubleSpinBox(box);
    m_naclSpin->setDecimals(4);
    m_naclSpin->setRange(0.001, 6.0);
    form->addRow(QStringLiteral("液膜名称:"), m_nameEdit);
    form->addRow(QStringLiteral("地区/站位:"), m_regionEdit);
    form->addRow(QStringLiteral("等效 NaCl 浓度 (mol/L):"), m_naclSpin);
    layout->addWidget(box);

    m_domainGroup = new DomainAssignmentGroup(this);
    layout->addWidget(m_domainGroup);
    connect(m_domainGroup, &DomainAssignmentGroup::domainsChanged, this, [this](const QVector<int>& ids) {
        m_data.assignedDomainIds = ids;
        if (!m_updatingUi)
            emit domainAssignmentChanged(m_data.id, ids);
    });

    auto* btnRow = new QHBoxLayout;
    auto* sampleBtn = new QPushButton(QStringLiteral("加载内置 365 天环境示例"), this);
    auto* importBtn = new QPushButton(QStringLiteral("导入自定义环境目录"), this);
    auto* analyzeBtn = new QPushButton(QStringLiteral("解析液膜参数"), this);
    btnRow->addWidget(sampleBtn);
    btnRow->addWidget(importBtn);
    btnRow->addWidget(analyzeBtn);
    layout->addLayout(btnRow);

    m_summaryLabel = new QLabel(this);
    m_summaryLabel->setWordWrap(true);
    layout->addWidget(m_summaryLabel);

    m_chart = new QChart;
    m_chart->setTitle(QStringLiteral("液膜电导率 / 相对湿度随时间演化"));
    m_chartView = new QChartView(m_chart, this);
    m_chartView->setRenderHint(QPainter::Antialiasing, true);
    m_chartView->setMinimumHeight(210);
    layout->addWidget(m_chartView);

    m_table = new QTableWidget(0, 7, this);
    m_table->setHorizontalHeaderLabels({
        QStringLiteral("时间(h)"), QStringLiteral("状态"), QStringLiteral("液膜厚度(m)"),
        QStringLiteral("pH"), QStringLiteral("O₂扩散(m²/s)"),
        QStringLiteral("电导率(S/m)"), QStringLiteral("O₂极限电流(A/m²)")
    });
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(m_table, 1);

    connect(sampleBtn, &QPushButton::clicked, this, &ThinFilmMaterialPage::onLoadSample365Clicked);
    connect(importBtn, &QPushButton::clicked, this, &ThinFilmMaterialPage::onImportSeriesClicked);
    connect(analyzeBtn, &QPushButton::clicked, this, &ThinFilmMaterialPage::onAnalyzeClicked);

    m_updatingUi = true;
    m_nameEdit->setText(m_data.name);
    m_regionEdit->setText(m_data.regionName);
    m_naclSpin->setValue(m_data.naclMolL);
    if (m_domainGroup)
    {
        m_domainGroup->setMaterialIdentity(m_data.id);
        m_domainGroup->setAssignedDomains(m_data.assignedDomainIds);
    }
    m_updatingUi = false;
    refreshDisplay();
}

void ThinFilmMaterialPage::beforeLoad()
{
    refreshDisplay();
    if (m_domainGroup)
    {
        m_domainGroup->refreshMeshDomains();
        m_domainGroup->highlightAssigned();
        m_domainGroup->startViewportPick();
    }
}

void ThinFilmMaterialPage::beforeUnload()
{
    m_data.name = m_nameEdit->text().trimmed();
    m_data.regionName = m_regionEdit->text().trimmed();
    m_data.naclMolL = m_naclSpin->value();
    if (m_domainGroup)
    {
        m_data.assignedDomainIds = m_domainGroup->assignedDomains();
        m_domainGroup->stopViewportPick();
        m_domainGroup->clearHighlight();
    }
    emit thinFilmChanged(m_data);
}

void ThinFilmMaterialPage::setThinFilmData(const ThinFilmMaterialData& data)
{
    m_updatingUi = true;
    m_data = data;
    m_nameEdit->setText(m_data.name);
    m_regionEdit->setText(m_data.regionName);
    m_naclSpin->setValue(m_data.naclMolL);
    if (m_domainGroup)
    {
        m_domainGroup->setMaterialIdentity(m_data.id);
        m_domainGroup->setAssignedDomains(m_data.assignedDomainIds);
    }
    m_updatingUi = false;
    refreshDisplay();
}

void ThinFilmMaterialPage::refreshDomainAssignments(const QMap<int, QPair<QString, QString>>& ownership)
{
    if (m_domainGroup)
        m_domainGroup->setOwnershipMap(ownership);
}

void ThinFilmMaterialPage::onLoadSample365Clicked()
{
    const QString envDir = QDir(CorrosionMaterialStore::resourceBaseDir())
                               .filePath(QStringLiteral("environment_curves"));
    m_tempSeries = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envDir).filePath(QStringLiteral("温度365.txt")));
    m_rhSeries = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envDir).filePath(QStringLiteral("湿度365.txt")));
    m_phSeries = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envDir).filePath(QStringLiteral("ph365.txt")));
    m_pressSeries = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envDir).filePath(QStringLiteral("P365.txt")));
    m_saltSeries = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envDir).filePath(QStringLiteral("LD365.txt")));
    onAnalyzeClicked();
}

void ThinFilmMaterialPage::onImportSeriesClicked()
{
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("选择包含环境曲线 TXT 的目录"));
    if (dir.isEmpty())
        return;
    auto tryLoad = [&](const QStringList& names) {
        for (const QString& n : names)
        {
            const QString p = QDir(dir).filePath(n);
            if (QFileInfo::exists(p))
                return ThinFilmAnalyzer::loadTimeSeriesTxt(p);
        }
        return QVector<QPair<double, double>>{};
    };
    m_tempSeries = tryLoad({QStringLiteral("温度365.txt"), QStringLiteral("temperature.txt"), QStringLiteral("T.txt")});
    m_rhSeries = tryLoad({QStringLiteral("湿度365.txt"), QStringLiteral("humidity.txt"), QStringLiteral("RH.txt")});
    m_phSeries = tryLoad({QStringLiteral("ph365.txt"), QStringLiteral("ph.txt")});
    m_pressSeries = tryLoad({QStringLiteral("P365.txt"), QStringLiteral("pressure.txt")});
    m_saltSeries = tryLoad({QStringLiteral("LD365.txt"), QStringLiteral("salt.txt")});
    onAnalyzeClicked();
}

void ThinFilmMaterialPage::onAnalyzeClicked()
{
    if (m_tempSeries.isEmpty() && m_rhSeries.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("缺少数据"), QStringLiteral("请先加载示例或导入环境曲线数据。"));
        return;
    }
    const QString existingId = m_data.id;
    m_data = ThinFilmAnalyzer::analyzeFromSeries(
        m_nameEdit->text().trimmed(), m_regionEdit->text().trimmed(),
        m_tempSeries, m_rhSeries, m_phSeries, m_pressSeries, m_saltSeries,
        m_naclSpin->value());
    m_data.id = existingId;
    refreshDisplay();
    emit thinFilmChanged(m_data);
}

void ThinFilmMaterialPage::refreshDisplay()
{
    const int total = m_data.points.size();
    m_summaryLabel->setText(
        QStringLiteral("采样时刻数: %1  |  无电化学腐蚀(干): %2  |  潮大气腐蚀: %3  |  湿大气腐蚀: %4  |  平均电导率: %5 S/m")
            .arg(total)
            .arg(m_data.dryHours)
            .arg(m_data.dampHours)
            .arg(m_data.wetHours)
            .arg(m_data.meanConductivitySm, 0, 'f', 4));

    const int showCount = std::min<int>(total, 300);
    m_table->setRowCount(showCount);
    for (int r = 0; r < showCount; ++r)
    {
        const auto& pt = m_data.points[r];
        const QString regimeStr = pt.regime == AtmosphericRegime::Wet
                                      ? QStringLiteral("湿大气")
                                      : (pt.regime == AtmosphericRegime::Damp ? QStringLiteral("潮大气") : QStringLiteral("干燥"));
        m_table->setItem(r, 0, new QTableWidgetItem(QString::number(pt.timeHours, 'f', 1)));
        m_table->setItem(r, 1, new QTableWidgetItem(regimeStr));
        m_table->setItem(r, 2, new QTableWidgetItem(QString::number(pt.filmThicknessM, 'e', 2)));
        m_table->setItem(r, 3, new QTableWidgetItem(QString::number(pt.ph, 'f', 2)));
        m_table->setItem(r, 4, new QTableWidgetItem(QString::number(pt.o2DiffusivityM2S, 'e', 2)));
        m_table->setItem(r, 5, new QTableWidgetItem(QString::number(pt.conductivitySm, 'f', 4)));
        m_table->setItem(r, 6, new QTableWidgetItem(QString::number(pt.o2LimitingCurrentAM2, 'f', 3)));
    }

    m_chart->removeAllSeries();
    for (auto* ax : m_chart->axes())
        m_chart->removeAxis(ax);
    if (m_data.points.isEmpty())
        return;

    auto* condSeries = new QLineSeries(m_chart);
    condSeries->setName(QStringLiteral("液膜电导率 (S/m)"));
    for (int i = 0; i < showCount; ++i)
        condSeries->append(m_data.points[i].timeHours, m_data.points[i].conductivitySm);
    m_chart->addSeries(condSeries);

    auto* axX = new QValueAxis(m_chart);
    axX->setTitleText(QStringLiteral("时间 (h)"));
    auto* axY = new QValueAxis(m_chart);
    axY->setTitleText(QStringLiteral("σ (S/m)"));
    m_chart->addAxis(axX, Qt::AlignBottom);
    m_chart->addAxis(axY, Qt::AlignLeft);
    condSeries->attachAxis(axX);
    condSeries->attachAxis(axY);
}

} // namespace Corrosion
