#include "ResultAnalysisDialog.h"
#include "PostTecplotUtils.h"
#include "PostResultAutoPrepare.h"
#include "PostResultSelectionUtils.h"
#include "ResultDisplayNames.h"
#include "ResultWordReport.h"
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <services/VisualWidgetService.h>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPdfWriter>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTextDocument>
#include <QTextStream>
#include <QThread>
#include <QVBoxLayout>
#include <QUuid>
#include <vtkActor2D.h>
#include <vtkCell.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkCoordinate.h>
#include <vtkDataArray.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper2D.h>
#include <vtkProperty2D.h>
#include <vtkStaticCellLocator.h>
#include <vtkUnstructuredGrid.h>
#include <cmath>
#include <array>
#include <limits>
#include <vector>

namespace {
vtkDataArray* array(vtkUnstructuredGrid* grid,const QString& name,int association){return !grid?nullptr:association==0?grid->GetPointData()->GetArray(name.toUtf8().constData()):grid->GetCellData()->GetArray(name.toUtf8().constData());}
double value(vtkDataArray* data,vtkIdType id,int component){if(component>=0)return data->GetComponent(id,component);double norm=0;for(int c=0;c<data->GetNumberOfComponents();++c)norm=std::hypot(norm,data->GetComponent(id,c));return norm;}
QString quoted(QString text){text.replace('"',QStringLiteral("\"\""));return '"'+text+'"';}
QString number(double v){return QString::number(v,'g',17);}
}
ResultAnalysisDialog::ResultAnalysisDialog(bool comparison,VisualWidgetService* visual,QWidget* parent):QDialog(parent),m_comparison(comparison),m_visual(visual),m_markerId(QStringLiteral("post.coordinate.")+QUuid::createUuid().toString(QUuid::WithoutBraces)){
    setWindowTitle(comparison?QStringLiteral("结果对比"):QStringLiteral("按坐标查询物理量"));resize(840,480);auto* layout=new QVBoxLayout(this);m_inputs=new QWidget(this);auto* form=new QFormLayout(m_inputs);form->setRowWrapPolicy(QFormLayout::WrapLongRows);layout->addWidget(m_inputs);
    const auto project=PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();QVector<QPair<QString,QString>> files;QSet<QString> seen;
    if(!project.isEmpty())for(const auto& group:PostResultAutoPrepare::resultGroups(project))for(const auto& file:PostResultAutoPrepare::resultFiles(project,group.sourcePath,true)){if(seen.contains(file.filePath))continue;seen.insert(file.filePath);files.append({group.displayName+QStringLiteral(" / ")+file.frameLabel+QStringLiteral(" / ")+file.displayName,file.filePath});}
    for(int i=0;i<(comparison?2:1);++i){m_files[i]=new QComboBox(m_inputs);m_files[i]->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);m_files[i]->setMinimumContentsLength(20);for(const auto& file:files)m_files[i]->addItem(file.first,file.second);form->addRow(comparison?(i?QStringLiteral("结果 B"):QStringLiteral("结果 A")):QStringLiteral("结果文件"),m_files[i]);connect(m_files[i],qOverload<int>(&QComboBox::activated),this,[this]{clearData();});}
    const int active=m_files[0]->findData(PostResultSelectionUtils::sharedResultSelection().resultFile);if(active>=0)m_files[0]->setCurrentIndex(active);if(comparison&&m_files[1]->count()>1)m_files[1]->setCurrentIndex(m_files[0]->currentIndex()==0?1:0);
    m_load=new QPushButton(comparison?QStringLiteral("读取两个结果"):QStringLiteral("读取结果"),this);form->addRow(m_load);
    m_field=new QComboBox(this);m_component=new QComboBox(this);form->addRow(QStringLiteral("物理量与对象"),m_field);form->addRow(QStringLiteral("分量"),m_component);
    if(!comparison){auto* coordinates=new QHBoxLayout;for(int axis=0;axis<3;++axis){m_position[axis]=new QDoubleSpinBox(this);m_position[axis]->setRange(-1e12,1e12);m_position[axis]->setDecimals(9);m_position[axis]->setKeyboardTracking(false);m_position[axis]->setPrefix(QStringList{"X ","Y ","Z "}[axis]);m_position[axis]->setSuffix(QStringLiteral(" m"));coordinates->addWidget(m_position[axis]);connect(m_position[axis],qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this]{m_userPosition=true;});}form->addRow(QStringLiteral("查询坐标"),coordinates);}
    auto* buttons=new QHBoxLayout;layout->addLayout(buttons);m_run=new QPushButton(comparison?QStringLiteral("计算统计"):QStringLiteral("查询并标记"),this);m_run->setEnabled(false);m_stop=new QPushButton(QStringLiteral("停止"),this);m_stop->setEnabled(false);m_export=new QPushButton(QStringLiteral("导出CSV…"),this);m_export->setEnabled(false);buttons->addWidget(m_run);buttons->addWidget(m_stop);buttons->addWidget(m_export);
    m_exportReport = new QPushButton(QStringLiteral("导出报表…"), this);
    m_exportReport->setEnabled(false);
    buttons->addWidget(m_exportReport);
    connect(m_exportReport, &QPushButton::clicked, this, [this] { exportReport(); });
    m_table=new QTableWidget(this);m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);layout->addWidget(m_table,1);
    m_status=new QLabel(comparison?QStringLiteral("选择结果或时间步，读取后选择物理量进行对比。"):QStringLiteral("在体网格内插值节点场或读取所在单元值；域外不使用最近点代替。坐标标记为屏幕叠加，可表示实体内部位置。"),this);m_status->setWordWrap(true);layout->addWidget(m_status);
    connect(m_load,&QPushButton::clicked,this,[this]{load();});connect(m_run,&QPushButton::clicked,this,[this]{calculate();});connect(m_stop,&QPushButton::clicked,this,[this]{if(m_cancel)m_cancel->store(true);});connect(m_export,&QPushButton::clicked,this,[this]{exportCsv();});connect(m_field,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{components();});
    auto invalidate=[this]{m_table->setRowCount(0);m_export->setEnabled(false);m_exportReport->setEnabled(false);if(m_visual){m_visual->removeProp(m_markerId,false);m_visual->render();}m_status->setText(QStringLiteral("物理量或分量已改变，请重新计算。"));};connect(m_field,qOverload<int>(&QComboBox::activated),this,invalidate);connect(m_component,qOverload<int>(&QComboBox::activated),this,invalidate);
}
ResultAnalysisDialog::~ResultAnalysisDialog(){if(m_cancel)m_cancel->store(true);if(m_thread){m_thread->wait();delete m_thread;}if(m_visual){m_visual->removeProp(m_markerId,false);m_visual->render();}}
void ResultAnalysisDialog::reject(){if(!isWindow())return;if(m_thread){m_closePending=true;m_cancel->store(true);m_status->setText(QStringLiteral("正在停止，读取结束后关闭…"));return;}QDialog::reject();}
void ResultAnalysisDialog::refreshSources(){
    if(m_thread)return;
    const auto project=PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
    QVector<QPair<QString,QString>> files; QSet<QString> seen;
    if(!project.isEmpty())for(const auto& group:PostResultAutoPrepare::resultGroups(project))for(const auto& file:PostResultAutoPrepare::resultFiles(project,group.sourcePath,true)){
        if(seen.contains(file.filePath))continue;seen.insert(file.filePath);
        files.append({group.displayName+QStringLiteral(" / ")+file.frameLabel+QStringLiteral(" / ")+file.displayName,file.filePath});
    }
    bool changed=m_files[0]->count()!=files.size();
    if(!changed)for(int i=0;i<files.size();++i)if(m_files[0]->itemData(i).toString()!=files[i].second||m_files[0]->itemText(i)!=files[i].first){changed=true;break;}
    if(!changed)return;
    clearData();
    for(int j=0;j<(m_comparison?2:1);++j){
        const auto kept=m_files[j]->currentData();const QSignalBlocker block(m_files[j]);m_files[j]->clear();
        for(const auto& f:files)m_files[j]->addItem(f.first,f.second);
        const int i=m_files[j]->findData(kept);if(i>=0)m_files[j]->setCurrentIndex(i);else if(j&&files.size()>1)m_files[j]->setCurrentIndex(1);
    }
}
void ResultAnalysisDialog::busy(bool working){m_inputs->setEnabled(!working);m_run->setEnabled(!working&&m_field->count()>0);m_export->setEnabled(!working&&m_table->rowCount()>0);m_exportReport->setEnabled(m_export->isEnabled());m_stop->setEnabled(working);}
void ResultAnalysisDialog::clearData(){for(auto& grid:m_grids)grid=nullptr;m_locator=nullptr;m_field->clear();m_table->setRowCount(0);busy(false);if(m_visual){m_visual->removeProp(m_markerId,false);m_visual->render();}m_status->setText(QStringLiteral("结果已切换，请重新读取。"));}
void ResultAnalysisDialog::fields(){
    m_field->clear();if(!m_grids[0])return;
    for(int association=0;association<2;++association){vtkFieldData* attributes=association==0?static_cast<vtkFieldData*>(m_grids[0]->GetPointData()):static_cast<vtkFieldData*>(m_grids[0]->GetCellData());
        for(int i=0;i<attributes->GetNumberOfArrays();++i){auto* data=attributes->GetArray(i);if(!data||!data->GetName())continue;const auto name=QString::fromUtf8(data->GetName());if(ResultDisplayNames::isInternalField(name))continue;if(m_comparison){auto* other=array(m_grids[1],name,association);if(!other||other->GetNumberOfComponents()!=data->GetNumberOfComponents())continue;}
            m_field->addItem(ResultDisplayNames::displayName(name)+(association==0?QStringLiteral(" · 节点"):QStringLiteral(" · 单元")),name);int row=m_field->count()-1;m_field->setItemData(row,association,Qt::UserRole+1);m_field->setItemData(row,data->GetNumberOfComponents(),Qt::UserRole+2);
        }
    }
    const int preferred=m_field->findData(PostResultSelectionUtils::sharedResultSelection().fieldName);if(preferred>=0)m_field->setCurrentIndex(preferred);components();
}
void ResultAnalysisDialog::components(){m_component->clear();const int size=m_field->currentData(Qt::UserRole+2).toInt();if(size>1)m_component->addItem(QStringLiteral("模长"),-1);for(int c=0;c<size;++c)m_component->addItem(size==1?QStringLiteral("标量值"):size==3?QStringLiteral("%1 分量").arg(QStringList{"X","Y","Z"}[c]):QStringLiteral("分量 %1").arg(c),c);}
void ResultAnalysisDialog::load(){
    if(m_thread)return;const QString a=m_files[0]->currentData().toString(),b=m_comparison?m_files[1]->currentData().toString():QString();if(a.isEmpty()||(m_comparison&&b.isEmpty())){m_status->setText(QStringLiteral("请选择有效的结果文件。"));return;}
    clearData();busy(true);m_status->setText(QStringLiteral("正在读取结果…"));m_cancel=std::make_shared<std::atomic_bool>(false);const auto cancel=m_cancel;
    struct Loaded{vtkSmartPointer<vtkUnstructuredGrid> grids[2];vtkSmartPointer<vtkStaticCellLocator> locator;QString error;};auto result=std::make_shared<Loaded>();const bool comparison=m_comparison;
    m_thread=QThread::create([=]{try{
        using PostTecplotUtils::ResultGridScope;
        const auto scope = comparison ? ResultGridScope::InternalWhenAvailable : ResultGridScope::All;
        result->grids[0] = PostTecplotUtils::readGrid(a, &result->error, scope);
        if (!result->grids[0] || cancel->load()) return;
        if (comparison) result->grids[1] = PostTecplotUtils::readGrid(b, &result->error, scope);
        else {
            result->locator=vtkSmartPointer<vtkStaticCellLocator>::New();
            result->locator->SetDataSet(result->grids[0]);
            result->locator->BuildLocator();
        }
    }catch(const std::exception& error){result->error=QString::fromUtf8(error.what());}catch(...){result->error=QStringLiteral("结果读取失败。");}});
    auto* thread=m_thread;connect(thread,&QThread::finished,this,[this,thread,result,cancel]{m_thread=nullptr;thread->deleteLater();if(!cancel->load()&&result->grids[0]&&(!m_comparison||result->grids[1])){for(int i=0;i<2;++i)m_grids[i]=result->grids[i];m_locator=result->locator;fields();if(!m_comparison&&!m_userPosition){double bounds[6];m_grids[0]->GetBounds(bounds);for(int i=0;i<3;++i){const QSignalBlocker block(m_position[i]);m_position[i]->setValue((bounds[2*i]+bounds[2*i+1])/2);}}m_status->setText(m_field->count()?QStringLiteral("结果已读取，可开始查询或统计。"):QStringLiteral("没有可用的共同物理量，请检查字段和节点/单元关联。"));}else m_status->setText(cancel->load()?QStringLiteral("已停止。"):result->error.isEmpty()?QStringLiteral("结果读取失败。"):result->error);busy(false);if(m_closePending)QDialog::reject();});thread->start();
}
void ResultAnalysisDialog::calculate(){
    if(m_thread||!m_grids[0]||m_field->currentIndex()<0)return;const auto name=m_field->currentData().toString();const int association=m_field->currentData(Qt::UserRole+1).toInt(),component=m_component->currentData().toInt();std::array<double,3> position{};if(!m_comparison)for(int i=0;i<3;++i)position[i]=m_position[i]->value();
    const auto a=m_grids[0],b=m_grids[1];const auto locator=m_locator;const bool comparison=m_comparison;const auto labelA=m_files[0]->currentText(),fileA=m_files[0]->currentData().toString(),labelB=comparison?m_files[1]->currentText():QString(),fileB=comparison?m_files[1]->currentData().toString():QString();const auto componentName=m_component->currentText();
    struct Result{QVector<QStringList> rows;QString error;};auto result=std::make_shared<Result>();m_cancel=std::make_shared<std::atomic_bool>(false);const auto cancel=m_cancel;m_table->setRowCount(0);if(m_visual){m_visual->removeProp(m_markerId,false);m_visual->render();}busy(true);m_status->setText(QStringLiteral("正在计算…"));
    m_thread=QThread::create([=]{try{
        if(comparison){for(int side=0;side<2;++side){auto grid=side?b:a;auto* data=array(grid,name,association);const auto count=association==0?grid->GetNumberOfPoints():grid->GetNumberOfCells();if(!data||data->GetNumberOfTuples()!=count){result->error=QStringLiteral("字段长度与网格不一致，无法统计。");return;}vtkIdType valid=0,invalid=0;double minimum=std::numeric_limits<double>::infinity(),maximum=-minimum;long double mean=0;
                for(vtkIdType id=0;id<count;++id){if(id%4096==0&&cancel->load())return;const double v=value(data,id,component);if(!std::isfinite(v)){++invalid;continue;}++valid;minimum=std::min(minimum,v);maximum=std::max(maximum,v);mean=mean*(1.0L-1.0L/valid)+static_cast<long double>(v)/valid;}
                if(!valid){result->error=QStringLiteral("至少一个结果没有有限数值，无法对比。");return;}result->rows.append({side?labelB:labelA,side?fileB:fileA,name,association==0?QStringLiteral("节点"):QStringLiteral("单元"),componentName,QString::number(valid),QString::number(invalid),number(minimum),number(maximum),number(double(mean))});
            }
        }else{
            double point[3]{position[0],position[1],position[2]};const vtkIdType cellId=locator?locator->FindCell(point):-1;if(cellId<0){result->error=QStringLiteral("该坐标不在所选结果网格内，没有使用最近点替代。");return;}auto* cell=a->GetCell(cellId);auto* data=array(a,name,association);if(!data){result->error=QStringLiteral("物理量不存在。");return;}double scalar=0;
            if(association==1){if(cellId>=data->GetNumberOfTuples()){result->error=QStringLiteral("单元字段长度无效。");return;}scalar=value(data,cellId,component);}
            else{const int count=cell->GetNumberOfPoints();std::vector<double> weights(count);double closest[3],pcoords[3],distance;int subId=0;if(cell->EvaluatePosition(point,closest,subId,pcoords,distance,weights.data())<0){result->error=QStringLiteral("无法在该单元内插值。");return;}const int components=data->GetNumberOfComponents();std::vector<double> interpolated(components,0);for(int n=0;n<count;++n){const auto id=cell->GetPointId(n);if(id>=data->GetNumberOfTuples()){result->error=QStringLiteral("节点字段长度无效。");return;}for(int c=0;c<components;++c)interpolated[c]+=weights[n]*data->GetComponent(id,c);}if(component>=0)scalar=interpolated[component];else for(double v:interpolated)scalar=std::hypot(scalar,v);}
            if(!std::isfinite(scalar)){result->error=QStringLiteral("该处数值不是有限数，未生成查询结果。");return;}result->rows.append({labelA,fileA,name,association==0?QStringLiteral("节点插值"):QStringLiteral("单元值"),componentName,number(point[0]),number(point[1]),number(point[2]),QString::number(cellId),number(scalar)});
        }
    }catch(const std::exception& error){result->error=QString::fromUtf8(error.what());}catch(...){result->error=QStringLiteral("结果计算失败。");}});
    auto* thread=m_thread;connect(thread,&QThread::finished,this,[this,thread,result,cancel,position]{m_thread=nullptr;thread->deleteLater();if(cancel->load())m_status->setText(QStringLiteral("已停止。"));else if(!result->error.isEmpty())m_status->setText(result->error);else{
            const QStringList headings=m_comparison?QStringList{QStringLiteral("工况/时刻"),QStringLiteral("源文件"),QStringLiteral("物理量"),QStringLiteral("对象"),QStringLiteral("分量"),QStringLiteral("有效数量"),QStringLiteral("非有限数量"),QStringLiteral("最小值"),QStringLiteral("最大值"),QStringLiteral("算术平均")}:QStringList{QStringLiteral("工况/时刻"),QStringLiteral("源文件"),QStringLiteral("物理量"),QStringLiteral("取值方式"),QStringLiteral("分量"),QStringLiteral("X(m)"),QStringLiteral("Y(m)"),QStringLiteral("Z(m)"),QStringLiteral("所在单元编号"),QStringLiteral("值")};m_table->setRowCount(0);m_table->setColumnCount(headings.size());m_table->setHorizontalHeaderLabels(headings);
            for(const auto& row:result->rows){int r=m_table->rowCount();m_table->insertRow(r);for(int c=0;c<row.size();++c)m_table->setItem(r,c,new QTableWidgetItem(row[c]));}m_table->setColumnHidden(1,true);if(!m_comparison)marker(position.data());m_status->setText(m_comparison?QStringLiteral("统计完成。平均值按选定节点/单元算术计算，非有限值已排除；未进行网格差值计算。"):QStringLiteral("查询完成，已标记所选坐标。"));}
        busy(false);if(m_closePending)QDialog::reject();});thread->start();
}
void ResultAnalysisDialog::marker(const double position[3]){
    if(!m_visual)return;auto points=vtkSmartPointer<vtkPoints>::New();points->SetDataTypeToDouble();points->InsertNextPoint(position);auto cells=vtkSmartPointer<vtkCellArray>::New();vtkIdType id=0;cells->InsertNextCell(1,&id);auto data=vtkSmartPointer<vtkPolyData>::New();data->SetPoints(points);data->SetVerts(cells);auto coordinate=vtkSmartPointer<vtkCoordinate>::New();coordinate->SetCoordinateSystemToWorld();auto mapper=vtkSmartPointer<vtkPolyDataMapper2D>::New();mapper->SetInputData(data);mapper->SetTransformCoordinate(coordinate);auto actor=vtkSmartPointer<vtkActor2D>::New();actor->SetMapper(mapper);actor->GetProperty()->SetPointSize(12);actor->GetProperty()->SetColor(1,0.3,0.05);actor->PickableOff();m_visual->addProp(m_markerId,actor,QStringLiteral("post"),QStringLiteral("查询坐标"),false,false);m_visual->render();
}
void ResultAnalysisDialog::exportCsv(){
    if(m_thread||!m_table->rowCount())return;const auto path=QFileDialog::getSaveFileName(this,QStringLiteral("导出查询与统计"),m_comparison?QStringLiteral("工况统计对比.csv"):QStringLiteral("坐标查询.csv"),QStringLiteral("CSV文件 (*.csv)"));if(path.isEmpty())return;QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)){m_status->setText(file.errorString());return;}QTextStream stream(&file);stream.setGenerateByteOrderMark(true);QStringList headers;for(int c=0;c<m_table->columnCount();++c)headers<<quoted(m_table->horizontalHeaderItem(c)->text());stream<<headers.join(',')<<"\r\n";for(int r=0;r<m_table->rowCount();++r){QStringList row;for(int c=0;c<m_table->columnCount();++c)row<<quoted(m_table->item(r,c)?m_table->item(r,c)->text():QString());stream<<row.join(',')<<"\r\n";}stream.flush();if(stream.status()!=QTextStream::Ok||!file.commit())m_status->setText(QStringLiteral("CSV导出失败。"));else m_status->setText(QStringLiteral("CSV已导出。"));
}

