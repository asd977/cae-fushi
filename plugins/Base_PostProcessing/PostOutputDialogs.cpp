#include "PostOutputDialogs.h"
#include "PostVisualUtils.h"

#include <PublicConstants.h>
#include <PublicVariables.h>

#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>

#include <vtkCamera.h>
#include <vtkImageData.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkSmartPointer.h>
#include <vtkWindowToImageFilter.h>

#include <cmath>

namespace {
QString projectDirectory()
{
    return PublicVariables::instance().get(PublicConstants::kProjectDirectoryKey).toString();
}

QString viewTemplatePath()
{
    const QString directory = projectDirectory();
    return directory.isEmpty() ? QString() : QDir(directory).filePath(QStringLiteral("view-bookmarks.json"));
}

QJsonObject readTemplates(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool saveTemplates(const QString& path, const QJsonObject& templates)
{
    if (path.isEmpty()) return false;
    QSaveFile output(path);
    const QByteArray bytes = QJsonDocument(templates).toJson();
    return output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size()
           && output.commit();
}

QJsonArray cameraVector(const double* value)
{
    return QJsonArray{value[0], value[1], value[2]};
}

bool readCameraVector(const QJsonObject& object, const char* name, double* result)
{
    const QJsonArray values = object.value(QLatin1String(name)).toArray();
    if (values.size() != 3) return false;
    for (int index = 0; index < 3; ++index) {
        if (!values.at(index).isDouble() || !std::isfinite(values.at(index).toDouble())) return false;
        result[index] = values.at(index).toDouble();
    }
    return true;
}

QLabel* hintLabel(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    return label;
}
}

void showPostViewTemplateDialog(VisualWidgetService* service, QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("视图模板"));
    dialog.setMinimumWidth(420);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(hintLabel(QStringLiteral("保存当前视角和显示样式，以后可以一键恢复。不包含计算结果数据。"), &dialog));

    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* name = new QLineEdit(&dialog);
    name->setPlaceholderText(QStringLiteral("例如：堆芯整体视图"));
    form->addRow(QStringLiteral("新模板名称"), name);
    auto* saved = new QComboBox(&dialog);
    form->addRow(QStringLiteral("已保存模板"), saved);
    auto* status = hintLabel(QString(), &dialog);
    layout->addWidget(status);

    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    auto* save = new QPushButton(QStringLiteral("保存当前视图"), &dialog);
    auto* apply = new QPushButton(QStringLiteral("应用"), &dialog);
    auto* remove = new QPushButton(QStringLiteral("删除"), &dialog);
    row->addWidget(save);
    row->addWidget(apply);
    row->addWidget(remove);
    auto* bottom = new QHBoxLayout;
    layout->addLayout(bottom);
    bottom->addStretch();
    auto* close = new QPushButton(QStringLiteral("关闭"), &dialog);
    bottom->addWidget(close);
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);

    auto refresh = [&](const QString& choose = QString()) {
        const QString previous = choose.isEmpty() ? saved->currentData().toString() : choose;
        saved->clear();
        saved->addItem(QStringLiteral("请选择已保存的模板"), QString());
        const QJsonObject templates = readTemplates(viewTemplatePath());
        for (auto it = templates.begin(); it != templates.end(); ++it)
            saved->addItem(it.key(), it.key());
        const int index = saved->findData(previous);
        saved->setCurrentIndex(index >= 0 ? index : 0);
        apply->setEnabled(!saved->currentData().toString().isEmpty());
        remove->setEnabled(!saved->currentData().toString().isEmpty());
    };
    QObject::connect(saved, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog,
                     [&](int) {
                         const bool selected = !saved->currentData().toString().isEmpty();
                         apply->setEnabled(selected);
                         remove->setEnabled(selected);
                     });

    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        if (!service || !service->renderer() || viewTemplatePath().isEmpty()) {
            QMessageBox::warning(&dialog, QStringLiteral("视图模板"), QStringLiteral("请先打开工程和图形视图。"));
            return;
        }
        const QString label = name->text().trimmed();
        if (label.isEmpty()) {
            QMessageBox::information(&dialog, QStringLiteral("视图模板"), QStringLiteral("请先输入模板名称。"));
            name->setFocus();
            return;
        }
        QJsonObject templates = readTemplates(viewTemplatePath());
        if (templates.contains(label) &&
            QMessageBox::question(&dialog, QStringLiteral("覆盖模板"),
                                  QStringLiteral("同名模板已存在，是否覆盖？")) != QMessageBox::Yes) return;
        vtkCamera* camera = service->renderer()->GetActiveCamera();
        if (!camera) return;
        QJsonObject view{{QStringLiteral("position"), cameraVector(camera->GetPosition())},
                         {QStringLiteral("focal"), cameraVector(camera->GetFocalPoint())},
                         {QStringLiteral("up"), cameraVector(camera->GetViewUp())},
                         {QStringLiteral("parallel"), bool(camera->GetParallelProjection())},
                         {QStringLiteral("scale"), camera->GetParallelScale()},
                         {QStringLiteral("angle"), camera->GetViewAngle()},
                         {QStringLiteral("display_settings"), savePostDisplaySettings()}};
        templates.insert(label, view);
        if (!saveTemplates(viewTemplatePath(), templates)) {
            QMessageBox::warning(&dialog, QStringLiteral("视图模板"), QStringLiteral("保存失败，请检查工程目录权限。"));
            return;
        }
        refresh(label);
        status->setText(QStringLiteral("已保存“%1”。模板保存在当前工程中。 ").arg(label).trimmed());
    });

    QObject::connect(apply, &QPushButton::clicked, &dialog, [&] {
        if (!service || !service->renderer()) {
            QMessageBox::warning(&dialog, QStringLiteral("视图模板"), QStringLiteral("没有可用的图形视图。"));
            return;
        }
        const QString label = saved->currentData().toString();
        if (label.isEmpty()) return;
        const QJsonObject view = readTemplates(viewTemplatePath()).value(label).toObject();
        double position[3], focal[3], up[3];
        if (!readCameraVector(view, "position", position) ||
            !readCameraVector(view, "focal", focal) ||
            !readCameraVector(view, "up", up)) {
            QMessageBox::warning(&dialog, QStringLiteral("视图模板"), QStringLiteral("模板中的视角数据无效。"));
            return;
        }
        const double scale = view.value(QStringLiteral("scale")).toDouble(1.0);
        const double angle = view.value(QStringLiteral("angle")).toDouble(30.0);
        if (!std::isfinite(scale) || scale <= 0.0 ||
            !std::isfinite(angle) || angle <= 0.0 || angle >= 180.0) {
            QMessageBox::warning(&dialog, QStringLiteral("视图模板"), QStringLiteral("模板中的相机参数无效。"));
            return;
        }
        vtkCamera* camera = service->renderer()->GetActiveCamera();
        camera->SetPosition(position);
        camera->SetFocalPoint(focal);
        camera->SetViewUp(up);
        camera->SetParallelProjection(view.value(QStringLiteral("parallel")).toBool());
        camera->SetParallelScale(scale);
        camera->SetViewAngle(angle);
        service->renderer()->ResetCameraClippingRange();
        // Existing camera-only bookmarks remain readable. New templates also
        // restore the corresponding color bar and view appearance settings.
        if (view.value(QStringLiteral("display_settings")).isObject()) {
            loadPostDisplaySettings(view.value(QStringLiteral("display_settings")).toObject());
            postDisplaySettingsAuthoritative() = true;
            notifyPostDisplaySettingsChanged(QStringLiteral("view-template"));
        }
        service->render();
        status->setText(QStringLiteral("已应用“%1”。").arg(label));
    });

    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        const QString label = saved->currentData().toString();
        if (label.isEmpty()) return;
        if (QMessageBox::question(&dialog, QStringLiteral("删除模板"),
                                  QStringLiteral("确定删除“%1”？").arg(label)) != QMessageBox::Yes) return;
        QJsonObject templates = readTemplates(viewTemplatePath());
        templates.remove(label);
        if (!saveTemplates(viewTemplatePath(), templates)) {
            QMessageBox::warning(&dialog, QStringLiteral("视图模板"), QStringLiteral("删除失败，请检查文件权限。"));
            return;
        }
        refresh();
        status->setText(QStringLiteral("已删除“%1”。").arg(label));
    });
    refresh();
    dialog.exec();
}

