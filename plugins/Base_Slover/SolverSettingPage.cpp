#include "SolverSettingPage.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QLineSeries>
#include <QtCharts/QValueAxis>

#include <algorithm>
#include <cmath>

namespace Corrosion
{

SolverSettingPage::SolverSettingPage(QWidget* parent)
    : BasePage(QStringLiteral("CorrosionSolverSetting"))
{
    if (parent)
        setParent(parent);
    setupUi();
    updateModeVisibility();
}

void SolverSettingPage::beforeLoad()
{
    updateModeVisibility();
}

void SolverSettingPage::beforeUnload()
{
}

void SolverSettingPage::setupUi()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    // Top command bar
    auto* topBar = new QHBoxLayout();
    m_checkBtn = new QPushButton(QStringLiteral("检查设置"), this);
    m_runBtn = new QPushButton(QStringLiteral("运行计算"), this);
    m_runBtn->setStyleSheet(QStringLiteral("QPushButton { background-color: #1677ff; color: white; font-weight: bold; padding: 5px 14px; border-radius: 4px; }"
                                           "QPushButton:disabled { background-color: #9dc3f7; }"));
    m_stopBtn = new QPushButton(QStringLiteral("停止计算"), this);
    m_stopBtn->setEnabled(false);
    m_viewContourBtn = new QPushButton(QStringLiteral("查看电位云图"), this);
    m_viewVectorBtn = new QPushButton(QStringLiteral("查看电流矢量"), this);

    topBar->addWidget(m_checkBtn);
    topBar->addWidget(m_runBtn);
    topBar->addWidget(m_stopBtn);
    topBar->addSpacing(12);
    topBar->addWidget(m_viewContourBtn);
    topBar->addWidget(m_viewVectorBtn);
    topBar->addStretch(1);
    root->addLayout(topBar);

    // Status + Progress bar
    auto* statusRow = new QHBoxLayout();
    m_statusLabel = new QLabel(QStringLiteral("就绪：配置求解参数后点击“运行计算”。"), this);
    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setFixedWidth(220);
    statusRow->addWidget(m_statusLabel, 1);
    statusRow->addWidget(m_progressBar);
    root->addLayout(statusRow);

    // Main splitter: left = settings, right = convergence + table
    auto* splitter = new QSplitter(Qt::Vertical, this);

    auto* scrollArea = new QScrollArea(splitter);
    scrollArea->setWidgetResizable(true);
    auto* configHost = new QWidget(scrollArea);
    auto* configLayout = new QVBoxLayout(configHost);
    configLayout->setContentsMargins(4, 4, 4, 4);
    configLayout->setSpacing(8);

    // 1. General & Discretization
    auto* generalGroup = new QGroupBox(QStringLiteral("求解模式与有限元离散"), configHost);
    auto* genForm = new QFormLayout(generalGroup);

    m_caseNameEdit = new QLineEdit(QStringLiteral("corrosion_case1"), generalGroup);

    auto* modeRow = new QHBoxLayout();
    modeRow->setSpacing(6);
    const QString cardRadioStyle = QStringLiteral(
        "QRadioButton { border: 1px solid #cad5de; padding: 6px 10px; border-radius: 3px; background: #ffffff; }"
        "QRadioButton:checked { background: #eff6fc; border-color: #215b95; font-weight: 600; }");
    m_modePrimaryRadio = new QRadioButton(QStringLiteral("一次电流分布"), generalGroup);
    m_modeSecondaryRadio = new QRadioButton(QStringLiteral("二次电流分布"), generalGroup);
    m_modeSeriesRadio = new QRadioButton(QStringLiteral("准稳态历程"), generalGroup);
    m_modePrimaryRadio->setStyleSheet(cardRadioStyle);
    m_modeSecondaryRadio->setStyleSheet(cardRadioStyle);
    m_modeSeriesRadio->setStyleSheet(cardRadioStyle);
    m_modeSecondaryRadio->setChecked(true);
    modeRow->addWidget(m_modePrimaryRadio);
    modeRow->addWidget(m_modeSecondaryRadio);
    modeRow->addWidget(m_modeSeriesRadio);
    modeRow->addStretch(1);

    m_feOrderCombo = new QComboBox(generalGroup);
    m_feOrderCombo->addItem(QStringLiteral("1 阶 Lagrange 单元 (P1)"), 1);
    m_feOrderCombo->addItem(QStringLiteral("2 阶 Lagrange 单元 (P2)"), 2);

