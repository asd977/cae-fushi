#include "CorrosionPhysicsPage.h"

#include <ServiceRegistry.h>
#include <services/MaterialManagerService.h>
#include <services/MeshModuleControllerService.h>

#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QTableWidget>
#include <QTextStream>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace Corrosion
{
namespace
{
QVector<QPair<double, double>> parseTwoColTxt(const QString& filePath, QString* errMsg = nullptr)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errMsg) *errMsg = QStringLiteral("无法打开文件：%1").arg(filePath);
        return {};
    }
    QVector<QPair<double, double>> pts;
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8);
    static const QRegularExpression sep(QStringLiteral("[\\s,;\\t]+"));
    bool first = true;
    while (!in.atEnd())
    {
        QString line = in.readLine();
        if (first && !line.isEmpty() && line.at(0) == QChar(0xFEFF))
            line.remove(0, 1);
        first = false;
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QStringList cols = line.split(sep, Qt::SkipEmptyParts);
        if (cols.size() < 2)
            continue;
        bool ok0 = false, ok1 = false;
        const double t = cols[0].toDouble(&ok0);
        const double v = cols[1].toDouble(&ok1);
        if (ok0 && ok1 && std::isfinite(t) && std::isfinite(v))
            pts.push_back({t, v});
    }
    if (pts.size() < 2 && errMsg)
        *errMsg = QStringLiteral("有效时间序列点少于 2 个。");
    return pts;
}

QString envResourcesDir()
{
    const QString exe = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(exe).filePath(QStringLiteral("corrosion-resources/environment_curves")),
        QDir(exe).filePath(QStringLiteral("../corrosion-resources/environment_curves")),
        QDir(exe).filePath(QStringLiteral("../../resources/corrosion/environment_curves")),
    };
    for (const QString& c : candidates)
        if (QFileInfo::exists(c))
            return QDir::cleanPath(c);
    return candidates.first();
}

QString unitForSeriesKey(const QString& key)
{
    if (key == QLatin1String("temperature")) return QStringLiteral("°C");
    if (key == QLatin1String("humidity"))    return QStringLiteral("0~1 / %");
    if (key == QLatin1String("ph"))          return QStringLiteral("1");
    if (key == QLatin1String("pressure"))    return QStringLiteral("kPa");
    if (key == QLatin1String("saltfall"))    return QStringLiteral("mg/100cm²");
    return {};
}
} // namespace

