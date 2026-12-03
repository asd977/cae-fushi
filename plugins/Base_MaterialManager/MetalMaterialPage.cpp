#include "MetalMaterialPage.h"
#include "DomainAssignmentGroup.h"
#include "PolarizationAnalyzer.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace Corrosion
{

MetalMaterialPage::MetalMaterialPage(const MetalMaterialData& initial, QWidget* parent)
    : BasePage(QStringLiteral("MetalMaterialPage"))
    , m_data(initial)
{
    if (parent)
        setParent(parent);

    m_fitTimer = new QTimer(this);
    m_fitTimer->setSingleShot(true);
    m_fitTimer->setInterval(450);
    connect(m_fitTimer, &QTimer::timeout, this, &MetalMaterialPage::onAnalyzeClicked);

    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outerLayout->addWidget(scroll);

    auto* content = new QWidget(scroll);
    scroll->setWidget(content);
    auto* mainLayout = new QVBoxLayout(content);
    mainLayout->setContentsMargins(10, 10, 10, 14);
    mainLayout->setSpacing(10);

    // Header title + source caption
    m_titleLabel = new QLabel(m_data.name, content);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: bold; color: #202831;"));
    m_sourceNoteLabel = new QLabel(content);
    m_sourceNoteLabel->setWordWrap(true);
    m_sourceNoteLabel->setStyleSheet(QStringLiteral("color: #526675; font-size: 12px;"));
    mainLayout->addWidget(m_titleLabel);
    mainLayout->addWidget(m_sourceNoteLabel);

    // 1. Basic & Physical Properties
    m_basicBox = new QGroupBox(QStringLiteral("基础参数"), content);
    auto* basicForm = new QFormLayout(m_basicBox);
    m_nameEdit = new QLineEdit(m_basicBox);
    m_categoryEdit = new QLineEdit(m_basicBox);
    m_sigmaSpin = new QDoubleSpinBox(m_basicBox);
    m_sigmaSpin->setDecimals(2);
    m_sigmaSpin->setRange(1.0, 1e9);
    m_densitySpin = new QDoubleSpinBox(m_basicBox);
    m_densitySpin->setDecimals(4);
    m_densitySpin->setRange(0.01, 30.0);
    m_densitySpin->setSuffix(QStringLiteral(" g/cm³"));
    m_molarSpin = new QDoubleSpinBox(m_basicBox);
    m_molarSpin->setDecimals(4);
    m_molarSpin->setRange(1.0, 500.0);
    m_molarSpin->setSuffix(QStringLiteral(" g/mol"));
    m_electronsSpin = new QDoubleSpinBox(m_basicBox);
    m_electronsSpin->setDecimals(2);
    m_electronsSpin->setRange(0.5, 12.0);
    m_eqWeightLabel = new QLabel(m_basicBox);

    basicForm->addRow(QStringLiteral("材料名称:"), m_nameEdit);
    basicForm->addRow(QStringLiteral("材料分类:"), m_categoryEdit);
    basicForm->addRow(QStringLiteral("电导率 σ (S/m):"), m_sigmaSpin);
    basicForm->addRow(QStringLiteral("密度 ρ:"), m_densitySpin);
    basicForm->addRow(QStringLiteral("摩尔质量 M:"), m_molarSpin);
    basicForm->addRow(QStringLiteral("电子转移数 n:"), m_electronsSpin);
    basicForm->addRow(QStringLiteral("当量 M/n:"), m_eqWeightLabel);
    mainLayout->addWidget(m_basicBox);

    // 1b. Domain Assignment (3D volume domains)
    m_domainGroup = new DomainAssignmentGroup(content);
    mainLayout->addWidget(m_domainGroup);
    connect(m_domainGroup, &DomainAssignmentGroup::domainsChanged, this, [this](const QVector<int>& ids) {
        m_data.assignedDomainIds = ids;
        if (!m_updatingUi && !m_catalogPreview)
            emit domainAssignmentChanged(m_data.id, ids);
    });

    // 2. Electrochemical Kinetics Defaults
    m_kinBox = new QGroupBox(QStringLiteral("电化学动力学默认参数"), content);
    auto* kinForm = new QFormLayout(m_kinBox);
    m_kineticCombo = new QComboBox(m_kinBox);
    m_kineticCombo->addItem(QStringLiteral("Tafel 公式"), static_cast<int>(ElectrodeKineticModel::Tafel));
    m_kineticCombo->addItem(QStringLiteral("Butler-Volmer 公式"), static_cast<int>(ElectrodeKineticModel::ButlerVolmer));
    m_kineticCombo->addItem(QStringLiteral("材料极化曲线数据"), static_cast<int>(ElectrodeKineticModel::PolarizationCurve));

    m_eeqSpin = new QDoubleSpinBox(m_kinBox);
    m_eeqSpin->setDecimals(5);
    m_eeqSpin->setRange(-10.0, 10.0);
    m_eeqSpin->setSuffix(QStringLiteral(" V"));
    m_i0Spin = new QDoubleSpinBox(m_kinBox);
    m_i0Spin->setDecimals(8);
    m_i0Spin->setRange(1e-12, 100.0);
    m_i0Spin->setSuffix(QStringLiteral(" A/cm²"));
    m_betaASpin = new QDoubleSpinBox(m_kinBox);
    m_betaASpin->setDecimals(5);
    m_betaASpin->setRange(0.001, 5.0);
    m_betaASpin->setSuffix(QStringLiteral(" V/dec"));
    m_betaCSpin = new QDoubleSpinBox(m_kinBox);
    m_betaCSpin->setDecimals(5);
    m_betaCSpin->setRange(0.001, 5.0);
    m_betaCSpin->setSuffix(QStringLiteral(" V/dec"));
    m_alphaASpin = new QDoubleSpinBox(m_kinBox);
    m_alphaASpin->setDecimals(3);
    m_alphaASpin->setRange(0.01, 5.0);
    m_alphaCSpin = new QDoubleSpinBox(m_kinBox);
    m_alphaCSpin->setDecimals(3);
    m_alphaCSpin->setRange(0.01, 5.0);

    kinForm->addRow(QStringLiteral("默认动力学:"), m_kineticCombo);
    kinForm->addRow(QStringLiteral("平衡/腐蚀电位 Eeq:"), m_eeqSpin);
    kinForm->addRow(QStringLiteral("交换/腐蚀电流密度 i₀:"), m_i0Spin);
    kinForm->addRow(QStringLiteral("阳极 Tafel 斜率 βa:"), m_betaASpin);
    kinForm->addRow(QStringLiteral("阴极 Tafel 斜率 βc:"), m_betaCSpin);
    kinForm->addRow(QStringLiteral("阳极传递系数 αa:"), m_alphaASpin);
    kinForm->addRow(QStringLiteral("阴极传递系数 αc:"), m_alphaCSpin);
    mainLayout->addWidget(m_kinBox);

    // 3. Polarization Table + Toolbar (matches materials.js)
    auto* curveBox = new QGroupBox(QStringLiteral("极化数据与拟合参数"), content);
    auto* curveLayout = new QVBoxLayout(curveBox);
    curveLayout->setSpacing(6);

    // Table
    m_curveTable = new QTableWidget(0, 3, curveBox);
    m_curveTable->setHorizontalHeaderLabels({
        QStringLiteral("电位 (V)"),
        QStringLiteral("电流密度 (A/cm²)"),
        QStringLiteral("20·log10|i| (dB)")
    });
    m_curveTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_curveTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_curveTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_curveTable->setMinimumHeight(210);
    m_curveTable->setMaximumHeight(280);
    curveLayout->addWidget(m_curveTable);

    // Compact toolbar matching materials.js
    m_tableToolbarWidget = new QWidget(curveBox);
    auto* tbLayout = new QHBoxLayout(m_tableToolbarWidget);
    tbLayout->setContentsMargins(0, 0, 0, 0);
    tbLayout->setSpacing(4);
    m_moveUpBtn = new QPushButton(QStringLiteral("↑ 上移"), m_tableToolbarWidget);
    m_moveDownBtn = new QPushButton(QStringLiteral("↓ 下移"), m_tableToolbarWidget);
    m_addPointBtn = new QPushButton(QStringLiteral("＋ 新增"), m_tableToolbarWidget);
    m_removePointBtn = new QPushButton(QStringLiteral("－ 删除"), m_tableToolbarWidget);
    m_openImportBtn = new QPushButton(QStringLiteral("打开 ▾"), m_tableToolbarWidget);
    m_openImportBtn->setCheckable(true);
    m_analyzeBtn = new QPushButton(QStringLiteral("解析并绘图"), m_tableToolbarWidget);
    m_analyzeBtn->setStyleSheet(QStringLiteral("QPushButton { background: #215b95; color: #ffffff; border: 1px solid #215b95; font-weight: bold; }"));
    m_exportJsonBtn = new QPushButton(QStringLiteral("另存 JSON"), m_tableToolbarWidget);

    tbLayout->addWidget(m_moveUpBtn);
    tbLayout->addWidget(m_moveDownBtn);
    tbLayout->addWidget(m_addPointBtn);
    tbLayout->addWidget(m_removePointBtn);
    tbLayout->addWidget(m_openImportBtn);
    tbLayout->addWidget(m_analyzeBtn);
    tbLayout->addWidget(m_exportJsonBtn);
    curveLayout->addWidget(m_tableToolbarWidget);

    // Collapsible inline import & unit drawer
    m_importDrawer = new QWidget(curveBox);
    m_importDrawer->setStyleSheet(QStringLiteral("QWidget#importDrawer { border: 1px solid #e1e5e8; background: #fafbfc; border-radius: 3px; }"));
    m_importDrawer->setObjectName(QStringLiteral("importDrawer"));
    auto* drawerLayout = new QVBoxLayout(m_importDrawer);
    drawerLayout->setContentsMargins(8, 8, 8, 8);
    drawerLayout->setSpacing(6);

    auto* importForm = new QFormLayout();
    m_orderCombo = new QComboBox(m_importDrawer);
    m_orderCombo->addItem(QStringLiteral("电位、电流密度 (potential-current)"), QStringLiteral("potential-current"));
    m_orderCombo->addItem(QStringLiteral("电流密度、电位 (current-potential)"), QStringLiteral("current-potential"));

    m_areaSpin = new QDoubleSpinBox(m_importDrawer);
    m_areaSpin->setDecimals(4);
    m_areaSpin->setRange(1e-4, 1e6);
    m_areaSpin->setSuffix(QStringLiteral(" cm²"));
    m_areaSpin->setValue(1.0);

    m_maxPointsSpin = new QSpinBox(m_importDrawer);
    m_maxPointsSpin->setRange(30, 5000);
    m_maxPointsSpin->setValue(450);

    m_etaCSpin = new QDoubleSpinBox(m_importDrawer);
    m_etaCSpin->setDecimals(4);
    m_etaCSpin->setRange(0.001, 1.0);
    m_etaCSpin->setSuffix(QStringLiteral(" V"));
    m_etaCSpin->setValue(0.03);

    m_lcSpin = new QDoubleSpinBox(m_importDrawer);
    m_lcSpin->setDecimals(4);
    m_lcSpin->setRange(0.005, 1.0);
    m_lcSpin->setSuffix(QStringLiteral(" V"));
    m_lcSpin->setValue(0.05);

    m_etaASpin = new QDoubleSpinBox(m_importDrawer);
    m_etaASpin->setDecimals(4);
    m_etaASpin->setRange(0.001, 1.0);
    m_etaASpin->setSuffix(QStringLiteral(" V"));
    m_etaASpin->setValue(0.03);

    m_laSpin = new QDoubleSpinBox(m_importDrawer);
    m_laSpin->setDecimals(4);
    m_laSpin->setRange(0.005, 1.0);
    m_laSpin->setSuffix(QStringLiteral(" V"));
    m_laSpin->setValue(0.05);

    importForm->addRow(QStringLiteral("无表头列顺序:"), m_orderCombo);
    importForm->addRow(QStringLiteral("文件导入电极面积:"), m_areaSpin);
    importForm->addRow(QStringLiteral("最大重采样点数:"), m_maxPointsSpin);
    importForm->addRow(QStringLiteral("阴/阳极起点偏移:"), m_etaCSpin);
    importForm->addRow(QStringLiteral("阴极拟合窗口:"), m_lcSpin);
    importForm->addRow(QStringLiteral("阳极起点偏移:"), m_etaASpin);
    importForm->addRow(QStringLiteral("阳极拟合窗口:"), m_laSpin);
    drawerLayout->addLayout(importForm);

    auto* fileBtnRow = new QHBoxLayout();
    auto* pickCurveBtn = new QPushButton(QStringLiteral("选择极化文件 (.txt/.csv/.dat)..."), m_importDrawer);
    auto* loadJsonBtn = new QPushButton(QStringLiteral("读取材料 JSON..."), m_importDrawer);
    fileBtnRow->addWidget(pickCurveBtn);
    fileBtnRow->addWidget(loadJsonBtn);
    drawerLayout->addLayout(fileBtnRow);

    auto* multiCurveRow = new QHBoxLayout();
    m_importedSeriesCombo = new QComboBox(m_importDrawer);
    m_replaceSeriesBtn = new QPushButton(QStringLiteral("替换表格数据"), m_importDrawer);
    m_replaceSeriesBtn->setEnabled(false);
    multiCurveRow->addWidget(new QLabel(QStringLiteral("文件中的曲线:"), m_importDrawer));
    multiCurveRow->addWidget(m_importedSeriesCombo, 1);
    multiCurveRow->addWidget(m_replaceSeriesBtn);
    drawerLayout->addLayout(multiCurveRow);

    // Table entry unit converter
    auto* unitBox = new QHBoxLayout();
    m_potUnitCombo = new QComboBox(m_importDrawer);
    m_potUnitCombo->addItem(QStringLiteral("V"), 1.0);
    m_potUnitCombo->addItem(QStringLiteral("mV"), 1e-3);
    m_currUnitCombo = new QComboBox(m_importDrawer);
    m_currUnitCombo->addItem(QStringLiteral("A/cm²"), 1.0);
    m_currUnitCombo->addItem(QStringLiteral("mA/cm²"), 1e-3);
    m_currUnitCombo->addItem(QStringLiteral("µA/cm²"), 1e-6);
    m_currUnitCombo->addItem(QStringLiteral("A (总电流)"), -1.0);
    m_currUnitCombo->addItem(QStringLiteral("mA (总电流)"), -1e-3);
    auto* applyUnitBtn = new QPushButton(QStringLiteral("按此单位换算当前表"), m_importDrawer);
    unitBox->addWidget(new QLabel(QStringLiteral("表格输入单位:"), m_importDrawer));
    unitBox->addWidget(m_potUnitCombo);
    unitBox->addWidget(m_currUnitCombo);
    unitBox->addWidget(applyUnitBtn);
    drawerLayout->addLayout(unitBox);

    m_entryAreaRow = new QWidget(m_importDrawer);
    auto* areaRowL = new QHBoxLayout(m_entryAreaRow);
    areaRowL->setContentsMargins(0, 0, 0, 0);
    m_entryAreaSpin = new QDoubleSpinBox(m_entryAreaRow);
    m_entryAreaSpin->setDecimals(4);
    m_entryAreaSpin->setRange(1e-4, 1e6);
    m_entryAreaSpin->setValue(1.0);
    m_entryAreaSpin->setSuffix(QStringLiteral(" cm²"));
    areaRowL->addWidget(new QLabel(QStringLiteral("换算用电极面积:"), m_entryAreaRow));
    areaRowL->addWidget(m_entryAreaSpin, 1);
    m_entryAreaRow->setVisible(false);
    drawerLayout->addWidget(m_entryAreaRow);

    m_importDrawer->setVisible(false);
    curveLayout->addWidget(m_importDrawer);

    m_statusLabel = new QLabel(curveBox);
    m_statusLabel->setWordWrap(true);
    curveLayout->addWidget(m_statusLabel);

    mainLayout->addWidget(curveBox);

    // 4. Linear Tafel Analysis Results Table (matches materials.js 3-column grid)
    auto* resBox = new QGroupBox(QStringLiteral("解析参数"), content);
    auto* resLayout = new QVBoxLayout(resBox);
    m_resultTable = new QTableWidget(5, 3, resBox);
    m_resultTable->setHorizontalHeaderLabels({QStringLiteral("参数"), QStringLiteral("数值"), QStringLiteral("单位")});
    m_resultTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_resultTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_resultTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_resultTable->verticalHeader()->setVisible(false);
    m_resultTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_resultTable->setFixedHeight(192);
    const QStringList pNames{
        QStringLiteral("自腐蚀电位 Ecorr"),
        QStringLiteral("腐蚀电流密度 icorr"),
        QStringLiteral("阳极 Tafel 斜率 βa"),
        QStringLiteral("阴极 Tafel 斜率 βc"),
        QStringLiteral("均匀腐蚀速率")
    };
    const QStringList pUnits{
        QStringLiteral("V"), QStringLiteral("A/cm²"),
        QStringLiteral("mV/dec"), QStringLiteral("mV/dec"),
        QStringLiteral("mm/year")
    };
    for (int i = 0; i < 5; ++i)
    {
        m_resultTable->setItem(i, 0, new QTableWidgetItem(pNames[i]));
        auto* valItem = new QTableWidgetItem(QStringLiteral("—"));
        valItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_resultTable->setItem(i, 1, valItem);
        m_resultTable->setItem(i, 2, new QTableWidgetItem(pUnits[i]));
    }
    resLayout->addWidget(m_resultTable);
    mainLayout->addWidget(resBox);

    // 5. Footer actions: chart preview + catalog confirm/clone
    m_catalogFooter = new QWidget(content);
    auto* footerLayout = new QHBoxLayout(m_catalogFooter);
    footerLayout->setContentsMargins(0, 0, 0, 0);
    m_confirmAddBtn = new QPushButton(QStringLiteral("确认选择（添加到工程）"), m_catalogFooter);
    m_confirmAddBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: #215b95; color: #ffffff; border: 1px solid #215b95; font-weight: bold; padding: 6px 14px; }"
        "QPushButton:disabled { background: #9db7cf; border-color: #9db7cf; }"));
    m_cloneCustomBtn = new QPushButton(QStringLiteral("复制为自定义材料"), m_catalogFooter);
    m_openChartBtn = new QPushButton(QStringLiteral("在图形区查看极化曲线"), content);
    footerLayout->addWidget(m_confirmAddBtn);
    footerLayout->addWidget(m_cloneCustomBtn);
    footerLayout->addStretch(1);
    mainLayout->addWidget(m_catalogFooter);
    mainLayout->addWidget(m_openChartBtn, 0, Qt::AlignLeft);
    m_catalogFooter->setVisible(false);

    mainLayout->addStretch(1);

    // Connections
    connect(m_openImportBtn, &QPushButton::toggled, m_importDrawer, &QWidget::setVisible);
    connect(pickCurveBtn, &QPushButton::clicked, this, &MetalMaterialPage::onImportCurveClicked);
    connect(loadJsonBtn, &QPushButton::clicked, this, &MetalMaterialPage::onImportMaterialJsonClicked);
    connect(m_replaceSeriesBtn, &QPushButton::clicked, this, &MetalMaterialPage::onApplyImportedSeriesClicked);
    connect(applyUnitBtn, &QPushButton::clicked, this, &MetalMaterialPage::onUnitConvertClicked);
    connect(m_currUnitCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        m_entryAreaRow->setVisible(m_currUnitCombo->currentData().toDouble() < 0.0);
    });

    connect(m_analyzeBtn, &QPushButton::clicked, this, &MetalMaterialPage::onAnalyzeClicked);
    connect(m_addPointBtn, &QPushButton::clicked, this, &MetalMaterialPage::onAddRowClicked);
    connect(m_removePointBtn, &QPushButton::clicked, this, &MetalMaterialPage::onRemoveRowClicked);
    connect(m_moveUpBtn, &QPushButton::clicked, this, &MetalMaterialPage::onMoveRowUpClicked);
    connect(m_moveDownBtn, &QPushButton::clicked, this, &MetalMaterialPage::onMoveRowDownClicked);
    connect(m_exportJsonBtn, &QPushButton::clicked, this, &MetalMaterialPage::onExportMaterialJsonClicked);
    connect(m_kineticCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MetalMaterialPage::onKineticModeChanged);
    connect(m_curveTable, &QTableWidget::cellChanged, this, &MetalMaterialPage::onCurveCellChanged);

    connect(m_confirmAddBtn, &QPushButton::clicked, this, [this]() {
        emit addToProjectRequested(m_data.id);
    });
    connect(m_cloneCustomBtn, &QPushButton::clicked, this, [this]() {
        pullFromUi();
        emit cloneAsCustomRequested(m_data);
    });
    connect(m_openChartBtn, &QPushButton::clicked, this, [this]() {
        pullFromUi();
        emit polarizationPreviewRequested(m_data);
    });

    auto updateEq = [this]() {
        const double eq = m_molarSpin->value() / std::max(0.1, m_electronsSpin->value());
        m_eqWeightLabel->setText(QStringLiteral("%1 g/eq").arg(eq, 0, 'f', 2));
        if (!m_updatingUi && !m_catalogPreview)
        {
            pullFromUi();
            emit materialChanged(m_data);
        }
    };
    connect(m_molarSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, updateEq);
    connect(m_electronsSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, updateEq);
    connect(m_nameEdit, &QLineEdit::editingFinished, this, [this]() {
        if (!m_updatingUi && !m_catalogPreview)
        {
            pullFromUi();
            m_titleLabel->setText(m_data.name);
            emit materialChanged(m_data);
        }
    });

    pushToUi();
}

