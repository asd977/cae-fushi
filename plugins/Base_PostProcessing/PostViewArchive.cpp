#include "PostViewArchive.h"
#include "PostVisualUtils.h"
#include "PostResultSelectionUtils.h"
#include "ResultDisplayNames.h"
#include "ResultExportDialog.h"
#include "ResultAnalysisDialog.h"
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <ProjectOpenState.h>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>
#include <vtkCamera.h>
#include <vtkImageData.h>
#include <vtkRenderer.h>
#include <vtkRenderWindow.h>
#include <vtkWindowToImageFilter.h>
#include <cmath>

namespace {
QString project(){return PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();}
QString bookmarkPath(){const auto root=project();return root.isEmpty()?QString():QDir(root).filePath(QStringLiteral("view-bookmarks.json"));}
QJsonObject read(const QString& path){QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};return QJsonDocument::fromJson(file.readAll()).object();}
bool write(const QString& path,const QJsonObject& object){if(path.isEmpty())return false;QSaveFile file(path);const auto bytes=QJsonDocument(object).toJson();return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit();}
QJsonArray vector(const double* values){return {values[0],values[1],values[2]};}
bool readVector(const QJsonObject& object,const char* key,double* out){const auto a=object.value(key).toArray();if(a.size()!=3)return false;for(int i=0;i<3;++i){if(!a[i].isDouble()||!std::isfinite(a[i].toDouble()))return false;out[i]=a[i].toDouble();}return true;}
}
PostViewArchive::PostViewArchive(VisualWidgetService* service,QWidget* parent):QWidget(parent)
{
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
    auto* group=new QGroupBox(QStringLiteral("视图模板"),this);auto* contents=new QVBoxLayout(group);layout->addWidget(group);
    auto* bookmarks=new QComboBox(group);bookmarks->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);bookmarks->setMinimumContentsLength(10);contents->addWidget(bookmarks);
    auto refresh=[bookmarks]{const auto kept=bookmarks->currentText();const QSignalBlocker blocker(bookmarks);bookmarks->clear();const auto values=read(bookmarkPath());for(auto it=values.begin();it!=values.end();++it)bookmarks->addItem(it.key());const int i=bookmarks->findText(kept);if(i>=0)bookmarks->setCurrentIndex(i);};
    auto* row=new QHBoxLayout;contents->addLayout(row);
    auto* save=new QPushButton(QStringLiteral("保存视角…"),group);auto* restore=new QPushButton(QStringLiteral("恢复"),group);auto* remove=new QPushButton(QStringLiteral("删除"),group);
    row->addWidget(save);row->addWidget(restore);row->addWidget(remove);
    auto error=[this](const QString& text){QMessageBox::warning(this,QStringLiteral("视图归档"),text);};
    connect(save,&QPushButton::clicked,this,[=]{
        if(!service||!service->renderer()||project().isEmpty()){error(QStringLiteral("请先打开工程。"));return;}
        bool ok=false;const auto name=QInputDialog::getText(this,QStringLiteral("保存视角"),QStringLiteral("名称"),QLineEdit::Normal,QString(),&ok).trimmed();if(!ok||name.isEmpty())return;
        auto values=read(bookmarkPath());if(values.contains(name)&&QMessageBox::question(this,QStringLiteral("覆盖视角"),QStringLiteral("同名视角已存在，是否覆盖？"))!=QMessageBox::Yes)return;
        auto* c=service->renderer()->GetActiveCamera();QJsonObject camera{{"position",vector(c->GetPosition())},{"focal",vector(c->GetFocalPoint())},{"up",vector(c->GetViewUp())},{"parallel",bool(c->GetParallelProjection())},{"scale",c->GetParallelScale()},{"angle",c->GetViewAngle()}};
        values.insert(name,camera);if(!write(bookmarkPath(),values))error(QStringLiteral("视角保存失败。"));refresh();bookmarks->setCurrentText(name);
    });
    connect(restore,&QPushButton::clicked,this,[=]{
        if(!service||!service->renderer())return;const auto state=read(bookmarkPath()).value(bookmarks->currentText()).toObject();
        double position[3],focal[3],up[3];if(!readVector(state,"position",position)||!readVector(state,"focal",focal)||!readVector(state,"up",up)){error(QStringLiteral("该视角不存在或数据无效。"));return;}
        const double scale=state.value("scale").toDouble(1),angle=state.value("angle").toDouble(30);if(!std::isfinite(scale)||scale<=0||!std::isfinite(angle)||angle<=0||angle>=180)return;
        auto* camera=service->renderer()->GetActiveCamera();camera->SetPosition(position);camera->SetFocalPoint(focal);camera->SetViewUp(up);camera->SetParallelProjection(state.value("parallel").toBool());camera->SetParallelScale(scale);camera->SetViewAngle(angle);service->renderer()->ResetCameraClippingRange();service->render();
    });
    connect(remove,&QPushButton::clicked,this,[=]{auto values=read(bookmarkPath());if(values.contains(bookmarks->currentText())){values.remove(bookmarks->currentText());if(!write(bookmarkPath(),values))error(QStringLiteral("视角删除失败。"));}refresh();});
    auto* image=new QPushButton(QStringLiteral("导出当前视图（PNG）…"),group);contents->addWidget(image);
    image->setObjectName(QStringLiteral("postExportPNG"));
    connect(image,&QPushButton::clicked,this,[=]{
        if(!service||!service->renderWindow())return;const QString path=QFileDialog::getSaveFileName(this,QStringLiteral("导出当前视图"),project()+QStringLiteral("/结果视图.png"),QStringLiteral("PNG 图片 (*.png)"));if(path.isEmpty())return;
        service->render();auto capture=vtkSmartPointer<vtkWindowToImageFilter>::New();capture->SetInput(service->renderWindow());capture->SetInputBufferTypeToRGB();capture->ReadFrontBufferOff();capture->Update();
        auto* pixels=capture->GetOutput();const int* dims=pixels->GetDimensions();QImage img(static_cast<const uchar*>(pixels->GetScalarPointer()),dims[0],dims[1],dims[0]*3,QImage::Format_RGB888);
        QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)||!img.mirrored().save(&file,"PNG")||!file.commit())error(QStringLiteral("图片导出失败。"));
    });
    auto* templateRow=new QHBoxLayout;contents->addLayout(templateRow);
    auto* favorites=new QComboBox(group);favorites->setMinimumContentsLength(10);favorites->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);contents->addWidget(favorites);
    auto refreshFavorites=[favorites]{const auto kept=favorites->currentData().toString();const QSignalBlocker blocker(favorites);favorites->clear();const auto root=project();if(root.isEmpty())return;const auto values=read(QDir(root).filePath(QStringLiteral("result-favorites.json")));for(auto it=values.begin();it!=values.end();++it)favorites->addItem(ResultDisplayNames::displayName(it.key()),it.key());const int index=favorites->findData(kept);if(index>=0)favorites->setCurrentIndex(index);};
    auto* favoriteRow=new QHBoxLayout;contents->addLayout(favoriteRow);auto* addFavorite=new QPushButton(QStringLiteral("收藏当前变量"),group);auto* useFavorite=new QPushButton(QStringLiteral("切换云图变量"),group);auto* removeFavorite=new QPushButton(QStringLiteral("移除"),group);favoriteRow->addWidget(addFavorite);favoriteRow->addWidget(useFavorite);favoriteRow->addWidget(removeFavorite);
    connect(addFavorite,&QPushButton::clicked,this,[=]{if(project().isEmpty())return;const auto context=postDisplayFieldContext();if(!context.valid){error(QStringLiteral("请先显示一个结果变量。"));return;}const auto path=QDir(project()).filePath(QStringLiteral("result-favorites.json"));auto values=read(path);values.insert(context.fieldName,true);if(!write(path,values))error(QStringLiteral("变量收藏保存失败。"));refreshFavorites();});
    connect(removeFavorite,&QPushButton::clicked,this,[=]{if(project().isEmpty())return;const auto path=QDir(project()).filePath(QStringLiteral("result-favorites.json"));auto values=read(path);values.remove(favorites->currentData().toString());if(!write(path,values))error(QStringLiteral("变量收藏保存失败。"));refreshFavorites();});
    connect(useFavorite,&QPushButton::clicked,this,[=]{const auto name=favorites->currentData().toString();if(name.isEmpty())return;PostResultSelectionUtils::sharedResultSelection().fieldName=name;EventManager::instance().sendEvent(QStringLiteral("post.favorite.apply"),{{QStringLiteral("field"),name}});});
    EventManager::instance().registerHandler(QString::fromLatin1(ProjectOpenState::finishedEvent),this,[refreshFavorites](const QVariantMap&){refreshFavorites();});
    connect(addFavorite,&QPushButton::pressed,this,refreshFavorites);refreshFavorites();
    auto* saveStyle=new QPushButton(QStringLiteral("保存显示模板…"),group);auto* loadStyle=new QPushButton(QStringLiteral("应用显示模板…"),group);templateRow->addWidget(saveStyle);templateRow->addWidget(loadStyle);
    connect(saveStyle,&QPushButton::clicked,this,[=]{const QString path=QFileDialog::getSaveFileName(this,QStringLiteral("保存显示模板"),project()+QStringLiteral("/显示模板.json"),QStringLiteral("JSON 文件 (*.json)"));if(path.isEmpty())return;if(!write(path,QJsonObject{{"schema",QStringLiteral("TMSR.DisplayTemplate.v1")},{"display_settings",savePostDisplaySettings()}}))error(QStringLiteral("显示模板保存失败。"));});
    connect(loadStyle,&QPushButton::clicked,this,[=]{const QString path=QFileDialog::getOpenFileName(this,QStringLiteral("应用显示模板"),project(),QStringLiteral("JSON 文件 (*.json)"));if(path.isEmpty())return;const auto root=read(path);if(root.value("schema").toString()!=QLatin1String("TMSR.DisplayTemplate.v1")||!root.value("display_settings").isObject()){error(QStringLiteral("不是有效的 TMSR 显示模板。"));return;}loadPostDisplaySettings(root.value("display_settings").toObject());postDisplaySettingsAuthoritative()=true;notifyPostDisplaySettingsChanged(QStringLiteral("template"));});
    // Refresh only on explicit open; never poll/reposition the user's view.
    EventManager::instance().registerHandler(QString::fromLatin1(ProjectOpenState::finishedEvent),this,[refresh](const QVariantMap&){refresh();});
    connect(save,&QPushButton::pressed,this,refresh);connect(restore,&QPushButton::pressed,this,refresh);connect(remove,&QPushButton::pressed,this,refresh);
    refresh();
}
