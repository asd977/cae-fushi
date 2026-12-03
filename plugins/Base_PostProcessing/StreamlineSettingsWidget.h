#pragma once
#include <BasePage.h>
#include <vtkSmartPointer.h>
#include <QDateTime>
#include <array>
#include <atomic>
#include <memory>

class VisualWidgetService;
class QComboBox;
class QFormLayout;
class QDoubleSpinBox;
class QSpinBox;
class QPushButton;
class QLabel;
class QThread;
class vtkUnstructuredGrid;
class vtkPolyData;

class StreamlineSettingsWidget final : public BasePage {
public:
    explicit StreamlineSettingsWidget(VisualWidgetService* service);
    ~StreamlineSettingsWidget() override;
    void beforeLoad() override;
    void beforeUnload() override;
    QJsonObject saveJson() override;
    void loadJson(const QJsonObject& state) override;

private:
    void refreshResultGroups();
    void onAnalysisChanged();
    void onStageChanged();
    void onTimeChanged();
    void onStepChanged();
    void loadData();
    void generate();
    void display();
    void busy(bool enabled);
    void updateSeedInputs();
    void updateComponentRowsVisibility();
    QString currentFilePath() const;

    VisualWidgetService* m_service;
    QComboBox* m_analysisCombo;
    QComboBox* m_stageCombo;
    QComboBox* m_timeCombo;
    QComboBox* m_stepCombo;
    QComboBox* m_vector;
    std::array<QComboBox*, 3> m_components;
    QComboBox* m_seedMode;
    QComboBox* m_direction;
    std::array<std::array<QDoubleSpinBox*, 3>, 3> m_positions;
    QSpinBox* m_count;
    QSpinBox* m_steps;
    QDoubleSpinBox* m_length;
    QDoubleSpinBox* m_width;
    QWidget* m_editor;
    QFormLayout* m_seedForm = nullptr;
    QFormLayout* m_parameterForm = nullptr;
    std::array<QWidget*, 3> m_positionRows{};
    QPushButton* m_generate;
    QPushButton* m_stop;
    QLabel* m_status;
    QThread* m_thread = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancel;
    vtkSmartPointer<vtkUnstructuredGrid> m_grid;
    vtkSmartPointer<vtkPolyData> m_lines;
    QString m_loadedFile;
    qint64 m_loadedFileSize = -1;
    QDateTime m_loadedFileModified;
    QString m_preferredAnalysis;
    QString m_preferredResultDir;
    QString m_preferredTimeKey;
    QString m_preferredFile;
    QString m_preferredVector;
    QStringList m_preferredComponents;
    bool m_active = false;
    bool m_updatingControls = false;
    bool m_savedCoordinates = false;
    bool m_coordinatesInitialized = false;
    bool m_regenerateOnLoad = false;
};