void MetalMaterialPage::beforeLoad()
{
    pushToUi();
    if (m_domainGroup)
    {
        m_domainGroup->refreshMeshDomains();
        if (!m_catalogPreview)
        {
            m_domainGroup->highlightAssigned();
            m_domainGroup->startViewportPick();
        }
    }
    emit polarizationPreviewRequested(m_data);
}

void MetalMaterialPage::beforeUnload()
{
    if (!m_catalogPreview)
        pullFromUi();
    if (m_domainGroup)
    {
        m_domainGroup->stopViewportPick();
        m_domainGroup->clearHighlight();
    }
}

void MetalMaterialPage::setStatus(const QString& text, const QString& kind)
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

void MetalMaterialPage::setCatalogPreviewMode(bool catalogPreview, bool alreadyInProject)
{
    m_catalogPreview = catalogPreview;
    m_alreadyInProject = alreadyInProject;

    const bool editable = !catalogPreview;
    m_nameEdit->setReadOnly(!editable);
    m_categoryEdit->setReadOnly(!editable);
    m_sigmaSpin->setReadOnly(!editable);
    m_densitySpin->setReadOnly(!editable);
    m_molarSpin->setReadOnly(!editable);
    m_electronsSpin->setReadOnly(!editable);

    m_kineticCombo->setEnabled(editable);
    m_eeqSpin->setReadOnly(!editable);
    m_i0Spin->setReadOnly(!editable);
    m_betaASpin->setReadOnly(!editable);
    m_betaCSpin->setReadOnly(!editable);
    m_alphaASpin->setReadOnly(!editable);
    m_alphaCSpin->setReadOnly(!editable);

    m_curveTable->setEditTriggers(editable
        ? (QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed)
        : QAbstractItemView::NoEditTriggers);
    m_tableToolbarWidget->setVisible(editable);
    if (!editable)
        m_importDrawer->setVisible(false);

    const QString tableBg = editable ? QStringLiteral("#ffffff") : QStringLiteral("#edf0f3");
    m_curveTable->setStyleSheet(QStringLiteral("QTableWidget { background: %1; }").arg(tableBg));

    m_catalogFooter->setVisible(catalogPreview);
    if (m_domainGroup)
        m_domainGroup->setVisible(!catalogPreview);
    m_confirmAddBtn->setEnabled(!alreadyInProject);
    m_confirmAddBtn->setText(alreadyInProject
                                 ? QStringLiteral("已添加到工程")
                                 : QStringLiteral("确认选择（添加到工程）"));
}

