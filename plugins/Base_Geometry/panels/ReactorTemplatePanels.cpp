#include "GeometryUnitUi.h"
#include "ReactorTemplatePanels.h"

#include "GeometryPanelUi.h"
#include "ui_SingleChannelDialog.h"
#include "ui_ChannelArrayDialog.h"
#include "ui_CoreThermalDomainDialog.h"

#include <GeometryServiceAccess.h>
#include <PublicConstants.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>

#include <cmath>

namespace
{
QJsonObject semanticItem(const QString& name, const QString& role)
{
    QJsonObject item;
    item[QStringLiteral("name")] = name;
    item[QStringLiteral("role")] = role;
    return item;
}

void addCommonSemanticHeader(QJsonObject& state)
{
    state[QStringLiteral("semanticSchema")] = QStringLiteral("ReactorTemplateSemantics.v1");
}

void setStatusLabel(QLabel* label, const QString& text, bool ok)
{
    if (!label)
        return;
    const QString trimmed = text.trimmed();
    label->setText(trimmed);
    label->setVisible(!trimmed.isEmpty());
    if (!trimmed.isEmpty())
        label->setStyleSheet(ok ? QStringLiteral("color: #167a36;")
                                : QStringLiteral("color: #a33a00;"));
}

ReactorLatticeType latticeFromIndex(int index)
{
    switch (index)
    {
    case 1: return ReactorLatticeType::Triangular;
    case 2: return ReactorLatticeType::Hexagonal;
    case 0:
    default: return ReactorLatticeType::Rectangular;
    }
}
}

SingleChannelDialog::SingleChannelDialog(QWidget* parent)
    : BasePage(PublicConstants::kPageGeomSingleChannel),
      ui(new Ui::SingleChannelDialog)
{
    Q_UNUSED(parent);
    ui->setupUi(this);
    GeometryUnitUi::bind(this);
    GeometryPanelUi::apply(this);
    connect(ui->applyButton, &QPushButton::clicked, this, &SingleChannelDialog::onApplyClicked);
}

SingleChannelDialog::~SingleChannelDialog()
{
    delete ui;
}

QJsonObject SingleChannelDialog::saveJson()
{
    QJsonObject state;
    state[QStringLiteral("diameter")] = ui->diameterSpin->value();
    state[QStringLiteral("length")] = ui->lengthSpin->value();
    state[QStringLiteral("inletExtension")] = ui->inletExtensionSpin->value();
    state[QStringLiteral("outletExtension")] = ui->outletExtensionSpin->value();
    addCommonSemanticHeader(state);
    QJsonArray regions;
    regions.append(semanticItem(QStringLiteral("Fluid"), QStringLiteral("fluid")));
    state[QStringLiteral("semanticRegions")] = regions;
    QJsonArray boundaries;
    boundaries.append(semanticItem(QStringLiteral("inlet"), QStringLiteral("inlet")));
    boundaries.append(semanticItem(QStringLiteral("outlet"), QStringLiteral("outlet")));
    boundaries.append(semanticItem(QStringLiteral("wall"), QStringLiteral("wall")));
    state[QStringLiteral("semanticBoundaries")] = boundaries;
    return state;
}

void SingleChannelDialog::loadJson(const QJsonObject& state)
{
    ui->diameterSpin->setValue(state.value(QStringLiteral("diameter")).toDouble(20.0));
    ui->lengthSpin->setValue(state.value(QStringLiteral("length")).toDouble(1500.0));
    ui->inletExtensionSpin->setValue(state.value(QStringLiteral("inletExtension")).toDouble(100.0));
    ui->outletExtensionSpin->setValue(state.value(QStringLiteral("outletExtension")).toDouble(100.0));
}

void SingleChannelDialog::onApplyClicked()
{
    SingleChannelParameters p;
    p.diameter = ui->diameterSpin->value();
    p.length = ui->lengthSpin->value();
    p.inletExtension = ui->inletExtensionSpin->value();
    p.outletExtension = ui->outletExtensionSpin->value();

    if (p.diameter <= 0.0 || p.length <= 0.0)
    {
        updateStatus(tr("流道直径和长度必须大于 0。"), false);
        return;
    }

    IGeometryService* service = requireGeometryService(this);
    if (!service)
    {
        updateStatus(tr("当前无法创建几何，请重新打开工程后再试。"), false);
        return;
    }

    const bool ok = service->recreateSingleChannel(m_uuid, getDisplayName(), p);
    updateStatus(ok ? tr("单流道已生成，并保存入口、出口和壁面语义。")
                    : tr("单流道生成失败，请检查参数。"),
                 ok);
}

