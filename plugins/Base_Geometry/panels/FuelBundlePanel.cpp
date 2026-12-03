#include "GeometryUnitUi.h"
#include "FuelBundlePanel.h"
#include "ui_FuelBundleDialog.h"
#include "GeometryPanelUi.h"

#include <PublicConstants.h>
#include <GeometryServiceAccess.h>

#include <QComboBox>
#include <QJsonArray>
#include <QPushButton>

namespace
{
QJsonObject semanticItem(const QString& name, const QString& role)
{
    QJsonObject item;
    item[QStringLiteral("name")] = name;
    item[QStringLiteral("role")] = role;
    return item;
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

FuelBundleDialog::FuelBundleDialog(QWidget* parent)
    : BasePage(PublicConstants::kPageGeomFuelBundle),
      ui(new Ui::FuelBundleDialog)
{
    Q_UNUSED(parent);
    ui->setupUi(this);
    GeometryUnitUi::bind(this);
    connect(ui->applyButton, &QPushButton::clicked, this, &FuelBundleDialog::onApplyClicked);
    connect(ui->latticeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this]
            {
                const bool hexagonal = ui->latticeCombo->currentIndex() == 2;
                ui->rowsSpin->setEnabled(!hexagonal);
                ui->columnsSpin->setEnabled(!hexagonal);
                ui->ringsSpin->setEnabled(hexagonal);
            });
    GeometryPanelUi::apply(this);
    ui->latticeCombo->setCurrentIndex(0);
    ui->ringsSpin->setEnabled(false);
}

FuelBundleDialog::~FuelBundleDialog()
{
    delete ui;
}

QJsonObject FuelBundleDialog::saveJson()
{
    QJsonObject obj;
    obj[QStringLiteral("fuelBundleSchema")] = 2;
    obj[QStringLiteral("lattice")] = ui->latticeCombo->currentIndex();
    obj[QStringLiteral("rows")] = ui->rowsSpin->value();
    obj[QStringLiteral("columns")] = ui->columnsSpin->value();
    obj[QStringLiteral("rings")] = ui->ringsSpin->value();
    obj[QStringLiteral("rodDiameter")] = ui->rodDiameterSpin->value();
    obj[QStringLiteral("rodLength")] = ui->rodLengthSpin->value();
    obj[QStringLiteral("pitch")] = ui->pitchSpin->value();
    obj[QStringLiteral("channelMargin")] = ui->marginSpin->value();
    obj[QStringLiteral("createSolid")] = ui->createSolidCheck->isChecked();
    obj[QStringLiteral("createFluid")] = ui->createFluidCheck->isChecked();
    obj[QStringLiteral("semanticSchema")] = QStringLiteral("ReactorTemplateSemantics.v1");

    QJsonArray regions;
    if (ui->createSolidCheck->isChecked())
        regions.append(semanticItem(QStringLiteral("RodBundle"), QStringLiteral("solid")));
    if (ui->createFluidCheck->isChecked())
        regions.append(semanticItem(QStringLiteral("Fluid"), QStringLiteral("fluid")));
    obj[QStringLiteral("semanticRegions")] = regions;

    QJsonArray boundaries;
    boundaries.append(semanticItem(QStringLiteral("inlet"), QStringLiteral("inlet")));
    boundaries.append(semanticItem(QStringLiteral("outlet"), QStringLiteral("outlet")));
    boundaries.append(semanticItem(QStringLiteral("rod_wall"), QStringLiteral("wall")));
    boundaries.append(semanticItem(QStringLiteral("outer_wall"), QStringLiteral("wall")));
    obj[QStringLiteral("semanticBoundaries")] = boundaries;
    return obj;
}

void FuelBundleDialog::loadJson(const QJsonObject& obj)
{
    ui->latticeCombo->setCurrentIndex(obj.value(QStringLiteral("lattice")).toInt(0));
    ui->rowsSpin->setValue(obj.value(QStringLiteral("rows")).toInt(5));
    ui->columnsSpin->setValue(obj.value(QStringLiteral("columns")).toInt(5));
    ui->ringsSpin->setValue(obj.value(QStringLiteral("rings")).toInt(3));
    const double diameter = obj.contains(QStringLiteral("rodDiameter"))
        ? obj.value(QStringLiteral("rodDiameter")).toDouble(0.8)
        : 2.0 * obj.value(QStringLiteral("rodRadius")).toDouble(0.4);
    ui->rodDiameterSpin->setValue(diameter);
    ui->rodLengthSpin->setValue(obj.value(QStringLiteral("rodLength")).toDouble(20.0));
    ui->pitchSpin->setValue(obj.value(QStringLiteral("pitch")).toDouble(1.2));
    ui->marginSpin->setValue(obj.value(QStringLiteral("channelMargin")).toDouble(1.0));
    ui->createSolidCheck->setChecked(obj.value(QStringLiteral("createSolid")).toBool(true));
    ui->createFluidCheck->setChecked(obj.value(QStringLiteral("createFluid")).toBool(true));
    const bool hexagonal = ui->latticeCombo->currentIndex() == 2;
    ui->rowsSpin->setEnabled(!hexagonal);
    ui->columnsSpin->setEnabled(!hexagonal);
    ui->ringsSpin->setEnabled(hexagonal);
}

void FuelBundleDialog::onApplyClicked()
{
    FuelBundleParameters p;
    p.lattice = latticeFromIndex(ui->latticeCombo->currentIndex());
    p.rows = ui->rowsSpin->value();
    p.columns = ui->columnsSpin->value();
    p.rings = ui->ringsSpin->value();
    p.rodDiameter = ui->rodDiameterSpin->value();
    p.rodLength = ui->rodLengthSpin->value();
    p.pitch = ui->pitchSpin->value();
    p.channelMargin = ui->marginSpin->value();
    p.createSolid = ui->createSolidCheck->isChecked();
    p.createFluid = ui->createFluidCheck->isChecked();

    if (p.pitch <= p.rodDiameter)
    {
        updateStatus(tr("节距必须大于棒 / 管直径。"), false);
        return;
    }
    if (!p.createSolid && !p.createFluid)
    {
        updateStatus(tr("至少选择生成实体或流体域中的一种。"), false);
        return;
    }

    IGeometryService* service = requireGeometryService(this);
    if (!service)
    {
        updateStatus(tr("当前无法创建几何，请重新打开工程后再试。"), false);
        return;
    }

    const bool ok = service->recreateFuelBundle(m_uuid, getDisplayName(), p);
    updateStatus(ok ? tr("管束 / 流体域已生成，并保存区域和边界语义。")
                    : tr("生成失败，请检查排列、尺寸和节距。"),
                 ok);
}

void FuelBundleDialog::updateStatus(const QString& text, bool ok)
{
    if (!ui->statusLabel)
        return;
    const QString trimmed = text.trimmed();
    ui->statusLabel->setText(trimmed);
    ui->statusLabel->setVisible(!trimmed.isEmpty());
    if (!trimmed.isEmpty())
        ui->statusLabel->setStyleSheet(ok ? QStringLiteral("color: #167a36;")
                                           : QStringLiteral("color: #a33a00;"));
}
