#include "ElectrolyteMaterialPage.h"
#include "DomainAssignmentGroup.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace Corrosion
{

ElectrolyteMaterialPage::ElectrolyteMaterialPage(const ElectrolyteMaterialData& initial, QWidget* parent)
    : BasePage(QStringLiteral("ElectrolyteMaterialPage"))
    , m_data(initial)
{
    Q_UNUSED(parent);
    auto* layout = new QVBoxLayout(this);

    auto* box = new QGroupBox(QStringLiteral("电解液介质属性"), this);
    auto* form = new QFormLayout(box);

    m_nameEdit = new QLineEdit(box);
    m_densitySpin = new QDoubleSpinBox(box);
    m_densitySpin->setDecimals(2);
    m_densitySpin->setRange(100.0, 5000.0);

    m_sigmaSpin = new QDoubleSpinBox(box);
    m_sigmaSpin->setDecimals(5);
    m_sigmaSpin->setRange(1e-6, 1000.0);

    m_salinitySpin = new QDoubleSpinBox(box);
    m_salinitySpin->setDecimals(3);
    m_salinitySpin->setRange(0.0, 400.0);

    m_phSpin = new QDoubleSpinBox(box);
    m_phSpin->setDecimals(2);
    m_phSpin->setRange(0.0, 14.0);

    m_doSpin = new QDoubleSpinBox(box);
    m_doSpin->setDecimals(3);
    m_doSpin->setRange(0.0, 50.0);

    m_tempSpin = new QDoubleSpinBox(box);
    m_tempSpin->setDecimals(2);
    m_tempSpin->setRange(-50.0, 200.0);

    form->addRow(QStringLiteral("名称:"), m_nameEdit);
    form->addRow(QStringLiteral("密度 (kg/m³):"), m_densitySpin);
    form->addRow(QStringLiteral("电导率 σ (S/m):"), m_sigmaSpin);
    form->addRow(QStringLiteral("含盐度 (‰):"), m_salinitySpin);
    form->addRow(QStringLiteral("酸碱度 pH:"), m_phSpin);
    form->addRow(QStringLiteral("溶解氧 (mg/L):"), m_doSpin);
    form->addRow(QStringLiteral("温度 (°C):"), m_tempSpin);

    auto* applyBtn = new QPushButton(QStringLiteral("应用属性"), box);
    connect(applyBtn, &QPushButton::clicked, this, [this]() {
        pullFromUi();
        emit electrolyteChanged(m_data);
    });

    layout->addWidget(box);

    m_domainGroup = new DomainAssignmentGroup(this);
    layout->addWidget(m_domainGroup);
    connect(m_domainGroup, &DomainAssignmentGroup::domainsChanged, this, [this](const QVector<int>& ids) {
        m_data.assignedDomainIds = ids;
        if (!m_updatingUi)
            emit domainAssignmentChanged(m_data.id, ids);
    });

    layout->addWidget(applyBtn);
    layout->addStretch(1);
    pushToUi();
}

void ElectrolyteMaterialPage::beforeLoad()
{
    pushToUi();
    if (m_domainGroup)
    {
        m_domainGroup->refreshMeshDomains();
        m_domainGroup->highlightAssigned();
        m_domainGroup->startViewportPick();
    }
}

void ElectrolyteMaterialPage::beforeUnload()
{
    pullFromUi();
    if (m_domainGroup)
    {
        m_domainGroup->stopViewportPick();
        m_domainGroup->clearHighlight();
    }
    emit electrolyteChanged(m_data);
}

void ElectrolyteMaterialPage::setElectrolyteData(const ElectrolyteMaterialData& data)
{
    m_data = data;
    pushToUi();
}

void ElectrolyteMaterialPage::refreshDomainAssignments(const QMap<int, QPair<QString, QString>>& ownership)
{
    if (m_domainGroup)
        m_domainGroup->setOwnershipMap(ownership);
}

void ElectrolyteMaterialPage::pushToUi()
{
    m_updatingUi = true;
    m_nameEdit->setText(m_data.name);
    m_densitySpin->setValue(m_data.densityKgM3);
    m_sigmaSpin->setValue(m_data.conductivitySm);
    m_salinitySpin->setValue(m_data.salinityPpt);
    m_phSpin->setValue(m_data.ph);
    m_doSpin->setValue(m_data.dissolvedOxygenMgL);
    m_tempSpin->setValue(m_data.temperatureC);
    if (m_domainGroup)
    {
        m_domainGroup->setMaterialIdentity(m_data.id);
        m_domainGroup->setAssignedDomains(m_data.assignedDomainIds);
    }
    m_updatingUi = false;
}

void ElectrolyteMaterialPage::pullFromUi()
{
    m_data.name = m_nameEdit->text().trimmed();
    m_data.densityKgM3 = m_densitySpin->value();
    m_data.conductivitySm = m_sigmaSpin->value();
    m_data.salinityPpt = m_salinitySpin->value();
    m_data.ph = m_phSpin->value();
    m_data.dissolvedOxygenMgL = m_doSpin->value();
    m_data.temperatureC = m_tempSpin->value();
    if (m_domainGroup)
        m_data.assignedDomainIds = m_domainGroup->assignedDomains();
}

} // namespace Corrosion