    m_refineSpin = new QSpinBox(generalGroup);
    m_refineSpin->setRange(0, 3);
    m_refineSpin->setValue(0);

    genForm->addRow(QStringLiteral("算例名称:"), m_caseNameEdit);
    genForm->addRow(QStringLiteral("求解模式:"), modeRow);
    genForm->addRow(QStringLiteral("基函数阶次:"), m_feOrderCombo);
    genForm->addRow(QStringLiteral("均匀加密次数:"), m_refineSpin);
    configLayout->addWidget(generalGroup);

    // Collapsible advanced numerical & time-stepping container
    m_advToggleBtn = new QToolButton(configHost);
    m_advToggleBtn->setText(QStringLiteral("▸ 高级数值求解与时间步设置"));
    m_advToggleBtn->setCheckable(true);
    m_advToggleBtn->setChecked(false);
    m_advToggleBtn->setStyleSheet(QStringLiteral(
        "QToolButton { border: 1px solid #e1e5e8; background: #f5f8fa; font-weight: 600; padding: 6px 10px; text-align: left; }"));
    m_advToggleBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    configLayout->addWidget(m_advToggleBtn);

    m_advContainer = new QWidget(configHost);
    auto* advLayout = new QVBoxLayout(m_advContainer);
    advLayout->setContentsMargins(0, 0, 0, 0);
    advLayout->setSpacing(6);

    auto* linGroup = new QGroupBox(QStringLiteral("线性求解器 (PCG)"), m_advContainer);
    auto* linForm = new QFormLayout(linGroup);
    m_linRelTolEdit = new QLineEdit(QStringLiteral("1e-9"), linGroup);
    m_linMaxIterSpin = new QSpinBox(linGroup);
    m_linMaxIterSpin->setRange(50, 50000);
    m_linMaxIterSpin->setValue(2000);
    linForm->addRow(QStringLiteral("线性相对容差:"), m_linRelTolEdit);
    linForm->addRow(QStringLiteral("最大线性迭代:"), m_linMaxIterSpin);
    advLayout->addWidget(linGroup);

    // 2. Nonlinear Newton settings
    m_nonlinearGroup = new QGroupBox(QStringLiteral("非线性极化 Newton 迭代"), m_advContainer);
    auto* nlForm = new QFormLayout(m_nonlinearGroup);
    m_newtonRelTolEdit = new QLineEdit(QStringLiteral("1e-6"), m_nonlinearGroup);
    m_newtonMaxIterSpin = new QSpinBox(m_nonlinearGroup);
    m_newtonMaxIterSpin->setRange(5, 500);
    m_newtonMaxIterSpin->setValue(60);

    m_newtonDampingSpin = new QDoubleSpinBox(m_nonlinearGroup);
    m_newtonDampingSpin->setRange(0.05, 1.0);
    m_newtonDampingSpin->setSingleStep(0.1);
    m_newtonDampingSpin->setDecimals(2);
    m_newtonDampingSpin->setValue(1.0);

    m_lineSearchCheck = new QCheckBox(QStringLiteral("启用 Armijo 回溯线搜索 (提高强极化/大曲线鲁棒性)"), m_nonlinearGroup);
    m_lineSearchCheck->setChecked(true);
    m_warmStartCheck = new QCheckBox(QStringLiteral("启用一次电流分布热启动初值"), m_nonlinearGroup);
    m_warmStartCheck->setChecked(true);

    nlForm->addRow(QStringLiteral("Newton 相对残差容差:"), m_newtonRelTolEdit);
    nlForm->addRow(QStringLiteral("Newton 最大迭代数:"), m_newtonMaxIterSpin);
    nlForm->addRow(QStringLiteral("初始松弛阻尼系数:"), m_newtonDampingSpin);
    nlForm->addRow(QString(), m_lineSearchCheck);
    nlForm->addRow(QString(), m_warmStartCheck);
    advLayout->addWidget(m_nonlinearGroup);

    // 3. Quasi-steady series settings
    m_seriesGroup = new QGroupBox(QStringLiteral("准稳态环境历程时间步"), m_advContainer);
    auto* tsForm = new QFormLayout(m_seriesGroup);
    m_seriesDurationSpin = new QDoubleSpinBox(m_seriesGroup);
    m_seriesDurationSpin->setRange(1.0, 87600.0);
    m_seriesDurationSpin->setDecimals(1);
    m_seriesDurationSpin->setValue(240.0);
    m_seriesDurationSpin->setSuffix(QStringLiteral(" 小时"));

