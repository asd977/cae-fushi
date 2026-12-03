#include "CorrosionBoundaryNodePage.h"

#include <ServiceRegistry.h>
#include <services/MaterialManagerService.h>
#include <services/MeshModuleControllerService.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace Corrosion
{

namespace
{
constexpr int kRolePhysId = Qt::UserRole + 1;

QVector<int> parseTagList(const QString& text)
{
    QVector<int> ids;
    QSet<int> seen;
    static const QRegularExpression re(QStringLiteral("[,;\\s]+"));
    for (const QString& tok : text.split(re, Qt::SkipEmptyParts))
    {
        bool ok = false;
        const int v = tok.toInt(&ok);
        if (ok && v > 0 && !seen.contains(v))
        {
            seen.insert(v);
            ids.push_back(v);
        }
    }
    return ids;
}
} // namespace

CorrosionBoundaryNodePage::CorrosionBoundaryNodePage(const BoundaryNodeData& initial, QWidget* parent)
    : BasePage(QStringLiteral("CorrosionBoundaryNodePage"))
    , m_data(initial)
{
    if (parent)
        setParent(parent);
    buildUi();
    pushToUi();
    refreshMeshAndMaterials();
}

void CorrosionBoundaryNodePage::buildUi()
{
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(scroll);

    auto* content = new QWidget(scroll);
    scroll->setWidget(content);
    auto* main = new QVBoxLayout(content);
    main->setContentsMargins(10, 10, 10, 14);
    main->setSpacing(10);

    // Header: Name + Type badge
    auto* headerRow = new QHBoxLayout();
    m_nameEdit = new QLineEdit(content);
    m_nameEdit->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));
    m_typeBadge = new QLabel(boundaryTypeLabel(m_data.type), content);
    const QColor badgeCol = boundaryTypeBadgeColor(m_data.type);
    m_typeBadge->setStyleSheet(QStringLiteral(
        "QLabel { background: %1; color: white; font-weight: bold; padding: 3px 10px; border-radius: 3px; }")
                                   .arg(badgeCol.name()));
    headerRow->addWidget(new QLabel(QStringLiteral("节点名称:"), content));
    headerRow->addWidget(m_nameEdit, 1);
    headerRow->addWidget(m_typeBadge);
    main->addLayout(headerRow);

    // Section 1: 3D click-to-pick & selected boundary faces list (no checkboxes)
    auto* faceBox = new QGroupBox(QStringLiteral("适用边界面（3D 视口点选 / 已选列表）"), content);
    auto* faceLayout = new QVBoxLayout(faceBox);
    faceLayout->setSpacing(6);

    auto* pickBar = new QHBoxLayout();
    m_pick3dBtn = new QPushButton(QStringLiteral("3D 视口点选面"), faceBox);
    m_pick3dBtn->setCheckable(true);
    m_pick3dBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: #ffffff; border: 1px solid #215b95; color: #215b95; font-weight: 600; padding: 4px 10px; border-radius: 3px; }"
        "QPushButton:checked { background: #215b95; color: #ffffff; }"));
    m_xrayInterfaceBtn = new QCheckBox(QStringLiteral("穿透外壁（点选内部交界面）"), faceBox);
    m_xrayInterfaceBtn->setChecked(false);
    auto* addUnassignedBtn = new QPushButton(QStringLiteral("添加未分配面"), faceBox);
    pickBar->addWidget(m_pick3dBtn);
    pickBar->addWidget(m_xrayInterfaceBtn);
    pickBar->addStretch(1);
    pickBar->addWidget(addUnassignedBtn);
    faceLayout->addLayout(pickBar);

    auto* candRow = new QHBoxLayout();
    m_candidateFaceCombo = new QComboBox(faceBox);
    auto* addCandBtn = new QPushButton(QStringLiteral("＋ 添加"), faceBox);
    candRow->addWidget(new QLabel(QStringLiteral("候选面组:"), faceBox));
    candRow->addWidget(m_candidateFaceCombo, 1);
    candRow->addWidget(addCandBtn);
    faceLayout->addLayout(candRow);

    auto* selectedHeader = new QHBoxLayout();
    selectedHeader->addWidget(new QLabel(QStringLiteral("已绑定面组（点击高亮，或在 3D 视口直接点击面添加/移除）:"), faceBox));
    selectedHeader->addStretch(1);
    auto* refreshFacesBtn = new QPushButton(QStringLiteral("刷新"), faceBox);
    selectedHeader->addWidget(refreshFacesBtn);
    faceLayout->addLayout(selectedHeader);

    m_faceList = new QListWidget(faceBox);
    m_faceList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_faceList->setMinimumHeight(90);
    m_faceList->setMaximumHeight(150);
    faceLayout->addWidget(m_faceList);

    auto* listActionRow = new QHBoxLayout();
    auto* removeSelBtn = new QPushButton(QStringLiteral("移除选中面"), faceBox);
    auto* clearFacesBtn = new QPushButton(QStringLiteral("清空"), faceBox);
    auto* highlightBtn = new QPushButton(QStringLiteral("高亮全部已选面"), faceBox);
    listActionRow->addWidget(removeSelBtn);
    listActionRow->addWidget(clearFacesBtn);
    listActionRow->addStretch(1);
    listActionRow->addWidget(highlightBtn);
    faceLayout->addLayout(listActionRow);

    auto* manualRow = new QHBoxLayout();
    m_manualTagsEdit = new QLineEdit(faceBox);
    m_manualTagsEdit->setPlaceholderText(QStringLiteral("直接输入物理面标签 ID，用逗号分隔，例如: 10, 11"));
    manualRow->addWidget(new QLabel(QStringLiteral("面标签 ID:"), faceBox));
    manualRow->addWidget(m_manualTagsEdit, 1);
    faceLayout->addLayout(manualRow);
    main->addWidget(faceBox);

    // Section 2: Type-specific parameters
    if (m_data.type == BoundaryType::ElectrodeSurface)
    {
        m_electrodeBox = new QGroupBox(QStringLiteral("电极腐蚀动力学设置"), content);
        auto* eLayout = new QVBoxLayout(m_electrodeBox);

        m_inheritDomainCheck = new QCheckBox(QStringLiteral("自动继承相邻金属体域材料参数"), m_electrodeBox);
        m_inheritDomainCheck->setChecked(true);
        m_inheritInfoLabel = new QLabel(m_electrodeBox);
        m_inheritInfoLabel->setWordWrap(true);
        m_inheritInfoLabel->setStyleSheet(QStringLiteral("color: #526675; font-size: 12px; padding: 3px 6px; border-radius: 3px; background: #f2f5f8;"));
        eLayout->addWidget(m_inheritDomainCheck);
        eLayout->addWidget(m_inheritInfoLabel);
        connect(m_inheritDomainCheck, &QCheckBox::toggled, this, [this](bool checked) {
            if (m_updatingUi)
                return;
            m_data.params.inheritFromDomainMaterial = checked;
            applyInheritedDomainMaterial();
        });

        auto* topForm = new QFormLayout();
        m_kineticCombo = new QComboBox(m_electrodeBox);
        m_kineticCombo->addItem(QStringLiteral("Tafel 公式"), static_cast<int>(ElectrodeKineticModel::Tafel));
        m_kineticCombo->addItem(QStringLiteral("Butler–Volmer 公式"), static_cast<int>(ElectrodeKineticModel::ButlerVolmer));
        m_kineticCombo->addItem(QStringLiteral("材料极化曲线数据"), static_cast<int>(ElectrodeKineticModel::PolarizationCurve));

        m_phiMetalSpin = new QDoubleSpinBox(m_electrodeBox);
        m_phiMetalSpin->setDecimals(4);
        m_phiMetalSpin->setRange(-20.0, 20.0);
        m_phiMetalSpin->setSuffix(QStringLiteral(" V"));

        topForm->addRow(QStringLiteral("数据来源:"), m_kineticCombo);
        topForm->addRow(QStringLiteral("金属电极电位 φ_M:"), m_phiMetalSpin);
        eLayout->addLayout(topForm);

        // Helper fill row for Tafel/BV
        m_fillRow = new QWidget(m_electrodeBox);
        auto* fillLayout = new QHBoxLayout(m_fillRow);
        fillLayout->setContentsMargins(0, 0, 0, 0);
        m_fillMetalCombo = new QComboBox(m_fillRow);
        auto* fillBtn = new QPushButton(QStringLiteral("从工程金属填入拟合参数"), m_fillRow);
        fillLayout->addWidget(new QLabel(QStringLiteral("参考金属:"), m_fillRow));
        fillLayout->addWidget(m_fillMetalCombo, 1);
        fillLayout->addWidget(fillBtn);
        eLayout->addWidget(m_fillRow);
        connect(fillBtn, &QPushButton::clicked, this, &CorrosionBoundaryNodePage::onFillFromMaterialClicked);

        // Polarization Curve Panel
        m_curvePanel = new QWidget(m_electrodeBox);
        auto* cpLayout = new QVBoxLayout(m_curvePanel);
        cpLayout->setContentsMargins(0, 2, 0, 2);
        auto* cpRow = new QHBoxLayout();
        m_curveMaterialCombo = new QComboBox(m_curvePanel);
        auto* browseMatBtn = new QPushButton(QStringLiteral("浏览/添加材料"), m_curvePanel);
        cpRow->addWidget(new QLabel(QStringLiteral("材料极化曲线:"), m_curvePanel));
        cpRow->addWidget(m_curveMaterialCombo, 1);
        cpRow->addWidget(browseMatBtn);
        cpLayout->addLayout(cpRow);

        m_curveHintLabel = new QLabel(m_curvePanel);
        m_curveHintLabel->setWordWrap(true);
        m_curveHintLabel->setStyleSheet(QStringLiteral("color: #526675; font-size: 12px;"));
        cpLayout->addWidget(m_curveHintLabel);
        eLayout->addWidget(m_curvePanel);

        connect(browseMatBtn, &QPushButton::clicked, this, []() {
            if (auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>())
                matSvc->showMaterialLibraryBrowser();
        });
        connect(m_curveMaterialCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &CorrosionBoundaryNodePage::onCurveMaterialChanged);

        // Tafel Group
        m_tafelBox = new QGroupBox(QStringLiteral("Tafel 参数"), m_electrodeBox);
        auto* tf = new QFormLayout(m_tafelBox);
        m_tafelEeqSpin = new QDoubleSpinBox(m_tafelBox);
        m_tafelEeqSpin->setDecimals(4);
        m_tafelEeqSpin->setRange(-10.0, 10.0);
        m_tafelEeqSpin->setSuffix(QStringLiteral(" V"));

        m_useAnodicCheck = new QCheckBox(QStringLiteral("启用阳极析出分支"), m_tafelBox);
        m_useAnodicCheck->setChecked(true);
        m_i0ASpin = new QDoubleSpinBox(m_tafelBox);
        m_i0ASpin->setDecimals(8);
        m_i0ASpin->setRange(1e-12, 100.0);
        m_i0ASpin->setSuffix(QStringLiteral(" A/cm²"));
        m_betaASpin = new QDoubleSpinBox(m_tafelBox);
        m_betaASpin->setDecimals(4);
        m_betaASpin->setRange(0.005, 5.0);
        m_betaASpin->setSuffix(QStringLiteral(" V/dec"));

        m_useCathodicCheck = new QCheckBox(QStringLiteral("启用阴极还原分支"), m_tafelBox);
        m_useCathodicCheck->setChecked(true);
        m_i0CSpin = new QDoubleSpinBox(m_tafelBox);
        m_i0CSpin->setDecimals(8);
        m_i0CSpin->setRange(1e-12, 100.0);
        m_i0CSpin->setSuffix(QStringLiteral(" A/cm²"));
        m_betaCSpin = new QDoubleSpinBox(m_tafelBox);
        m_betaCSpin->setDecimals(4);
        m_betaCSpin->setRange(0.005, 5.0);
        m_betaCSpin->setSuffix(QStringLiteral(" V/dec"));

        tf->addRow(QStringLiteral("平衡电位 Eeq:"), m_tafelEeqSpin);
        tf->addRow(QString(), m_useAnodicCheck);
        tf->addRow(QStringLiteral("阳极交换电流密度 i₀a:"), m_i0ASpin);
        tf->addRow(QStringLiteral("阳极 Tafel 斜率 βa:"), m_betaASpin);
        tf->addRow(QString(), m_useCathodicCheck);
        tf->addRow(QStringLiteral("阴极交换电流密度 i₀c:"), m_i0CSpin);
        tf->addRow(QStringLiteral("阴极 Tafel 斜率 |βc|:"), m_betaCSpin);
        eLayout->addWidget(m_tafelBox);

        // Butler-Volmer Group
        m_bvBox = new QGroupBox(QStringLiteral("Butler–Volmer 参数"), m_electrodeBox);
        auto* bv = new QFormLayout(m_bvBox);
        m_bvEeqSpin = new QDoubleSpinBox(m_bvBox);
        m_bvEeqSpin->setDecimals(4);
        m_bvEeqSpin->setRange(-10.0, 10.0);
        m_bvEeqSpin->setSuffix(QStringLiteral(" V"));
        m_i0BvSpin = new QDoubleSpinBox(m_bvBox);
        m_i0BvSpin->setDecimals(8);
        m_i0BvSpin->setRange(1e-12, 100.0);
        m_i0BvSpin->setSuffix(QStringLiteral(" A/cm²"));
        m_alphaASpin = new QDoubleSpinBox(m_bvBox);
        m_alphaASpin->setDecimals(3);
        m_alphaASpin->setRange(0.01, 5.0);
        m_alphaCSpin = new QDoubleSpinBox(m_bvBox);
        m_alphaCSpin->setDecimals(3);
        m_alphaCSpin->setRange(0.01, 5.0);
        m_tempKSpin = new QDoubleSpinBox(m_bvBox);
        m_tempKSpin->setDecimals(2);
        m_tempKSpin->setRange(200.0, 500.0);
        m_tempKSpin->setSuffix(QStringLiteral(" K"));

        bv->addRow(QStringLiteral("平衡电位 Eeq:"), m_bvEeqSpin);
        bv->addRow(QStringLiteral("交换电流密度 i₀:"), m_i0BvSpin);
        bv->addRow(QStringLiteral("阳极传递系数 αa:"), m_alphaASpin);
        bv->addRow(QStringLiteral("阴极传递系数 αc:"), m_alphaCSpin);
        bv->addRow(QStringLiteral("绝对温度 T:"), m_tempKSpin);
        eLayout->addWidget(m_bvBox);

        // Faraday postprocessing metadata
        m_faradayBox = new QGroupBox(QStringLiteral("Faraday 腐蚀速率计算参数"), m_electrodeBox);
        auto* ff = new QFormLayout(m_faradayBox);
        m_molarSpin = new QDoubleSpinBox(m_faradayBox);
        m_molarSpin->setDecimals(3);
        m_molarSpin->setRange(1.0, 500.0);
        m_molarSpin->setSuffix(QStringLiteral(" g/mol"));
        m_densitySpin = new QDoubleSpinBox(m_faradayBox);
        m_densitySpin->setDecimals(3);
        m_densitySpin->setRange(0.01, 30.0);
        m_densitySpin->setSuffix(QStringLiteral(" g/cm³"));
        m_electronsSpin = new QDoubleSpinBox(m_faradayBox);
        m_electronsSpin->setDecimals(2);
        m_electronsSpin->setRange(0.5, 12.0);
        ff->addRow(QStringLiteral("摩尔质量 M:"), m_molarSpin);
        ff->addRow(QStringLiteral("材料密度 ρ:"), m_densitySpin);
        ff->addRow(QStringLiteral("电子转移数 n:"), m_electronsSpin);
        eLayout->addWidget(m_faradayBox);

        main->addWidget(m_electrodeBox);
        connect(m_kineticCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &CorrosionBoundaryNodePage::onKineticModelChanged);
    }
    else if (m_data.type == BoundaryType::FixedPotential)
    {
        m_fixedPotBox = new QGroupBox(QStringLiteral("指定电位边界条件"), content);
        auto* fp = new QFormLayout(m_fixedPotBox);
        m_fixedPotSpin = new QDoubleSpinBox(m_fixedPotBox);
        m_fixedPotSpin->setDecimals(4);
        m_fixedPotSpin->setRange(-50.0, 50.0);
        m_fixedPotSpin->setSuffix(QStringLiteral(" V"));
        m_refCombo = new QComboBox(m_fixedPotBox);
        m_refCombo->setEditable(true);
        m_refCombo->addItems({
            QStringLiteral("SHE"),
            QStringLiteral("SCE (饱和甘汞)"),
            QStringLiteral("Ag/AgCl (海水)"),
            QStringLiteral("Cu/CuSO4")
        });
        fp->addRow(QStringLiteral("指定电位 φ:"), m_fixedPotSpin);
        fp->addRow(QStringLiteral("电位参考基准:"), m_refCombo);
        main->addWidget(m_fixedPotBox);
    }
    else if (m_data.type == BoundaryType::ImpressedCurrent)
    {
        m_iccpBox = new QGroupBox(QStringLiteral("阴极保护外加电流 (ICCP)"), content);
        auto* ic = new QFormLayout(m_iccpBox);
        m_iccpModeCombo = new QComboBox(m_iccpBox);
        m_iccpModeCombo->addItem(QStringLiteral("按电流密度给定"), false);
        m_iccpModeCombo->addItem(QStringLiteral("按总注入电流给定"), true);
        m_iccpUnitCombo = new QComboBox(m_iccpBox);
        m_iccpUnitCombo->addItem(QStringLiteral("A/m²"), 1.0);
        m_iccpUnitCombo->addItem(QStringLiteral("A/cm²"), 10000.0);
        m_iccpValSpin = new QDoubleSpinBox(m_iccpBox);
        m_iccpValSpin->setDecimals(5);
        m_iccpValSpin->setRange(-1e6, 1e6);
        ic->addRow(QStringLiteral("输入方式:"), m_iccpModeCombo);
        ic->addRow(QStringLiteral("电流密度单位:"), m_iccpUnitCombo);
        ic->addRow(QStringLiteral("保护电流数值 (正=流入电解液):"), m_iccpValSpin);
        main->addWidget(m_iccpBox);

        connect(m_iccpModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            const bool isTot = m_iccpModeCombo->currentData().toBool();
            m_iccpUnitCombo->setEnabled(!isTot);
            m_iccpValSpin->setSuffix(isTot ? QStringLiteral(" A") : QStringLiteral(" ") + m_iccpUnitCombo->currentText());
        });
        connect(m_iccpUnitCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (!m_iccpModeCombo->currentData().toBool())
                m_iccpValSpin->setSuffix(QStringLiteral(" ") + m_iccpUnitCombo->currentText());
        });
    }
    else
    {
        m_infoBox = new QGroupBox(QStringLiteral("边界参数说明"), content);
        auto* il = new QVBoxLayout(m_infoBox);
        m_infoLabel = new QLabel(
            m_data.type == BoundaryType::Ground
                ? QStringLiteral("固定电解液电位 φ = 0 V（接地参考点），无需设置额外数值参数。")
                : QStringLiteral("自然零通量绝缘边界条件 (J·n = 0)，无需设置额外参数。"),
            m_infoBox);
        m_infoLabel->setWordWrap(true);
        m_infoLabel->setStyleSheet(QStringLiteral("color: #526675;"));
        il->addWidget(m_infoLabel);
        main->addWidget(m_infoBox);
    }

    // Section 3: Confirm button & status
    auto* actionRow = new QHBoxLayout();
    m_applyBtn = new QPushButton(QStringLiteral("确认应用"), content);
    m_applyBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background: #215b95; color: white; border: 1px solid #215b95; font-weight: bold; padding: 6px 16px; border-radius: 3px; }"
        "QPushButton:hover { background: #174a7d; }"));
    actionRow->addWidget(m_applyBtn);
    actionRow->addStretch(1);
    main->addLayout(actionRow);

    m_statusLabel = new QLabel(content);
    m_statusLabel->setWordWrap(true);
    main->addWidget(m_statusLabel);
    main->addStretch(1);

    connect(refreshFacesBtn, &QPushButton::clicked, this, &CorrosionBoundaryNodePage::refreshFaceList);
    connect(addUnassignedBtn, &QPushButton::clicked, this, &CorrosionBoundaryNodePage::onAddUnassignedClicked);
    connect(addCandBtn, &QPushButton::clicked, this, &CorrosionBoundaryNodePage::onAddCandidateFaceClicked);
    connect(removeSelBtn, &QPushButton::clicked, this, &CorrosionBoundaryNodePage::onRemoveSelectedFaceClicked);
    connect(clearFacesBtn, &QPushButton::clicked, this, &CorrosionBoundaryNodePage::onClearFacesClicked);
    connect(highlightBtn, &QPushButton::clicked, this, &CorrosionBoundaryNodePage::onHighlightSelectedClicked);
    connect(m_pick3dBtn, &QPushButton::toggled, this, &CorrosionBoundaryNodePage::onViewportPickToggled);
    connect(m_xrayInterfaceBtn, &QCheckBox::toggled, this, [this](bool) {
        if (m_pick3dBtn && m_pick3dBtn->isChecked())
            startViewportPick();
    });
    connect(m_candidateFaceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_updatingUi) return;
        const int pid = m_candidateFaceCombo->currentData().toInt();
        if (pid > 0)
        {
            if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
                meshSvc->highlightBoundaryTag(2, pid);
        }
    });
    connect(m_faceList, &QListWidget::itemClicked, this, [](QListWidgetItem* item) {
        if (!item) return;
        const int pid = item->data(kRolePhysId).toInt();
        if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
            meshSvc->highlightBoundaryTag(2, pid);
    });
    connect(m_manualTagsEdit, &QLineEdit::editingFinished, this, [this]() {
        if (m_updatingUi) return;
        m_data.physIds = parseTagList(m_manualTagsEdit->text());
        syncFaceSelectionUi();
        onHighlightSelectedClicked();
        if (m_data.type == BoundaryType::ElectrodeSurface)
            applyInheritedDomainMaterial();
    });
    connect(m_applyBtn, &QPushButton::clicked, this, &CorrosionBoundaryNodePage::onApplyClicked);
}