void MetalMaterialPage::setMaterialData(const MetalMaterialData& data)
{
    m_data = data;
    pushToUi();
}

MetalMaterialData MetalMaterialPage::materialData() const
{
    if (!m_catalogPreview)
        const_cast<MetalMaterialPage*>(this)->pullFromUi();
    return m_data;
}

void MetalMaterialPage::pushToUi()
{
    m_updatingUi = true;
    m_titleLabel->setText(m_data.name);
    QString src = m_data.source;
    if (!m_data.curveFile.isEmpty())
    {
        if (!src.isEmpty()) src += QStringLiteral("  |  ");
        src += QStringLiteral("%1 · %2 个数据点").arg(m_data.curveFile).arg(m_data.rawPoints.size());
    }
    m_sourceNoteLabel->setText(src);

    m_nameEdit->setText(m_data.name);
    m_categoryEdit->setText(m_data.category);
    m_sigmaSpin->setValue(m_data.conductivitySm);
    m_densitySpin->setValue(m_data.densityGCm3);
    m_molarSpin->setValue(m_data.molarMassGMol);
    m_electronsSpin->setValue(m_data.electrons);
    const double eq = m_data.molarMassGMol / std::max(0.1, m_data.electrons);
    m_eqWeightLabel->setText(QStringLiteral("%1 g/eq").arg(eq, 0, 'f', 2));

    const int kIdx = m_kineticCombo->findData(static_cast<int>(m_data.kineticMode));
    if (kIdx >= 0) m_kineticCombo->setCurrentIndex(kIdx);
    m_eeqSpin->setValue(m_data.eeqV);
    m_i0Spin->setValue(m_data.i0ACm2);
    m_betaASpin->setValue(m_data.betaAVDec);
    m_betaCSpin->setValue(m_data.betaCVDec);
    m_alphaASpin->setValue(m_data.alphaA);
    m_alphaCSpin->setValue(m_data.alphaC);

    const int oIdx = m_orderCombo->findData(m_data.analysisParams.defaultOrder);
    if (oIdx >= 0) m_orderCombo->setCurrentIndex(oIdx);
    m_areaSpin->setValue(m_data.analysisParams.electrodeAreaCm2);
    m_maxPointsSpin->setValue(m_data.analysisParams.maxPoints);
    m_etaCSpin->setValue(m_data.analysisParams.cathodicStartOffsetV);
    m_lcSpin->setValue(m_data.analysisParams.cathodicRangeV);
    m_etaASpin->setValue(m_data.analysisParams.anodicStartOffsetV);
    m_laSpin->setValue(m_data.analysisParams.anodicRangeV);

    refreshCurveTable();
    refreshAnalysisTable();
    if (m_domainGroup)
    {
        m_domainGroup->setMaterialIdentity(m_data.id);
        m_domainGroup->setAssignedDomains(m_data.assignedDomainIds);
    }
    m_updatingUi = false;
}