    m_seriesStepsSpin = new QSpinBox(m_seriesGroup);
    m_seriesStepsSpin->setRange(2, 365);
    m_seriesStepsSpin->setValue(5);

    tsForm->addRow(QStringLiteral("模拟总时长:"), m_seriesDurationSpin);
    tsForm->addRow(QStringLiteral("采样时间步数:"), m_seriesStepsSpin);
    advLayout->addWidget(m_seriesGroup);

    m_advContainer->setVisible(false);
    configLayout->addWidget(m_advContainer);

    connect(m_advToggleBtn, &QToolButton::toggled, this, [this](bool on) {
        m_advToggleBtn->setText(on ? QStringLiteral("▾ 高级数值求解与时间步设置") : QStringLiteral("▸ 高级数值求解与时间步设置"));
        m_advContainer->setVisible(on);
    });

    configLayout->addStretch(1);
    scrollArea->setWidget(configHost);

    // Lower results widget: KPI + Chart + Electrode Summary Table
    auto* resultsHost = new QWidget(splitter);
    auto* resultsLayout = new QVBoxLayout(resultsHost);
    resultsLayout->setContentsMargins(0, 4, 0, 0);
    resultsLayout->setSpacing(6);

    m_kpiLabel = new QLabel(QStringLiteral("计算摘要：尚未运行求解。"), resultsHost);
    m_kpiLabel->setWordWrap(true);
    m_kpiLabel->setStyleSheet(QStringLiteral("QLabel { background: #f5f7fa; border: 1px solid #dcdfe6; border-radius: 4px; padding: 6px 8px; }"));
    resultsLayout->addWidget(m_kpiLabel);

    auto* resSplit = new QSplitter(Qt::Horizontal, resultsHost);

    m_resSeries = new QLineSeries();
    m_resSeries->setName(QStringLiteral("log10(相对残差)"));
    m_chart = new QChart();
    m_chart->addSeries(m_resSeries);
    m_chart->setTitle(QStringLiteral("收敛历程"));
    m_chart->legend()->setVisible(false);
    m_chart->setMargins(QMargins(4, 4, 4, 4));

    m_axisX = new QValueAxis();
    m_axisX->setTitleText(QStringLiteral("迭代/时间步"));
    m_axisX->setLabelFormat(QStringLiteral("%d"));
    m_axisX->setRange(0, 10);

    m_axisY = new QValueAxis();
    m_axisY->setTitleText(QStringLiteral("log10(RelRes)"));
    m_axisY->setRange(-8, 0);

    m_chart->addAxis(m_axisX, Qt::AlignBottom);
    m_chart->addAxis(m_axisY, Qt::AlignLeft);
    m_resSeries->attachAxis(m_axisX);
    m_resSeries->attachAxis(m_axisY);

    m_chartView = new QChartView(m_chart, resSplit);
    m_chartView->setRenderHint(QPainter::Antialiasing);
    m_chartView->setMinimumHeight(180);

    m_electrodeTable = new QTableWidget(0, 8, resSplit);
    m_electrodeTable->setHorizontalHeaderLabels({
        QStringLiteral("标签"),
        QStringLiteral("边界名称"),
        QStringLiteral("电极角色"),
        QStringLiteral("面积 (m²)"),
        QStringLiteral("总电流 (A)"),
        QStringLiteral("均值 j (A/m²)"),
        QStringLiteral("最大 j (A/m²)"),
        QStringLiteral("最大腐蚀率 (mm/a)")
    });
    m_electrodeTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_electrodeTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_electrodeTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_electrodeTable->horizontalHeader()->setStretchLastSection(true);
    m_electrodeTable->setMinimumHeight(180);

    resSplit->setStretchFactor(0, 2);
    resSplit->setStretchFactor(1, 3);
    resultsLayout->addWidget(resSplit, 1);

    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    root->addWidget(splitter, 1);