void CorrosionBoundaryNodePage::beforeLoad()
{
    refreshMeshAndMaterials();
    pushToUi();
    onHighlightSelectedClicked();
    if (m_pick3dBtn)
    {
        m_pick3dBtn->blockSignals(true);
        m_pick3dBtn->setChecked(true);
        m_pick3dBtn->blockSignals(false);
    }
    startViewportPick();
    if (m_data.type == BoundaryType::ElectrodeSurface &&
        m_data.params.kineticModel == ElectrodeKineticModel::PolarizationCurve &&
        !m_data.params.materialId.isEmpty())
    {
        if (auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>())
            matSvc->previewMetalPolarization(m_data.params.materialId);
    }
}

void CorrosionBoundaryNodePage::beforeUnload()
{
    stopViewportPick();
    pullFromUi();
    if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        meshSvc->highlightBoundaryTag(2, -1);
}

void CorrosionBoundaryNodePage::setNodeData(const BoundaryNodeData& data)
{
    m_data = data;
    pushToUi();
}

void CorrosionBoundaryNodePage::setOwnershipMap(const QMap<int, QPair<QString, QString>>& tagOwners)
{
    m_tagOwners = tagOwners;
    refreshFaceList();
}

void CorrosionBoundaryNodePage::refreshMeshAndMaterials()
{
    refreshFaceList();
    if (m_data.type == BoundaryType::ElectrodeSurface)
    {
        refreshMaterialCombos();
        applyInheritedDomainMaterial();
    }
}