CorrosionPhysicsPage::CorrosionPhysicsPage(QWidget* parent)
    : BasePage(QStringLiteral("CorrosionPhysicsPage"))
{
    if (parent)
        setParent(parent);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(scroll);

    auto* content = new QWidget(scroll);
    scroll->setWidget(content);
    auto* mainLayout = new QVBoxLayout(content);
    mainLayout->setContentsMargins(10, 10, 10, 14);
    mainLayout->setSpacing(10);

    auto* titleLabel = new QLabel(QStringLiteral("物理模型"), content);
    titleLabel->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: bold; color: #202831;"));
    mainLayout->addWidget(titleLabel);

    // 1. Corrosion Environment Type & Input Mode
    auto* envBox = new QGroupBox(QStringLiteral("环境与输运模型"), content);
    auto* envLayout = new QVBoxLayout(envBox);

    auto* typeForm = new QFormLayout;
    m_envTypeCombo = new QComboBox(envBox);
    m_envTypeCombo->addItem(QStringLiteral("全浸腐蚀"), static_cast<int>(EnvironmentMode::Immersion));
    m_envTypeCombo->addItem(QStringLiteral("大气腐蚀"), static_cast<int>(EnvironmentMode::Atmosphere));
    typeForm->addRow(QStringLiteral("腐蚀类型:"), m_envTypeCombo);

    auto* radioRow = new QHBoxLayout;
    radioRow->setSpacing(8);
    const QString cardRadioStyle = QStringLiteral(
        "QRadioButton { border: 1px solid #cad5de; padding: 6px 12px; border-radius: 3px; background: #ffffff; }"
        "QRadioButton:checked { background: #eff6fc; border-color: #215b95; font-weight: 600; }");
    m_constRadio = new QRadioButton(QStringLiteral("常数输入"), envBox);
    m_seriesRadio = new QRadioButton(QStringLiteral("时间序列输入"), envBox);
    m_constRadio->setStyleSheet(cardRadioStyle);
    m_seriesRadio->setStyleSheet(cardRadioStyle);
    m_constRadio->setChecked(true);
    radioRow->addWidget(m_constRadio);
    radioRow->addWidget(m_seriesRadio);
    radioRow->addStretch(1);
    typeForm->addRow(QStringLiteral("环境输入:"), radioRow);
    envLayout->addLayout(typeForm);

    // Immersion constants
    m_immersionBox = new QGroupBox(QStringLiteral("全浸环境常数"), envBox);
    auto* immForm = new QFormLayout(m_immersionBox);
    m_condSpin = new QDoubleSpinBox(m_immersionBox);
    m_condSpin->setDecimals(5);
    m_condSpin->setRange(1e-6, 1000.0);
    m_condSpin->setSuffix(QStringLiteral(" S/m"));
    m_doSpin = new QDoubleSpinBox(m_immersionBox);
    m_doSpin->setDecimals(3);
    m_doSpin->setRange(0.0, 50.0);
    m_doSpin->setSuffix(QStringLiteral(" mg/L"));
    m_salinitySpin = new QDoubleSpinBox(m_immersionBox);
    m_salinitySpin->setDecimals(3);
    m_salinitySpin->setRange(0.0, 400.0);
    m_salinitySpin->setSuffix(QStringLiteral(" ‰"));
    m_immPhSpin = new QDoubleSpinBox(m_immersionBox);
    m_immPhSpin->setDecimals(2);
    m_immPhSpin->setRange(0.0, 14.0);
    m_immTempSpin = new QDoubleSpinBox(m_immersionBox);
    m_immTempSpin->setDecimals(2);
    m_immTempSpin->setRange(-50.0, 200.0);
    m_immTempSpin->setSuffix(QStringLiteral(" °C"));
    immForm->addRow(QStringLiteral("电导率 σ:"), m_condSpin);
    immForm->addRow(QStringLiteral("溶解氧:"), m_doSpin);
    immForm->addRow(QStringLiteral("盐度:"), m_salinitySpin);
    immForm->addRow(QStringLiteral("pH:"), m_immPhSpin);
    immForm->addRow(QStringLiteral("温度:"), m_immTempSpin);
    envLayout->addWidget(m_immersionBox);

    // Atmosphere constants
    m_atmBox = new QGroupBox(QStringLiteral("大气环境常数"), envBox);
    auto* atmForm = new QFormLayout(m_atmBox);
    m_pressSpin = new QDoubleSpinBox(m_atmBox);
    m_pressSpin->setDecimals(3);
    m_pressSpin->setRange(1.0, 500.0);
    m_pressSpin->setSuffix(QStringLiteral(" kPa"));
    m_atmTempSpin = new QDoubleSpinBox(m_atmBox);
    m_atmTempSpin->setDecimals(2);
    m_atmTempSpin->setRange(-50.0, 100.0);
    m_atmTempSpin->setSuffix(QStringLiteral(" °C"));
    m_humiditySpin = new QDoubleSpinBox(m_atmBox);
    m_humiditySpin->setDecimals(2);
    m_humiditySpin->setRange(1.0, 100.0);
    m_humiditySpin->setSuffix(QStringLiteral(" %"));
    m_atmPhSpin = new QDoubleSpinBox(m_atmBox);
    m_atmPhSpin->setDecimals(2);
    m_atmPhSpin->setRange(0.0, 14.0);
    m_saltFallSpin = new QDoubleSpinBox(m_atmBox);
    m_saltFallSpin->setDecimals(3);
    m_saltFallSpin->setRange(0.0, 5000.0);
    m_saltFallSpin->setSuffix(QStringLiteral(" mg/100cm²"));
    atmForm->addRow(QStringLiteral("大气压:"), m_pressSpin);
    atmForm->addRow(QStringLiteral("温度:"), m_atmTempSpin);
    atmForm->addRow(QStringLiteral("相对湿度:"), m_humiditySpin);
    atmForm->addRow(QStringLiteral("pH:"), m_atmPhSpin);
    atmForm->addRow(QStringLiteral("氯离子/盐雾沉降量:"), m_saltFallSpin);
    envLayout->addWidget(m_atmBox);

    // Time-series panel (matches workbench.js)
    m_seriesBox = new QGroupBox(QStringLiteral("环境时间序列输入"), envBox);
    auto* serLayout = new QVBoxLayout(m_seriesBox);
    auto* serForm = new QFormLayout;
    m_seriesFieldCombo = new QComboBox(m_seriesBox);
    m_seriesFieldCombo->addItem(QStringLiteral("温度 (°C)"), QStringLiteral("temperature"));
    m_seriesFieldCombo->addItem(QStringLiteral("湿度 (0~1 / %)"), QStringLiteral("humidity"));
    m_seriesFieldCombo->addItem(QStringLiteral("pH"), QStringLiteral("ph"));
    m_seriesFieldCombo->addItem(QStringLiteral("大气压 (kPa)"), QStringLiteral("pressure"));
    m_seriesFieldCombo->addItem(QStringLiteral("盐沉降/氯离子 (LD)"), QStringLiteral("saltfall"));

    m_valueUnitLabel = new QLabel(QStringLiteral("°C"), m_seriesBox);
    m_timeUnitCombo = new QComboBox(m_seriesBox);
    m_timeUnitCombo->addItems({QStringLiteral("小时"), QStringLiteral("天"), QStringLiteral("秒")});
    m_interpCombo = new QComboBox(m_seriesBox);
    m_interpCombo->addItem(QStringLiteral("线性"), QStringLiteral("linear"));
    m_interpCombo->addItem(QStringLiteral("阶梯"), QStringLiteral("previous"));

    serForm->addRow(QStringLiteral("环境参数:"), m_seriesFieldCombo);
    serForm->addRow(QStringLiteral("数值单位:"), m_valueUnitLabel);
    serForm->addRow(QStringLiteral("时间单位:"), m_timeUnitCombo);
    serForm->addRow(QStringLiteral("插值方式:"), m_interpCombo);
    serLayout->addLayout(serForm);

    auto* serBtnRow = new QHBoxLayout;
    auto* importSerBtn = new QPushButton(QStringLiteral("导入 TXT"), m_seriesBox);
    auto* sampleSerBtn = new QPushButton(QStringLiteral("加载 365 天示例"), m_seriesBox);
    m_drawSeriesBtn = new QPushButton(QStringLiteral("绘图"), m_seriesBox);
    m_clearSeriesBtn = new QPushButton(QStringLiteral("清除"), m_seriesBox);
    m_drawSeriesBtn->setEnabled(false);
    m_clearSeriesBtn->setEnabled(false);
    serBtnRow->addWidget(importSerBtn);
    serBtnRow->addWidget(sampleSerBtn);
    serBtnRow->addWidget(m_drawSeriesBtn);
    serBtnRow->addWidget(m_clearSeriesBtn);
    serLayout->addLayout(serBtnRow);

    m_seriesInfoLabel = new QLabel(m_seriesBox);
    m_seriesInfoLabel->setWordWrap(true);
    m_seriesInfoLabel->setStyleSheet(QStringLiteral("color: #526675;"));
    serLayout->addWidget(m_seriesInfoLabel);
    envLayout->addWidget(m_seriesBox);

    mainLayout->addWidget(envBox);

    // 2. Electrolyte 3D Volume Domain Assignment
    auto* domBox = new QGroupBox(QStringLiteral("计算域材料归属与电解质电导率（体域 dim=3）"), content);
    auto* domLayout = new QVBoxLayout(domBox);
    auto* domBtnRow = new QHBoxLayout;
    auto* refreshBtn = new QPushButton(QStringLiteral("从网格/材料同步体域"), domBox);
    auto* highlightBtn = new QPushButton(QStringLiteral("高亮选中域"), domBox);
    domBtnRow->addWidget(refreshBtn);
    domBtnRow->addWidget(highlightBtn);
    domBtnRow->addStretch(1);
    domLayout->addLayout(domBtnRow);

    m_domainTable = new QTableWidget(0, 4, domBox);
    m_domainTable->setHorizontalHeaderLabels({
        QStringLiteral("物理组 ID"), QStringLiteral("域名称"),
        QStringLiteral("计算域材料类型 / 电解液"), QStringLiteral("电导率 σ (S/m)")
    });
    m_domainTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_domainTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_domainTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_domainTable->setMinimumHeight(140);
    m_domainTable->setMaximumHeight(220);
    domLayout->addWidget(m_domainTable);
    mainLayout->addWidget(domBox);

    auto* applyRow = new QHBoxLayout();
    auto* applyBtn = new QPushButton(QStringLiteral("确认"), content);
    applyBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: #215b95; color: white; border: 1px solid #215b95; font-weight: bold; padding: 6px 18px; border-radius: 3px; }"
        "QPushButton:hover { background: #174a7d; }"));
    applyRow->addWidget(applyBtn);
    applyRow->addStretch(1);
    mainLayout->addLayout(applyRow);

    m_statusLabel = new QLabel(content);
    m_statusLabel->setWordWrap(true);
    mainLayout->addWidget(m_statusLabel);
    mainLayout->addStretch(1);

    connect(m_envTypeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &CorrosionPhysicsPage::onModeOrInputChanged);
    connect(m_constRadio, &QRadioButton::toggled, this, &CorrosionPhysicsPage::onModeOrInputChanged);
    connect(importSerBtn, &QPushButton::clicked, this, &CorrosionPhysicsPage::onImportSeriesClicked);
    connect(sampleSerBtn, &QPushButton::clicked, this, &CorrosionPhysicsPage::onLoadSample365Clicked);
    connect(m_drawSeriesBtn, &QPushButton::clicked, this, &CorrosionPhysicsPage::onDrawSeriesClicked);
    connect(m_clearSeriesBtn, &QPushButton::clicked, this, &CorrosionPhysicsPage::onClearSeriesClicked);
    connect(m_seriesFieldCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &CorrosionPhysicsPage::onSeriesFieldChanged);
    connect(m_timeUnitCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &CorrosionPhysicsPage::onSeriesMetadataChanged);
    connect(m_interpCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &CorrosionPhysicsPage::onSeriesMetadataChanged);
    connect(refreshBtn, &QPushButton::clicked, this, [this]() {
        refreshMeshAndMaterials();
        onDomainSelectionChanged();
    });
    connect(highlightBtn, &QPushButton::clicked, this, &CorrosionPhysicsPage::onDomainSelectionChanged);
    connect(m_domainTable, &QTableWidget::itemSelectionChanged, this, &CorrosionPhysicsPage::onDomainSelectionChanged);
    connect(m_domainTable, &QTableWidget::cellClicked, this, [this](int row, int) {
        if (row >= 0)
            m_domainTable->selectRow(row);
        onDomainSelectionChanged();
    });
    connect(m_domainTable, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
        onDomainSelectionChanged();
    });
    connect(applyBtn, &QPushButton::clicked, this, &CorrosionPhysicsPage::onApplyClicked);

    pushToUi();
}

