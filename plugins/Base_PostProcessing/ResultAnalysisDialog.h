#pragma once
#include <QDialog>
#include <QStringList>
#include <vtkSmartPointer.h>
#include <atomic>
#include <memory>
class QComboBox;class QDoubleSpinBox;class QLabel;class QPushButton;class QTableWidget;class QThread;
class vtkUnstructuredGrid;class vtkStaticCellLocator;class VisualWidgetService;
class ResultAnalysisDialog final:public QDialog {
public:
    ResultAnalysisDialog(bool comparison,VisualWidgetService* visual,QWidget* parent=nullptr);
    ~ResultAnalysisDialog()override;
    void reject()override;
    void refreshSources();
private:
    void load();void calculate();void exportCsv();void fields();void components();void busy(bool value);void clearData();void marker(const double position[3]);
    void exportReport();
    bool m_comparison;VisualWidgetService* m_visual;QString m_markerId;
    QWidget* m_inputs;QComboBox* m_files[2]{};QComboBox* m_field;QComboBox* m_component;QDoubleSpinBox* m_position[3]{};
    QPushButton* m_load;QPushButton* m_run;QPushButton* m_stop;QPushButton* m_export;QLabel* m_status;QTableWidget* m_table;
    QPushButton* m_exportReport;
    vtkSmartPointer<vtkUnstructuredGrid> m_grids[2];vtkSmartPointer<vtkStaticCellLocator> m_locator;
    QThread* m_thread=nullptr;std::shared_ptr<std::atomic_bool> m_cancel;bool m_closePending=false;bool m_userPosition=false;
};
