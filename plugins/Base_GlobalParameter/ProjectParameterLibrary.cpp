#include "ProjectParameterLibrary.h"
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>
#include <algorithm>

namespace {
const QString owner=QStringLiteral("user.parameter.library");
bool scalar(const QVariant& value){const auto type=value.typeId();return type==QMetaType::QString||type==QMetaType::Bool||type==QMetaType::Double||type==QMetaType::Int||type==QMetaType::UInt||type==QMetaType::LongLong||type==QMetaType::ULongLong;}
bool writeLibrary(const QString& path,const QVariantMap& values){QSaveFile f(path);const auto bytes=QJsonDocument(QJsonObject{{"schema",QStringLiteral("TMSR.Parameters.v1")},{"parameters",QJsonObject::fromVariantMap(values)}}).toJson();return f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size()&&f.commit();}
QVariant typed(const QString& input){const auto s=input.trimmed();if(s.compare("true",Qt::CaseInsensitive)==0)return true;if(s.compare("false",Qt::CaseInsensitive)==0)return false;bool ok=false;double value=s.toDouble(&ok);if(ok&&std::isfinite(value))return value;return s;}
}
ProjectParameterLibrary::ProjectParameterLibrary():BasePage(QStringLiteral("ProjectParameterLibrary")){
    auto* layout=new QVBoxLayout(this);layout->addWidget(new QLabel(QStringLiteral("工程参数库"),this));
    m_table=new QTableWidget(0,2,this);m_table->setHorizontalHeaderLabels({QStringLiteral("参数名"),QStringLiteral("值 / 表达式")});m_table->horizontalHeader()->setStretchLastSection(true);m_table->setSelectionBehavior(QAbstractItemView::SelectRows);layout->addWidget(m_table,1);
    auto* row=new QHBoxLayout;layout->addLayout(row);auto* add=new QPushButton(QStringLiteral("添加"),this);auto* remove=new QPushButton(QStringLiteral("删除"),this);auto* applyButton=new QPushButton(QStringLiteral("应用"),this);row->addWidget(add);row->addWidget(remove);row->addWidget(applyButton);
    auto* files=new QHBoxLayout;layout->addLayout(files);auto* read=new QPushButton(QStringLiteral("导入参数库…"),this);auto* write=new QPushButton(QStringLiteral("导出参数库…"),this);files->addWidget(read);files->addWidget(write);
    m_status=new QLabel(this);m_status->setWordWrap(true);layout->addWidget(m_status);
    connect(add,&QPushButton::clicked,this,[this]{int r=m_table->rowCount();m_table->insertRow(r);m_table->setItem(r,0,new QTableWidgetItem);m_table->setItem(r,1,new QTableWidgetItem);m_table->setCurrentCell(r,0);m_table->editItem(m_table->item(r,0));m_dirty=true;});
    connect(remove,&QPushButton::clicked,this,[this]{auto rows=m_table->selectionModel()->selectedRows();std::sort(rows.begin(),rows.end(),[](const QModelIndex& a,const QModelIndex& b){return a.row()>b.row();});for(const auto& row:rows)m_table->removeRow(row.row());m_dirty=true;});
    connect(applyButton,&QPushButton::clicked,this,[this]{apply();});connect(read,&QPushButton::clicked,this,[this]{importLibrary();});connect(write,&QPushButton::clicked,this,[this]{exportLibrary();});connect(m_table,&QTableWidget::itemChanged,this,[this]{m_dirty=true;});
}
void ProjectParameterLibrary::populate(const QVariantMap& values){const QSignalBlocker blocker(m_table);m_table->setRowCount(0);for(auto it=values.cbegin();it!=values.cend();++it){int row=m_table->rowCount();m_table->insertRow(row);m_table->setItem(row,0,new QTableWidgetItem(it.key()));m_table->setItem(row,1,new QTableWidgetItem(it.value().typeId()==QMetaType::Bool?(it.value().toBool()?"true":"false"):it.value().toString()));}m_dirty=false;}
void ProjectParameterLibrary::beforeLoad(){
    const auto root=PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();const auto path=root.isEmpty()?QString():QDir(root).filePath(QStringLiteral("project-parameters.json"));if(path==m_path)return;
    auto& vars=PublicVariables::instance();for(const auto& key:vars.keysForOwner(owner))vars.remove(key,owner);m_path=path;populate({});m_status->clear();if(path.isEmpty())return;
    QFile file(path);if(!file.exists())return;if(!file.open(QIODevice::ReadOnly)){m_status->setText(file.errorString());return;}const auto doc=QJsonDocument::fromJson(file.readAll());if(doc.object().value("schema").toString()!=QLatin1String("TMSR.Parameters.v1")||!doc.object().value("parameters").isObject()){m_status->setText(QStringLiteral("参数库格式无效，原文件未修改。"));return;}
    const auto stored=doc.object().value("parameters").toObject().toVariantMap();for(const auto& value:stored)if(!scalar(value)){m_status->setText(QStringLiteral("参数库含不支持的复合值，原文件未修改。"));return;}
    populate(stored);QVariantMap values;QString error;if(!collect(values,error)){m_status->setText(error);return;}for(auto it=values.cbegin();it!=values.cend();++it)vars.set(it.key(),it.value(),owner);
}
bool ProjectParameterLibrary::collect(QVariantMap& values,QString& error)const{
    const QRegularExpression name(QStringLiteral("^[\\p{L}_][\\p{L}\\p{N}_.]*$"));values.clear();
    for(int row=0;row<m_table->rowCount();++row){const auto key=m_table->item(row,0)?m_table->item(row,0)->text().trimmed():QString();if(!name.match(key).hasMatch()){error=QStringLiteral("第 %1 行参数名无效。请使用字母、数字、下划线或点，且不能以数字开头。").arg(row+1);return false;}if(values.contains(key)){error=QStringLiteral("参数名重复：%1").arg(key);return false;}const auto existing=PublicVariables::instance().ownerOf(key);if(!existing.isEmpty()&&existing!=owner){error=QStringLiteral("参数名已由系统使用：%1").arg(key);return false;}values.insert(key,typed(m_table->item(row,1)?m_table->item(row,1)->text():QString()));}return true;
}
bool ProjectParameterLibrary::apply(){QVariantMap values;QString error;if(m_path.isEmpty()||!collect(values,error)){m_status->setText(error.isEmpty()?QStringLiteral("请先打开工程。"):error);return false;}if(!writeLibrary(m_path,values)){m_status->setText(QStringLiteral("参数保存失败，请检查目录权限和磁盘空间。"));return false;}auto& vars=PublicVariables::instance();for(const auto& key:vars.keysForOwner(owner))if(!values.contains(key))vars.remove(key,owner);for(auto it=values.cbegin();it!=values.cend();++it)vars.set(it.key(),it.value(),owner);m_dirty=false;m_status->setText(QStringLiteral("已保存 %1 个工程参数。").arg(values.size()));return true;}
bool ProjectParameterLibrary::canLeave(){return !m_dirty||apply();}
void ProjectParameterLibrary::exportLibrary(){QVariantMap values;QString error;if(!collect(values,error)){m_status->setText(error);return;}auto path=QFileDialog::getSaveFileName(this,QStringLiteral("导出参数库"),QStringLiteral("工程参数.json"),QStringLiteral("参数库 (*.json)"));if(!path.isEmpty()&&!writeLibrary(path,values))m_status->setText(QStringLiteral("导出失败。"));}
void ProjectParameterLibrary::importLibrary(){
    QVariantMap current;QString error;if(!collect(current,error)){m_status->setText(error);return;}const auto path=QFileDialog::getOpenFileName(this,QStringLiteral("导入参数库"),QString(),QStringLiteral("参数库 (*.json)"));if(path.isEmpty())return;QFile file(path);if(!file.open(QIODevice::ReadOnly)){m_status->setText(file.errorString());return;}const auto root=QJsonDocument::fromJson(file.readAll()).object();if(root.value("schema").toString()!=QLatin1String("TMSR.Parameters.v1")||!root.value("parameters").isObject()){m_status->setText(QStringLiteral("不是有效的工程参数库。"));return;}
    const auto values=root.value("parameters").toObject().toVariantMap();QStringList duplicates;for(auto it=values.cbegin();it!=values.cend();++it){if(!scalar(it.value())){m_status->setText(QStringLiteral("参数值应为数字、布尔值或表达式文本。"));return;}if(current.contains(it.key()))duplicates<<it.key();}
    if(!duplicates.isEmpty()&&QMessageBox::question(this,QStringLiteral("合并参数库"),QStringLiteral("将覆盖 %1 个同名参数：%2\n是否继续？").arg(duplicates.size()).arg(duplicates.join(QStringLiteral("、"))))!=QMessageBox::Yes)return;
    const bool wasDirty=m_dirty;auto merged=current;for(auto it=values.cbegin();it!=values.cend();++it)merged.insert(it.key(),it.value());populate(merged);QVariantMap checked;if(!collect(checked,error)){populate(current);m_dirty=wasDirty;m_status->setText(error);return;}m_dirty=true;apply();
}