void CorrosionPhysicsPage::beforeLoad()
{
    refreshMeshAndMaterials();
    pushToUi();
    if (m_domainTable->rowCount() > 0)
    {
        if (m_domainTable->currentRow() < 0)
        {
            int preferredRow = 0;
            for (int r = 0; r < m_tableRows.size(); ++r)
            {
                if (!m_tableRows[r].isMetal)
                {
                    preferredRow = r;
                    break;
                }
            }
            m_domainTable->selectRow(preferredRow);
        }
        onDomainSelectionChanged();
    }
}

void CorrosionPhysicsPage::beforeUnload()
{
    pullFromUi();
    if (auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        mesh->highlightBoundaryTag(3, -1);
    emit physicsChanged();
}

void CorrosionPhysicsPage::setStatus(const QString& text, const QString& kind)
{
    m_statusLabel->setText(text);
    if (kind == QLatin1String("error"))
        m_statusLabel->setStyleSheet(QStringLiteral("color: #a82424; font-weight: 600;"));
    else if (kind == QLatin1String("warning"))
        m_statusLabel->setStyleSheet(QStringLiteral("color: #8b540f; font-weight: 600;"));
    else if (kind == QLatin1String("success"))
        m_statusLabel->setStyleSheet(QStringLiteral("color: #216141; font-weight: 600;"));
    else
        m_statusLabel->setStyleSheet(QStringLiteral("color: #526675;"));
}

void CorrosionPhysicsPage::setConfig(const EnvironmentConfig& env, const QVector<ElectrolyteDomainAssignment>& domains)
{
    m_env = env;
    m_domains = domains;
    pushToUi();
}

void CorrosionPhysicsPage::refreshMeshAndMaterials()
{
    auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>();

    const auto domainSets = mesh ? mesh->domainTagSets() : QVector<MeshTagSet>{};
    if (!domainSets.isEmpty())
    {
        QVector<ElectrolyteDomainAssignment> updated;
        QVector<TableDomainRow> rows;
        for (const auto& set : domainSets)
        {
            const int physId = set.key.id;
            const QString domName = set.name.isEmpty() ? QStringLiteral("domain_%1").arg(physId) : set.name;

            MetalMaterialData assignedMetal;
            if (matSvc && matSvc->findAssignedMetalForDomain(physId, assignedMetal))
            {
                TableDomainRow tr;
                tr.physId = physId;
                tr.name = domName;
                tr.isMetal = true;
                tr.metalName = assignedMetal.name;
                tr.elecIndex = -1;
                rows.push_back(tr);
                continue;
            }

            ElectrolyteDomainAssignment item;
            item.physId = physId;
            item.name = domName;
            item.sigmaSm = m_env.conductivitySm;

            for (const auto& old : m_domains)
            {
                if (old.physId == item.physId)
                {
                    item.materialId = old.materialId;
                    item.sigmaSm = old.sigmaSm;
                    break;
                }
            }

            ElectrolyteMaterialData assignedElec;
            if (matSvc && matSvc->findAssignedElectrolyteForDomain(physId, assignedElec))
            {
                item.materialId = assignedElec.id;
                item.sigmaSm = assignedElec.conductivitySm;
            }
            else if (item.materialId.isEmpty() && matSvc && !matSvc->projectElectrolytes().isEmpty())
            {
                const auto& e0 = matSvc->projectElectrolytes().first();
                item.materialId = e0.id;
                item.sigmaSm = e0.conductivitySm;
            }

            TableDomainRow tr;
            tr.physId = physId;
            tr.name = domName;
            tr.isMetal = false;
            tr.elecIndex = updated.size();
            rows.push_back(tr);
            updated.push_back(item);
        }
        m_domains = updated;
        m_tableRows = rows;
    }
    else
    {
        m_tableRows.clear();
        for (int i = 0; i < m_domains.size(); ++i)
        {
            TableDomainRow tr;
            tr.physId = m_domains[i].physId;
            tr.name = m_domains[i].name;
            tr.isMetal = false;
            tr.elecIndex = i;
            m_tableRows.push_back(tr);
        }
    }
    refreshDomainTable();
}

void CorrosionPhysicsPage::pushToUi()
{
    m_updatingUi = true;
    const int modeIdx = m_envTypeCombo->findData(static_cast<int>(m_env.mode));
    m_envTypeCombo->setCurrentIndex(modeIdx >= 0 ? modeIdx : 0);
    m_constRadio->setChecked(!m_env.useTimeSeries);
    m_seriesRadio->setChecked(m_env.useTimeSeries);

    m_condSpin->setValue(m_env.conductivitySm);
    m_doSpin->setValue(m_env.dissolvedOxygenMgL);
    m_salinitySpin->setValue(m_env.salinityPpt);
    m_immPhSpin->setValue(m_env.ph);
    m_immTempSpin->setValue(m_env.temperatureC);

    m_pressSpin->setValue(m_env.pressureKpa);
    m_atmTempSpin->setValue(m_env.temperatureC);
    m_humiditySpin->setValue(m_env.humidityPct);
    m_atmPhSpin->setValue(m_env.ph);
    m_saltFallSpin->setValue(m_env.saltFallMg100Cm2);

    onModeOrInputChanged();
    refreshDomainTable();
    updateSeriesControls();
    m_updatingUi = false;
}

void CorrosionPhysicsPage::pullFromUi()
{
    if (m_updatingUi)
        return;
    m_env.mode = static_cast<EnvironmentMode>(m_envTypeCombo->currentData().toInt());
    m_env.useTimeSeries = m_seriesRadio->isChecked();

    m_env.conductivitySm = m_condSpin->value();
    m_env.dissolvedOxygenMgL = m_doSpin->value();
    m_env.salinityPpt = m_salinitySpin->value();
    m_env.ph = (m_env.mode == EnvironmentMode::Immersion) ? m_immPhSpin->value() : m_atmPhSpin->value();
    m_env.temperatureC = (m_env.mode == EnvironmentMode::Immersion) ? m_immTempSpin->value() : m_atmTempSpin->value();

    m_env.pressureKpa = m_pressSpin->value();
    m_env.humidityPct = m_humiditySpin->value();
    m_env.saltFallMg100Cm2 = m_saltFallSpin->value();

    for (int r = 0; r < m_domainTable->rowCount() && r < m_tableRows.size(); ++r)
    {
        const int eIdx = m_tableRows[r].elecIndex;
        if (m_tableRows[r].isMetal || eIdx < 0 || eIdx >= m_domains.size())
            continue;
        if (auto* combo = qobject_cast<QComboBox*>(m_domainTable->cellWidget(r, 2)))
            m_domains[eIdx].materialId = combo->currentData().toString();
        if (auto* spin = qobject_cast<QDoubleSpinBox*>(m_domainTable->cellWidget(r, 3)))
            m_domains[eIdx].sigmaSm = spin->value();
    }
}

void CorrosionPhysicsPage::refreshDomainTable()
{
    auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>();
    const auto elecs = matSvc ? matSvc->projectElectrolytes() : QVector<ElectrolyteMaterialData>{};

    if (m_tableRows.isEmpty() && !m_domains.isEmpty())
    {
        for (int i = 0; i < m_domains.size(); ++i)
            m_tableRows.push_back({m_domains[i].physId, m_domains[i].name, false, QString(), i});
    }

    m_domainTable->blockSignals(true);
    m_domainTable->setRowCount(m_tableRows.size());
    for (int r = 0; r < m_tableRows.size(); ++r)
    {
        const auto& tr = m_tableRows[r];
        auto* idItem = new QTableWidgetItem(QString::number(tr.physId));
        idItem->setData(Qt::UserRole, tr.physId);
        idItem->setFlags(idItem->flags() & ~Qt::ItemIsEditable);
        auto* nameItem = new QTableWidgetItem(tr.name);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        m_domainTable->setItem(r, 0, idItem);
        m_domainTable->setItem(r, 1, nameItem);

        if (tr.isMetal)
        {
            auto* typeItem = new QTableWidgetItem(
                QStringLiteral("金属固体域 (%1 · 界面极化来源，不作电解质求解)").arg(tr.metalName));
            typeItem->setFlags(typeItem->flags() & ~Qt::ItemIsEditable);
            typeItem->setForeground(QColor(QStringLiteral("#215b95")));
            auto* dashItem = new QTableWidgetItem(QStringLiteral("—（非电解质）"));
            dashItem->setFlags(dashItem->flags() & ~Qt::ItemIsEditable);
            dashItem->setForeground(QColor(QStringLiteral("#526675")));
            m_domainTable->setCellWidget(r, 2, nullptr);
            m_domainTable->setCellWidget(r, 3, nullptr);
            m_domainTable->setItem(r, 2, typeItem);
            m_domainTable->setItem(r, 3, dashItem);
            continue;
        }

        const auto& d = m_domains[tr.elecIndex];
        auto* combo = new QComboBox(m_domainTable);
        combo->addItem(QStringLiteral("自定义电导率"), QString());
        for (const auto& e : elecs)
            combo->addItem(QStringLiteral("%1 (%2 S/m)").arg(e.name).arg(e.conductivitySm), e.id);
        const int idx = combo->findData(d.materialId);
        combo->setCurrentIndex(idx >= 0 ? idx : 0);
        m_domainTable->setCellWidget(r, 2, combo);

        auto* spin = new QDoubleSpinBox(m_domainTable);
        spin->setDecimals(5);
        spin->setRange(1e-6, 1000.0);
        spin->setValue(d.sigmaSm);
        m_domainTable->setCellWidget(r, 3, spin);

        connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, matSvc, combo, spin, r](int) {
            m_domainTable->selectRow(r);
            onDomainSelectionChanged();
            const QString id = combo->currentData().toString();
            if (!id.isEmpty() && matSvc)
            {
                ElectrolyteMaterialData e;
                if (matSvc->findElectrolyte(id, e))
                    spin->setValue(e.conductivitySm);
            }
        });
    }
    m_domainTable->blockSignals(false);
}

