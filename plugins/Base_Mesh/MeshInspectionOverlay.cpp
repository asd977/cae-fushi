#include "MeshInspectionOverlay.h"
#include <ServiceRegistry.h>
#include <services/VisualWidgetService.h>
#include <vtkActor.h>
#include <vtkAppendPolyData.h>
#include <vtkCellArray.h>
#include <vtkDataSetSurfaceFilter.h>
#include <vtkExtractCells.h>
#include <vtkIdList.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkUnstructuredGrid.h>

void MeshInspectionOverlay::clear()
{
    auto* vis=ServiceRegistry::instance().getService<VisualWidgetService>();
    if(!vis) { m_visibility.clear(); return; }
    vis->removeProp(m_id, false);
    for(auto it=m_visibility.cbegin();it!=m_visibility.cend();++it)
        if(vis->getProp(it.key())) vis->setVisible(it.key(),it.value(),false);
    m_visibility.clear();
    vis->render();
}
bool MeshInspectionOverlay::show(vtkUnstructuredGrid* grid, const std::vector<std::size_t>& cells,
    const std::vector<std::size_t>& points, bool isolate)
{
    clear();
    auto* vis=ServiceRegistry::instance().getService<VisualWidgetService>();
    if(!grid || !vis || (cells.empty() && points.empty())) return false;
    auto merged=vtkSmartPointer<vtkAppendPolyData>::New();
    auto ids=vtkSmartPointer<vtkIdList>::New();
    for(auto id:cells) if(id<std::size_t(grid->GetNumberOfCells())) ids->InsertNextId(vtkIdType(id));
    if(ids->GetNumberOfIds()) {
        auto extract=vtkSmartPointer<vtkExtractCells>::New();
        extract->SetInputData(grid); extract->SetCellList(ids);
        auto surface=vtkSmartPointer<vtkDataSetSurfaceFilter>::New();
        surface->SetInputConnection(extract->GetOutputPort()); surface->Update();
        merged->AddInputData(surface->GetOutput());
    }
    if(!points.empty()) {
        auto poly=vtkSmartPointer<vtkPolyData>::New();
        auto positions=vtkSmartPointer<vtkPoints>::New();
        auto vertices=vtkSmartPointer<vtkCellArray>::New();
        for(auto id:points) if(id<std::size_t(grid->GetNumberOfPoints())) {
            const vtkIdType index=positions->InsertNextPoint(grid->GetPoint(vtkIdType(id)));
            vertices->InsertNextCell(1,&index);
        }
        poly->SetPoints(positions); poly->SetVerts(vertices); merged->AddInputData(poly);
    }
    merged->Update();
    if(!merged->GetOutput()->GetNumberOfPoints()) return false;
    auto mapper=vtkSmartPointer<vtkPolyDataMapper>::New(); mapper->SetInputData(merged->GetOutput()); mapper->ScalarVisibilityOff();
    auto actor=vtkSmartPointer<vtkActor>::New(); actor->SetMapper(mapper); actor->PickableOff();
    actor->GetProperty()->SetColor(1.0,0.25,0.03); actor->GetProperty()->EdgeVisibilityOn();
    actor->GetProperty()->SetLineWidth(2); actor->GetProperty()->SetPointSize(9);
    if(isolate) for(const auto& id:vis->allIds()) if(id.startsWith("mesh.") && id!=m_id) {
        auto* prop=vis->getProp(id); if(!prop)continue;
        m_visibility.insert(id,prop->GetVisibility()!=0); vis->setVisible(id,false,false);
    }
    vis->addProp(m_id,actor,"MeshInspection",m_id,false,false);
    // Selecting a node or cell changes its highlight only, never the user's view.
    vis->showVisualizationView(); vis->render(); return true;
}
