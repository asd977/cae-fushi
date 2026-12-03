#include "ProjectArchiveDialog.h"
#include <ProjectFileKinds.h>
#include <PublicVariables.h>
#include <QCheckBox>
#include <QDateTime>
#include <QColor>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <functional>
#include <exception>

namespace {
struct Item{QString state,title,path,detail;bool blocking=false;};
struct Scan{QVector<Item> items;QStringList files;QHash<QString,QPair<qint64,QDateTime>> stamps;int errors=0;int warnings=0;qint64 bytes=0;};
QString absolute(const QString& root,const QString& path){return QDir::cleanPath(QDir::isAbsolutePath(path)?path:QDir(root).absoluteFilePath(path));}
bool inside(const QString& root,const QString& path){return path.compare(root,Qt::CaseInsensitive)==0||path.startsWith(root+'/',Qt::CaseInsensitive);}
QString quote(QString value){value.replace('"',QStringLiteral("\"\""));return '"'+value+'"';}
QString projectNameFromManifest(const QString& manifest){
    QFile file(manifest);
    if(file.open(QIODevice::ReadOnly)){
        QXmlStreamReader xml(&file);int depth=0;
        while(!xml.atEnd()){
            xml.readNext();
            if(xml.isStartElement()){
                if(depth==1&&xml.name()==QLatin1String("Name")){
                    const auto name=xml.readElementText().trimmed();
                    if(!name.isEmpty())return name;
                }else ++depth;
            }else if(xml.isEndElement())--depth;
        }
    }
    return QFileInfo(manifest).completeBaseName();
}
QString projectNameError(const QString& name){
    static const QRegularExpression invalid(QStringLiteral(R"([<>:"/\\|?*\x00-\x1f])"));
    static const QRegularExpression reserved(QStringLiteral(R"(^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\..*)?$)"),QRegularExpression::CaseInsensitiveOption);
    if(name.isEmpty())return QStringLiteral("请输入工程名。");
    if(name.size()>120)return QStringLiteral("工程名不能超过120个字符。");
    if(name!=name.trimmed())return QStringLiteral("工程名不能以空格开头或结尾。");
    if(name=="."||name==".."||name.endsWith('.')||invalid.match(name).hasMatch()||reserved.match(name).hasMatch())
        return QStringLiteral("工程名不能包含路径分隔符、Windows保留字符或保留名称，也不能以句点结尾。");
    return {};
}
QString renamedManifest(const QString& source,const QString& destination,const QString& projectName,const QString& root){
    QFile input(source);if(!input.open(QIODevice::ReadOnly))return input.errorString();
    QXmlStreamReader reader(&input);QByteArray data;QXmlStreamWriter writer(&data);writer.setAutoFormatting(true);
    int depth=0;bool named=false,inProjectFiles=false;
    while(!reader.atEnd()){
        reader.readNext();
        if(reader.isStartElement()){
            if(depth==1&&reader.name()==QLatin1String("Name")){
                writer.writeTextElement(QStringLiteral("Name"),projectName);reader.skipCurrentElement();named=true;continue;
            }
            if(depth==2&&inProjectFiles){
                const auto element=reader.name().toString();const auto text=reader.readElementText();
                const auto resolved=absolute(root,QDir::fromNativeSeparators(text));
                writer.writeTextElement(element,!text.trimmed().isEmpty()&&inside(root,resolved)?QDir(root).relativeFilePath(resolved):text);continue;
            }
            if(depth==1&&reader.name()==QLatin1String("ProjectFiles"))inProjectFiles=true;
            ++depth;
        }else if(reader.isEndElement()){
            --depth;
            if(depth==1&&reader.name()==QLatin1String("ProjectFiles"))inProjectFiles=false;
            if(depth==0&&!named)writer.writeTextElement(QStringLiteral("Name"),projectName);
        }
        writer.writeCurrentToken(reader);
    }
    if(reader.hasError()||writer.hasError())return QStringLiteral("无法更新工程主文件中的工程名。");
    QSaveFile output(destination);if(!output.open(QIODevice::WriteOnly))return output.errorString();
    if(output.write(data)!=data.size()||!output.commit())return output.errorString();
    return {};
}
Scan scan(const QString& project,const QString& manifest,bool results,const std::atomic_bool& cancel){
    Scan report;const auto root=QDir(project).canonicalPath();QSet<QString> checked,jsonFiles,xmlFiles;
    auto add=[&](QString state,QString title,QString path,QString detail,bool blocking=false){report.items.append({state,title,path,detail,blocking});report.errors+=blocking;if(state!="正常"&&!blocking)++report.warnings;};
    auto exists=[&](const QString& path,const QString& title,bool required){const auto resolved=absolute(root,path);const QFileInfo info(resolved);const bool ok=info.exists()&&info.isReadable();
        if(required&&inside(root,resolved)&&ProjectFileKinds::archiveExcludedPath(QDir(root).relativeFilePath(resolved),results)){
            add(QStringLiteral("归档范围冲突"),title,resolved,QStringLiteral("当前工程引用了不参与打包的文件，请将该输入移到工程数据目录并更新引用。"),true);return false;
        }
        if(!ok)add(required?QStringLiteral("缺失"):QStringLiteral("参考缺失"),title,resolved,required?QStringLiteral("缺少工程恢复所需文件或文件不可读。"):QStringLiteral("原始来源或可选文件缺失；检查缓存及是否需要重新指定来源。"),required);else add(inside(root,resolved)?QStringLiteral("正常"):QStringLiteral("外部依赖"),title,resolved,inside(root,resolved)?QStringLiteral("文件存在。"):QStringLiteral("位于工程目录外，打包不会自动改写引用。"));return ok;};
    if(root.isEmpty()){add(QStringLiteral("缺失"),QStringLiteral("工程目录"),project,QStringLiteral("目录不存在。"),true);return report;}
    if(!exists(manifest,QStringLiteral("工程主文件"),true))return report;
    QFile input(manifest);if(!input.open(QIODevice::ReadOnly)){add(QStringLiteral("不可读"),QStringLiteral("工程主文件"),manifest,input.errorString(),true);return report;}QXmlStreamReader xml(&input);bool modules=false,validRoot=false;
    while(!xml.atEnd()){xml.readNext();if(xml.isStartElement()){const auto name=xml.name().toString();if(name=="SmartCAEProject")validRoot=true;else if(name=="ProjectFiles")modules=true;else if(modules){const auto text=xml.readElementText().trimmed();if(name=="Surrogate"){if(!QFileInfo::exists(absolute(root,text)))add(QStringLiteral("已停用模块"),name,text,QStringLiteral("代理模型未启用，不作为缺失依赖。"));continue;}if(!text.isEmpty()){const auto path=absolute(root,text);if(exists(path,name,true)&&path.endsWith(".json",Qt::CaseInsensitive))jsonFiles.insert(path);}}}else if(xml.isEndElement()&&xml.name()==QLatin1String("ProjectFiles"))modules=false;}
    if(xml.hasError()||!validRoot)add(QStringLiteral("配置无效"),QStringLiteral("工程XML"),manifest,xml.hasError()?xml.errorString():QStringLiteral("不是SmartCAEProject工程。"),true);
    QDirIterator files(root,QDir::Files|QDir::Dirs|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot,QDirIterator::Subdirectories);
    while(files.hasNext()){if(cancel.load())return report;const auto path=files.next();const auto info=files.fileInfo();const auto relative=QDir(root).relativeFilePath(path);if(relative.startsWith("../")||QDir::isAbsolutePath(relative)){add(QStringLiteral("路径无效"),QStringLiteral("工程文件"),path,QStringLiteral("文件不在工程内。"),true);continue;}
        if(ProjectFileKinds::archiveExcludedPath(relative,results))continue;
        if(info.isSymLink()||info.isJunction()){add(QStringLiteral("链接依赖"),QStringLiteral("文件或目录链接"),path,QStringLiteral("不会跟随目录链接打包，请先将需要的文件实际归档到工程内。"),true);continue;}
        if(!info.isFile())continue;
        report.files<<relative;report.bytes+=info.size();report.stamps.insert(relative,{info.size(),info.lastModified()});
        if(info.suffix().compare("json",Qt::CaseInsensitive)==0&&!ProjectFileKinds::resultPath(relative)&&info.size()<=256LL*1024*1024)jsonFiles.insert(path);
        if(results&&QStringList{"vtm","pvtu","pvtp"}.contains(info.suffix().toLower()))xmlFiles.insert(path);
        if(info.fileName()=="case.yaml"){
            if(!info.isReadable()||info.size()==0)add(QStringLiteral("配置无效"),QStringLiteral("工况配置"),path,QStringLiteral("case.yaml为空或不可读。"),true);
            const QDir setup(QDir(info.absolutePath()).filePath(QStringLiteral("setup")));QStringList meshes;if(QDir(setup.filePath("ThorMesh")).exists())meshes<<setup.filePath("ThorMesh");for(const auto& region:setup.entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot))if(QDir(QDir(region.absoluteFilePath()).filePath("ThorMesh")).exists())meshes<<QDir(region.absoluteFilePath()).filePath("ThorMesh");
            if(meshes.isEmpty())add(QStringLiteral("未配置网格"),QStringLiteral("工况网格"),path,QStringLiteral("未发现setup/ThorMesh；空工况可保留，求解前需要接入网格。"));
            for(const auto& mesh:meshes)for(const auto& name:QStringList{"points","faces","owner","neighbour","boundary"})exists(QDir(mesh).filePath(name),QStringLiteral("工况网格 / ")+name,true);
        }
    }
    const QRegularExpression fileKey(QStringLiteral("(?:^path$|^file$|filePath$|sourcePath$|inputStepPath$|snapshot_file$|mesh_map_file$|cache_file$|brep_file$|cachedBrepFile$|cachedBrepAsset$|resultDir$|resultFile$)"),QRegularExpression::CaseInsensitiveOption);
    std::function<void(const QJsonValue&,const QString&,const QString&,int)> visit;
    visit=[&](const QJsonValue& value,const QString& path,const QString& location,int depth){if(cancel.load()||depth>128)return;if(value.isArray()){int i=0;for(const auto& entry:value.toArray())visit(entry,path,location+'/'+QString::number(i++),depth+1);return;}if(!value.isObject())return;const auto object=value.toObject();for(auto it=object.begin();it!=object.end();++it){if(it.value().isArray()||it.value().isObject()){visit(it.value(),path,location+'/'+it.key(),depth+1);continue;}if(!it.value().isString()||!fileKey.match(it.key()).hasMatch())continue;const auto text=QDir::fromNativeSeparators(it.value().toString().trimmed());if(text.isEmpty()||text.size()>2048||text.contains('\n')||text.contains("://"))continue;
            const bool resultReference=QFileInfo(path).fileName().startsWith("postprocessing",Qt::CaseInsensitive)||it.key().startsWith("result",Qt::CaseInsensitive)||ProjectFileKinds::resultPath(text);if(resultReference&&!results)continue;
            const auto resolved=absolute(root,text);const auto identity=path+'|'+resolved;if(checked.contains(identity))continue;checked.insert(identity);const bool origin=it.key().compare("path",Qt::CaseInsensitive)==0||it.key().contains("source",Qt::CaseInsensitive)||it.key()=="inputStepPath";
            if(!inside(root,resolved)&&!origin){add(QStringLiteral("外部必需依赖"),QFileInfo(path).fileName()+location+'/'+it.key(),resolved,QStringLiteral("请先归档到工程内并更新引用后再打包。"),true);continue;}
            exists(resolved,QFileInfo(path).fileName()+location+'/'+it.key(),!origin);
        }};
    for(const auto& path:jsonFiles){if(cancel.load())return report;QFile file(path);if(!file.open(QIODevice::ReadOnly)){add(QStringLiteral("不可读"),QStringLiteral("JSON配置"),path,file.errorString(),true);continue;}if(file.size()>256LL*1024*1024){add(QStringLiteral("未检查"),QStringLiteral("大型JSON配置"),path,QStringLiteral("超过256MB，未完整解析。"),true);continue;}QJsonParseError error;const auto doc=QJsonDocument::fromJson(file.readAll(),&error);if(error.error!=QJsonParseError::NoError){add(QStringLiteral("配置无效"),QStringLiteral("JSON配置"),path,error.errorString(),true);continue;}visit(doc.isObject()?QJsonValue(doc.object()):QJsonValue(doc.array()),path,{},0);}
    for(const auto& path:xmlFiles){if(cancel.load())return report;QFile file(path);if(!file.open(QIODevice::ReadOnly)){exists(path,QStringLiteral("VTK索引"),true);continue;}QXmlStreamReader reader(&file);while(!reader.atEnd()){reader.readNext();if(reader.isStartElement()&&reader.attributes().hasAttribute("file")){const auto text=reader.attributes().value("file").toString();if(!text.isEmpty())exists(absolute(QFileInfo(path).absolutePath(),text),QStringLiteral("VTK数据块"),true);}}if(reader.hasError())add(QStringLiteral("配置无效"),QStringLiteral("VTK索引"),path,reader.errorString(),true);}
    return report;
}
QString archive(const Scan& report,const QString& root,const QString& destination,const std::atomic_bool& cancel,
                const QString& projectName={},const QString& manifest={}){
    QTemporaryDir workspace;if(!workspace.isValid())return QStringLiteral("无法创建打包清单目录。");
    const auto temporaryPath=workspace.filePath(QStringLiteral("project.zip"));
    const bool rename=!projectName.isEmpty();QString manifestRelative,manifestCopy;
    if(rename){
        const auto nameError=projectNameError(projectName);if(!nameError.isEmpty())return nameError;
        manifestRelative=QDir(root).relativeFilePath(QFileInfo(manifest).absoluteFilePath());
        if(manifest.isEmpty()||!report.files.contains(manifestRelative))return QStringLiteral("工程主文件不在打包清单中。");
        manifestCopy=workspace.filePath(QStringLiteral("renamed-project.xml"));
        const auto error=renamedManifest(manifest,manifestCopy,projectName,root);if(!error.isEmpty())return error;
    }
    QJsonArray entries;QSet<QString> entryNames;
    for(const auto& relative:report.files){
        const bool isManifest=rename&&relative==manifestRelative;
        const auto entry=(rename?projectName+'/':QString())+(isManifest?projectName+QStringLiteral(".xml"):relative);
        if(entryNames.contains(entry.toLower()))return QStringLiteral("打包后的工程文件名冲突：%1，请更换工程名。").arg(entry);
        entryNames.insert(entry.toLower());
        entries.append(QJsonObject{{QStringLiteral("source"),isManifest?manifestCopy:QDir(root).absoluteFilePath(relative)},
                                   {QStringLiteral("entry"),entry}});
    }
    QString program;QStringList arguments;
#ifdef Q_OS_WIN
    // Windows tar interprets its file list using the system ANSI code page.
    // .NET ZipArchive preserves Unicode paths and UTF-8 entry names directly.
    program=QDir(qEnvironmentVariable("WINDIR",QStringLiteral("C:/Windows"))).filePath(QStringLiteral("System32/WindowsPowerShell/v1.0/powershell.exe"));
    if(!QFileInfo::exists(program))return QStringLiteral("未找到系统ZIP打包组件Windows PowerShell。");
    QFile config(workspace.filePath(QStringLiteral("archive.json")));
    if(!config.open(QIODevice::WriteOnly))return config.errorString();
    const auto configBytes=QJsonDocument(QJsonObject{{QStringLiteral("destination"),temporaryPath},{QStringLiteral("files"),entries}}).toJson(QJsonDocument::Compact);
    if(config.write(configBytes)!=configBytes.size())return config.errorString();config.close();
    QFile script(workspace.filePath(QStringLiteral("archive.ps1")));
    if(!script.open(QIODevice::WriteOnly))return script.errorString();
    const QByteArray scriptBytes=R"PS(param([string]$ConfigPath)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
$archiveConfig = Get-Content -LiteralPath $ConfigPath -Raw -Encoding UTF8 | ConvertFrom-Json
$archiveOutput = [IO.File]::Open($archiveConfig.destination, [IO.FileMode]::CreateNew)
try {
    $archiveZip = [IO.Compression.ZipArchive]::new($archiveOutput, [IO.Compression.ZipArchiveMode]::Create, $true, [Text.Encoding]::UTF8)
    try {
        foreach ($archiveFile in $archiveConfig.files) {
            $archiveEntry = $archiveZip.CreateEntry($archiveFile.entry, [IO.Compression.CompressionLevel]::Optimal)
            $archiveInput = [IO.File]::OpenRead($archiveFile.source)
            try {
                $archiveStream = $archiveEntry.Open()
                try { $archiveInput.CopyTo($archiveStream) } finally { $archiveStream.Dispose() }
            } finally { $archiveInput.Dispose() }
        }
    } finally { $archiveZip.Dispose() }
} finally { $archiveOutput.Dispose() }
)PS";
    if(script.write(scriptBytes)!=scriptBytes.size())return script.errorString();script.close();
    arguments={QStringLiteral("-NoProfile"),QStringLiteral("-NonInteractive"),QStringLiteral("-ExecutionPolicy"),QStringLiteral("Bypass"),QStringLiteral("-File"),script.fileName(),QStringLiteral("-ConfigPath"),config.fileName()};
