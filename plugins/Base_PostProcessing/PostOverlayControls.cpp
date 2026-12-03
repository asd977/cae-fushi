#include "PostOverlayControls.h"
#include "PostVisualUtils.h"
#include "ResultDisplayNames.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUuid>
#include <QVBoxLayout>
#include <vtkDataSetMapper.h>
#include <vtkDataSet.h>
#include <vtkMatrix4x4.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkUnstructuredGrid.h>
#include <vtkLookupTable.h>
#include <vtkRenderer.h>
#include <memory>
#include <algorithm>

PostOverlayControls::PostOverlayControls(VisualWidgetService* service,QWidget* parent):QWidget(parent)
{
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
    auto* box=new QGroupBox(QStringLiteral("效果叠加"),this);layout->addWidget(box);auto* form=new QVBoxLayout(box);
    auto* layer=new QComboBox(box);layer->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);layer->setMinimumContentsLength(8);form->addWidget(layer);
    layer->setObjectName(QStringLiteral("retainedEffectCombo"));
    auto titles=std::make_shared<QHash<QString,QString>>();
    auto* row=new QHBoxLayout;auto* pin=new QPushButton(QStringLiteral("保留当前效果"),box);auto* remove=new QPushButton(QStringLiteral("删除选中"),box);row->addWidget(pin);row->addWidget(remove);form->addLayout(row);
    auto* show=new QPushButton(QStringLiteral("显示选中效果"),box);form->addWidget(show);
    auto* opacity=new QDoubleSpinBox(box);opacity->setRange(0,100);opacity->setSuffix(QStringLiteral(" %"));opacity->setValue(0);opacity->setKeyboardTracking(false);
    auto* opacityRow=new QHBoxLayout;opacityRow->addWidget(new QLabel(QStringLiteral("选中图层透明度"),box));opacityRow->addWidget(opacity);form->addLayout(opacityRow);
    auto* clear=new QPushButton(QStringLiteral("清除全部叠加效果"),box);form->addWidget(clear);
    auto* status=new QLabel(box);status->setWordWrap(true);form->addWidget(status);
    auto* help=new QLabel(QStringLiteral("先显示结果并保留，再切换到流线或切面节点。保留图层仅在本次打开工程期间有效。"),box);help->setWordWrap(true);form->addWidget(help);
    auto refresh=[=]{if(!service)return;const QString selected=layer->currentData().toString();const QSignalBlocker blocker(layer);layer->clear();auto ids=service->allIds();std::sort(ids.begin(),ids.end());for(const auto& id:ids)if(id.startsWith(QStringLiteral("post.pinned.")))layer->addItem(titles->value(id,QStringLiteral("保留效果 %1").arg(layer->count()+1)),id);const int index=layer->findData(selected);if(index>=0)layer->setCurrentIndex(index);const QSignalBlocker opacityBlocker(opacity);auto* actor=vtkActor::SafeDownCast(service->getProp(layer->currentData().toString()));opacity->setEnabled(actor!=nullptr);show->setEnabled(actor!=nullptr);remove->setEnabled(actor!=nullptr);opacity->setValue(actor?100*(1-actor->GetProperty()->GetOpacity()):0);};
    connect(pin,&QPushButton::clicked,this,[=]{
        if(!service)return;int count=0;
        for(const auto& id:service->allIds()){
            if(!id.startsWith("post.")||id.startsWith("post.pinned."))continue;
            auto* actor=vtkActor::SafeDownCast(service->getProp(id));if(!actor||!actor->GetVisibility()||!actor->GetMapper())continue;
            auto* sourceMapper=actor->GetMapper();sourceMapper->Update();auto* data=sourceMapper->GetInput();if(!data||!data->GetNumberOfPoints())continue;
            vtkSmartPointer<vtkDataSet> frozen;frozen.TakeReference(vtkDataSet::SafeDownCast(data->NewInstance()));if(!frozen)continue;frozen->DeepCopy(data);
            vtkSmartPointer<vtkMapper> mapper;
            if(auto* poly=vtkPolyData::SafeDownCast(frozen)){auto m=vtkSmartPointer<vtkPolyDataMapper>::New();m->ShallowCopy(sourceMapper);m->SetInputData(poly);mapper=m;}
            else{auto m=vtkSmartPointer<vtkDataSetMapper>::New();m->ShallowCopy(sourceMapper);m->SetInputData(frozen);mapper=m;}
            if(auto* sourceLut=vtkLookupTable::SafeDownCast(sourceMapper->GetLookupTable())){auto lut=vtkSmartPointer<vtkLookupTable>::New();lut->DeepCopy(sourceLut);mapper->SetLookupTable(lut);}
            auto retained=vtkSmartPointer<vtkActor>::New();retained->ShallowCopy(actor);retained->SetMapper(mapper);auto property=vtkSmartPointer<vtkProperty>::New();property->DeepCopy(actor->GetProperty());retained->SetProperty(property);
            auto transform=vtkSmartPointer<vtkMatrix4x4>::New();transform->DeepCopy(actor->GetMatrix());retained->SetPosition(0,0,0);retained->SetOrientation(0,0,0);retained->SetScale(1,1,1);retained->SetOrigin(0,0,0);retained->SetUserMatrix(transform);retained->PickableOff();
            const auto retainedId=QStringLiteral("post.pinned.")+QUuid::createUuid().toString(QUuid::WithoutBraces);
            const auto field=postDisplayFieldContext().fieldName;
            const auto title=QStringLiteral("%1 · 图层 %2").arg(field.isEmpty()?QStringLiteral("结果效果"):ResultDisplayNames::displayName(field)).arg(titles->size()+1);
            if(service->addProp(retainedId,retained,"post",title,false,false)){
                titles->insert(retainedId,title);service->setVisible(retainedId,true,false);++count;
            }
        }
        refresh();status->setText(count?QStringLiteral("已保留 %1 个图层。刚保留时与原图重合，切换结果节点后可看到叠加。").arg(count):QStringLiteral("当前没有可保留的结果，请先在图形区显示云图、切面或流线。"));service->render();
    });
    connect(show,&QPushButton::clicked,this,[=]{if(service&&service->getProp(layer->currentData().toString())){postSceneStyle().visible=true;showPostProcessingOnly(service,false);service->setVisible(layer->currentData().toString(),true,false);if(auto* renderer=service->renderer())renderer->ResetCameraClippingRange();notifyPostDisplaySettingsChanged(QStringLiteral("overlay-show"));service->render();status->setText(QStringLiteral("已显示选中图层。若遮挡内部结果，可调高该图层的透明度。"));}});
    connect(remove,&QPushButton::clicked,this,[=]{if(service){titles->remove(layer->currentData().toString());service->removeProp(layer->currentData().toString(),false);refresh();service->render();}});
    connect(clear,&QPushButton::clicked,this,[=]{if(service){for(const auto& id:service->allIds())if(id.startsWith("post.pinned."))service->removeProp(id,false);titles->clear();refresh();service->render();status->clear();}});
    connect(layer,qOverload<int>(&QComboBox::currentIndexChanged),this,[=]{if(!service)return;const QSignalBlocker blocker(opacity);if(auto* actor=vtkActor::SafeDownCast(service->getProp(layer->currentData().toString())))opacity->setValue(100*(1-actor->GetProperty()->GetOpacity()));});
    connect(opacity,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[=](double value){if(service){service->setOpacity(layer->currentData().toString(),1-value/100.0,false);service->render();}});
    EventManager::instance().registerHandler(postDisplayContextChangedEvent(),this,[refresh](const QVariantMap&){refresh();});
    refresh();
}