void CorrosionPhysicsPage::onModeOrInputChanged()
{
    const bool isImmersion = (static_cast<EnvironmentMode>(m_envTypeCombo->currentData().toInt()) == EnvironmentMode::Immersion);
    const bool isSeries = m_seriesRadio->isChecked();
    m_immersionBox->setVisible(isImmersion && !isSeries);
    m_atmBox->setVisible(!isImmersion && !isSeries);
    m_seriesBox->setVisible(isSeries);
}

void CorrosionPhysicsPage::onImportSeriesClicked()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入环境时间序列 TXT"), QString(),
        QStringLiteral("文本/CSV 文件 (*.txt *.csv);;所有文件 (*.*)"));
    if (path.isEmpty())
        return;

    QString err;
    const auto pts = parseTwoColTxt(path, &err);
    if (pts.isEmpty())
    {
        setStatus(QStringLiteral("TXT 导入失败：%1").arg(err), QStringLiteral("error"));
        emit statusLogged(QStringLiteral("环境曲线导入失败：%1").arg(err), true);
        return;
    }

    const QString key = m_seriesFieldCombo->currentData().toString();
    TimeSeriesCurve curve;
    curve.fieldKey = key;
    curve.fileName = QFileInfo(path).fileName();
    curve.timeUnit = m_timeUnitCombo->currentText();
    curve.interpolation = m_interpCombo->currentData().toString();
    curve.points = pts;

    bool replaced = false;
    for (auto& existing : m_env.series)
    {
        if (existing.fieldKey == key)
        {
            existing = curve;
            replaced = true;
            break;
        }
    }
    if (!replaced)
        m_env.series.push_back(curve);

    updateSeriesControls();
    onDrawSeriesClicked();
    setStatus(QStringLiteral("已导入 %1（%2 点）。").arg(curve.fileName).arg(pts.size()), QStringLiteral("success"));
    emit statusLogged(QStringLiteral("已导入环境序列 %1（%2 点）").arg(curve.fileName).arg(pts.size()), false);
}

