#pragma once

#include "CorrosionBoundaryNodeTypes.h"
#include <BasePage.h>
#include <QMap>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace Corrosion
{

class CorrosionBoundaryNodePage : public BasePage
{
    Q_OBJECT
public:
    explicit CorrosionBoundaryNodePage(const BoundaryNodeData& initial, QWidget* parent = nullptr);

    void beforeLoad() override;
    void beforeUnload() override;

    void setNodeData(const BoundaryNodeData& data);
    const BoundaryNodeData& nodeData() const { return m_data; }

    // Used by PhysicalField to label faces claimed by other nodes
    void setOwnershipMap(const QMap<int, QPair<QString, QString>>& tagOwners);
    void refreshMeshAndMaterials();

signals:
    void applyRequested(const Corrosion::BoundaryNodeData& updated);
    void statusLogged(const QString& text, bool isWarning);

private slots:
    void onApplyClicked();
    void onKineticModelChanged();
    void onCurveMaterialChanged();
    void onFillFromMaterialClicked();
    void onAddUnassignedClicked();
    void onAddCandidateFaceClicked();
    void onRemoveSelectedFaceClicked();
    void onClearFacesClicked();
    void onHighlightSelectedClicked();
    void onViewportPickToggled(bool checked);
    void onViewportFacePicked(int physId);

private:
    void buildUi();
    void pushToUi();
    void pullFromUi();
    void refreshFaceList();
    void syncFaceSelectionUi();
    void startViewportPick();
    void stopViewportPick();
    void refreshMaterialCombos();
    void updateElectrodeSubVisibility();
    bool resolveInheritedMetal(MetalMaterialData& outMetal, int* outDomainId = nullptr) const;
    void applyInheritedDomainMaterial();
    void setStatus(const QString& text, const QString& kind = QString());

    BoundaryNodeData m_data;
    QMap<int, QPair<QString, QString>> m_tagOwners; // physId -> (nodeId, nodeName)
    bool m_updatingUi = false;

    QLineEdit* m_nameEdit = nullptr;
    QLabel* m_typeBadge = nullptr;

    // Face assignment (3D click-to-pick + candidate add + selected list)
    QPushButton* m_pick3dBtn = nullptr;
    QCheckBox* m_xrayInterfaceBtn = nullptr;
    QComboBox* m_candidateFaceCombo = nullptr;
    QListWidget* m_faceList = nullptr;
    QLineEdit* m_manualTagsEdit = nullptr;

    // ElectrodeSurface controls
    QGroupBox* m_electrodeBox = nullptr;
    QCheckBox* m_inheritDomainCheck = nullptr;
    QLabel* m_inheritInfoLabel = nullptr;
    QComboBox* m_kineticCombo = nullptr;
    QDoubleSpinBox* m_phiMetalSpin = nullptr;

    QWidget* m_fillRow = nullptr;
    QComboBox* m_fillMetalCombo = nullptr;

    QWidget* m_curvePanel = nullptr;
    QComboBox* m_curveMaterialCombo = nullptr;
    QLabel* m_curveHintLabel = nullptr;

    QGroupBox* m_tafelBox = nullptr;
    QDoubleSpinBox* m_tafelEeqSpin = nullptr;
    QCheckBox* m_useAnodicCheck = nullptr;
    QDoubleSpinBox* m_i0ASpin = nullptr;
    QDoubleSpinBox* m_betaASpin = nullptr;
    QCheckBox* m_useCathodicCheck = nullptr;
    QDoubleSpinBox* m_i0CSpin = nullptr;
    QDoubleSpinBox* m_betaCSpin = nullptr;

    QGroupBox* m_bvBox = nullptr;
    QDoubleSpinBox* m_bvEeqSpin = nullptr;
    QDoubleSpinBox* m_i0BvSpin = nullptr;
    QDoubleSpinBox* m_alphaASpin = nullptr;
    QDoubleSpinBox* m_alphaCSpin = nullptr;
    QDoubleSpinBox* m_tempKSpin = nullptr;

    QGroupBox* m_faradayBox = nullptr;
    QDoubleSpinBox* m_molarSpin = nullptr;
    QDoubleSpinBox* m_densitySpin = nullptr;
    QDoubleSpinBox* m_electronsSpin = nullptr;

    // FixedPotential controls
    QGroupBox* m_fixedPotBox = nullptr;
    QDoubleSpinBox* m_fixedPotSpin = nullptr;
    QComboBox* m_refCombo = nullptr;

    // ImpressedCurrent controls
    QGroupBox* m_iccpBox = nullptr;
    QComboBox* m_iccpModeCombo = nullptr;
    QComboBox* m_iccpUnitCombo = nullptr;
    QDoubleSpinBox* m_iccpValSpin = nullptr;

    // Ground / Insulation info
    QGroupBox* m_infoBox = nullptr;
    QLabel* m_infoLabel = nullptr;

    QPushButton* m_applyBtn = nullptr;
    QLabel* m_statusLabel = nullptr;
};

} // namespace Corrosion