void MetalMaterialPage::refreshDomainAssignments(const QMap<int, QPair<QString, QString>>& ownership)
{
    if (m_domainGroup)
        m_domainGroup->setOwnershipMap(ownership);
}

void MetalMaterialPage::pullFromUi()
{
    if (m_updatingUi)
        return;
    m_data.name = m_nameEdit->text().trimmed();
    if (m_data.name.isEmpty())
        m_data.name = QStringLiteral("未命名金属");
    m_data.category = m_categoryEdit->text().trimmed();
    m_data.conductivitySm = m_sigmaSpin->value();
    m_data.densityGCm3 = m_densitySpin->value();
    m_data.molarMassGMol = m_molarSpin->value();
    m_data.electrons = m_electronsSpin->value();

    m_data.kineticMode = static_cast<ElectrodeKineticModel>(m_kineticCombo->currentData().toInt());
    m_data.eeqV = m_eeqSpin->value();
    m_data.i0ACm2 = m_i0Spin->value();
    m_data.betaAVDec = m_betaASpin->value();
    m_data.betaCVDec = m_betaCSpin->value();
    m_data.alphaA = m_alphaASpin->value();
    m_data.alphaC = m_alphaCSpin->value();

    m_data.analysisParams.defaultOrder = m_orderCombo->currentData().toString();
    m_data.analysisParams.electrodeAreaCm2 = m_areaSpin->value();
    m_data.analysisParams.maxPoints = m_maxPointsSpin->value();
    m_data.analysisParams.cathodicStartOffsetV = m_etaCSpin->value();
    m_data.analysisParams.cathodicRangeV = m_lcSpin->value();
    m_data.analysisParams.anodicStartOffsetV = m_etaASpin->value();
    m_data.analysisParams.anodicRangeV = m_laSpin->value();

    QVector<PolarizationPoint> pts;
    pts.reserve(m_curveTable->rowCount());
    for (int r = 0; r < m_curveTable->rowCount(); ++r)
    {
        auto* eItem = m_curveTable->item(r, 0);
        auto* iItem = m_curveTable->item(r, 1);
        if (!eItem || !iItem)
            continue;
        bool okE = false, okI = false;
        const double e = eItem->text().trimmed().toDouble(&okE);
        const double i = iItem->text().trimmed().toDouble(&okI);
        if (okE && okI && std::isfinite(e) && std::isfinite(i))
            pts.push_back({e, i});
    }
    if (!pts.isEmpty())
        m_data.rawPoints = pts;
    if (m_domainGroup)
        m_data.assignedDomainIds = m_domainGroup->assignedDomains();
}