void CorrosionPhysicsPage::onLoadSample365Clicked()
{
    const QString dir = envResourcesDir();
    const QVector<QPair<QString, QString>> files = {
        {QStringLiteral("temperature"), QStringLiteral("温度365.txt")},
        {QStringLiteral("humidity"), QStringLiteral("湿度365.txt")},
        {QStringLiteral("ph"), QStringLiteral("ph365.txt")},
        {QStringLiteral("pressure"), QStringLiteral("P365.txt")},
        {QStringLiteral("saltfall"), QStringLiteral("LD365.txt")},
    };
    m_env.series.clear();
    for (const auto& f : files)
    {
        const auto pts = parseTwoColTxt(QDir(dir).filePath(f.second));
        if (!pts.isEmpty())
        {
            TimeSeriesCurve c;
            c.fieldKey = f.first;
            c.fileName = f.second;
            c.timeUnit = QStringLiteral("小时");
            c.interpolation = m_interpCombo->currentData().toString();
            c.points = pts;
            m_env.series.push_back(c);
        }
    }
    updateSeriesControls();
    onDrawSeriesClicked();
    setStatus(QStringLiteral("已加载 5 条 365 天内置大气环境序列。"), QStringLiteral("success"));
    emit statusLogged(QStringLiteral("已加载 365 天内置环境序列（%1 条）").arg(m_env.series.size()), false);
}

