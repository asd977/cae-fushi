#include "ResultExportDialog.h"
#include "PostTecplotUtils.h"
#include "PostResultAutoPrepare.h"
#include "PostResultSelectionUtils.h"
#include "ResultDisplayNames.h"
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QTextStream>
#include <QThread>
#include <QSet>
#include <QStringConverter>
#include <vector>
#include <exception>
#include <QVBoxLayout>
#include <vtkCell.h>
#include <vtkCellData.h>
#include <vtkPointData.h>
#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkStringArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridWriter.h>
#include <vtkCallbackCommand.h>
#include <vtkCommand.h>
#include <vtkErrorCode.h>

namespace {
QString quote(QString value){value.replace('"',QStringLiteral("\"\""));return QStringLiteral("\"%1\"").arg(value);}
}
ResultExportDialog::ResultExportDialog(QWidget* parent):QDialog(parent){
    setWindowTitle(QStringLiteral("导出数据"));
    setMinimumWidth(480);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(QStringLiteral("选择计算结果及时间步，再选择要保存的文件类型。"), this));
    auto* form = new QFormLayout;
    layout->addLayout(form);
    m_file = new QComboBox(this);
    m_file->setMinimumContentsLength(22);
    m_file->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    form->addRow(QStringLiteral("结果"), m_file);
    m_format = new QComboBox(this);
    m_format->addItem(QStringLiteral("VTU（网格 + 所有结果量）"));
    m_format->addItem(QStringLiteral("CSV（节点数据，Excel 可打开）"));
    m_format->addItem(QStringLiteral("CSV（单元数据，Excel 可打开）"));
    form->addRow(QStringLiteral("格式"), m_format);
    auto* hint = new QLabel(QStringLiteral("不确定怎么选？想用 Excel 看数值就选 CSV；想保留完整网格和物理场就选 VTU。"), this);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    row->addStretch();
    m_stop = new QPushButton(QStringLiteral("停止"), this);
    m_stop->setEnabled(false);
    m_export = new QPushButton(QStringLiteral("导出…"), this);
    m_export->setDefault(true);
    auto* close = new QPushButton(QStringLiteral("关闭"), this);
    row->addWidget(m_stop);
    row->addWidget(m_export);
    row->addWidget(close);
    m_export->setEnabled(false);
    connect(m_export, &QPushButton::clicked, this, [this]{ start(); });
    connect(m_stop, &QPushButton::clicked, this, [this]{ if(m_cancel) m_cancel->store(true); });
    connect(close, &QPushButton::clicked, this, &ResultExportDialog::reject);
}