    connect(m_checkBtn, &QPushButton::clicked, this, &SolverSettingPage::checkSetupRequested);
    connect(m_runBtn, &QPushButton::clicked, this, &SolverSettingPage::runSolveRequested);
    connect(m_stopBtn, &QPushButton::clicked, this, &SolverSettingPage::stopSolveRequested);
    connect(m_viewContourBtn, &QPushButton::clicked, this, &SolverSettingPage::viewContourRequested);
    connect(m_viewVectorBtn, &QPushButton::clicked, this, &SolverSettingPage::viewVectorRequested);

    auto emitChanged = [this]() { emit settingsChanged(); };
    auto onModeToggled = [this](bool checked) {
        if (!checked) return;
        updateModeVisibility();
        emit settingsChanged();
    };
    connect(m_modePrimaryRadio, &QRadioButton::toggled, this, onModeToggled);
    connect(m_modeSecondaryRadio, &QRadioButton::toggled, this, onModeToggled);
    connect(m_modeSeriesRadio, &QRadioButton::toggled, this, onModeToggled);
    connect(m_caseNameEdit, &QLineEdit::textChanged, this, emitChanged);
    connect(m_feOrderCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, emitChanged);
    connect(m_refineSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, emitChanged);
    connect(m_linRelTolEdit, &QLineEdit::textChanged, this, emitChanged);
    connect(m_linMaxIterSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, emitChanged);
    connect(m_newtonRelTolEdit, &QLineEdit::textChanged, this, emitChanged);
    connect(m_newtonMaxIterSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, emitChanged);
    connect(m_newtonDampingSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, emitChanged);
    connect(m_lineSearchCheck, &QCheckBox::toggled, this, emitChanged);
    connect(m_warmStartCheck, &QCheckBox::toggled, this, emitChanged);
    connect(m_seriesDurationSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, emitChanged);
    connect(m_seriesStepsSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, emitChanged);
}

void SolverSettingPage::updateModeVisibility()
{
    const SolveMode mode = m_modePrimaryRadio->isChecked()
        ? SolveMode::PrimaryCurrent
        : (m_modeSeriesRadio->isChecked() ? SolveMode::QuasiSteadySeries : SolveMode::SecondaryCurrent);
    if (m_nonlinearGroup)
        m_nonlinearGroup->setEnabled(mode != SolveMode::PrimaryCurrent);
    if (m_seriesGroup)
        m_seriesGroup->setEnabled(mode == SolveMode::QuasiSteadySeries);
}

QString SolverSettingPage::caseName() const
{
    QString raw = m_caseNameEdit ? m_caseNameEdit->text().trimmed() : QStringLiteral("corrosion_case1");
    raw.replace('/', '_').replace('\\', '_');
    return raw.isEmpty() ? QStringLiteral("corrosion_case1") : raw;
}

MfemSolveConfig SolverSettingPage::buildSolveConfig() const
{
    MfemSolveConfig cfg;
    cfg.mode = m_modePrimaryRadio->isChecked()
        ? SolveMode::PrimaryCurrent
        : (m_modeSeriesRadio->isChecked() ? SolveMode::QuasiSteadySeries : SolveMode::SecondaryCurrent);
    cfg.feOrder = std::clamp(m_feOrderCombo->currentData().toInt(), 1, 2);
    cfg.refineLevels = m_refineSpin->value();

    bool okLin = false;
    const double linTol = m_linRelTolEdit->text().trimmed().toDouble(&okLin);
    cfg.linRelTol = (okLin && linTol > 0.0) ? linTol : 1e-9;
    cfg.linMaxIter = m_linMaxIterSpin->value();

    bool okNewt = false;
    const double newtTol = m_newtonRelTolEdit->text().trimmed().toDouble(&okNewt);
    cfg.newtonRelTol = (okNewt && newtTol > 0.0) ? newtTol : 1e-6;
    cfg.newtonMaxIter = m_newtonMaxIterSpin->value();
    cfg.newtonDamping = m_newtonDampingSpin->value();
    cfg.useLineSearch = m_lineSearchCheck->isChecked();
    cfg.usePrimaryWarmStart = m_warmStartCheck->isChecked();

    cfg.seriesDurationHours = m_seriesDurationSpin->value();
    cfg.seriesSteps = m_seriesStepsSpin->value();
    return cfg;
}