void MetalMaterialPage::refreshCurveTable()
{
    m_updatingUi = true;
    m_curveTable->setRowCount(0);
    const int n = m_data.rawPoints.size();
    m_curveTable->setRowCount(n);
    for (int r = 0; r < n; ++r)
    {
        const double e = m_data.rawPoints[r].potentialV;
        const double i = m_data.rawPoints[r].currentDensityACm2;
        const double db = (std::abs(i) > 1e-20) ? (20.0 * std::log10(std::abs(i))) : -400.0;
        m_curveTable->setItem(r, 0, new QTableWidgetItem(QString::number(e, 'g', 6)));
        m_curveTable->setItem(r, 1, new QTableWidgetItem(QString::number(i, 'g', 6)));
        auto* dbItem = new QTableWidgetItem(QString::number(db, 'f', 2));
        dbItem->setFlags(dbItem->flags() & ~Qt::ItemIsEditable);
        m_curveTable->setItem(r, 2, dbItem);
    }
    m_updatingUi = false;
}

void MetalMaterialPage::refreshAnalysisTable()
{
    const auto& ar = m_data.analysisResult;
    if (!ar.valid)
    {
        for (int r = 0; r < 5; ++r)
            m_resultTable->item(r, 1)->setText(QStringLiteral("—"));
        return;
    }
    m_resultTable->item(0, 1)->setText(QString::number(ar.ecorrV, 'f', 4));
    m_resultTable->item(1, 1)->setText(QString::number(ar.icorrACm2, 'e', 3));
    m_resultTable->item(2, 1)->setText(
        (ar.betaAMvDec > 0 ? QStringLiteral("+") : QString()) + QString::number(ar.betaAMvDec, 'f', 1));
    m_resultTable->item(3, 1)->setText(QString::number(ar.betaCMvDec, 'f', 1));
    m_resultTable->item(4, 1)->setText(QString::number(ar.corrosionRateMmYear, 'f', 3));
}