void SingleChannelDialog::updateStatus(const QString& text, bool ok)
{
    setStatusLabel(ui->statusLabel, text, ok);
}

ChannelArrayDialog::ChannelArrayDialog(QWidget* parent)
    : BasePage(PublicConstants::kPageGeomChannelArray),
      ui(new Ui::ChannelArrayDialog)
{
    Q_UNUSED(parent);
    ui->setupUi(this);
    GeometryUnitUi::bind(this);
    GeometryPanelUi::apply(this);
    connect(ui->applyButton, &QPushButton::clicked, this, &ChannelArrayDialog::onApplyClicked);
    connect(ui->latticeCombo, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &ChannelArrayDialog::updateLatticeUi);
    updateLatticeUi();
}

ChannelArrayDialog::~ChannelArrayDialog()
{
    delete ui;
}

ChannelArrayParameters ChannelArrayDialog::parameters() const
{
    ChannelArrayParameters p;
    p.lattice = latticeFromIndex(ui->latticeCombo->currentIndex());
    p.rows = ui->rowsSpin->value();
    p.columns = ui->columnsSpin->value();
    p.rings = ui->ringsSpin->value();
    p.channelDiameter = ui->channelDiameterSpin->value();
    p.pitchX = ui->pitchXSpin->value();
    p.pitchY = ui->pitchYSpin->value();
    p.blockWidth = ui->blockWidthSpin->value();
    p.blockDepth = ui->blockDepthSpin->value();
    p.blockHeight = ui->blockHeightSpin->value();
    p.createGraphite = ui->createGraphiteCheck->isChecked();
    p.createFluid = ui->createFluidCheck->isChecked();
    return p;
}

QJsonObject ChannelArrayDialog::saveJson()
{
    const ChannelArrayParameters p = parameters();
    QJsonObject state;
    state[QStringLiteral("lattice")] = int(p.lattice);
    state[QStringLiteral("rows")] = p.rows;
    state[QStringLiteral("columns")] = p.columns;
    state[QStringLiteral("rings")] = p.rings;
    state[QStringLiteral("channelDiameter")] = p.channelDiameter;
    state[QStringLiteral("pitchX")] = p.pitchX;
    state[QStringLiteral("pitchY")] = p.pitchY;
    state[QStringLiteral("blockWidth")] = p.blockWidth;
    state[QStringLiteral("blockDepth")] = p.blockDepth;
    state[QStringLiteral("blockHeight")] = p.blockHeight;
    state[QStringLiteral("createGraphite")] = p.createGraphite;
    state[QStringLiteral("createFluid")] = p.createFluid;
    addCommonSemanticHeader(state);

    QJsonArray regions;
    if (p.createGraphite)
        regions.append(semanticItem(QStringLiteral("Graphite"), QStringLiteral("solid")));
    if (p.createFluid)
        regions.append(semanticItem(QStringLiteral("FuelSalt"), QStringLiteral("fluid")));
    state[QStringLiteral("semanticRegions")] = regions;

    QJsonArray boundaries;
    boundaries.append(semanticItem(QStringLiteral("inlet"), QStringLiteral("inlet")));
    boundaries.append(semanticItem(QStringLiteral("outlet"), QStringLiteral("outlet")));
    boundaries.append(semanticItem(QStringLiteral("graphite_wall"), QStringLiteral("wall")));
    boundaries.append(semanticItem(QStringLiteral("outer_wall"), QStringLiteral("wall")));
    state[QStringLiteral("semanticBoundaries")] = boundaries;
    return state;
}

void ChannelArrayDialog::loadJson(const QJsonObject& state)
{
    ui->latticeCombo->setCurrentIndex(state.value(QStringLiteral("lattice")).toInt(0));
    ui->rowsSpin->setValue(state.value(QStringLiteral("rows")).toInt(8));
    ui->columnsSpin->setValue(state.value(QStringLiteral("columns")).toInt(8));
    ui->ringsSpin->setValue(state.value(QStringLiteral("rings")).toInt(4));
    ui->channelDiameterSpin->setValue(state.value(QStringLiteral("channelDiameter")).toDouble(20.0));
    ui->pitchXSpin->setValue(state.value(QStringLiteral("pitchX")).toDouble(35.0));
    ui->pitchYSpin->setValue(state.value(QStringLiteral("pitchY")).toDouble(35.0));
    ui->blockWidthSpin->setValue(state.value(QStringLiteral("blockWidth")).toDouble(400.0));
    ui->blockDepthSpin->setValue(state.value(QStringLiteral("blockDepth")).toDouble(400.0));
    ui->blockHeightSpin->setValue(state.value(QStringLiteral("blockHeight")).toDouble(1500.0));
    ui->createGraphiteCheck->setChecked(state.value(QStringLiteral("createGraphite")).toBool(true));
    ui->createFluidCheck->setChecked(state.value(QStringLiteral("createFluid")).toBool(true));
    updateLatticeUi();
}