QJsonObject SolverSettingPage::saveJson()
{
    QJsonObject obj;
    obj[QStringLiteral("caseName")] = caseName();
    const int modeInt = m_modePrimaryRadio->isChecked()
        ? static_cast<int>(SolveMode::PrimaryCurrent)
        : (m_modeSeriesRadio->isChecked()
               ? static_cast<int>(SolveMode::QuasiSteadySeries)
               : static_cast<int>(SolveMode::SecondaryCurrent));
    obj[QStringLiteral("mode")] = modeInt;
    obj[QStringLiteral("feOrder")] = m_feOrderCombo->currentData().toInt();
    obj[QStringLiteral("refineLevels")] = m_refineSpin->value();
    obj[QStringLiteral("linRelTol")] = m_linRelTolEdit->text().trimmed();
    obj[QStringLiteral("linMaxIter")] = m_linMaxIterSpin->value();
    obj[QStringLiteral("newtonRelTol")] = m_newtonRelTolEdit->text().trimmed();
    obj[QStringLiteral("newtonMaxIter")] = m_newtonMaxIterSpin->value();
    obj[QStringLiteral("newtonDamping")] = m_newtonDampingSpin->value();
    obj[QStringLiteral("useLineSearch")] = m_lineSearchCheck->isChecked();
    obj[QStringLiteral("usePrimaryWarmStart")] = m_warmStartCheck->isChecked();
    obj[QStringLiteral("seriesDurationHours")] = m_seriesDurationSpin->value();
    obj[QStringLiteral("seriesSteps")] = m_seriesStepsSpin->value();
    return obj;
}

void SolverSettingPage::loadJson(const QJsonObject& json)
{
    if (json.isEmpty())
        return;
    if (json.contains(QStringLiteral("caseName")))
        m_caseNameEdit->setText(json[QStringLiteral("caseName")].toString(QStringLiteral("corrosion_case1")));
    if (json.contains(QStringLiteral("mode")))
    {
        const int m = json[QStringLiteral("mode")].toInt(1);
        m_modePrimaryRadio->setChecked(m == static_cast<int>(SolveMode::PrimaryCurrent));
        m_modeSeriesRadio->setChecked(m == static_cast<int>(SolveMode::QuasiSteadySeries));
        if (!m_modePrimaryRadio->isChecked() && !m_modeSeriesRadio->isChecked())
            m_modeSecondaryRadio->setChecked(true);
    }
    if (json.contains(QStringLiteral("feOrder")))
    {
        const int idx = m_feOrderCombo->findData(json[QStringLiteral("feOrder")].toInt(1));
        if (idx >= 0)
            m_feOrderCombo->setCurrentIndex(idx);
    }
    m_refineSpin->setValue(json[QStringLiteral("refineLevels")].toInt(0));
    if (json.contains(QStringLiteral("linRelTol")))
        m_linRelTolEdit->setText(json[QStringLiteral("linRelTol")].toString(QStringLiteral("1e-9")));
    m_linMaxIterSpin->setValue(json[QStringLiteral("linMaxIter")].toInt(2000));
    if (json.contains(QStringLiteral("newtonRelTol")))
        m_newtonRelTolEdit->setText(json[QStringLiteral("newtonRelTol")].toString(QStringLiteral("1e-6")));
    m_newtonMaxIterSpin->setValue(json[QStringLiteral("newtonMaxIter")].toInt(60));
    m_newtonDampingSpin->setValue(json[QStringLiteral("newtonDamping")].toDouble(1.0));
    m_lineSearchCheck->setChecked(json[QStringLiteral("useLineSearch")].toBool(true));
    m_warmStartCheck->setChecked(json[QStringLiteral("usePrimaryWarmStart")].toBool(true));
    m_seriesDurationSpin->setValue(json[QStringLiteral("seriesDurationHours")].toDouble(240.0));
    m_seriesStepsSpin->setValue(json[QStringLiteral("seriesSteps")].toInt(5));
    updateModeVisibility();
}

void SolverSettingPage::setInlineCheckStatus(const QString& text, const QString& kind)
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

void SolverSettingPage::setRunningState(bool running)
{
    m_runBtn->setEnabled(!running);
    m_checkBtn->setEnabled(!running);
    m_stopBtn->setEnabled(running);
    m_modePrimaryRadio->setEnabled(!running);
    m_modeSecondaryRadio->setEnabled(!running);
    m_modeSeriesRadio->setEnabled(!running);
    m_feOrderCombo->setEnabled(!running);
    m_refineSpin->setEnabled(!running);
    if (running)
    {
        setInlineCheckStatus(QStringLiteral("正在执行 MFEM 电化学有限元求解..."));
        m_progressBar->setValue(0);
    }
}

