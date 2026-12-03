#pragma once

#include <BasePage.h>
#include <corrosion/CorrosionTypes.h>

class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QRadioButton;
class QTableWidget;

namespace Corrosion
{

class CorrosionPhysicsPage : public BasePage
{
    Q_OBJECT
public:
    explicit CorrosionPhysicsPage(QWidget* parent = nullptr);

    void beforeLoad() override;
    void beforeUnload() override;

    void setConfig(const EnvironmentConfig& env, const QVector<ElectrolyteDomainAssignment>& domains);
    EnvironmentConfig environmentConfig() const { return m_env; }
    QVector<ElectrolyteDomainAssignment> electrolyteDomains() const { return m_domains; }
    void refreshMeshAndMaterials();

signals:
    void physicsChanged();
    void envCurvePreviewRequested(const QString& title, const QString& unitLabel, const Corrosion::TimeSeriesCurve& curve);
    void statusLogged(const QString& text, bool isWarning);

private slots:
    void onModeOrInputChanged();
    void onImportSeriesClicked();
    void onLoadSample365Clicked();
    void onDrawSeriesClicked();
    void onClearSeriesClicked();
    void onSeriesFieldChanged();
    void onSeriesMetadataChanged();
    void onDomainSelectionChanged();
    void onApplyClicked();

private:
    void pushToUi();
    void pullFromUi();
    void refreshDomainTable();
    void updateSeriesControls();
    void setStatus(const QString& text, const QString& kind = QString());

    struct TableDomainRow
    {
        int physId = -1;
        QString name;
        bool isMetal = false;
        QString metalName;
        int elecIndex = -1;
    };

    EnvironmentConfig m_env;
    QVector<ElectrolyteDomainAssignment> m_domains;
    QVector<TableDomainRow> m_tableRows;
    bool m_updatingUi = false;

    QComboBox* m_envTypeCombo = nullptr;
    QRadioButton* m_constRadio = nullptr;
    QRadioButton* m_seriesRadio = nullptr;

    QGroupBox* m_immersionBox = nullptr;
    QDoubleSpinBox* m_condSpin = nullptr;
    QDoubleSpinBox* m_doSpin = nullptr;
    QDoubleSpinBox* m_salinitySpin = nullptr;
    QDoubleSpinBox* m_immPhSpin = nullptr;
    QDoubleSpinBox* m_immTempSpin = nullptr;

    QGroupBox* m_atmBox = nullptr;
    QDoubleSpinBox* m_pressSpin = nullptr;
    QDoubleSpinBox* m_atmTempSpin = nullptr;
    QDoubleSpinBox* m_humiditySpin = nullptr;
    QDoubleSpinBox* m_atmPhSpin = nullptr;
    QDoubleSpinBox* m_saltFallSpin = nullptr;

    QGroupBox* m_seriesBox = nullptr;
    QComboBox* m_seriesFieldCombo = nullptr;
    QLabel* m_valueUnitLabel = nullptr;
    QComboBox* m_timeUnitCombo = nullptr;
    QComboBox* m_interpCombo = nullptr;
    QPushButton* m_drawSeriesBtn = nullptr;
    QPushButton* m_clearSeriesBtn = nullptr;
    QLabel* m_seriesInfoLabel = nullptr;

    QTableWidget* m_domainTable = nullptr;
    QLabel* m_statusLabel = nullptr;
};

} // namespace Corrosion