ResultExportDialog::~ResultExportDialog(){if(m_cancel)m_cancel->store(true);if(m_thread){m_thread->wait();delete m_thread;}}
void ResultExportDialog::reject(){if(!isWindow())return;if(m_thread){m_closePending=true;m_cancel->store(true);m_status->setText(QStringLiteral("正在停止，读取结束后关闭…"));return;}QDialog::reject();}
void ResultExportDialog::refreshSources(){
    if(m_thread)return;
    const auto kept=m_file->currentData();m_file->clear();
    const auto project=PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();QSet<QString> seen;
    if(!project.isEmpty())for(const auto& group:PostResultAutoPrepare::resultGroups(project))for(const auto& file:PostResultAutoPrepare::resultFiles(project,group.sourcePath,true)){
        if(seen.contains(file.filePath))continue;seen.insert(file.filePath);
        m_file->addItem(group.displayName+QStringLiteral(" / ")+file.frameLabel+QStringLiteral(" / ")+file.displayName,file.filePath);
        const int row=m_file->count()-1;m_file->setItemData(row,group.analysisName,Qt::UserRole+1);m_file->setItemData(row,file.frameLabel,Qt::UserRole+2);
    }
    int index=m_file->findData(kept);
    if(index<0)index=m_file->findData(PostResultSelectionUtils::sharedResultSelection().resultFile);
    if(index>=0)m_file->setCurrentIndex(index);
    m_export->setEnabled(m_file->count()>0);
    m_status->setText(m_file->count()>0 ? QStringLiteral("可以导出。") : QStringLiteral("当前工程还没有可导出的计算结果。"));
}
void ResultExportDialog::start(){
    if(m_thread)return;const auto source=m_file->currentData().toString();if(source.isEmpty()){m_status->setText(QStringLiteral("没有可导出的结果。"));return;}const int format=m_format->currentIndex();
    const QString projectDir=PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    const QString suggested=QDir(projectDir.isEmpty()?QDir::homePath():projectDir).filePath(
        QStringLiteral("结果数据")+(format?QStringLiteral(".csv"):QStringLiteral(".vtu")));
    QString destination=QFileDialog::getSaveFileName(this,QStringLiteral("保存导出数据"),suggested,
        format?QStringLiteral("CSV 文件 (*.csv)"):QStringLiteral("VTK 网格结果 (*.vtu)"));
    if(destination.isEmpty())return;
    if(QFileInfo(destination).suffix().isEmpty())destination+=format?QStringLiteral(".csv"):QStringLiteral(".vtu");
    if(QFileInfo(source).absoluteFilePath().compare(QFileInfo(destination).absoluteFilePath(),Qt::CaseInsensitive)==0){m_status->setText(QStringLiteral("请选择其他文件名，不能覆盖源结果。"));return;}
    const auto project=PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();const auto analysis=m_file->currentData(Qt::UserRole+1).toString(),time=m_file->currentData(Qt::UserRole+2).toString();
    m_cancel=std::make_shared<std::atomic_bool>(false);const auto cancel=m_cancel;auto error=std::make_shared<QString>();
    m_file->setEnabled(false);m_format->setEnabled(false);m_export->setEnabled(false);m_stop->setEnabled(true);m_status->setText(QStringLiteral("正在读取并导出结果…"));
    m_thread=QThread::create([=]{try{
        auto grid=PostTecplotUtils::readGrid(source,error.get());if(cancel->load())return;if(!grid){if(error->isEmpty())*error=QStringLiteral("结果读取失败。");return;}
        QSaveFile output(destination);if(!output.open(QIODevice::WriteOnly)){*error=output.errorString();return;}
        if(format==0){
            auto exported=vtkSmartPointer<vtkUnstructuredGrid>::New();exported->ShallowCopy(grid);grid=exported;
            auto metadata=[&](const char* key,const QString& value){auto array=vtkSmartPointer<vtkStringArray>::New();array->SetName(key);array->InsertNextValue(value.toUtf8().constData());grid->GetFieldData()->AddArray(array);};
            metadata("TMSR.Project",project);metadata("TMSR.Analysis",analysis);metadata("TMSR.Time",time);metadata("TMSR.Source",source);
            QTemporaryFile temporary(QDir(QFileInfo(destination).absolutePath()).filePath(QStringLiteral(".tmsr-export-XXXXXX.vtu")));if(!temporary.open()){*error=temporary.errorString();return;}const auto name=temporary.fileName();temporary.close();
            auto writer=vtkSmartPointer<vtkXMLUnstructuredGridWriter>::New();writer->SetInputData(grid);writer->SetFileName(name.toUtf8().constData());writer->SetDataModeToAppended();writer->EncodeAppendedDataOff();
            auto observer=vtkSmartPointer<vtkCallbackCommand>::New();observer->SetClientData(cancel.get());observer->SetCallback([](vtkObject* caller,unsigned long,void* data,void*){if(static_cast<std::atomic_bool*>(data)->load())vtkXMLUnstructuredGridWriter::SafeDownCast(caller)->SetAbortExecute(1);});writer->AddObserver(vtkCommand::ProgressEvent,observer);
            if(!writer->Write()||writer->GetErrorCode()!=vtkErrorCode::NoError){*error=QStringLiteral("VTK文件写入失败。");return;}if(cancel->load())return;QFile input(name);if(!input.open(QIODevice::ReadOnly)){*error=input.errorString();return;}
            while(!input.atEnd()){if(cancel->load())return;const auto chunk=input.read(1024*1024);if(chunk.isEmpty()&&input.error()!=QFile::NoError){*error=input.errorString();return;}if(output.write(chunk)!=chunk.size()){*error=output.errorString();return;}}
        }else{
            QTextStream stream(&output);stream.setEncoding(QStringConverter::Utf8);stream.setGenerateByteOrderMark(true);stream.setRealNumberPrecision(17);
            const bool nodes=format==1;vtkFieldData* attributes=nodes?static_cast<vtkFieldData*>(grid->GetPointData()):static_cast<vtkFieldData*>(grid->GetCellData());
            std::vector<vtkDataArray*> arrays;QStringList header{QStringLiteral("工程"),QStringLiteral("工况"),QStringLiteral("结果时刻"),QStringLiteral("源文件"),QStringLiteral("对象类型"),QStringLiteral("VTK编号"),QStringLiteral("X(m)"),QStringLiteral("Y(m)"),QStringLiteral("Z(m)"),QStringLiteral("单元类型"),QStringLiteral("连接节点编号")};
            for(int a=0;a<attributes->GetNumberOfArrays();++a){auto* array=attributes->GetArray(a);if(!array)continue;arrays.push_back(array);const auto name=QString::fromUtf8(array->GetName()?array->GetName():"Array");for(int c=0;c<array->GetNumberOfComponents();++c)header<<name+(array->GetNumberOfComponents()>1?QStringLiteral("_%1").arg(c):QString());}
            for(auto& value:header)value=quote(value);stream<<header.join(',')<<"\r\n";const vtkIdType count=nodes?grid->GetNumberOfPoints():grid->GetNumberOfCells();
            const QString prefix=quote(project)+','+quote(analysis)+','+quote(time)+','+quote(source)+','+quote(nodes?QStringLiteral("节点"):QStringLiteral("单元"))+',';
            for(vtkIdType id=0;id<count;++id){if(id%1024==0&&cancel->load())return;double p[3]{};QString cellType;QStringList connections;
                if(nodes)grid->GetPoint(id,p);else{auto* cell=grid->GetCell(id);cellType=QString::fromLatin1(cell->GetClassName());const auto size=cell->GetNumberOfPoints();for(vtkIdType j=0;j<size;++j){connections<<QString::number(cell->GetPointId(j));double coordinate[3];grid->GetPoint(cell->GetPointId(j),coordinate);for(int axis=0;axis<3;++axis)p[axis]+=coordinate[axis]/double(size);}}
                stream<<prefix<<id<<','<<p[0]<<','<<p[1]<<','<<p[2]<<','<<quote(cellType)<<','<<quote(connections.join(' '));
                for(auto* array:arrays)for(int c=0;c<array->GetNumberOfComponents();++c){stream<<',';if(id<array->GetNumberOfTuples())stream<<array->GetComponent(id,c);}stream<<"\r\n";
                if(id%1024==0&&stream.status()!=QTextStream::Ok){*error=QStringLiteral("CSV写入失败，请检查磁盘空间。");return;}
            }
            stream.flush();if(stream.status()!=QTextStream::Ok){*error=QStringLiteral("CSV写入失败。");return;}
        }
        if(!cancel->load()&&!output.commit())*error=output.errorString();
    }catch(const std::exception& exception){*error=QString::fromUtf8(exception.what());}catch(...){*error=QStringLiteral("结果导出发生异常。");}});
    auto* thread=m_thread;connect(thread,&QThread::finished,this,[this,thread,error,cancel,destination]{if(m_thread==thread)m_thread=nullptr;thread->deleteLater();m_file->setEnabled(true);m_format->setEnabled(true);m_export->setEnabled(true);m_stop->setEnabled(false);m_status->setText(cancel->load()?QStringLiteral("已停止，未发布不完整文件。"):error->isEmpty()?QStringLiteral("已导出：%1").arg(QDir::toNativeSeparators(destination)):*error);if(m_closePending)QDialog::reject();});thread->start();
}
