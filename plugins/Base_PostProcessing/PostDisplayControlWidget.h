#pragma once

#include <QWidget>
#include <QString>
#include <vtkSmartPointer.h>

class VisualWidgetService;
class vtkCallbackCommand;
class vtkObject;
class QCheckBox;
class QComboBox;
class QSpinBox;
class QLabel;
class QPushButton;
class QListWidget;
class QGroupBox;

namespace Ui
{
class PostDisplayControlWidget;
}

class PostDisplayControlWidget : public QWidget
{
    Q_OBJECT

  public:
    explicit PostDisplayControlWidget(VisualWidgetService* visualService,
                                      QWidget* parent = nullptr);
    ~PostDisplayControlWidget() override;
    void showEvent(QShowEvent* event) override;

    void syncFromState();
    void refreshOptimizationProfiles();
    QWidget* optimizationControls() const { return m_optimizationControls; }

  private:
    QWidget* m_optimizationControls = nullptr;
    void syncRangeControls();
    void rebuildMeshFilterLists();
    void commitMeshFilter(QListWidget* list, const QString& dimension);
    void refreshOptimizationTasks();
    void refreshOptimizationEvaluations();
    void syncOptimizationLoadState();
    void applyScalarBarAppearance(bool renderNow = true);
    void notifyRefresh(const QString& reason);
    void installScalarBarDragInteraction();
    void removeScalarBarDragInteraction();
    bool handleScalarBarDragEvent(unsigned long eventId);
    static void scalarBarDragCallback(vtkObject* caller, unsigned long eventId,
                                      void* clientData, void* callData);

  private:
    Ui::PostDisplayControlWidget* ui{nullptr};
    VisualWidgetService* m_visualService{nullptr};
    bool m_syncing{false};
    vtkSmartPointer<vtkCallbackCommand> m_scalarBarDragCallback;
    unsigned long m_middlePressObserverId{0};
    unsigned long m_mouseMoveObserverId{0};
    unsigned long m_middleReleaseObserverId{0};
    bool m_draggingScalarBar{false};
    double m_dragOffsetX{0.0};
    double m_dragOffsetY{0.0};

    QSpinBox* m_gridLineStrengthSpinBox{nullptr};
    QWidget* m_filterPanel{nullptr};
    QGroupBox* m_materialFilterGroup{nullptr};
    QGroupBox* m_layerFilterGroup{nullptr};
    QListWidget* m_materialFilterList{nullptr};
    QListWidget* m_layerFilterList{nullptr};
    QCheckBox* m_reverseColorsCheckBox{nullptr};
    QComboBox* m_contourModeComboBox{nullptr};
    QComboBox* m_optimizationProfiles{nullptr};
    QComboBox* m_optimizationTasks{nullptr};
    QComboBox* m_optimizationEvaluations{nullptr};
    QComboBox* m_optimizationField{nullptr};
    QLabel* m_optimizationStatus{nullptr};
    QPushButton* m_optimizationLoad{nullptr};
    QString m_optimizationProject;

};