void ResultAnalysisDialog::exportReport()
{
    if (m_thread || !m_table->rowCount()) return;
    const QString title = windowTitle();
    const QString pdf = QStringLiteral("PDF 文件 (*.pdf)");
    const QString word = QStringLiteral("Word 文档 (*.docx)");
    QString format = pdf;
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出报表"),
        title, pdf + QStringLiteral(";;") + word, &format);
    if (path.isEmpty()) return;
    const bool wordReport = format == word;
    const QString suffix = wordReport ? QStringLiteral(".docx") : QStringLiteral(".pdf");
    if (!path.endsWith(suffix, Qt::CaseInsensitive)) path += suffix;

    QList<QStringList> rows(1);
    QList<int> columns;
    for (int column = 0; column < m_table->columnCount(); ++column) {
        if (m_table->isColumnHidden(column)) continue;
        columns.append(column);
        rows.first().append(m_table->horizontalHeaderItem(column)->text());
    }
    for (int row = 0; row < m_table->rowCount(); ++row)
    {
        QStringList values;
        for (int column : columns) {
            const auto* item = m_table->item(row, column);
            values.append(item ? item->text() : QString());
        }
        rows.append(values);
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
    {
        m_status->setText(file.errorString());
        return;
    }
    bool written = false;
    if (wordReport) {
        written = ResultWordReport::write(file, title, rows);
    } else {
        QString html = QStringLiteral("<h2>%1</h2><table cellspacing='0' cellpadding='4' border='1'>")
                           .arg(title.toHtmlEscaped());
        for (qsizetype row = 0; row < rows.size(); ++row) {
            const QString tag = row == 0 ? QStringLiteral("th") : QStringLiteral("td");
            html += QStringLiteral("<tr>");
            for (const auto& value : rows[row])
                html += QStringLiteral("<%1>%2</%1>").arg(tag, value.toHtmlEscaped());
            html += QStringLiteral("</tr>");
        }
        html += QStringLiteral("</table>");
        QPdfWriter writer(&file);
        writer.setTitle(title);
        writer.setPageOrientation(QPageLayout::Landscape);
        QTextDocument report;
        report.setHtml(html);
        report.print(&writer);
        written = true;
    }
    const bool saved = written && file.size() > 0 && file.commit();
    m_status->setText(saved ? QStringLiteral("报表已导出。") : QStringLiteral("报表导出失败。"));
}
