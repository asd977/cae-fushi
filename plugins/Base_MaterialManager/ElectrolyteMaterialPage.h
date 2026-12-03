#pragma once

#include <BasePage.h>
#include <corrosion/CorrosionTypes.h>
#include <QMap>
#include <QPair>

class QDoubleSpinBox;
class QLineEdit;

namespace Corrosion
{
class DomainAssignmentGroup;

class ElectrolyteMaterialPage : public BasePage
{
    Q_OBJECT
public:
    explicit ElectrolyteMaterialPage(const ElectrolyteMaterialData& initial, QWidget* parent = nullptr);

    void beforeLoad() override;
    void beforeUnload() override;

    void setElectrolyteData(const ElectrolyteMaterialData& data);
    ElectrolyteMaterialData electrolyteData() const { return m_data; }
    void refreshDomainAssignments(const QMap<int, QPair<QString, QString>>& ownership);

signals:
    void electrolyteChanged(const Corrosion::ElectrolyteMaterialData& updated);
    void domainAssignmentChanged(const QString& materialId, const QVector<int>& domainIds);

private:
    void pushToUi();
    void pullFromUi();

    ElectrolyteMaterialData m_data;
    bool m_updatingUi = false;
    DomainAssignmentGroup* m_domainGroup = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    QDoubleSpinBox* m_densitySpin = nullptr;
    QDoubleSpinBox* m_sigmaSpin = nullptr;
    QDoubleSpinBox* m_salinitySpin = nullptr;
    QDoubleSpinBox* m_phSpin = nullptr;
    QDoubleSpinBox* m_doSpin = nullptr;
    QDoubleSpinBox* m_tempSpin = nullptr;
};

} // namespace Corrosion