void SolverSettingPage::clearConvergencePlot()
{
    m_resSeries->clear();
    m_pointCounter = 0;
    m_minLogRes = -8.0;
    m_maxLogRes = 0.0;
    m_axisX->setRange(0, 10);
    m_axisY->setRange(-8.0, 0.0);
}

void SolverSettingPage::appendResidualPoint(int iterIndex, double relResidual)
{
    const double safeRes = std::max(relResidual, 1e-16);
    const double logVal = std::log10(safeRes);
    m_resSeries->append(iterIndex, logVal);

    if (iterIndex > m_axisX->max())
        m_axisX->setMax(iterIndex + 2);
    m_minLogRes = std::min(m_minLogRes, std::floor(logVal) - 0.5);
    m_maxLogRes = std::max(m_maxLogRes, std::ceil(logVal) + 0.5);
    m_axisY->setRange(m_minLogRes, m_maxLogRes);
}

void SolverSettingPage::updateProgress(int step, int totalSteps, double relResidual)
{
    const int safeTotal = std::max(1, totalSteps);
    const int pct = std::clamp(static_cast<int>(std::round(100.0 * step / safeTotal)), 0, 100);
    m_progressBar->setValue(pct);
    m_statusLabel->setText(QStringLiteral("求解进度：步 %1 / %2，相对残差 = %3")
                               .arg(step)
                               .arg(safeTotal)
                               .arg(relResidual, 0, 'e', 3));
    ++m_pointCounter;
    appendResidualPoint(m_pointCounter, relResidual);
}

void SolverSettingPage::displaySolveResult(const MfemSolveResult& result)
{
    if (!result.success)
    {
        m_statusLabel->setText(QStringLiteral("求解失败：%1").arg(result.errorMessage));
        m_progressBar->setValue(0);
        m_kpiLabel->setText(QStringLiteral("求解未成功：%1").arg(result.errorMessage));
        return;
    }

    m_progressBar->setValue(100);
    m_statusLabel->setText(QStringLiteral("求解完成：输出 %1 个 VTU 结果文件。").arg(result.vtuFilePaths.size()));

    if (m_resSeries->count() == 0 && !result.residualHistory.isEmpty())
    {
        for (int i = 0; i < result.residualHistory.size(); ++i)
            appendResidualPoint(i + 1, result.residualHistory[i]);
    }

    m_kpiLabel->setText(QStringLiteral(
        "<b>求解汇总</b> | 电解液电位范围: [%1, %2] V | 最大电流密度: %3 A/m² | "
        "最大局部腐蚀速率: <b>%4 mm/a</b> | 电极净电流守恒偏差: %5 A | Newton 迭代: %6 次")
                            .arg(result.phiMinV, 0, 'f', 4)
                            .arg(result.phiMaxV, 0, 'f', 4)
                            .arg(result.maxCurrentDensityAM2, 0, 'f', 4)
                            .arg(result.maxCorrosionRateMmYear, 0, 'f', 4)
                            .arg(result.netCurrentBalanceA, 0, 'e', 3)
                            .arg(result.newtonIterations));

    m_electrodeTable->setRowCount(0);
    for (const auto& s : result.electrodeSummaries)
    {
        const int row = m_electrodeTable->rowCount();
        m_electrodeTable->insertRow(row);
        m_electrodeTable->setItem(row, 0, new QTableWidgetItem(QString::number(s.physId)));
        m_electrodeTable->setItem(row, 1, new QTableWidgetItem(s.name));
        m_electrodeTable->setItem(row, 2, new QTableWidgetItem(s.role));
        m_electrodeTable->setItem(row, 3, new QTableWidgetItem(QString::number(s.areaM2, 'e', 4)));
        m_electrodeTable->setItem(row, 4, new QTableWidgetItem(QString::number(s.totalCurrentA, 'e', 4)));
        m_electrodeTable->setItem(row, 5, new QTableWidgetItem(QString::number(s.meanCurrentDensityAM2, 'f', 4)));
        m_electrodeTable->setItem(row, 6, new QTableWidgetItem(QString::number(s.maxCurrentDensityAM2, 'f', 4)));
        m_electrodeTable->setItem(row, 7, new QTableWidgetItem(QString::number(s.maxCorrosionRateMmYear, 'f', 4)));
    }
}

} // namespace Corrosion
