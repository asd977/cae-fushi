#pragma once

#include <BasePage.h>
#include <QString>
#include <QThread>
#include "core/MeshWorkerBase.h"
#include "core/MeshSmeshWorkflowState.h"
#include "core/MeshControlSelectionPresentation.h"

class QWidget;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QSpinBox;
class QPushButton;
class QListWidget;
class QLineEdit;

namespace Ui
{
class MeshGlobalMeshingWidget;
}

class MeshGlobalMeshingWidget : public BasePage
{
    Q_OBJECT

public:
    explicit MeshGlobalMeshingWidget(QWidget* parent = nullptr);
    ~MeshGlobalMeshingWidget();

    void beforeLoad() override;
    void beforeUnload() override;
    bool selectBaseEngine(int engine);
    void setMeshTaskIdentity(const QString& kind, const QString& uuid, const QString& displayName);

public slots:
    void generateMesh();
    void requestStopMesh();
    // Generate only the selected base method. The controller calls this after
    // deciding whether scoped Sweep methods need to participate.
    void generateBaseMesh();
    void generateBaseMeshForTetTasks(const QVector<MeshSmeshWorkflowState::TetTask>& tasks,
                                     bool previewOnly);
    void generateBaseMeshForTetIncremental(const QVector<MeshSmeshWorkflowState::TetTask>& tasks);
    bool commitDefaultTetScope();
    void refreshConfigurationSummary();
    void showGeneratedMeshSize(qint64 volumeCells, qint64 surfaceCells);

signals:
    void meshGenerated(const QString& mshPath, const QString& vtkPath, const QString& nasPath);
    void logMessage(const QString& msg);

    /** @brief 开始加载信号 */
    void sigLoadingStart(const QString& tipText);
    /** @brief 结束加载信号 */
    void sigLoadingStop(bool success, const QString& msg);

private slots:
    void onGenerate();
    void onExportAs();
    void onOpenTempDir();
    void onDimChanged(int idx);
    void onBaseMethodChanged(int idx);
    void on_generateButton_clicked();

private:
    void refreshLengthUnitUi();
    void initCombos();
    void initGmshSizingUi();
    void loadGmshSizingSettings();
    void updateGmshSizingUi();
    void initNetgenAdvancedUi();
    void loadNetgenAdvancedSettings();
    void updateNetgenAdvancedUi();
    void refreshAlgoCombo(int dim);
    void refreshBaseMethodCombo(int dim, int preferredBackend = -1, int preferredElemType = -1);
    int selectedBackendCode() const;
    int selectedElementTypeCode() const;
    void updateBackendHint();
    void notifyMeshPlanChanged(const QString& reason = QString());
    void persistBaseSettings();
    void applyDensityPreset();
    void updateSimpleSizingUi();
    void reloadDefaultTetScope();
    bool saveDefaultTetScope();
    void updateDefaultTetScopeUi();
    void switchToCustomPreset();
    Params collectParams() const;

public:
    double baseVolumeSize() const;

private:
    Ui::MeshGlobalMeshingWidget* ui = nullptr;
    QGroupBox* m_densityGroup = nullptr;
    QComboBox* m_densityPreset = nullptr;
    QDoubleSpinBox* m_quickTargetSize = nullptr;
    QComboBox* m_netgenQuickPrecision = nullptr;
    QLabel* m_netgenQuickPrecisionLabel = nullptr;
    QComboBox* m_quickMethod = nullptr;
    QPushButton* m_reduceMeshButton = nullptr;
    QLabel* m_densityHint = nullptr;
    QCheckBox* m_showExpertSettings = nullptr;
    double m_presetBaseSize = 5.0;
    bool m_applyingDensityPreset = false;
    QGroupBox* m_gmshSizingGroup = nullptr;
    QComboBox* m_gmshMinSizeMode = nullptr;
    QComboBox* m_gmshSurfacePrecision = nullptr;
    QLabel* m_gmshPrecisionHint = nullptr;
    QPushButton* m_gmshRecommendedPrecision = nullptr;
    QPushButton* m_gmshLimitInterior = nullptr;
    QGroupBox* m_defaultTetScopeGroup = nullptr;
    QComboBox* m_defaultTetScopeMode = nullptr;
    QListWidget* m_defaultTetScopeList = nullptr;
    QLineEdit* m_defaultTetScopeFilter = nullptr;
    QLabel* m_defaultTetScopeHint = nullptr;
    QLabel* m_meshSizeHint = nullptr;
    QLabel* m_meshSizeResult = nullptr;
    QPushButton* m_domainSettings = nullptr;
    QPushButton* m_faceSettings = nullptr;
    bool m_gmshCustomPrecision = false;
    QComboBox* m_gmshSurfaceAlgorithm = nullptr;
    QLabel* m_gmshSurfaceAlgorithmLabel = nullptr;
    QComboBox* m_gmshExtendFromBoundary = nullptr;
    QLabel* m_gmshExtensionLabel = nullptr;
    QDoubleSpinBox* m_gmshTransitionDistance = nullptr;
    QLabel* m_gmshTransitionLabel = nullptr;
    QCheckBox* m_gmshCurvature = nullptr;
    QSpinBox* m_gmshCurvatureElements = nullptr;
    QLabel* m_gmshCurvatureLabel = nullptr;
    QCheckBox* m_gmshShowAdvanced = nullptr;
    QThread* m_thread = nullptr;
    QPushButton* m_stopButton = nullptr;
    bool m_stopRequested = false;
    bool m_canCancelNativeTet = false;
    QVector<MeshSmeshWorkflowState::TetTask> m_requestedTetTasks;
    bool m_requestedTetPreview = false;
    bool m_requestedTetIncremental = false;
    qint64 m_lastNativeCompleted = -1;
    qint64 m_lastNativeTotal = -1;
    QString m_meshTaskKind;
    QString m_meshTaskUuid;
    QString m_meshTaskName;
    QGroupBox* m_netgenAdvancedGroup = nullptr;
    QGroupBox* m_netgenBasicGroup = nullptr;
    QComboBox* m_netgenMinSizeMode = nullptr;
    QDoubleSpinBox* m_netgenManualMinSize = nullptr;
    QCheckBox* m_netgenShowAdvanced = nullptr;
    bool m_netgenSharedFieldsInAdvanced = false;
    QComboBox* m_netgenFineness = nullptr;
    QCheckBox* m_netgenSurfaceCurvature = nullptr;
    QCheckBox* m_netgenChordalErrorEnabled = nullptr;
    QDoubleSpinBox* m_netgenChordalError = nullptr;
    QPushButton* m_netgenRecommendedPrecision = nullptr;
    QLabel* m_netgenPrecisionHint = nullptr;
    QCheckBox* m_netgenOptimize = nullptr;
    QDoubleSpinBox* m_netgenGrowthRate = nullptr;
    QDoubleSpinBox* m_netgenSegPerEdge = nullptr;
    QDoubleSpinBox* m_netgenSegPerRadius = nullptr;
    QLabel* m_netgenCustomHint = nullptr;
    QLabel* m_configurationSummary = nullptr;
    QLabel* m_lengthUnitHint = nullptr;
    bool m_initializingUi = true;
    MeshControlSelectionPresentation m_selectionPresentation;
};