void CorrosionPhysicsPage::onDrawSeriesClicked()
{
    const QString key = m_seriesFieldCombo->currentData().toString();
    for (const auto& c : m_env.series)
    {
        if (c.fieldKey == key && !c.points.isEmpty())
        {
            emit envCurvePreviewRequested(m_seriesFieldCombo->currentText(), unitForSeriesKey(key), c);
            return;
        }
    }
}

void CorrosionPhysicsPage::onClearSeriesClicked()
{
    const QString key = m_seriesFieldCombo->currentData().toString();
    for (int i = m_env.series.size() - 1; i >= 0; --i)
    {
        if (m_env.series[i].fieldKey == key)
            m_env.series.removeAt(i);
    }
    updateSeriesControls();
    setStatus(QStringLiteral("已清除“%1”的时间序列。").arg(m_seriesFieldCombo->currentText()));
}

void CorrosionPhysicsPage::onSeriesFieldChanged()
{
    updateSeriesControls();
    onDrawSeriesClicked();
}

void CorrosionPhysicsPage::onSeriesMetadataChanged()
{
    if (m_updatingUi)
        return;
    const QString key = m_seriesFieldCombo->currentData().toString();
    for (auto& c : m_env.series)
    {
        if (c.fieldKey == key)
        {
            c.timeUnit = m_timeUnitCombo->currentText();
            c.interpolation = m_interpCombo->currentData().toString();
            emit envCurvePreviewRequested(m_seriesFieldCombo->currentText(), unitForSeriesKey(key), c);
            break;
        }
    }
}