void MetalMaterialPage::scheduleDebouncedFit()
{
    if (!m_catalogPreview && m_fitTimer)
        m_fitTimer->start();
}

void MetalMaterialPage::onCurveCellChanged(int row, int col)
{
    if (m_updatingUi || col > 1)
        return;
    if (auto* iItem = m_curveTable->item(row, 1))
    {
        bool okI = false;
        const double val = iItem->text().trimmed().toDouble(&okI);
        if (okI && std::abs(val) > 1e-20)
        {
            m_updatingUi = true;
            if (auto* dbItem = m_curveTable->item(row, 2))
                dbItem->setText(QString::number(20.0 * std::log10(std::abs(val)), 'f', 2));
            m_updatingUi = false;
        }
    }
    scheduleDebouncedFit();
}

void MetalMaterialPage::onImportCurveClicked()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入极化曲线数据"), QString(),
        QStringLiteral("数据文件 (*.txt *.csv *.dat);;所有文件 (*.*)"));
    if (path.isEmpty())
        return;

    pullFromUi();
    QString err;
    const auto curves = PolarizationAnalyzer::loadCurvesFromFile(
        path, m_data.analysisParams.defaultOrder, m_data.analysisParams.electrodeAreaCm2, &err);
    if (curves.isEmpty())
    {
        setStatus(QStringLiteral("导入失败：%1").arg(err), QStringLiteral("error"));
        return;
    }

    m_lastImportedCurves = curves;
    m_importedSeriesCombo->clear();
    for (int i = 0; i < curves.size(); ++i)
        m_importedSeriesCombo->addItem(QStringLiteral("%1 (%2 点)").arg(curves[i].name).arg(curves[i].points.size()), i);
    m_replaceSeriesBtn->setEnabled(true);

    m_data.rawPoints = curves.first().points;
    m_data.curveFile = path;
    refreshCurveTable();
    onAnalyzeClicked();
    setStatus(QStringLiteral("已导入 %1（%2 点，识别：%3）")
                  .arg(curves.first().name)
                  .arg(m_data.rawPoints.size())
                  .arg(curves.first().detectionMethod),
              QStringLiteral("success"));
}