#else
    program=QStandardPaths::findExecutable(QStringLiteral("bsdtar"));if(program.isEmpty())return QStringLiteral("未找到系统ZIP打包工具bsdtar。");
    const auto stage=workspace.filePath(QStringLiteral("entries"));
    QFile list(workspace.filePath(QStringLiteral("files.list")));if(!list.open(QIODevice::WriteOnly))return list.errorString();
    for(const auto& value:entries){
        const auto entry=value.toObject();const auto name=entry.value(QStringLiteral("entry")).toString();
        const auto path=QDir(stage).filePath(name);if(!QDir().mkpath(QFileInfo(path).absolutePath()))return QStringLiteral("无法准备工程目录。");
        if(!QFile::link(entry.value(QStringLiteral("source")).toString(),path))return QStringLiteral("无法准备打包文件：%1").arg(name);
        const auto bytes=(QStringLiteral("./")+name).toUtf8();if(list.write(bytes)!=bytes.size()||list.write("\0",1)!=1)return list.errorString();
    }
    list.close();
    arguments={QStringLiteral("-a"),QStringLiteral("-h"),QStringLiteral("-cf"),temporaryPath,QStringLiteral("-C"),stage,QStringLiteral("--null"),QStringLiteral("-T"),list.fileName(),QStringLiteral("--no-recursion")};