void showPostImageExportDialog(VisualWidgetService* service, QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("导出图片"));
    dialog.setMinimumWidth(450);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(hintLabel(QStringLiteral("将当前图形区显示的内容保存为 PNG 图片（不含菜单和设置面板）。"), &dialog));
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* path = new QLineEdit(&dialog);
    const QString directory = projectDirectory().isEmpty() ? QDir::homePath() : projectDirectory();
    path->setText(QDir(directory).filePath(QStringLiteral("结果视图.png")));
    auto* browse = new QPushButton(QStringLiteral("浏览…"), &dialog);
    auto* location = new QWidget(&dialog);
    auto* locationLayout = new QHBoxLayout(location);
    locationLayout->setContentsMargins(0, 0, 0, 0);
    locationLayout->addWidget(path, 1);
    locationLayout->addWidget(browse);
    form->addRow(QStringLiteral("保存位置"), location);
    form->addRow(QStringLiteral("格式"), hintLabel(QStringLiteral("PNG 图片"), &dialog));
    auto* status = hintLabel(QString(), &dialog);
    layout->addWidget(status);
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    row->addStretch();
    auto* save = new QPushButton(QStringLiteral("导出图片"), &dialog);
    save->setDefault(true);
    auto* close = new QPushButton(QStringLiteral("关闭"), &dialog);
    row->addWidget(save);
    row->addWidget(close);
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);

    QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
        const QString selected = QFileDialog::getSaveFileName(
            &dialog, QStringLiteral("选择图片保存位置"), path->text(), QStringLiteral("PNG 图片 (*.png)"));
        if (!selected.isEmpty()) path->setText(selected);
    });
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        if (!service || !service->renderWindow()) {
            QMessageBox::warning(&dialog, QStringLiteral("导出图片"), QStringLiteral("没有可导出的图形视图。"));
            return;
        }
        QString destination = path->text().trimmed();
        if (destination.isEmpty()) {
            QMessageBox::information(&dialog, QStringLiteral("导出图片"), QStringLiteral("请先选择保存位置。"));
            return;
        }
        if (QFileInfo(destination).suffix().isEmpty()) destination += QStringLiteral(".png");
        if (QFileInfo(destination).suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0) {
            QMessageBox::warning(&dialog, QStringLiteral("导出图片"), QStringLiteral("请使用 .png 文件名。"));
            return;
        }
        if (QFileInfo::exists(destination) &&
            QMessageBox::question(&dialog, QStringLiteral("覆盖图片"),
                                  QStringLiteral("文件已经存在，确定覆盖吗？")) != QMessageBox::Yes) return;
        service->render();
        auto capture = vtkSmartPointer<vtkWindowToImageFilter>::New();
        capture->SetInput(service->renderWindow());
        capture->SetInputBufferTypeToRGB();
        capture->ReadFrontBufferOff();
        capture->Update();
        vtkImageData* pixels = capture->GetOutput();
        const int* dimensions = pixels ? pixels->GetDimensions() : nullptr;
        if (!dimensions || dimensions[0] <= 0 || dimensions[1] <= 0 || !pixels->GetScalarPointer()) {
            QMessageBox::warning(&dialog, QStringLiteral("导出图片"), QStringLiteral("无法读取当前图形画面。"));
            return;
        }
        const QImage frame(static_cast<const uchar*>(pixels->GetScalarPointer()),
                           dimensions[0], dimensions[1], dimensions[0] * 3, QImage::Format_RGB888);
        QSaveFile output(destination);
        if (!output.open(QIODevice::WriteOnly) || !frame.mirrored().save(&output, "PNG") || !output.commit()) {
            output.cancelWriting();
            QMessageBox::warning(&dialog, QStringLiteral("导出图片"), QStringLiteral("图片保存失败，请检查路径和写入权限。"));
            return;
        }
        path->setText(destination);
        status->setText(QStringLiteral("导出成功：%1").arg(QDir::toNativeSeparators(destination)));
    });
    dialog.exec();
}
