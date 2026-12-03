#include "MeshInspectionDialog.h"
#include <ServiceRegistry.h>
#include <services/MeshModuleControllerService.h>
#include <services/VisualWidgetService.h>
#include <QCheckBox>
#include <QComboBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <vtkActor.h>
#include <vtkCallbackCommand.h>
#include <vtkCell.h>
#include <vtkCellType.h>
#include <vtkCellData.h>
#include <vtkCellPicker.h>
#include <vtkCommand.h>
#include <vtkDataArray.h>
#include <vtkDataSet.h>
#include <vtkFieldData.h>
#include <vtkMapper.h>
#include <vtkPointData.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkStaticCellLocator.h>
#include <vtkStaticPointLocator.h>
#include <vtkUnstructuredGrid.h>

namespace {
QString cellTypeName(int type)
{
    switch(type) {
    case VTK_VERTEX: return QStringLiteral("顶点");
    case VTK_LINE: return QStringLiteral("线段");
    case VTK_TRIANGLE: return QStringLiteral("三角形");
    case VTK_QUAD: return QStringLiteral("四边形");
    case VTK_POLYGON: return QStringLiteral("多边形");
    case VTK_TETRA: return QStringLiteral("四面体");
    case VTK_HEXAHEDRON: return QStringLiteral("六面体");
    case VTK_WEDGE: return QStringLiteral("三棱柱");
    case VTK_PYRAMID: return QStringLiteral("金字塔");
    case VTK_POLYHEDRON: return QStringLiteral("多面体");
    case VTK_QUADRATIC_EDGE: return QStringLiteral("二次线段");
    case VTK_QUADRATIC_TRIANGLE: return QStringLiteral("二次三角形");
    case VTK_QUADRATIC_QUAD: return QStringLiteral("二次四边形");
    case VTK_BIQUADRATIC_QUAD: return QStringLiteral("双二次四边形");
    case VTK_QUADRATIC_TETRA: return QStringLiteral("二次四面体");
    case VTK_QUADRATIC_HEXAHEDRON: return QStringLiteral("二次六面体");
    case VTK_TRIQUADRATIC_HEXAHEDRON: return QStringLiteral("二次六面体（27 节点）");
    case VTK_QUADRATIC_WEDGE: return QStringLiteral("二次三棱柱");
    case VTK_BIQUADRATIC_QUADRATIC_WEDGE: return QStringLiteral("双二次三棱柱");
    case VTK_QUADRATIC_PYRAMID: return QStringLiteral("二次金字塔");
    default: return QStringLiteral("单元类型 %1").arg(type);
    }
}
vtkSmartPointer<vtkUnstructuredGrid> currentMesh() {
    auto* mesh=ServiceRegistry::instance().getService<MeshModuleControllerService>();
    return mesh?mesh->getVtkUnstructuredGrid():nullptr;
} }
MeshInspectionDialog::MeshInspectionDialog(QWidget* parent):QDialog(parent)
{
    setWindowTitle(QStringLiteral("网格节点与单元查询")); resize(530,500);
    auto* layout=new QVBoxLayout(this); auto* row=new QHBoxLayout;
    m_kind=new QComboBox(this); m_kind->addItems({QStringLiteral("节点"),QStringLiteral("单元")});
    m_id=new QLineEdit(this); m_id->setPlaceholderText(QStringLiteral("VTK 编号，从 0 开始"));
    auto* find=new QPushButton(QStringLiteral("查询并定位"),this);
    row->addWidget(m_kind);row->addWidget(m_id,1);row->addWidget(find);layout->addLayout(row);
    m_pick=new QCheckBox(QStringLiteral("在视图中点选网格"),this);layout->addWidget(m_pick);
    m_table=new QTableWidget(0,2,this);m_table->setHorizontalHeaderLabels({QStringLiteral("属性"),QStringLiteral("值")});
    m_table->horizontalHeader()->setStretchLastSection(true);m_table->setColumnWidth(0,140);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);layout->addWidget(m_table,1);
    m_status=new QLabel(this);m_status->setWordWrap(true);layout->addWidget(m_status);
    connect(find,&QPushButton::clicked,this,[this]{query();});
    connect(m_id,&QLineEdit::returnPressed,this,[this]{query();});
    connect(m_kind,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{m_overlay.clear();});
    auto* vis=ServiceRegistry::instance().getService<VisualWidgetService>();
    if(vis && vis->interactor()) {
        m_interactor=vis->interactor();m_callback=vtkSmartPointer<vtkCallbackCommand>::New();m_callback->SetClientData(this);
        m_callback->SetCallback([](vtkObject*,unsigned long,void* data,void*){
            auto* self=static_cast<MeshInspectionDialog*>(data);
            self->m_callback->SetAbortFlag(0);
            if(self->isVisible() && self->m_pick->isChecked()) {
                self->pick();
                self->m_callback->SetAbortFlag(1); // Do not also start a camera gesture.
            }
        });
        m_observer=m_interactor->AddObserver(vtkCommand::LeftButtonPressEvent,m_callback,0.7);
    } else m_pick->setEnabled(false);
}
MeshInspectionDialog::~MeshInspectionDialog(){if(m_interactor && m_observer)m_interactor->RemoveObserver(m_observer);}
void MeshInspectionDialog::query()
{
    auto grid=currentMesh();bool ok=false;const qlonglong id=m_id->text().trimmed().toLongLong(&ok);
    m_table->setRowCount(0);
    if(!grid || !ok || id<0 || id>=(m_kind->currentIndex()==0?grid->GetNumberOfPoints():grid->GetNumberOfCells())) {
        m_status->setText(QStringLiteral("编号无效或当前没有网格。"));m_overlay.clear();return;
    }
    auto add=[this](const QString& label,const QString& value){int row=m_table->rowCount();m_table->insertRow(row);m_table->setItem(row,0,new QTableWidgetItem(label));m_table->setItem(row,1,new QTableWidgetItem(value));};
    add(QStringLiteral("VTK 编号"),QString::number(id));vtkFieldData* attributes=nullptr;
    if(m_kind->currentIndex()==0) {
        double p[3];grid->GetPoint(id,p);add(QStringLiteral("坐标（m）"),QStringLiteral("%1, %2, %3").arg(p[0],0,'g',15).arg(p[1],0,'g',15).arg(p[2],0,'g',15));
        attributes=grid->GetPointData();m_overlay.show(grid,{}, {std::size_t(id)});
    } else {
        auto* cell=grid->GetCell(id);add(QStringLiteral("单元类型"),cellTypeName(cell->GetCellType()));
        add(QStringLiteral("拓扑维数"),QString::number(cell->GetCellDimension()));
        QStringList nodes;for(vtkIdType j=0;j<cell->GetNumberOfPoints();++j)nodes<<QString::number(cell->GetPointId(j));
        add(QStringLiteral("连接节点编号"),nodes.join(QStringLiteral(", ")));attributes=grid->GetCellData();m_overlay.show(grid,{std::size_t(id)});
    }
    if(attributes)for(int a=0;a<attributes->GetNumberOfArrays();++a) {
        auto* array=attributes->GetArray(a);if(!array || id>=array->GetNumberOfTuples())continue;
        QStringList values;for(int c=0;c<array->GetNumberOfComponents();++c)values<<QString::number(array->GetComponent(id,c),'g',15);
        add(array->GetName()?QString::fromUtf8(array->GetName()):QStringLiteral("属性数组"),values.join(QStringLiteral(", ")));
    }
    m_status->setText(QStringLiteral("网格共 %1 个节点、%2 个单元。").arg(grid->GetNumberOfPoints()).arg(grid->GetNumberOfCells()));
}
void MeshInspectionDialog::pick()
{
    auto grid=currentMesh();auto* vis=ServiceRegistry::instance().getService<VisualWidgetService>();if(!grid || !vis || !vis->renderer())return;
    auto picker=vtkSmartPointer<vtkCellPicker>::New();picker->PickFromListOn();picker->SetTolerance(0.0005);
    for(const auto& id:vis->allIds())if(id.startsWith("mesh.") && !id.startsWith("mesh.inspection"))
        if(auto* actor=vtkActor::SafeDownCast(vis->getProp(id)))if(actor->GetVisibility() && actor->GetPickable())picker->AddPickList(actor);
    int* mouse=m_interactor->GetEventPosition();if(!picker->Pick(mouse[0],mouse[1],0,vis->renderer()))return;
    auto* data=picker->GetDataSet();double pos[3];picker->GetPickPosition(pos);vtkIdType id=-1;
    if(m_locatorGrid!=grid || m_locatorMTime!=grid->GetMTime()) {
        m_locatorGrid=grid;m_locatorMTime=grid->GetMTime();m_pointLocator=nullptr;m_cellLocator=nullptr;
    }
    if(m_kind->currentIndex()==0) {
        if(!m_pointLocator){m_pointLocator=vtkSmartPointer<vtkStaticPointLocator>::New();m_pointLocator->SetDataSet(grid);m_pointLocator->BuildLocator();}
        id=m_pointLocator->FindClosestPoint(pos);
    } else {
        auto* originals=data?data->GetCellData()->GetArray("vtkOriginalCellIds"):nullptr;
        const auto local=picker->GetCellId();
        if(originals && local>=0 && local<originals->GetNumberOfTuples())id=vtkIdType(originals->GetTuple1(local));
        else if(data==grid.GetPointer())id=local;
        else {if(!m_cellLocator){m_cellLocator=vtkSmartPointer<vtkStaticCellLocator>::New();m_cellLocator->SetDataSet(grid);m_cellLocator->BuildLocator();}double closest[3],distance;int sub;m_cellLocator->FindClosestPoint(pos,closest,id,sub,distance);}
    }
    if(id>=0){m_id->setText(QString::number(id));query();}
}