void CorrosionBoundaryNodePage::refreshFaceList()
{
    syncFaceSelectionUi();
}

void CorrosionBoundaryNodePage::syncFaceSelectionUi()
{
    m_updatingUi = true;
    m_faceList->clear();

    QMap<int, MeshTagSet> tagMap;
    auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    const auto patches = meshSvc ? meshSvc->boundaryTagSets(2) : QVector<MeshTagSet>{};
    for (const auto& t : patches)
        tagMap.insert(t.key.id, t);

    bool hasInternalInterfaces = false;
    if (m_candidateFaceCombo)
    {
        const int prevCand = m_candidateFaceCombo->currentData().toInt();
        m_candidateFaceCombo->clear();
        m_candidateFaceCombo->addItem(QStringLiteral("请选择或点选边界面组..."), -1);
        for (const auto& t : patches)
        {
            const int pid = t.key.id;
            const qsizetype elemCount = t.cellIds.isEmpty() ? t.faceKeys.size() : t.cellIds.size();
            const QVector<int> adj = meshSvc ? meshSvc->adjacentDomainIdsForBoundaryTag(pid) : QVector<int>{};
            if (adj.size() >= 2)
                hasInternalInterfaces = true;

            QString label = QStringLiteral("Tag %1 · %2 (%3 单元)")
                                .arg(pid)
                                .arg(t.name)
                                .arg(elemCount);
            if (!adj.isEmpty())
            {
                QStringList dStrs;
                for (int d : adj) dStrs << QString::number(d);
                label += QStringLiteral(" [邻接域: %1]").arg(dStrs.join(QLatin1Char(',')));
            }
            if (m_tagOwners.contains(pid) && m_tagOwners[pid].first != m_data.id)
                label += QStringLiteral(" [已属: %1]").arg(m_tagOwners[pid].second);
            m_candidateFaceCombo->addItem(label, pid);
        }
        const int idx = m_candidateFaceCombo->findData(prevCand);
        m_candidateFaceCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    if (m_xrayInterfaceBtn)
        m_xrayInterfaceBtn->setEnabled(hasInternalInterfaces);

    QStringList tagStrs;
    for (int pid : m_data.physIds)
    {
        tagStrs << QString::number(pid);
        QString label;
        if (tagMap.contains(pid))
        {
            const auto& t = tagMap[pid];
            const qsizetype elemCount = t.cellIds.isEmpty() ? t.faceKeys.size() : t.cellIds.size();
            label = QStringLiteral("Tag %1 · %2 (%3 单元)").arg(pid).arg(t.name).arg(elemCount);
        }
        else
        {
            label = QStringLiteral("Tag %1 (等待网格加载)").arg(pid);
        }
        auto* item = new QListWidgetItem(label, m_faceList);
        item->setData(kRolePhysId, pid);
    }

    if (m_faceList->count() == 0)
    {
        auto* hintItem = new QListWidgetItem(
            QStringLiteral("暂未绑定边界面（请在 3D 视口直接点击面，或通过上方下拉添加）"), m_faceList);
        hintItem->setFlags(Qt::NoItemFlags);
        hintItem->setForeground(QColor(QStringLiteral("#7a8694")));
    }

    m_manualTagsEdit->setText(tagStrs.join(QStringLiteral(", ")));
    m_updatingUi = false;
}

void CorrosionBoundaryNodePage::refreshMaterialCombos()
{
    if (!m_fillMetalCombo || !m_curveMaterialCombo)
        return;

    m_updatingUi = true;
    const QString prevFill = m_fillMetalCombo->currentData().toString();
    const QString prevCurve = m_data.params.materialId;

    m_fillMetalCombo->clear();
    m_curveMaterialCombo->clear();

    auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>();
    if (matSvc)
    {
        for (const auto& m : matSvc->projectMetals())
        {
            m_fillMetalCombo->addItem(m.name, m.id);
            if (m.rawPoints.size() >= 2)
                m_curveMaterialCombo->addItem(QStringLiteral("%1 (%2 点)").arg(m.name).arg(m.rawPoints.size()), m.id);
        }
    }

    if (m_curveMaterialCombo->count() == 0)
    {
        m_curveMaterialCombo->addItem(QStringLiteral("暂无工程极化曲线（请先从材料库添加）"), QString());
        m_curveMaterialCombo->setEnabled(false);
    }
    else
    {
        m_curveMaterialCombo->setEnabled(true);
    }

    int fIdx = m_fillMetalCombo->findData(prevFill);
    if (fIdx < 0 && m_fillMetalCombo->count() > 0) fIdx = 0;
    if (fIdx >= 0) m_fillMetalCombo->setCurrentIndex(fIdx);

    int cIdx = m_curveMaterialCombo->findData(prevCurve);
    if (cIdx < 0 && m_curveMaterialCombo->count() > 0) cIdx = 0;
    if (cIdx >= 0) m_curveMaterialCombo->setCurrentIndex(cIdx);

    m_updatingUi = false;
    updateElectrodeSubVisibility();
}

void CorrosionBoundaryNodePage::pushToUi()
{
    m_updatingUi = true;
    m_nameEdit->setText(m_data.name);

    QStringList tagStrs;
    for (int pid : m_data.physIds)
        tagStrs << QString::number(pid);
    m_manualTagsEdit->setText(tagStrs.join(QStringLiteral(", ")));

    const BoundaryCondition& p = m_data.params;
    if (m_data.type == BoundaryType::ElectrodeSurface)
    {
        if (m_inheritDomainCheck)
            m_inheritDomainCheck->setChecked(p.inheritFromDomainMaterial);
        int kIdx = m_kineticCombo->findData(static_cast<int>(p.kineticModel));
        if (kIdx < 0) kIdx = 0;
        m_kineticCombo->setCurrentIndex(kIdx);
        m_phiMetalSpin->setValue(p.phiMetalV);

        m_tafelEeqSpin->setValue(p.eeqV);
        m_useAnodicCheck->setChecked(p.useAnodicTafel);
        m_i0ASpin->setValue(p.i0AAM2 / 10000.0);
        m_betaASpin->setValue(p.betaAVDec);
        m_useCathodicCheck->setChecked(p.useCathodicTafel);
        m_i0CSpin->setValue(p.i0CAM2 / 10000.0);
        m_betaCSpin->setValue(p.betaCVDec);

        m_bvEeqSpin->setValue(p.eeqV);
        m_i0BvSpin->setValue(p.i0BvAM2 / 10000.0);
        m_alphaASpin->setValue(p.alphaA);
        m_alphaCSpin->setValue(p.alphaC);
        m_tempKSpin->setValue(p.temperatureK);

        m_molarSpin->setValue(p.molarMassGMol);
        m_densitySpin->setValue(p.densityGCm3);
        m_electronsSpin->setValue(p.electrons);
    }
    else if (m_data.type == BoundaryType::FixedPotential)
    {
        m_fixedPotSpin->setValue(p.fixedPotentialV);
        m_refCombo->setCurrentText(p.potentialReference);
    }
    else if (m_data.type == BoundaryType::ImpressedCurrent)
    {
        const int idx = m_iccpModeCombo->findData(p.impressedCurrentIsTotal);
        if (idx >= 0) m_iccpModeCombo->setCurrentIndex(idx);
        m_iccpUnitCombo->setCurrentIndex(0); // A/m² default
        m_iccpUnitCombo->setEnabled(!p.impressedCurrentIsTotal);
        m_iccpValSpin->setValue(p.impressedCurrentIsTotal ? p.impressedTotalCurrentA : p.impressedCurrentDensityAM2);
        m_iccpValSpin->setSuffix(p.impressedCurrentIsTotal ? QStringLiteral(" A") : QStringLiteral(" A/m²"));
    }

    m_updatingUi = false;
    refreshFaceList();
    if (m_data.type == BoundaryType::ElectrodeSurface)
    {
        updateElectrodeSubVisibility();
        applyInheritedDomainMaterial();
    }
}

void CorrosionBoundaryNodePage::pullFromUi()
{
    if (m_updatingUi)
        return;

    const QString editedName = m_nameEdit->text().trimmed();
    if (!editedName.isEmpty())
        m_data.name = editedName;

    QVector<int> ids;
    QSet<int> seen;
    for (int i = 0; i < m_faceList->count(); ++i)
    {
        auto* it = m_faceList->item(i);
        if (it && (it->flags() & Qt::ItemIsSelectable))
        {
            const int pid = it->data(kRolePhysId).toInt();
            if (pid > 0 && !seen.contains(pid))
            {
                seen.insert(pid);
                ids.push_back(pid);
            }
        }
    }
    if (ids.isEmpty() && !m_manualTagsEdit->text().trimmed().isEmpty())
        ids = parseTagList(m_manualTagsEdit->text());
    m_data.physIds = ids;

    BoundaryCondition& p = m_data.params;
    p.type = m_data.type;
    if (m_data.type == BoundaryType::ElectrodeSurface)
    {
        p.inheritFromDomainMaterial = !m_inheritDomainCheck || m_inheritDomainCheck->isChecked();
        p.phiMetalV = m_phiMetalSpin->value();

        MetalMaterialData inherited;
        if (p.inheritFromDomainMaterial && resolveInheritedMetal(inherited))
        {
            hydrateBoundaryFromMetal(p, inherited);
            return;
        }

        p.kineticModel = static_cast<ElectrodeKineticModel>(m_kineticCombo->currentData().toInt());

        if (p.kineticModel == ElectrodeKineticModel::Tafel)
        {
            p.eeqV = m_tafelEeqSpin->value();
            p.useAnodicTafel = m_useAnodicCheck->isChecked();
            p.i0AAM2 = m_i0ASpin->value() * 10000.0;
            p.betaAVDec = m_betaASpin->value();
            p.useCathodicTafel = m_useCathodicCheck->isChecked();
            p.i0CAM2 = m_i0CSpin->value() * 10000.0;
            p.betaCVDec = m_betaCSpin->value();
        }
        else if (p.kineticModel == ElectrodeKineticModel::ButlerVolmer)
        {
            p.eeqV = m_bvEeqSpin->value();
            p.i0BvAM2 = m_i0BvSpin->value() * 10000.0;
            p.alphaA = m_alphaASpin->value();
            p.alphaC = m_alphaCSpin->value();
            p.temperatureK = m_tempKSpin->value();
        }
        else if (p.kineticModel == ElectrodeKineticModel::PolarizationCurve)
        {
            const QString matId = m_curveMaterialCombo->currentData().toString();
            p.materialId = matId;
            p.curvePointsV_AM2.clear();
            if (!matId.isEmpty())
            {
                if (auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>())
                {
                    MetalMaterialData m;
                    if (matSvc->findMetal(matId, m))
                    {
                        const auto& src = m.analysisResult.processedCurve.isEmpty()
                            ? m.rawPoints
                            : m.analysisResult.processedCurve;
                        for (const auto& pt : src)
                            p.curvePointsV_AM2.push_back({pt.potentialV, pt.currentDensityACm2 * 10000.0});
                        std::sort(p.curvePointsV_AM2.begin(), p.curvePointsV_AM2.end(),
                                  [](const auto& a, const auto& b) { return a.first < b.first; });
                        p.eeqV = m.analysisResult.valid ? m.analysisResult.ecorrV : m.eeqV;
                    }
                }
            }
        }

        p.molarMassGMol = m_molarSpin->value();
        p.densityGCm3 = m_densitySpin->value();
        p.electrons = m_electronsSpin->value();
    }
    else if (m_data.type == BoundaryType::FixedPotential)
    {
        p.fixedPotentialV = m_fixedPotSpin->value();
        p.potentialReference = m_refCombo->currentText().trimmed();
    }
    else if (m_data.type == BoundaryType::ImpressedCurrent)
    {
        p.impressedCurrentIsTotal = m_iccpModeCombo->currentData().toBool();
        if (p.impressedCurrentIsTotal)
        {
            p.impressedTotalCurrentA = m_iccpValSpin->value();
        }
        else
        {
            const double mul = m_iccpUnitCombo->currentData().toDouble();
            p.impressedCurrentDensityAM2 = m_iccpValSpin->value() * mul;
        }
    }
}

void CorrosionBoundaryNodePage::updateElectrodeSubVisibility()
{
    if (m_data.type != BoundaryType::ElectrodeSurface)
        return;

    const auto km = static_cast<ElectrodeKineticModel>(m_kineticCombo->currentData().toInt());
    const bool isTafel = (km == ElectrodeKineticModel::Tafel);
    const bool isBv = (km == ElectrodeKineticModel::ButlerVolmer);
    const bool isCurve = (km == ElectrodeKineticModel::PolarizationCurve);

    m_fillRow->setVisible(isTafel || isBv);
    m_curvePanel->setVisible(isCurve);
    m_tafelBox->setVisible(isTafel);
    m_bvBox->setVisible(isBv);
}

bool CorrosionBoundaryNodePage::resolveInheritedMetal(MetalMaterialData& outMetal, int* outDomainId) const
{
    auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>();
    if (!meshSvc || !matSvc)
        return false;

    QVector<int> faceIds = m_data.physIds;
    if (faceIds.isEmpty() && m_manualTagsEdit && !m_manualTagsEdit->text().trimmed().isEmpty())
        faceIds = parseTagList(m_manualTagsEdit->text());

    for (int pid : faceIds)
    {
        const QVector<int> adjDomains = meshSvc->adjacentDomainIdsForBoundaryTag(pid);
        for (int domId : adjDomains)
        {
            if (matSvc->findAssignedMetalForDomain(domId, outMetal))
            {
                if (outDomainId)
                    *outDomainId = domId;
                return true;
            }
        }
    }
    return false;
}

void CorrosionBoundaryNodePage::applyInheritedDomainMaterial()
{
    if (m_data.type != BoundaryType::ElectrodeSurface || !m_inheritDomainCheck)
        return;

    const bool inheritEnabled = m_inheritDomainCheck->isChecked();
    m_data.params.inheritFromDomainMaterial = inheritEnabled;

    MetalMaterialData metal;
    int domId = -1;
    const bool foundMetal = inheritEnabled && resolveInheritedMetal(metal, &domId);

    if (foundMetal)
    {
        BoundaryCondition hydrated = m_data.params;
        hydrateBoundaryFromMetal(hydrated, metal);

        m_updatingUi = true;
        int kIdx = m_kineticCombo->findData(static_cast<int>(hydrated.kineticModel));
        if (kIdx >= 0) m_kineticCombo->setCurrentIndex(kIdx);

        int fIdx = m_fillMetalCombo->findData(metal.id);
        if (fIdx >= 0) m_fillMetalCombo->setCurrentIndex(fIdx);
        int cIdx = m_curveMaterialCombo->findData(metal.id);
        if (cIdx >= 0) m_curveMaterialCombo->setCurrentIndex(cIdx);

        m_tafelEeqSpin->setValue(hydrated.eeqV);
        m_useAnodicCheck->setChecked(hydrated.useAnodicTafel);
        m_i0ASpin->setValue(hydrated.i0AAM2 / 10000.0);
        m_betaASpin->setValue(hydrated.betaAVDec);
        m_useCathodicCheck->setChecked(hydrated.useCathodicTafel);
        m_i0CSpin->setValue(hydrated.i0CAM2 / 10000.0);
        m_betaCSpin->setValue(hydrated.betaCVDec);

        m_bvEeqSpin->setValue(hydrated.eeqV);
        m_i0BvSpin->setValue(hydrated.i0BvAM2 / 10000.0);
        m_alphaASpin->setValue(hydrated.alphaA);
        m_alphaCSpin->setValue(hydrated.alphaC);

        m_molarSpin->setValue(hydrated.molarMassGMol);
        m_densitySpin->setValue(hydrated.densityGCm3);
        m_electronsSpin->setValue(hydrated.electrons);
        m_data.params = hydrated;
        m_updatingUi = false;

        updateElectrodeSubVisibility();
        if (m_curveHintLabel)
        {
            const double ecorr = metal.analysisResult.valid ? metal.analysisResult.ecorrV : metal.eeqV;
            const double icorr = metal.analysisResult.valid ? metal.analysisResult.icorrACm2 : metal.i0ACm2;
            m_curveHintLabel->setText(
                QStringLiteral("继承自体域 Tag %1 材料 %2 · 共 %3 点 · Ecorr = %4 V · icorr = %5 A/cm²")
                    .arg(domId)
                    .arg(metal.name)
                    .arg(metal.rawPoints.size())
                    .arg(ecorr, 0, 'f', 4)
                    .arg(icorr, 0, 'e', 3));
        }
        if (auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>())
            matSvc->previewMetalPolarization(metal.id);

        if (m_inheritInfoLabel)
        {
            m_inheritInfoLabel->setText(
                QStringLiteral("已从相邻三维金属体域 (Tag %1) 自动继承材料：%2").arg(domId).arg(metal.name));
            m_inheritInfoLabel->setStyleSheet(
                QStringLiteral("color: #216141; font-weight: 600; font-size: 12px; padding: 4px 8px; border-radius: 3px; background: #e8f5ee;"));
        }
    }
    else if (inheritEnabled)
    {
        if (m_inheritInfoLabel)
        {
            m_inheritInfoLabel->setText(
                QStringLiteral("当前选中边界面未检测到已分配金属材料的相邻三维体域（如单域模型），已自动回退为手动指定电极参数。"));
            m_inheritInfoLabel->setStyleSheet(
                QStringLiteral("color: #8b540f; font-size: 12px; padding: 4px 8px; border-radius: 3px; background: #fdf4e7;"));
        }
    }
    else
    {
        if (m_inheritInfoLabel)
        {
            m_inheritInfoLabel->setText(QStringLiteral("已关闭自动继承（当前为边界面手动覆盖模式）。"));
            m_inheritInfoLabel->setStyleSheet(
                QStringLiteral("color: #526675; font-size: 12px; padding: 4px 8px; border-radius: 3px; background: #f2f5f8;"));
        }
    }

    const bool lockInherited = foundMetal;
    m_kineticCombo->setEnabled(!lockInherited);
    m_fillRow->setEnabled(!lockInherited);
    const bool hasCurveItems = m_curveMaterialCombo->count() > 0 &&
                               !m_curveMaterialCombo->itemData(0).toString().isEmpty();
    m_curveMaterialCombo->setEnabled(!lockInherited && hasCurveItems);
    m_tafelBox->setEnabled(!lockInherited);
    m_bvBox->setEnabled(!lockInherited);
    m_faradayBox->setEnabled(!lockInherited);
}

void CorrosionBoundaryNodePage::onKineticModelChanged()
{
    if (m_updatingUi)
        return;
    updateElectrodeSubVisibility();
    onCurveMaterialChanged();
}

void CorrosionBoundaryNodePage::onCurveMaterialChanged()
{
    if (m_updatingUi || m_data.type != BoundaryType::ElectrodeSurface)
        return;

    const auto km = static_cast<ElectrodeKineticModel>(m_kineticCombo->currentData().toInt());
    if (km != ElectrodeKineticModel::PolarizationCurve)
        return;

    const QString matId = m_curveMaterialCombo->currentData().toString();
    if (matId.isEmpty())
    {
        m_curveHintLabel->setText(QStringLiteral("请先在右侧“材料”面板中选择材料并点击“确认选择”添加到工程。"));
        return;
    }

    if (auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>())
    {
        MetalMaterialData m;
        if (matSvc->findMetal(matId, m))
        {
            m_updatingUi = true;
            m_molarSpin->setValue(m.molarMassGMol);
            m_densitySpin->setValue(m.densityGCm3);
            m_electronsSpin->setValue(m.electrons);
            m_updatingUi = false;

            const double ecorr = m.analysisResult.valid ? m.analysisResult.ecorrV : m.eeqV;
            const double icorr = m.analysisResult.valid ? m.analysisResult.icorrACm2 : m.i0ACm2;
            m_curveHintLabel->setText(
                QStringLiteral("材料 %1 · 共 %2 点 · Ecorr = %3 V · icorr = %4 A/cm² · M = %5, ρ = %6, n = %7")
                    .arg(m.name)
                    .arg(m.rawPoints.size())
                    .arg(ecorr, 0, 'f', 4)
                    .arg(icorr, 0, 'e', 3)
                    .arg(m.molarMassGMol, 0, 'f', 2)
                    .arg(m.densityGCm3, 0, 'f', 2)
                    .arg(m.electrons, 0, 'f', 1));
            matSvc->previewMetalPolarization(matId);
        }
    }
}

void CorrosionBoundaryNodePage::onFillFromMaterialClicked()
{
    if (!m_fillMetalCombo || m_data.type != BoundaryType::ElectrodeSurface)
        return;
    const QString matId = m_fillMetalCombo->currentData().toString();
    if (matId.isEmpty())
    {
        setStatus(QStringLiteral("工程中暂无可选金属材料。"), QStringLiteral("warning"));
        return;
    }
    auto* matSvc = ServiceRegistry::instance().getService<MaterialManagerService>();
    MetalMaterialData m;
    if (!matSvc || !matSvc->findMetal(matId, m))
        return;

    m_updatingUi = true;
    const double eeq = m.analysisResult.valid ? m.analysisResult.ecorrV : m.eeqV;
    const double i0 = m.analysisResult.valid ? m.analysisResult.icorrACm2 : m.i0ACm2;
    const double ba = m.analysisResult.valid ? std::max(1e-3, std::abs(m.analysisResult.betaAMvDec) * 1e-3) : m.betaAVDec;
    const double bc = m.analysisResult.valid ? std::max(1e-3, std::abs(m.analysisResult.betaCMvDec) * 1e-3) : m.betaCVDec;

    m_tafelEeqSpin->setValue(eeq);
    m_i0ASpin->setValue(i0);
    m_i0CSpin->setValue(i0);
    m_betaASpin->setValue(ba);
    m_betaCSpin->setValue(bc);

    m_bvEeqSpin->setValue(eeq);
    m_i0BvSpin->setValue(i0);
    m_alphaASpin->setValue(m.alphaA);
    m_alphaCSpin->setValue(m.alphaC);

    m_molarSpin->setValue(m.molarMassGMol);
    m_densitySpin->setValue(m.densityGCm3);
    m_electronsSpin->setValue(m.electrons);
    m_data.params.materialId = matId;
    m_updatingUi = false;

    setStatus(QStringLiteral("已从材料“%1”填入腐蚀动力学与 Faraday 参数。").arg(m.name), QStringLiteral("success"));
}

void CorrosionBoundaryNodePage::startViewportPick()
{
    auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (!meshSvc)
        return;
    const bool xray = m_xrayInterfaceBtn && m_xrayInterfaceBtn->isEnabled() && m_xrayInterfaceBtn->isChecked();
    QPointer<CorrosionBoundaryNodePage> guard(this);
    meshSvc->beginInteractiveTagPick(2, [guard](int physId) {
        if (guard)
            guard->onViewportFacePicked(physId);
    }, xray);
}

void CorrosionBoundaryNodePage::stopViewportPick()
{
    if (m_pick3dBtn)
    {
        m_pick3dBtn->blockSignals(true);
        m_pick3dBtn->setChecked(false);
        m_pick3dBtn->blockSignals(false);
    }
    if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        meshSvc->endInteractiveTagPick();
}

void CorrosionBoundaryNodePage::onViewportPickToggled(bool checked)
{
    if (checked)
        startViewportPick();
    else if (auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        meshSvc->endInteractiveTagPick();
}

void CorrosionBoundaryNodePage::onViewportFacePicked(int physId)
{
    if (physId <= 0)
        return;
    const bool removed = m_data.physIds.contains(physId);
    if (removed)
        m_data.physIds.removeAll(physId);
    else
        m_data.physIds.push_back(physId);

    syncFaceSelectionUi();
    onHighlightSelectedClicked();
    if (m_data.type == BoundaryType::ElectrodeSurface)
        applyInheritedDomainMaterial();

    setStatus(removed
                  ? QStringLiteral("已在 3D 视口取消点选面组 Tag %1。").arg(physId)
                  : QStringLiteral("已在 3D 视口点选添加面组 Tag %1。").arg(physId),
              QStringLiteral("success"));
}

void CorrosionBoundaryNodePage::onAddCandidateFaceClicked()
{
    if (!m_candidateFaceCombo)
        return;
    const int pid = m_candidateFaceCombo->currentData().toInt();
    if (pid <= 0)
        return;
    if (!m_data.physIds.contains(pid))
        m_data.physIds.push_back(pid);
    syncFaceSelectionUi();
    onHighlightSelectedClicked();
    if (m_data.type == BoundaryType::ElectrodeSurface)
        applyInheritedDomainMaterial();
    setStatus(QStringLiteral("已添加面组 Tag %1。").arg(pid), QStringLiteral("success"));
}

void CorrosionBoundaryNodePage::onRemoveSelectedFaceClicked()
{
    auto* cur = m_faceList ? m_faceList->currentItem() : nullptr;
    if (!cur || !(cur->flags() & Qt::ItemIsSelectable))
        return;
    const int pid = cur->data(kRolePhysId).toInt();
    m_data.physIds.removeAll(pid);
    syncFaceSelectionUi();
    onHighlightSelectedClicked();
    if (m_data.type == BoundaryType::ElectrodeSurface)
        applyInheritedDomainMaterial();
}

void CorrosionBoundaryNodePage::onClearFacesClicked()
{
    m_data.physIds.clear();
    syncFaceSelectionUi();
    onHighlightSelectedClicked();
    if (m_data.type == BoundaryType::ElectrodeSurface)
        applyInheritedDomainMaterial();
}

void CorrosionBoundaryNodePage::onAddUnassignedClicked()
{
    auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (!meshSvc)
        return;
    for (const auto& t : meshSvc->boundaryTagSets(2))
    {
        const int pid = t.key.id;
        const bool free = !m_tagOwners.contains(pid) || m_tagOwners[pid].first == m_data.id;
        if (free && !m_data.physIds.contains(pid))
            m_data.physIds.push_back(pid);
    }
    syncFaceSelectionUi();
    onHighlightSelectedClicked();
    if (m_data.type == BoundaryType::ElectrodeSurface)
        applyInheritedDomainMaterial();
}

void CorrosionBoundaryNodePage::onHighlightSelectedClicked()
{
    auto* meshSvc = ServiceRegistry::instance().getService<MeshModuleControllerService>();
    if (!meshSvc)
        return;
    if (!m_data.physIds.isEmpty())
        meshSvc->highlightBoundaryTags(2, m_data.physIds);
    else
        meshSvc->highlightBoundaryTag(2, -1);
}

void CorrosionBoundaryNodePage::setStatus(const QString& text, const QString& kind)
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

void CorrosionBoundaryNodePage::onApplyClicked()
{
    pullFromUi();

    if (m_data.type == BoundaryType::ElectrodeSurface)
    {
        if (m_data.params.kineticModel == ElectrodeKineticModel::PolarizationCurve &&
            m_data.params.curvePointsV_AM2.size() < 2)
        {
            setStatus(QStringLiteral("请选择已添加到工程且包含有效极化曲线数据的材料。"), QStringLiteral("error"));
            emit statusLogged(QStringLiteral("%1：缺少有效极化曲线材料").arg(m_data.name), true);
            return;
        }
    }
    else if (m_data.type == BoundaryType::FixedPotential)
    {
        if (m_data.params.potentialReference.trimmed().isEmpty())
        {
            setStatus(QStringLiteral("请填写电位参考基准（如 SHE / SCE / Ag/AgCl）。"), QStringLiteral("error"));
            emit statusLogged(QStringLiteral("%1：缺少电位参考基准").arg(m_data.name), true);
            return;
        }
    }

    if (m_data.physIds.isEmpty())
    {
        setStatus(QStringLiteral("已保存参数，但尚未绑定任何边界面组（请在 3D 视口点选面或下拉添加）。"), QStringLiteral("warning"));
        emit statusLogged(QStringLiteral("已保存“%1”参数（未绑定面组）").arg(m_data.name), true);
    }
    else
    {
        setStatus(QStringLiteral("已为 %1 个面组应用“%2”设置。")
                      .arg(m_data.physIds.size())
                      .arg(boundaryTypeLabel(m_data.type)),
                  QStringLiteral("success"));
        emit statusLogged(QStringLiteral("已确认“%1”（%2，%3 个面组）")
                              .arg(m_data.name, boundaryTypeLabel(m_data.type))
                              .arg(m_data.physIds.size()),
                          false);
    }

    emit applyRequested(m_data);
}

} // namespace Corrosion
