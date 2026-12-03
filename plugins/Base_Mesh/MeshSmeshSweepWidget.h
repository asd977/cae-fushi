#pragma once

#include <BasePage.h>
#include <QEvent>
#include <QThread>
#include <QVector>

#include "core/MeshSmeshWorkflowState.h"
#include "core/MeshControlSelectionPresentation.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;

class MeshSmeshSweepWidget : public BasePage
{
    Q_OBJECT
public:
    explicit MeshSmeshSweepWidget(QWidget* parent = nullptr);
    ~MeshSmeshSweepWidget() override;

    void beforeLoad() override;
    void beforeUnload() override;
    void setMeshPlanIdentity(const QString& uuid, const QString& displayName);
    void setBaseVolumeSize(double size);

public slots:
    void generateMesh();
    void quickCheckCurrentRegion();
    void quickCheckBoundaryLayer();

signals:
    void logMessage(const QString& msg);
    void sigLoadingStart(const QString& tipText);
    void sigLoadingStop(bool success, const QString& msg);

protected:
    bool event(QEvent* ev) override;

private:
    enum PickMode { PickNone = 0, PickObject, PickSource, PickTarget };

    QObject* geometryBridge() const;
    void loadState();
    void saveState();
    void savePlanSettings(const QString& reason);
    void refreshMode();
    void refreshTable();
    void applyTaskToEditors(int row);
    MeshSmeshWorkflowState::SweepTask currentTask() const;
    bool validateTask(const MeshSmeshWorkflowState::SweepTask& task, QString* error = nullptr) const;
    QVariantList planes() const;
    bool hasPartition() const;
    void beginObjectPick();
    void beginFacePick(bool source);
    void stopPick();
    void refreshPickDisplay();
    void showCurrentPartitionSelection();
    void autoAnalyze();
    void addOrUpdateTask();
    void batchAddCadVolumes();
    void syncAllPartitionRegions();
    void removeTask();
    void clearTasks();
    void generate(bool localDiagnostic = false, const QVector<MeshSmeshWorkflowState::SweepTask>& forcedTasks = {});

private:
    QComboBox* m_objectMode = nullptr;
    QSpinBox* m_objectId = nullptr;
    QSpinBox* m_sourceFace = nullptr;
    QSpinBox* m_targetFace = nullptr;
    QSpinBox* m_layers = nullptr;
    QDoubleSpinBox* m_sourceSize = nullptr;
    QCheckBox* m_quadSource = nullptr;
    QComboBox* m_strategy = nullptr;
    QLabel* m_ownerLabel = nullptr;
    QLabel* m_hint = nullptr;
    QLabel* m_objectDisplay = nullptr;
    QLabel* m_sourceFaceDisplay = nullptr;
    QLabel* m_targetFaceDisplay = nullptr;
    QPushButton* m_objectPickButton = nullptr;
    QPushButton* m_sourcePickButton = nullptr;
    QPushButton* m_targetPickButton = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_batchAddCad = nullptr;
    QPushButton* m_syncRegions = nullptr;
    QPushButton* m_partitionButton = nullptr;
    QPushButton* m_quickCheckButton = nullptr;
    double m_baseVolumeSize = 5.0;
    QVector<MeshSmeshWorkflowState::SweepTask> m_tasks;
    PickMode m_pickMode = PickNone;
    QThread* m_thread = nullptr;
    QString m_planUuid;
    QString m_planName;
    MeshControlSelectionPresentation m_selectionPresentation;
};