void MetalMaterialPage::onApplyImportedSeriesClicked()
{
    const int idx = m_importedSeriesCombo->currentData().toInt();
    if (idx < 0 || idx >= m_lastImportedCurves.size())
        return;
    m_data.rawPoints = m_lastImportedCurves[idx].points;
    refreshCurveTable();
    onAnalyzeClicked();
}

void MetalMaterialPage::onUnitConvertClicked()
{
    pullFromUi();
    if (m_data.rawPoints.isEmpty())
        return;
    const double potMul = m_potUnitCombo->currentData().toDouble();
    const double currRaw = m_currUnitCombo->currentData().toDouble();
    const double currMul = (currRaw < 0.0)
        ? (std::abs(currRaw) / std::max(1e-6, m_entryAreaSpin->value()))
        : currRaw;

    for (auto& pt : m_data.rawPoints)
    {
        pt.potentialV *= potMul;
        pt.currentDensityACm2 *= currMul;
    }
    refreshCurveTable();
    onAnalyzeClicked();
    setStatus(QStringLiteral("已按选定单位换算为标准 SI (V, A/cm²)。"), QStringLiteral("success"));
}

void MetalMaterialPage::onAnalyzeClicked()
{
    pullFromUi();
    m_data.analysisResult = PolarizationAnalyzer::analyzeLinear(
        m_data.rawPoints, m_data.analysisParams,
        m_data.molarMassGMol, m_data.densityGCm3, m_data.electrons);

    if (m_data.analysisResult.valid)
    {
        m_data.eeqV = m_data.analysisResult.ecorrV;
        m_data.i0ACm2 = m_data.analysisResult.icorrACm2;
        m_data.betaAVDec = std::max(1e-3, std::abs(m_data.analysisResult.betaAMvDec) * 1e-3);
        m_data.betaCVDec = std::max(1e-3, std::abs(m_data.analysisResult.betaCMvDec) * 1e-3);

        m_updatingUi = true;
        m_eeqSpin->setValue(m_data.eeqV);
        m_i0Spin->setValue(m_data.i0ACm2);
        m_betaASpin->setValue(m_data.betaAVDec);
        m_betaCSpin->setValue(m_data.betaCVDec);
        m_updatingUi = false;

        if (m_data.analysisResult.anodicR2 < 0.0 || m_data.analysisResult.cathodicR2 < 0.0)
            setStatus(QStringLiteral("线性 Tafel 拟合出现负 R²，请复核极化曲线区间。"), QStringLiteral("warning"));
        else
            setStatus(QStringLiteral("线性 Tafel 解析完成，已同步更新 Ecorr / icorr / βa / βc。"), QStringLiteral("success"));
    }
    else
    {
        setStatus(m_data.analysisResult.warning.isEmpty()
                      ? QStringLiteral("极化点数不足，无法执行线性 Tafel 拟合。")
                      : m_data.analysisResult.warning,
                  QStringLiteral("warning"));
    }

    refreshAnalysisTable();
    emit polarizationPreviewRequested(m_data);
    if (!m_catalogPreview)
        emit materialChanged(m_data);
}