void ChannelArrayDialog::updateLatticeUi()
{
    const bool hexagonal = ui->latticeCombo->currentIndex() == 2;
    ui->rowsSpin->setEnabled(!hexagonal);
    ui->columnsSpin->setEnabled(!hexagonal);
    ui->ringsSpin->setEnabled(hexagonal);
    ui->pitchYSpin->setEnabled(!hexagonal);
}

void ChannelArrayDialog::onApplyClicked()
{
    const ChannelArrayParameters p = parameters();
    if (!p.createGraphite && !p.createFluid)
    {
        updateStatus(tr("至少选择生成石墨实体或熔盐流体域中的一种。"), false);
        return;
    }
    const bool spacingInvalid =
        p.lattice == ReactorLatticeType::Rectangular
            ? (p.pitchX <= p.channelDiameter || p.pitchY <= p.channelDiameter)
            : p.lattice == ReactorLatticeType::Triangular
                  ? (std::hypot(0.5 * p.pitchX, p.pitchY) <= p.channelDiameter)
                  : (p.pitchX <= p.channelDiameter);
    if (spacingInvalid)
    {
        updateStatus(tr("通道之间发生重叠，请增大节距或减小直径。"), false);
        return;
    }

    IGeometryService* service = requireGeometryService(this);
    if (!service)
    {
        updateStatus(tr("当前无法创建几何，请重新打开工程后再试。"), false);
        return;
    }
    const bool ok = service->recreateChannelArray(m_uuid, getDisplayName(), p);
    updateStatus(ok ? tr("流道阵列已生成，并保存区域和边界语义。")
                    : tr("流道阵列生成失败，请检查块尺寸、节距和排列数量。"),
                 ok);
}

void ChannelArrayDialog::updateStatus(const QString& text, bool ok)
{
    setStatusLabel(ui->statusLabel, text, ok);
}

CoreThermalDomainDialog::CoreThermalDomainDialog(QWidget* parent)
    : BasePage(PublicConstants::kPageGeomCoreThermalDomain),
      ui(new Ui::CoreThermalDomainDialog)
{
    Q_UNUSED(parent);
    ui->setupUi(this);
    GeometryUnitUi::bind(this);
    GeometryPanelUi::apply(this);
    connect(ui->applyButton, &QPushButton::clicked, this, &CoreThermalDomainDialog::onApplyClicked);
    connect(ui->latticeCombo, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &CoreThermalDomainDialog::updateLatticeUi);
    updateLatticeUi();
}

CoreThermalDomainDialog::~CoreThermalDomainDialog()
{
    delete ui;
}

CoreThermalDomainParameters CoreThermalDomainDialog::parameters() const
{
    CoreThermalDomainParameters p;
    p.lattice = latticeFromIndex(ui->latticeCombo->currentIndex());
    p.rows = ui->rowsSpin->value();
    p.columns = ui->columnsSpin->value();
    p.rings = ui->ringsSpin->value();
    p.coreDiameter = ui->coreDiameterSpin->value();
    p.coreHeight = ui->coreHeightSpin->value();
    p.channelDiameter = ui->channelDiameterSpin->value();
    p.pitch = ui->pitchSpin->value();
    p.upperPlenumHeight = ui->upperPlenumSpin->value();
    p.lowerPlenumHeight = ui->lowerPlenumSpin->value();
    p.inletDiameter = ui->inletDiameterSpin->value();
    p.outletDiameter = ui->outletDiameterSpin->value();
    p.inletExtension = ui->inletExtensionSpin->value();
    p.outletExtension = ui->outletExtensionSpin->value();
    return p;
}