#endif
    QProcess process;process.setProcessChannelMode(QProcess::MergedChannels);process.start(program,arguments);if(!process.waitForStarted(10000))return process.errorString();QByteArray output;
    while(!process.waitForFinished(100)){output+=process.readAll();if(output.size()>8192)output=output.right(8192);if(cancel.load()){process.kill();process.waitForFinished(5000);return QStringLiteral("已取消打包。");}}
    output+=process.readAll();if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0)return QStringLiteral("ZIP打包失败：%1").arg(QString::fromLocal8Bit(output.right(8192)));
    for(auto it=report.stamps.cbegin();it!=report.stamps.cend();++it){const QFileInfo current(QDir(root).filePath(it.key()));if(current.size()!=it.value().first||current.lastModified()!=it.value().second)return QStringLiteral("打包期间文件发生变化，请重新保存后打包：%1").arg(it.key());}
    QFile input(temporaryPath);if(!input.open(QIODevice::ReadOnly)||input.size()==0)return QStringLiteral("未生成有效归档文件。");QSaveFile target(destination);if(!target.open(QIODevice::WriteOnly))return target.errorString();while(!input.atEnd()){if(cancel.load())return QStringLiteral("已取消打包。");const auto bytes=input.read(1024*1024);if(bytes.isEmpty()&&input.error()!=QFile::NoError)return input.errorString();if(target.write(bytes)!=bytes.size())return target.errorString();}if(cancel.load())return QStringLiteral("已取消打包。");return target.commit()?QString():target.errorString();
}
}
ProjectArchiveDialog::ProjectArchiveDialog(const QString& root,const QString& manifest,QWidget* parent):QDialog(parent),m_root(root),m_manifest(manifest){
    setWindowTitle(QStringLiteral("工程检查与打包"));resize(900,540);setWindowModality(Qt::ApplicationModal);
    PublicVariables::instance().set(QStringLiteral("project.archive.busy"),true,QStringLiteral("project-file-tools"));
    auto* layout=new QVBoxLayout(this);
    auto* nameRow=new QHBoxLayout;layout->addLayout(nameRow);
    auto* nameLabel=new QLabel(QStringLiteral("工程名"),this);nameRow->addWidget(nameLabel);
    m_name=new QLineEdit(this);m_name->setObjectName(QStringLiteral("archiveProjectName"));
    m_name->setMaxLength(120);m_name->setClearButtonEnabled(true);m_name->setText(projectNameFromManifest(manifest));
    nameLabel->setBuddy(m_name);nameRow->addWidget(m_name,1);
    m_results=new QCheckBox(QStringLiteral("包含求解结果和历史时间步"),this);m_results->setChecked(false);layout->addWidget(m_results);
    auto* buttons=new QHBoxLayout;layout->addLayout(buttons);m_check=new QPushButton(QStringLiteral("检查文件"),this);m_package=new QPushButton(QStringLiteral("打包ZIP…"),this);m_export=new QPushButton(QStringLiteral("导出检查清单…"),this);m_stop=new QPushButton(QStringLiteral("停止"),this);m_stop->setEnabled(false);m_export->setEnabled(false);for(auto* button:{m_check,m_package,m_export,m_stop})buttons->addWidget(button);
    m_table=new QTableWidget(0,4,this);m_table->setHorizontalHeaderLabels({QStringLiteral("状态"),QStringLiteral("项目"),QStringLiteral("文件路径"),QStringLiteral("说明")});m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);m_table->horizontalHeader()->setStretchLastSection(true);m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);layout->addWidget(m_table,1);m_status=new QLabel(QStringLiteral("检查已保存的XML/JSON引用、案例网格与VTK数据块；外部源文件仅列出，暂不自动修复或改写引用。"),this);m_status->setWordWrap(true);layout->addWidget(m_status);
    connect(m_check,&QPushButton::clicked,this,[this]{start(false);});connect(m_package,&QPushButton::clicked,this,[this]{start(true);});connect(m_stop,&QPushButton::clicked,this,[this]{if(m_cancel)m_cancel->store(true);});connect(m_export,&QPushButton::clicked,this,[this]{exportReport();});connect(m_results,&QCheckBox::toggled,this,[this]{m_table->setRowCount(0);m_export->setEnabled(false);m_status->setText(QStringLiteral("检查范围已改变，请重新检查。"));});QTimer::singleShot(0,this,[this]{start(false);});
}
ProjectArchiveDialog::~ProjectArchiveDialog(){if(m_cancel)m_cancel->store(true);if(m_thread){m_thread->wait();delete m_thread;}PublicVariables::instance().set(QStringLiteral("project.archive.busy"),false,QStringLiteral("project-file-tools"));}
void ProjectArchiveDialog::reject(){if(m_thread){m_closePending=true;m_cancel->store(true);m_status->setText(QStringLiteral("正在停止…"));return;}QDialog::reject();}
void ProjectArchiveDialog::start(bool package){
    if(m_thread)return;
    QString destination,packageName;
    if(package){
        packageName=m_name->text().trimmed();
        auto nameError=projectNameError(packageName);
        if(!nameError.isEmpty()){m_status->setText(nameError);m_name->setFocus();return;}
        m_name->setText(packageName);
        destination=QFileDialog::getSaveFileName(this,QStringLiteral("打包工程"),
            QDir(QFileInfo(m_root).absolutePath()).filePath(packageName+QStringLiteral(".zip")),QStringLiteral("ZIP工程包 (*.zip)"));
        if(destination.isEmpty())return;
        if(!destination.endsWith(QStringLiteral(".zip"),Qt::CaseInsensitive))destination+=QStringLiteral(".zip");
        // A different filename chosen in Save As becomes the same project name
        // for the folder, manifest filename and manifest display name.
        packageName=QFileInfo(destination).completeBaseName();nameError=projectNameError(packageName);
        if(!nameError.isEmpty()){m_status->setText(nameError);m_name->setFocus();return;}
        m_name->setText(packageName);
        const auto parent=QFileInfo(destination).dir().canonicalPath();
        if(inside(QDir(m_root).canonicalPath(),parent)){
            m_status->setText(QStringLiteral("请将工程包保存到工程目录之外，避免把归档自身包含进去。"));return;
        }
    }
    m_name->setEnabled(false);m_check->setEnabled(false);m_package->setEnabled(false);m_results->setEnabled(false);m_export->setEnabled(false);m_stop->setEnabled(true);
    m_status->setText(package?QStringLiteral("正在检查并打包…"):QStringLiteral("正在检查工程文件…"));
    m_cancel=std::make_shared<std::atomic_bool>(false);const auto cancel=m_cancel;
    auto report=std::make_shared<Scan>();auto error=std::make_shared<QString>();
    const auto root=m_root,manifest=m_manifest;const bool results=m_results->isChecked();
    m_thread=QThread::create([=]{
        try{
            *report=scan(root,manifest,results,*cancel);
            if(package&&!cancel->load()){
                if(report->errors)*error=QStringLiteral("存在 %1 项必需文件或配置问题，未生成工程包。请先修正。外部原始来源等提示项可按说明处理。").arg(report->errors);
                else *error=archive(*report,root,destination,*cancel,packageName,manifest);
            }
        }catch(const std::exception& exception){*error=QString::fromUtf8(exception.what());}
        catch(...){*error=QStringLiteral("工程检查或打包失败。");}
    });
    auto* thread=m_thread;
    connect(thread,&QThread::finished,this,[this,thread,report,error,cancel,package,destination]{
        m_thread=nullptr;thread->deleteLater();m_name->setEnabled(true);m_check->setEnabled(true);m_package->setEnabled(true);m_results->setEnabled(true);m_stop->setEnabled(false);
        m_table->setRowCount(0);
        for(const auto& item:report->items){
            const int row=m_table->rowCount();m_table->insertRow(row);QStringList values{item.state,item.title,item.path,item.detail};
            for(int c=0;c<values.size();++c){auto* cell=new QTableWidgetItem(values[c]);cell->setToolTip(values[c]);if(item.blocking)cell->setForeground(QColor("#B03838"));m_table->setItem(row,c,cell);}
        }
        m_export->setEnabled(m_table->rowCount()>0);
        m_status->setText(cancel->load()?QStringLiteral("已停止，未发布不完整工程包。"):!error->isEmpty()?*error:package?
            QStringLiteral("工程已打包：%1（%2 个文件）").arg(destination).arg(report->files.size()):
            QStringLiteral("检查完成：%1 项必需问题，%2 项提示；归档范围 %3 个文件，约 %4 MiB。").arg(report->errors).arg(report->warnings).arg(report->files.size()).arg(report->bytes/1024.0/1024.0,0,'f',1));
        if(m_closePending)QDialog::reject();
    });
    thread->start();
}
void ProjectArchiveDialog::exportReport(){const auto path=QFileDialog::getSaveFileName(this,QStringLiteral("导出工程检查清单"),QStringLiteral("工程文件检查.csv"),QStringLiteral("CSV文件 (*.csv)"));if(path.isEmpty())return;QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)){m_status->setText(file.errorString());return;}QTextStream stream(&file);stream.setGenerateByteOrderMark(true);stream<<QStringLiteral("状态,项目,文件路径,说明\r\n");for(int row=0;row<m_table->rowCount();++row){QStringList values;for(int c=0;c<4;++c)values<<quote(m_table->item(row,c)->text());stream<<values.join(',')<<"\r\n";}stream.flush();if(stream.status()!=QTextStream::Ok||!file.commit())m_status->setText(QStringLiteral("检查清单导出失败。"));else m_status->setText(QStringLiteral("检查清单已导出。"));}