void MetalMaterialPage::onAddRowClicked()
{
    const int row = m_curveTable->currentRow() >= 0
        ? m_curveTable->currentRow() + 1
        : m_curveTable->rowCount();
    m_updatingUi = true;
    m_curveTable->insertRow(row);
    m_curveTable->setItem(row, 0, new QTableWidgetItem(QStringLiteral("0.0")));
    m_curveTable->setItem(row, 1, new QTableWidgetItem(QStringLiteral("1e-5")));
    auto* dbItem = new QTableWidgetItem(QStringLiteral("-100.00"));
    dbItem->setFlags(dbItem->flags() & ~Qt::ItemIsEditable);
    m_curveTable->setItem(row, 2, dbItem);
    m_curveTable->selectRow(row);
    m_updatingUi = false;
    scheduleDebouncedFit();
}

void MetalMaterialPage::onRemoveRowClicked()
{
    const int row = m_curveTable->currentRow();
    if (row >= 0)
    {
        m_curveTable->removeRow(row);
        scheduleDebouncedFit();
    }
}

void MetalMaterialPage::onMoveRowUpClicked()
{
    const int row = m_curveTable->currentRow();
    if (row <= 0)
        return;
    m_updatingUi = true;
    for (int c = 0; c < 3; ++c)
    {
        const QString a = m_curveTable->item(row, c) ? m_curveTable->item(row, c)->text() : QString();
        const QString b = m_curveTable->item(row - 1, c) ? m_curveTable->item(row - 1, c)->text() : QString();
        m_curveTable->item(row - 1, c)->setText(a);
        m_curveTable->item(row, c)->setText(b);
    }
    m_curveTable->selectRow(row - 1);
    m_updatingUi = false;
    scheduleDebouncedFit();
}

void MetalMaterialPage::onMoveRowDownClicked()
{
    const int row = m_curveTable->currentRow();
    if (row < 0 || row >= m_curveTable->rowCount() - 1)
        return;
    m_updatingUi = true;
    for (int c = 0; c < 3; ++c)
    {
        const QString a = m_curveTable->item(row, c) ? m_curveTable->item(row, c)->text() : QString();
        const QString b = m_curveTable->item(row + 1, c) ? m_curveTable->item(row + 1, c)->text() : QString();
        m_curveTable->item(row + 1, c)->setText(a);
        m_curveTable->item(row, c)->setText(b);
    }
    m_curveTable->selectRow(row + 1);
    m_updatingUi = false;
    scheduleDebouncedFit();
}

void MetalMaterialPage::onKineticModeChanged(int)
{
    if (m_updatingUi || m_catalogPreview)
        return;
    pullFromUi();
    emit materialChanged(m_data);
}

void MetalMaterialPage::onExportMaterialJsonClicked()
{
    pullFromUi();
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("另存材料 JSON"), m_data.name + QStringLiteral(".json"),
        QStringLiteral("JSON 文件 (*.json)"));
    if (path.isEmpty())
        return;
    QJsonObject obj;
    obj[QStringLiteral("format")] = QStringLiteral("electrocorr-metal-v1");
    obj[QStringLiteral("name")] = m_data.name;
    obj[QStringLiteral("category")] = m_data.category;
    obj[QStringLiteral("conductivitySm")] = m_data.conductivitySm;
    obj[QStringLiteral("densityGCm3")] = m_data.densityGCm3;
    obj[QStringLiteral("molarMassGMol")] = m_data.molarMassGMol;
    obj[QStringLiteral("electrons")] = m_data.electrons;
    QJsonArray pts;
    for (const auto& p : m_data.rawPoints)
        pts.append(QJsonArray{p.potentialV, p.currentDensityACm2});
    obj[QStringLiteral("rawPoints")] = pts;

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented)) < 0 || !f.commit())
        setStatus(QStringLiteral("无法写入材料 JSON：%1").arg(path), QStringLiteral("error"));
    else
        setStatus(QStringLiteral("材料 JSON 已保存到：%1").arg(path), QStringLiteral("success"));
}

void MetalMaterialPage::onImportMaterialJsonClicked()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("读取材料 JSON"), QString(),
        QStringLiteral("JSON 文件 (*.json)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
        setStatus(QStringLiteral("无法读取文件：%1").arg(path), QStringLiteral("error"));
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject() || doc.object().value(QStringLiteral("format")).toString() != QStringLiteral("electrocorr-metal-v1"))
    {
        setStatus(QStringLiteral("无效的材料 JSON 格式（需要 electrocorr-metal-v1）。"), QStringLiteral("error"));
        return;
    }
    const QJsonObject obj = doc.object();
    m_data.name = obj.value(QStringLiteral("name")).toString(m_data.name);
    m_data.category = obj.value(QStringLiteral("category")).toString(m_data.category);
    m_data.conductivitySm = obj.value(QStringLiteral("conductivitySm")).toDouble(m_data.conductivitySm);
    m_data.densityGCm3 = obj.value(QStringLiteral("densityGCm3")).toDouble(m_data.densityGCm3);
    m_data.molarMassGMol = obj.value(QStringLiteral("molarMassGMol")).toDouble(m_data.molarMassGMol);
    m_data.electrons = obj.value(QStringLiteral("electrons")).toDouble(m_data.electrons);
    QVector<PolarizationPoint> pts;
    for (const auto& pv : obj.value(QStringLiteral("rawPoints")).toArray())
    {
        const auto a = pv.toArray();
        if (a.size() >= 2)
            pts.push_back({a[0].toDouble(), a[1].toDouble()});
    }
    if (!pts.isEmpty())
        m_data.rawPoints = pts;
    m_data.curveFile = path;
    pushToUi();
    onAnalyzeClicked();
}

} // namespace Corrosion