void CorrosionPhysicsPage::updateSeriesControls()
{
    const QString key = m_seriesFieldCombo->currentData().toString();
    m_valueUnitLabel->setText(unitForSeriesKey(key));

    const TimeSeriesCurve* found = nullptr;
    for (const auto& c : m_env.series)
    {
        if (c.fieldKey == key)
        {
            found = &c;
            break;
        }
    }

    const bool hasPts = (found && !found->points.isEmpty());
    m_drawSeriesBtn->setEnabled(hasPts);
    m_clearSeriesBtn->setEnabled(found != nullptr);

    if (hasPts)
    {
        m_updatingUi = true;
        const int tIdx = m_timeUnitCombo->findText(found->timeUnit);
        if (tIdx >= 0) m_timeUnitCombo->setCurrentIndex(tIdx);
        const int iIdx = m_interpCombo->findData(found->interpolation);
        if (iIdx >= 0) m_interpCombo->setCurrentIndex(iIdx);
        m_updatingUi = false;

        m_seriesInfoLabel->setText(
            QStringLiteral("当前已载入：%1（%2 点）；全部已导入序列 %3 条。")
                .arg(found->fileName)
                .arg(found->points.size())
                .arg(m_env.series.size()));
    }
    else
    {
        m_seriesInfoLabel->setText(
            QStringLiteral("当前参数尚未导入时间序列（全部已导入 %1 条）。").arg(m_env.series.size()));
    }
}

