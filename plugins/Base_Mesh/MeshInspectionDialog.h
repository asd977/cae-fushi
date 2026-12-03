#pragma once
#include "MeshInspectionOverlay.h"
#include <QDialog>
#include <vtkSmartPointer.h>
class QComboBox;
class QLineEdit;
class QCheckBox;
class QTableWidget;
class QLabel;
class vtkCallbackCommand;
class vtkRenderWindowInteractor;
class vtkUnstructuredGrid;
class vtkStaticPointLocator;
class vtkStaticCellLocator;
class MeshInspectionDialog final : public QDialog {
public:
    explicit MeshInspectionDialog(QWidget* parent=nullptr);
    ~MeshInspectionDialog() override;
private:
    void query();
    void pick();
    QComboBox* m_kind;
    QLineEdit* m_id;
    QCheckBox* m_pick;
    QTableWidget* m_table;
    QLabel* m_status;
    vtkSmartPointer<vtkCallbackCommand> m_callback;
    vtkSmartPointer<vtkRenderWindowInteractor> m_interactor;
    unsigned long m_observer=0;
    vtkSmartPointer<vtkUnstructuredGrid> m_locatorGrid;
    vtkSmartPointer<vtkStaticPointLocator> m_pointLocator;
    vtkSmartPointer<vtkStaticCellLocator> m_cellLocator;
    unsigned long long m_locatorMTime=0;
    MeshInspectionOverlay m_overlay{QStringLiteral("mesh.inspection.selection")};
};
