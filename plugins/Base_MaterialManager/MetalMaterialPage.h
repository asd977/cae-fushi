#pragma once

#include "PolarizationAnalyzer.h"
#include <BasePage.h>
#include <corrosion/CorrosionTypes.h>

#include <QMap>
#include <QPair>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimer;
class QWidget;

namespace Corrosion
{
class DomainAssignmentGroup;

class MetalMaterialPage : public BasePage
{
    Q_OBJECT
public:
    explicit MetalMaterialPage(const MetalMaterialData& initial, QWidget* parent = nullptr);

    void beforeLoad() override;
    void beforeUnload() override;

    void setMaterialData(const MetalMaterialData& data);
    MetalMaterialData materialData() const;
    void refreshDomainAssignments(const QMap<int, QPair<QString, QString>>& ownership);

    // Catalog preview mode (readonly builtin item with "确认选择" / "复制为自定义")
    void setCatalogPreviewMode(bool catalogPreview, bool alreadyInProject);

signals:
    void materialChanged(const Corrosion::MetalMaterialData& updated);
    void domainAssignmentChanged(const QString& materialId, const QVector<int>& domainIds);
    void polarizationPreviewRequested(const Corrosion::MetalMaterialData& data);
    void addToProjectRequested(const QString& catalogId);
    void cloneAsCustomRequested(const Corrosion::MetalMaterialData& sourceData);

private slots:
    void onImportCurveClicked();
    void onApplyImportedSeriesClicked();
    void onAnalyzeClicked();
    void onAddRowClicked();
    void onRemoveRowClicked();
    void onMoveRowUpClicked();
    void onMoveRowDownClicked();
    void onCurveCellChanged(int row, int col);
    void onKineticModeChanged(int index);
    void onExportMaterialJsonClicked();
    void onImportMaterialJsonClicked();
    void onUnitConvertClicked();

private:
    void pullFromUi();
    void pushToUi();
    void refreshCurveTable();
    void refreshAnalysisTable();
    void setStatus(const QString& text, const QString& kind = QString());
    void scheduleDebouncedFit();

    MetalMaterialData m_data;
    QVector<ParsedCurveEntry> m_lastImportedCurves;
    bool m_updatingUi = false;
    bool m_catalogPreview = false;
    bool m_alreadyInProject = false;

    QLabel* m_titleLabel = nullptr;
    QLabel* m_sourceNoteLabel = nullptr;

    QGroupBox* m_basicBox = nullptr;
    DomainAssignmentGroup* m_domainGroup = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    QLineEdit* m_categoryEdit = nullptr;
    QDoubleSpinBox* m_sigmaSpin = nullptr;
    QDoubleSpinBox* m_densitySpin = nullptr;
    QDoubleSpinBox* m_molarSpin = nullptr;
    QDoubleSpinBox* m_electronsSpin = nullptr;
    QLabel* m_eqWeightLabel = nullptr;

    QGroupBox* m_kinBox = nullptr;
    QComboBox* m_kineticCombo = nullptr;
    QDoubleSpinBox* m_eeqSpin = nullptr;
    QDoubleSpinBox* m_i0Spin = nullptr;
    QDoubleSpinBox* m_betaASpin = nullptr;
    QDoubleSpinBox* m_betaCSpin = nullptr;
    QDoubleSpinBox* m_alphaASpin = nullptr;
    QDoubleSpinBox* m_alphaCSpin = nullptr;

    // Polarization curve unit & import drawer
    QWidget* m_tableToolbarWidget = nullptr;
    QPushButton* m_moveUpBtn = nullptr;
    QPushButton* m_moveDownBtn = nullptr;
    QPushButton* m_addPointBtn = nullptr;
    QPushButton* m_removePointBtn = nullptr;
    QPushButton* m_openImportBtn = nullptr;
    QPushButton* m_analyzeBtn = nullptr;
    QPushButton* m_exportJsonBtn = nullptr;

    QWidget* m_importDrawer = nullptr;
    QComboBox* m_orderCombo = nullptr;
    QDoubleSpinBox* m_areaSpin = nullptr;
    QComboBox* m_importedSeriesCombo = nullptr;
    QPushButton* m_replaceSeriesBtn = nullptr;

    QComboBox* m_potUnitCombo = nullptr;
    QComboBox* m_currUnitCombo = nullptr;
    QDoubleSpinBox* m_entryAreaSpin = nullptr;
    QWidget* m_entryAreaRow = nullptr;

    QSpinBox* m_maxPointsSpin = nullptr;
    QDoubleSpinBox* m_etaCSpin = nullptr;
    QDoubleSpinBox* m_lcSpin = nullptr;
    QDoubleSpinBox* m_etaASpin = nullptr;
    QDoubleSpinBox* m_laSpin = nullptr;

    QTableWidget* m_curveTable = nullptr;
    QTableWidget* m_resultTable = nullptr;
    QLabel* m_statusLabel = nullptr;

    // Catalog action footer vs preview footer
    QWidget* m_catalogFooter = nullptr;
    QPushButton* m_confirmAddBtn = nullptr;
    QPushButton* m_cloneCustomBtn = nullptr;
    QPushButton* m_openChartBtn = nullptr;

    QTimer* m_fitTimer = nullptr;
};

} // namespace Corrosion