void CorrosionPhysicsPage::onDomainSelectionChanged()
{
    auto* mesh = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (!mesh)
        return;
    const int row = m_domainTable->currentRow();
    if (row >= 0 && row < m_domainTable->rowCount())
    {
        if (auto* idItem = m_domainTable->item(row, 0))
        {
            mesh->highlightBoundaryTag(3, idItem->data(Qt::UserRole).toInt());
            return;
        }
    }
    mesh->highlightBoundaryTag(3, -1);
}

void CorrosionPhysicsPage::onApplyClicked()
{
    pullFromUi();
    if (m_env.useTimeSeries && m_env.series.isEmpty())
    {
        setStatus(QStringLiteral("请至少导入一个有效环境参数序列。"), QStringLiteral("error"));
        emit statusLogged(QStringLiteral("物理模型确认失败：时间序列模式下未导入任何序列"), true);
        return;
    }
    emit physicsChanged();
    setStatus(QStringLiteral("已记录当前物理模型与电解质域设置。"), QStringLiteral("success"));
    emit statusLogged(QStringLiteral("已更新腐蚀物理模型（%1）").arg(
                          m_env.mode == EnvironmentMode::Immersion ? QStringLiteral("全浸") : QStringLiteral("大气")),
                      false);
}

} // namespace Corrosion