QJsonObject CoreThermalDomainDialog::saveJson()
{
    const CoreThermalDomainParameters p = parameters();
    QJsonObject state;
    state[QStringLiteral("lattice")] = int(p.lattice);
    state[QStringLiteral("rows")] = p.rows;
    state[QStringLiteral("columns")] = p.columns;
    state[QStringLiteral("rings")] = p.rings;
    state[QStringLiteral("coreDiameter")] = p.coreDiameter;
    state[QStringLiteral("coreHeight")] = p.coreHeight;
    state[QStringLiteral("channelDiameter")] = p.channelDiameter;
    state[QStringLiteral("pitch")] = p.pitch;
    state[QStringLiteral("upperPlenumHeight")] = p.upperPlenumHeight;
    state[QStringLiteral("lowerPlenumHeight")] = p.lowerPlenumHeight;
    state[QStringLiteral("inletDiameter")] = p.inletDiameter;
    state[QStringLiteral("outletDiameter")] = p.outletDiameter;
    state[QStringLiteral("inletExtension")] = p.inletExtension;
    state[QStringLiteral("outletExtension")] = p.outletExtension;
    addCommonSemanticHeader(state);
    QJsonArray regions;
    regions.append(semanticItem(QStringLiteral("Fluid"), QStringLiteral("fluid")));
    state[QStringLiteral("semanticRegions")] = regions;
    QJsonArray boundaries;
    boundaries.append(semanticItem(QStringLiteral("inlet"), QStringLiteral("inlet")));
    boundaries.append(semanticItem(QStringLiteral("outlet"), QStringLiteral("outlet")));
    boundaries.append(semanticItem(QStringLiteral("wall"), QStringLiteral("wall")));
    state[QStringLiteral("semanticBoundaries")] = boundaries;
    return state;
}

void CoreThermalDomainDialog::loadJson(const QJsonObject& state)
{
    ui->latticeCombo->setCurrentIndex(state.value(QStringLiteral("lattice")).toInt(2));
    ui->rowsSpin->setValue(state.value(QStringLiteral("rows")).toInt(12));
    ui->columnsSpin->setValue(state.value(QStringLiteral("columns")).toInt(12));
    ui->ringsSpin->setValue(state.value(QStringLiteral("rings")).toInt(7));
    ui->coreDiameterSpin->setValue(state.value(QStringLiteral("coreDiameter")).toDouble(800.0));
    ui->coreHeightSpin->setValue(state.value(QStringLiteral("coreHeight")).toDouble(1500.0));
    ui->channelDiameterSpin->setValue(state.value(QStringLiteral("channelDiameter")).toDouble(20.0));
    ui->pitchSpin->setValue(state.value(QStringLiteral("pitch")).toDouble(35.0));
    ui->upperPlenumSpin->setValue(state.value(QStringLiteral("upperPlenumHeight")).toDouble(300.0));
    ui->lowerPlenumSpin->setValue(state.value(QStringLiteral("lowerPlenumHeight")).toDouble(300.0));
    ui->inletDiameterSpin->setValue(state.value(QStringLiteral("inletDiameter")).toDouble(150.0));
    ui->outletDiameterSpin->setValue(state.value(QStringLiteral("outletDiameter")).toDouble(150.0));
    ui->inletExtensionSpin->setValue(state.value(QStringLiteral("inletExtension")).toDouble(200.0));
    ui->outletExtensionSpin->setValue(state.value(QStringLiteral("outletExtension")).toDouble(200.0));
    updateLatticeUi();
}

void CoreThermalDomainDialog::updateLatticeUi()
{
    const bool hexagonal = ui->latticeCombo->currentIndex() == 2;
    ui->rowsSpin->setEnabled(!hexagonal);
    ui->columnsSpin->setEnabled(!hexagonal);
    ui->ringsSpin->setEnabled(hexagonal);
}

void CoreThermalDomainDialog::onApplyClicked()
{
    const CoreThermalDomainParameters p = parameters();
    if (p.pitch <= p.channelDiameter)
    {
        updateStatus(tr("流道节距必须大于流道直径。"), false);
        return;
    }
    if (p.inletDiameter > p.coreDiameter || p.outletDiameter > p.coreDiameter)
    {
        updateStatus(tr("入口和出口直径不能大于堆芯直径。"), false);
        return;
    }

    IGeometryService* service = requireGeometryService(this);
    if (!service)
    {
        updateStatus(tr("当前无法创建几何，请重新打开工程后再试。"), false);
        return;
    }
    const bool ok = service->recreateCoreThermalDomain(m_uuid, getDisplayName(), p);
    updateStatus(ok ? tr("堆芯热工计算域已生成，并保存入口、出口和壁面语义。")
                    : tr("堆芯热工计算域生成失败，请检查尺寸、节距和流道数量。"),
                 ok);
}

void CoreThermalDomainDialog::updateStatus(const QString& text, bool ok)
{
    setStatusLabel(ui->statusLabel, text, ok);
}
