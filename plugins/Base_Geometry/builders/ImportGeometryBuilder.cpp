#include "ImportGeometryBuilder.h"

#include "GeometryBuildUtils.h"
#include <ProjectLengthUnit.h>
#include <GeometryDisplayManager.h>

#include <GeomManagerInstance.h>
#include <GeomShapeObject.h>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Wire.hxx>
#include <TopoDS_Face.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopAbs_State.hxx>
#include <TopExp.hxx>
#include <TopoDS_Vertex.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <IGESControl_Reader.hxx>
#include <Interface_Static.hxx>
#include <Precision.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDataStd_Name.hxx>
#include <TDF_Label.hxx>
#include <TDF_LabelSequence.hxx>
#include <TDF_Tool.hxx>
#include <TCollection_AsciiString.hxx>
#include <TDocStd_Document.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_ColorType.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <Quantity_Color.hxx>
#include <Standard_Failure.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Trsf.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>
#include <gp_Vec.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QScopeGuard>
#include <QObject>
#include <QTextStream>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <limits>
#include <utility>
#include <TopoDS_Edge.hxx>

using namespace GeometryBuildUtils;

namespace
{
struct StepImportRegistryEntry
{
    QVector<StepImportPartInfo> parts;
    QHash<QString, int> indexBySourceKey;
    QHash<QString, int> indexBySemanticKey;
};

QString stepSemanticKey(const QString& assemblyPath, const QString& originalName)
{
    const QString path = assemblyPath.simplified().toCaseFolded();
    if (!path.isEmpty())
        return path;
    return originalName.simplified().toCaseFolded();
}

QHash<QString, StepImportRegistryEntry>& stepImportRegistry()
{
    static QHash<QString, StepImportRegistryEntry> registry;
    return registry;
}

QHash<QString, StepImportOptions>& stepImportOptionsRegistry()
{
    static QHash<QString, StepImportOptions> registry;
    return registry;
}

const QVector<StepImportPartInfo>& emptyStepImportParts()
{
    static const QVector<StepImportPartInfo> empty;
    return empty;
}

QSet<QString>& dirtyStepImports()
{
    static QSet<QString> imports;
    return imports;
}

QString extendedStringToQString(const TCollection_ExtendedString& text)
{
    QString value;
    value.reserve(text.Length());
    for (Standard_Integer i = 1; i <= text.Length(); ++i)
        value.append(QChar(static_cast<ushort>(text.Value(i))));
    return value.trimmed();
}

QString labelName(const TDF_Label& label)
{
    if (label.IsNull())
        return QString();

    Handle(TDataStd_Name) attribute;
    if (!label.FindAttribute(TDataStd_Name::GetID(), attribute) || attribute.IsNull())
        return QString();
    return extendedStringToQString(attribute->Get());
}

QString labelEntry(const TDF_Label& label)
{
    if (label.IsNull())
        return QString();
    TCollection_AsciiString entry;
    TDF_Tool::Entry(label, entry);
    return QString::fromLatin1(entry.ToCString());
}

QString shapeTypeName(const TopoDS_Shape& shape)
{
    switch (shape.ShapeType())
    {
    case TopAbs_COMPSOLID: return QObject::tr("复合实体");
    case TopAbs_SOLID: return QObject::tr("实体");
    case TopAbs_SHELL: return QObject::tr("壳");
    case TopAbs_FACE: return QObject::tr("曲面");
    case TopAbs_WIRE: return QObject::tr("线框");
    case TopAbs_EDGE: return QObject::tr("边");
    default: return QObject::tr("几何");
    }
}

bool labelColor(const Handle(XCAFDoc_ColorTool)& colorTool,
                const TDF_Label& instanceLabel,
                const TDF_Label& referredLabel,
                const TopoDS_Shape& shape,
                QColor& result)
{
    if (colorTool.IsNull())
        return false;

    Quantity_Color color;
    auto readFromLabel = [&colorTool, &color](const TDF_Label& label) -> bool
    {
        if (label.IsNull() || colorTool.IsNull())
            return false;
        // 兼容当前工程所使用的 OCCT 版本：Label 颜色接口是成员函数，
        // 必须通过 XCAFDoc_ColorTool 对象调用。
        return colorTool->GetColor(label, XCAFDoc_ColorSurf, color) ||
               colorTool->GetColor(label, XCAFDoc_ColorGen, color);
    };

    bool found = readFromLabel(instanceLabel);
    if (!found && !shape.IsNull())
    {
        found = colorTool->GetInstanceColor(shape, XCAFDoc_ColorSurf, color) ||
                colorTool->GetInstanceColor(shape, XCAFDoc_ColorGen, color) ||
                colorTool->GetColor(shape, XCAFDoc_ColorSurf, color) ||
                colorTool->GetColor(shape, XCAFDoc_ColorGen, color);
    }
    if (!found)
        found = readFromLabel(referredLabel);
    if (!found)
        return false;

    result = QColor::fromRgbF(color.Red(), color.Green(), color.Blue());
    return result.isValid();
}

void appendStepBodies(const TopoDS_Shape& shape, QVector<TopoDS_Shape>& result)
{
    if (shape.IsNull())
        return;

    // 只展开 Compound / CompSolid 的直接子对象。不能用 TopExp_Explorer 只找 Solid，
    // 否则同一 STEP 零件中与实体并存的壳或曲面会被静默丢弃。
    if (shape.ShapeType() == TopAbs_COMPOUND || shape.ShapeType() == TopAbs_COMPSOLID)
    {
        bool hasChild = false;
        for (TopoDS_Iterator iterator(shape); iterator.More(); iterator.Next())
        {
            hasChild = true;
            appendStepBodies(iterator.Value(), result);
        }
        if (hasChild)
            return;
    }

    result.push_back(shape);
}

QVector<TopoDS_Shape> splitStepShape(const TopoDS_Shape& shape)
{
    QVector<TopoDS_Shape> result;
    appendStepBodies(shape, result);
    return result;
}

void collectStepLeafParts(const TDF_Label& label,
                          const Handle(XCAFDoc_ShapeTool)& shapeTool,
                          const Handle(XCAFDoc_ColorTool)& colorTool,
                          const StepImportOptions& options,
                          const QStringList& parentPath,
                          const QString& parentKey,
                          const TopLoc_Location& parentLocation,
                          QVector<StepImportPartInfo>& parts,
                          int& encounteredLeafCount,
                          int depth = 0)
{
    if (label.IsNull() || shapeTool.IsNull() || depth > 128)
        return;

    TDF_Label referredLabel;
    const bool isReference = shapeTool->GetReferredShape(label, referredLabel);
    const TDF_Label definitionLabel = isReference ? referredLabel : label;
    const TopLoc_Location globalLocation =
        parentLocation.Multiplied(shapeTool->GetLocation(label));
    const QString entry = labelEntry(label);
    const QString currentKey = parentKey.isEmpty() ? entry : parentKey + QStringLiteral("/") + entry;

    QString name = labelName(label);
    if (name.isEmpty())
        name = labelName(definitionLabel);
    if (name.isEmpty())
        name = QObject::tr("零件 %1").arg(parts.size() + 1);

    QStringList currentPath = parentPath;
    currentPath.push_back(name);

    if (shapeTool->IsAssembly(definitionLabel))
    {
        TDF_LabelSequence components;
        if (shapeTool->GetComponents(definitionLabel, components, Standard_False) &&
            components.Length() > 0)
        {
            for (Standard_Integer i = 1; i <= components.Length(); ++i)
                collectStepLeafParts(components.Value(i), shapeTool, colorTool, options,
                                     currentPath, currentKey, globalLocation, parts,
                                     encounteredLeafCount, depth + 1);
            return;
        }
    }

    // GetShape(componentLabel) 会带上当前实例自身的位置；这里只再叠加父装配位置，
    // 避免重复应用当前实例的 Location。非引用标签则直接读取其定义 Shape。
    TopoDS_Shape locatedShape = shapeTool->GetShape(label);
    if (locatedShape.IsNull())
        locatedShape = shapeTool->GetShape(definitionLabel);
    if (locatedShape.IsNull())
        return;
    if (!parentLocation.IsIdentity())
        locatedShape = locatedShape.Moved(parentLocation);

    ++encounteredLeafCount;

    QColor color;
    const bool hasColor = options.preserveColors &&
                          labelColor(colorTool, label, definitionLabel, locatedShape, color);
    const bool visible = colorTool.IsNull() ||
                         (colorTool->IsVisible(label) &&
                          (definitionLabel.IsNull() || colorTool->IsVisible(definitionLabel)));
    if (!options.includeHidden && !visible)
        return;

    QVector<TopoDS_Shape> leafShapes;
    if (options.splitMode == StepImportSplitMode::Body)
        leafShapes = splitStepShape(locatedShape);
    else
        leafShapes.push_back(locatedShape);
    for (int localIndex = 0; localIndex < leafShapes.size(); ++localIndex)
    {
        StepImportPartInfo part;
        part.sourceKey = currentKey + QStringLiteral("#body:") + QString::number(localIndex);
        part.name = name;
        if (leafShapes.size() > 1)
        {
            part.name += QObject::tr(" - %1 %2")
                             .arg(shapeTypeName(leafShapes.at(localIndex)))
                             .arg(localIndex + 1);
        }
        part.assemblyPath = currentPath.join(QStringLiteral(" / "));
        part.colorHex = hasColor ? color.name(QColor::HexRgb).toUpper() : QString();
        part.visible = visible;
        part.shape = leafShapes.at(localIndex);
        parts.push_back(part);
    }
}

void makeUniqueStepPartNames(QVector<StepImportPartInfo>& parts)
{
    QHash<QString, int> counts;
    for (StepImportPartInfo& part : parts)
    {
        QString base = part.name.simplified();
        if (base.isEmpty())
            base = shapeTypeName(part.shape);

        QStringList pathSegments =
            part.assemblyPath.split(QStringLiteral(" / "), Qt::SkipEmptyParts);
        if (!pathSegments.isEmpty())
            pathSegments.removeLast();
        const QString parentPath = pathSegments.join(QStringLiteral(" / ")).toCaseFolded();
        const QString key = parentPath + QStringLiteral("\x1F") + base.toCaseFolded();
        const int count = counts.value(key, 0) + 1;
        counts.insert(key, count);
        part.name = count == 1 ? base : QObject::tr("%1 (%2)").arg(base).arg(count);
    }
}

bool readStepXde(const QString& importUuid,
                 const QString& filePath,
                 TopoDS_Shape& rootShape,
                 QString& errorMessage)
{
    const StepImportOptions options = stepImportOptionsRegistry().value(importUuid);
    Handle(TDocStd_Document) document;
    Handle(XCAFApp_Application) application = XCAFApp_Application::GetApplication();
    if (application.IsNull())
    {
        errorMessage = QObject::tr("无法初始化 STEP 读取组件。");
        return false;
    }

    application->NewDocument(TCollection_ExtendedString("MDTV-XCAF"), document);
    if (document.IsNull())
    {
        errorMessage = QObject::tr("无法创建 STEP 读取文档。");
        return false;
    }

    // XDE supplies the transfer target length from its document. Set it to
    // metres before Transfer() so STEP assemblies, colours and cached child
    // shapes all receive the SAME unit conversion. Legacy project readers
    // deliberately keep their historical interpretation unchanged.
    if (ProjectLengthUnit::usesMetreNativeGeometry())
        XCAFDoc_DocumentTool::SetLengthUnit(document, 1.0);

    STEPCAFControl_Reader reader;
    reader.SetColorMode(Standard_True);
    reader.SetNameMode(Standard_True);
    // 当前模型树只使用结构、名称和颜色。图层及属性读取会遍历额外的
    // STEP/XDE 数据，但结果没有被使用，大文件导入时会增加明显开销。
    reader.SetLayerMode(Standard_False);
    reader.SetPropsMode(Standard_False);

    const IFSelect_ReturnStatus status = reader.ReadFile(filePath.toUtf8().constData());
    if (status != IFSelect_RetDone)
    {
        errorMessage = QObject::tr("STEP 文件读取失败，状态码：%1")
                           .arg(static_cast<int>(status));
        application->Close(document);
        return false;
    }
    if (!reader.Transfer(document))
    {
        errorMessage = QObject::tr("STEP 文件内容无法转换为可用几何。");
        application->Close(document);
        return false;
    }

    Handle(XCAFDoc_ShapeTool) shapeTool = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    Handle(XCAFDoc_ColorTool) colorTool = XCAFDoc_DocumentTool::ColorTool(document->Main());
    if (shapeTool.IsNull())
    {
        errorMessage = QObject::tr("STEP 文件中没有可识别的形状结构。");
        application->Close(document);
        return false;
    }

    QVector<StepImportPartInfo> parts;
    int encounteredLeafCount = 0;
    TDF_LabelSequence freeLabels;
    shapeTool->GetFreeShapes(freeLabels);

    // 当前工程使用的 OCCT 版本没有 XCAFDoc_ShapeTool::GetOneShape()。
    // 直接由顶层自由 Shape 组成完整导入 Shape，作用与 GetOneShape() 相同，
    // 同时保留各个自由对象原有的装配位置。
    QVector<TopoDS_Shape> freeShapes;
    freeShapes.reserve(freeLabels.Length());
    for (Standard_Integer i = 1; i <= freeLabels.Length(); ++i)
    {
        const TDF_Label freeLabel = freeLabels.Value(i);
        const TopoDS_Shape freeShape = shapeTool->GetShape(freeLabel);
        if (!freeShape.IsNull())
            freeShapes.push_back(freeShape);

        if (options.splitMode != StepImportSplitMode::WholeModel)
        {
            collectStepLeafParts(freeLabel, shapeTool, colorTool, options, {}, QString(),
                                 TopLoc_Location(), parts, encounteredLeafCount);
        }
    }

    if (freeShapes.size() == 1)
    {
        rootShape = freeShapes.front();
    }
    else if (!freeShapes.isEmpty())
    {
        TopoDS_Compound compound;
        BRep_Builder builder;
        builder.MakeCompound(compound);
        for (const TopoDS_Shape& freeShape : freeShapes)
            builder.Add(compound, freeShape);
        rootShape = compound;
    }

    if (options.splitMode == StepImportSplitMode::WholeModel && !rootShape.IsNull())
    {
        StepImportPartInfo part;
        part.sourceKey = QStringLiteral("whole-model");
        part.name = QFileInfo(filePath).completeBaseName();
        if (part.name.trimmed().isEmpty())
            part.name = QObject::tr("STEP 模型");
        part.assemblyPath = part.name;
        part.visible = true;
        part.shape = rootShape;
        parts.push_back(part);
    }

    if (parts.isEmpty() && !rootShape.IsNull() && encounteredLeafCount == 0)
    {
        const QVector<TopoDS_Shape> fallbackShapes =
            options.splitMode == StepImportSplitMode::Body
                ? splitStepShape(rootShape)
                : QVector<TopoDS_Shape>{rootShape};
        for (int i = 0; i < fallbackShapes.size(); ++i)
        {
            StepImportPartInfo part;
            part.sourceKey = QStringLiteral("fallback:%1").arg(i);
            part.name = QObject::tr("STEP %1 %2")
                            .arg(shapeTypeName(fallbackShapes.at(i)))
                            .arg(i + 1);
            part.assemblyPath = part.name;
            part.shape = fallbackShapes.at(i);
            parts.push_back(part);
        }
    }

    if (rootShape.IsNull() && !parts.isEmpty())
    {
        if (parts.size() == 1)
        {
            rootShape = parts.front().shape;
        }
        else
        {
            TopoDS_Compound compound;
            BRep_Builder builder;
            builder.MakeCompound(compound);
            for (const StepImportPartInfo& part : parts)
                builder.Add(compound, part.shape);
            rootShape = compound;
        }
    }

    if (!options.includeHidden && parts.isEmpty() && encounteredLeafCount > 0)
    {
        errorMessage = QObject::tr(
            "STEP 文件中没有可见对象；可勾选‘导入 STEP 中隐藏的对象’后重试。");
        application->Close(document);
        return false;
    }

    if (rootShape.IsNull() || parts.isEmpty())
    {
        errorMessage = QObject::tr("STEP 文件中没有有效实体或曲面。");
        application->Close(document);
        return false;
    }

    makeUniqueStepPartNames(parts);
    for (int i = 0; i < parts.size(); ++i)
    {
        parts[i].partIndex = i;
        if (parts[i].sourceKey.isEmpty())
            parts[i].sourceKey = QStringLiteral("part:%1").arg(i);
        const QByteArray digest = QCryptographicHash::hash(
            parts[i].sourceKey.toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
        parts[i].uuid = importUuid + QStringLiteral("_step_") + QString::fromLatin1(digest);
    }
    StepImportRegistryEntry registryEntry;
    registryEntry.parts = std::move(parts);
    registryEntry.indexBySourceKey.reserve(registryEntry.parts.size());
    registryEntry.indexBySemanticKey.reserve(registryEntry.parts.size());
    for (int i = 0; i < registryEntry.parts.size(); ++i)
    {
        const StepImportPartInfo& part = registryEntry.parts.at(i);
        if (!part.sourceKey.isEmpty() &&
            !registryEntry.indexBySourceKey.contains(part.sourceKey))
        {
            registryEntry.indexBySourceKey.insert(part.sourceKey, i);
        }
        const QString semanticKey = stepSemanticKey(part.assemblyPath, part.name);
        if (!semanticKey.isEmpty() &&
            !registryEntry.indexBySemanticKey.contains(semanticKey))
        {
            registryEntry.indexBySemanticKey.insert(semanticKey, i);
        }
    }
    const int recognizedPartCount = registryEntry.parts.size();
    stepImportRegistry().insert(importUuid, std::move(registryEntry));
    dirtyStepImports().insert(importUuid);
    QString modeText;
    switch (options.splitMode)
    {
    case StepImportSplitMode::WholeModel: modeText = QObject::tr("整体"); break;
    case StepImportSplitMode::Body: modeText = QObject::tr("实体"); break;
    case StepImportSplitMode::Part:
    default: modeText = QObject::tr("零件"); break;
    }
    errorMessage = QObject::tr("按%1识别到 %2 个可独立操作的 STEP 对象。")
                       .arg(modeText)
                       .arg(recognizedPartCount);
    application->Close(document);
    return true;
}

void applyActorColor(GeomShapeObject* object, const QColor& color)
{
    if (!object || !color.isValid())
        return;
    object->setDisplayColor(color);
}

struct DxfPair
{
    int code = -1;
    QString value;
};

struct DxfEntity
{
    QString type;
    QVector<DxfPair> pairs;
};

struct DxfVertex
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double bulge = 0.0;
};

constexpr double kDxfPi = 3.14159265358979323846;

double dxfValue(const QVector<DxfPair>& pairs, int code, double fallback = 0.0)
{
    for (const DxfPair& pair : pairs)
    {
        if (pair.code == code)
            return pair.value.toDouble();
    }
    return fallback;
}

int dxfIntValue(const QVector<DxfPair>& pairs, int code, int fallback = 0)
{
    for (const DxfPair& pair : pairs)
    {
        if (pair.code == code)
            return pair.value.toInt();
    }
    return fallback;
}

QVector<double> dxfValues(const QVector<DxfPair>& pairs, int code)
{
    QVector<double> values;
    for (const DxfPair& pair : pairs)
    {
        if (pair.code == code)
            values.push_back(pair.value.toDouble());
    }
    return values;
}

gp_Dir dxfNormal(const QVector<DxfPair>& pairs)
{
    const double nx = dxfValue(pairs, 210, 0.0);
    const double ny = dxfValue(pairs, 220, 0.0);
    const double nz = dxfValue(pairs, 230, 1.0);
    const gp_Vec n(nx, ny, nz);
    if (n.Magnitude() <= Precision::Confusion())
        return gp_Dir(0.0, 0.0, 1.0);
    return gp_Dir(n);
}

gp_Dir dxfOcsXAxis(const gp_Dir& normal)
{
    gp_Vec n(normal);
    gp_Vec x;
    if (std::abs(normal.X()) < (1.0 / 64.0) && std::abs(normal.Y()) < (1.0 / 64.0))
        x = gp_Vec(0.0, 1.0, 0.0).Crossed(n);
    else
        x = gp_Vec(0.0, 0.0, 1.0).Crossed(n);
    if (x.Magnitude() <= Precision::Confusion())
        return gp_Dir(1.0, 0.0, 0.0);
    return gp_Dir(x);
}

gp_Pnt dxfOcsPoint(double x, double y, double z, const gp_Dir& normal)
{
    gp_Vec axisX(dxfOcsXAxis(normal));
    gp_Vec axisY = gp_Vec(normal).Crossed(axisX);
    axisX.Multiply(x);
    axisY.Multiply(y);
    gp_Vec axisZ(normal);
    axisZ.Multiply(z);
    gp_Vec world = axisX.Added(axisY).Added(axisZ);
    return gp_Pnt(world.X(), world.Y(), world.Z());
}

gp_Pnt dxfPoint(const QVector<DxfPair>& pairs,
                int xCode,
                int yCode,
                int zCode,
                double fallbackZ = 0.0)
{
    return gp_Pnt(dxfValue(pairs, xCode),
                  dxfValue(pairs, yCode),
                  dxfValue(pairs, zCode, fallbackZ));
}

bool addDxfLine(BRep_Builder& builder,
                TopoDS_Compound& compound,
                const gp_Pnt& p1,
                const gp_Pnt& p2)
{
    if (p1.Distance(p2) <= Precision::Confusion())
        return false;

    BRepBuilderAPI_MakeEdge makeEdge(p1, p2);
    if (!makeEdge.IsDone())
        return false;

    builder.Add(compound, makeEdge.Edge());
    return true;
}

bool addDxfCircle(BRep_Builder& builder,
                  TopoDS_Compound& compound,
                  const gp_Pnt& center,
                  const gp_Dir& normal,
                  double radius)
{
    if (radius <= Precision::Confusion())
        return false;

    BRepBuilderAPI_MakeEdge makeEdge(
        gp_Circ(gp_Ax2(center, normal, dxfOcsXAxis(normal)), radius));
    if (!makeEdge.IsDone())
        return false;

    builder.Add(compound, makeEdge.Edge());
    return true;
}

bool addDxfArc(BRep_Builder& builder,
               TopoDS_Compound& compound,
               const gp_Pnt& center,
               const gp_Dir& normal,
               double radius,
               double startDegree,
               double endDegree)
{
    if (radius <= Precision::Confusion())
        return false;

    const double startRad = startDegree * kDxfPi / 180.0;
    double endRad = endDegree * kDxfPi / 180.0;
    while (endRad <= startRad)
        endRad += 2.0 * kDxfPi;

    BRepBuilderAPI_MakeEdge makeEdge(
        gp_Circ(gp_Ax2(center, normal, dxfOcsXAxis(normal)), radius), startRad, endRad);
    if (!makeEdge.IsDone())
        return false;

    builder.Add(compound, makeEdge.Edge());
    return true;
}

bool addDxfEllipse(BRep_Builder& builder,
                   TopoDS_Compound& compound,
                   const QVector<DxfPair>& pairs)
{
    const gp_Pnt center = dxfPoint(pairs, 10, 20, 30);
    const gp_Vec majorVector(dxfValue(pairs, 11), dxfValue(pairs, 21), dxfValue(pairs, 31));
    const double majorRadius = majorVector.Magnitude();
    const double ratio = dxfValue(pairs, 40, 1.0);
    const double minorRadius = majorRadius * ratio;
    if (majorRadius <= Precision::Confusion() || minorRadius <= Precision::Confusion() ||
        ratio <= 0.0 || ratio > 1.0 + Precision::Confusion())
    {
        return false;
    }

    const gp_Dir normal = dxfNormal(pairs);
    const gp_Vec normalVector(normal);
    gp_Vec planarMajor = majorVector.Subtracted(normalVector.Multiplied(majorVector.Dot(normalVector)));
    if (planarMajor.Magnitude() <= Precision::Confusion())
        planarMajor = gp_Vec(dxfOcsXAxis(normal));
    const gp_Dir majorDirection(planarMajor);
    const gp_Elips ellipse(gp_Ax2(center, normal, majorDirection), majorRadius, minorRadius);
    const double start = dxfValue(pairs, 41, 0.0);
    double end = dxfValue(pairs, 42, 2.0 * kDxfPi);
    while (end <= start)
        end += 2.0 * kDxfPi;

    TopoDS_Edge edge;
    if (end - start >= 2.0 * kDxfPi - 1.0e-9)
    {
        BRepBuilderAPI_MakeEdge makeEdge(ellipse);
        if (!makeEdge.IsDone())
            return false;
        edge = makeEdge.Edge();
    }
    else
    {
        BRepBuilderAPI_MakeEdge makeEdge(ellipse, start, end);
        if (!makeEdge.IsDone())
            return false;
        edge = makeEdge.Edge();
    }
    if (edge.IsNull())
        return false;
    builder.Add(compound, edge);
    return true;
}

QVector<DxfVertex> dxfLwVertices(const QVector<DxfPair>& pairs)
{
    QVector<DxfVertex> vertices;
    DxfVertex current;
    bool active = false;
    for (const DxfPair& pair : pairs)
    {
        if (pair.code == 10)
        {
            if (active)
                vertices.push_back(current);
            current = DxfVertex{};
            current.x = pair.value.toDouble();
            active = true;
        }
        else if (active && pair.code == 20)
            current.y = pair.value.toDouble();
        else if (active && pair.code == 30)
            current.z = pair.value.toDouble();
        else if (active && pair.code == 42)
            current.bulge = pair.value.toDouble();
    }
    if (active)
        vertices.push_back(current);
    return vertices;
}

QVector<DxfVertex> dxfPointSequence(const QVector<DxfPair>& pairs,
                                    int xCode, int yCode, int zCode)
{
    QVector<DxfVertex> vertices;
    DxfVertex current;
    bool active = false;
    for (const DxfPair& pair : pairs)
    {
        if (pair.code == xCode)
        {
            if (active)
                vertices.push_back(current);
            current = DxfVertex{};
            current.x = pair.value.toDouble();
            active = true;
        }
        else if (active && pair.code == yCode)
            current.y = pair.value.toDouble();
        else if (active && pair.code == zCode)
            current.z = pair.value.toDouble();
    }
    if (active)
        vertices.push_back(current);
    return vertices;
}

bool addDxfBulgeSegment(BRep_Builder& builder,
                        TopoDS_Compound& compound,
                        const DxfVertex& a,
                        const DxfVertex& b,
                        const gp_Dir& normal,
                        bool useOcs)
{
    if (std::abs(a.bulge) <= 1.0e-12)
    {
        const gp_Pnt p1 = useOcs ? dxfOcsPoint(a.x, a.y, a.z, normal) : gp_Pnt(a.x, a.y, a.z);
        const gp_Pnt p2 = useOcs ? dxfOcsPoint(b.x, b.y, b.z, normal) : gp_Pnt(b.x, b.y, b.z);
        return addDxfLine(builder, compound, p1, p2);
    }

    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double chord = std::sqrt(dx * dx + dy * dy);
    if (chord <= Precision::Confusion())
        return false;

    const double bulge = a.bulge;
    const double theta = 4.0 * std::atan(bulge);
    const double midX = 0.5 * (a.x + b.x);
    const double midY = 0.5 * (a.y + b.y);
    const double leftX = -dy / chord;
    const double leftY = dx / chord;
    const double centerOffset = chord * (1.0 - bulge * bulge) / (4.0 * bulge);
    const double centerX = midX + leftX * centerOffset;
    const double centerY = midY + leftY * centerOffset;
    const double radius = chord * (1.0 + bulge * bulge) / (4.0 * std::abs(bulge));
    if (radius <= Precision::Confusion())
        return false;

    const double startAngle = std::atan2(a.y - centerY, a.x - centerX);
    const double middleAngle = startAngle + 0.5 * theta;
    const double middleZ = 0.5 * (a.z + b.z);
    const DxfVertex middle{centerX + radius * std::cos(middleAngle),
                           centerY + radius * std::sin(middleAngle),
                           middleZ,
                           0.0};

    const gp_Pnt p1 = useOcs ? dxfOcsPoint(a.x, a.y, a.z, normal) : gp_Pnt(a.x, a.y, a.z);
    const gp_Pnt pm = useOcs ? dxfOcsPoint(middle.x, middle.y, middle.z, normal)
                             : gp_Pnt(middle.x, middle.y, middle.z);
    const gp_Pnt p2 = useOcs ? dxfOcsPoint(b.x, b.y, b.z, normal) : gp_Pnt(b.x, b.y, b.z);
    GC_MakeArcOfCircle arcMaker(p1, pm, p2);
    if (!arcMaker.IsDone())
        return false;
    BRepBuilderAPI_MakeEdge edgeMaker(arcMaker.Value());
    if (!edgeMaker.IsDone())
        return false;
    builder.Add(compound, edgeMaker.Edge());
    return true;
}

int addDxfPolylineVertices(BRep_Builder& builder,
                           TopoDS_Compound& compound,
                           QVector<DxfVertex> vertices,
                           bool closed,
                           const gp_Dir& normal,
                           bool useOcs,
                           double elevation)
{
    if (vertices.size() < 2)
        return 0;
    if (useOcs)
    {
        for (DxfVertex& vertex : vertices)
        {
            if (std::abs(vertex.z) <= Precision::Confusion())
                vertex.z = elevation;
        }
    }

    int edgeCount = 0;
    for (int i = 1; i < vertices.size(); ++i)
    {
        if (addDxfBulgeSegment(builder, compound, vertices.at(i - 1), vertices.at(i), normal, useOcs))
            ++edgeCount;
    }
    if (closed && vertices.size() > 2 &&
        addDxfBulgeSegment(builder, compound, vertices.last(), vertices.first(), normal, useOcs))
    {
        ++edgeCount;
    }
    return edgeCount;
}

int addDxfLwPolyline(BRep_Builder& builder,
                     TopoDS_Compound& compound,
                     const QVector<DxfPair>& pairs)
{
    return addDxfPolylineVertices(builder,
                                  compound,
                                  dxfLwVertices(pairs),
                                  (dxfIntValue(pairs, 70) & 1) != 0,
                                  dxfNormal(pairs),
                                  true,
                                  dxfValue(pairs, 38, 0.0));
}

bool addDxfSpline(BRep_Builder& builder,
                  TopoDS_Compound& compound,
                  const QVector<DxfPair>& pairs)
{
    const QVector<DxfVertex> controlPoints = dxfPointSequence(pairs, 10, 20, 30);
    const QVector<double> fullKnots = dxfValues(pairs, 40);
    const QVector<double> weights = dxfValues(pairs, 41);
    const int degree = std::max(1, dxfIntValue(pairs, 71, 3));
    const int flags = dxfIntValue(pairs, 70);
    const bool periodic = (flags & 2) != 0;

    // 优先按 DXF 的控制点、节点矢量和权重构造真实 B 样条。
    if (controlPoints.size() >= degree + 1 && fullKnots.size() >= 2)
    {
        try
        {
            QVector<double> uniqueKnots;
            QVector<int> multiplicities;
            for (double knot : fullKnots)
            {
                if (uniqueKnots.isEmpty() || std::abs(uniqueKnots.last() - knot) > 1.0e-12)
                {
                    uniqueKnots.push_back(knot);
                    multiplicities.push_back(1);
                }
                else
                {
                    ++multiplicities.last();
                }
            }

            if (uniqueKnots.size() >= 2)
            {
                TColgp_Array1OfPnt poles(1, controlPoints.size());
                for (int i = 0; i < controlPoints.size(); ++i)
                {
                    const DxfVertex& point = controlPoints.at(i);
                    poles.SetValue(i + 1, gp_Pnt(point.x, point.y, point.z));
                }

                TColStd_Array1OfReal knots(1, uniqueKnots.size());
                TColStd_Array1OfInteger mults(1, multiplicities.size());
                for (int i = 0; i < uniqueKnots.size(); ++i)
                {
                    knots.SetValue(i + 1, uniqueKnots.at(i));
                    mults.SetValue(i + 1, multiplicities.at(i));
                }

                Handle(Geom_BSplineCurve) curve;
                if (weights.size() == controlPoints.size())
                {
                    TColStd_Array1OfReal occWeights(1, weights.size());
                    for (int i = 0; i < weights.size(); ++i)
                        occWeights.SetValue(i + 1, std::max(weights.at(i), Precision::Confusion()));
                    curve = new Geom_BSplineCurve(poles, occWeights, knots, mults,
                                                  degree, periodic ? Standard_True : Standard_False);
                }
                else
                {
                    curve = new Geom_BSplineCurve(poles, knots, mults,
                                                  degree, periodic ? Standard_True : Standard_False);
                }

                if (!curve.IsNull())
                {
                    BRepBuilderAPI_MakeEdge edgeMaker(curve);
                    if (edgeMaker.IsDone() && !edgeMaker.Edge().IsNull())
                    {
                        builder.Add(compound, edgeMaker.Edge());
                        return true;
                    }
                }
            }
        }
        catch (...)
        {
            // 某些 DXF 的节点/次数数据不完整，下面使用拟合点兼容导入。
        }
    }

    QVector<DxfVertex> fitPoints = dxfPointSequence(pairs, 11, 21, 31);
    if (fitPoints.size() < 2)
        fitPoints = controlPoints;
    if (fitPoints.size() < 2)
        return false;

    if (periodic && fitPoints.size() > 2)
    {
        const DxfVertex& first = fitPoints.first();
        const DxfVertex& last = fitPoints.last();
        const double distance = std::sqrt((first.x - last.x) * (first.x - last.x) +
                                          (first.y - last.y) * (first.y - last.y) +
                                          (first.z - last.z) * (first.z - last.z));
        if (distance <= Precision::Confusion())
            fitPoints.removeLast();
    }
    if (fitPoints.size() < (periodic ? 3 : 2))
        return false;

    Handle(TColgp_HArray1OfPnt) points = new TColgp_HArray1OfPnt(1, fitPoints.size());
    for (int i = 0; i < fitPoints.size(); ++i)
        points->SetValue(i + 1, gp_Pnt(fitPoints.at(i).x, fitPoints.at(i).y, fitPoints.at(i).z));

    GeomAPI_Interpolate interpolation(points, periodic ? Standard_True : Standard_False,
                                      Precision::Confusion());
    interpolation.Perform();
    if (!interpolation.IsDone() || interpolation.Curve().IsNull())
        return false;
    BRepBuilderAPI_MakeEdge edgeMaker(interpolation.Curve());
    if (!edgeMaker.IsDone())
        return false;
    builder.Add(compound, edgeMaker.Edge());
    return true;
}
QVector<DxfEntity> dxfEntities(const QVector<DxfPair>& allPairs)
{
    QVector<DxfEntity> entities;
    DxfEntity current;
    bool active = false;
    for (const DxfPair& pair : allPairs)
    {
        if (pair.code == 0)
        {
            if (active)
                entities.push_back(current);
            current = DxfEntity{};
            current.type = pair.value.trimmed().toUpper();
            active = true;
        }
        else if (active)
        {
            current.pairs.push_back(pair);
        }
    }
    if (active)
        entities.push_back(current);
    return entities;
}

bool buildConnectedDxfShape(const TopoDS_Compound& edgeCompound,
                            TopoDS_Shape& result,
                            int& closedProfileCount,
                            int& openWireCount)
{
    result.Nullify();
    closedProfileCount = 0;
    openWireCount = 0;

    constexpr double tolerance = 1.0e-6;
    ShapeAnalysis_FreeBounds freeBounds(edgeCompound, tolerance,
                                        Standard_False, Standard_True);
    const TopoDS_Compound closedWires = freeBounds.GetClosedWires();
    const TopoDS_Compound openWires = freeBounds.GetOpenWires();

    struct ClosedWireInfo
    {
        TopoDS_Wire wire;
        TopoDS_Face referenceFace;
        gp_Pnt samplePoint;
        double area = 0.0;
        int parent = -1;
        int depth = 0;
    };

    QVector<ClosedWireInfo> closed;
    for (TopExp_Explorer exp(closedWires, TopAbs_WIRE); exp.More(); exp.Next())
    {
        const TopoDS_Wire wire = TopoDS::Wire(exp.Current());
        if (wire.IsNull())
            continue;

        BRepBuilderAPI_MakeFace faceMaker(wire, Standard_True);
        faceMaker.Build();
        if (!faceMaker.IsDone() || faceMaker.Face().IsNull())
            continue;

        ClosedWireInfo info;
        info.wire = wire;
        info.referenceFace = faceMaker.Face();
        try
        {
            GProp_GProps properties;
            BRepGProp::SurfaceProperties(info.referenceFace, properties);
            info.area = std::abs(properties.Mass());
        }
        catch (...)
        {
            info.area = 0.0;
        }

        TopExp_Explorer vertexExplorer(wire, TopAbs_VERTEX);
        if (!vertexExplorer.More())
            continue;
        const TopoDS_Vertex vertex = TopoDS::Vertex(vertexExplorer.Current());
        if (vertex.IsNull())
            continue;
        info.samplePoint = BRep_Tool::Pnt(vertex);
        closed.push_back(info);
    }

    // 先按面积从大到小排列，再寻找最小的包含父轮廓。奇数层是孔，偶数层是实体岛。
    std::sort(closed.begin(), closed.end(), [](const ClosedWireInfo& left,
                                               const ClosedWireInfo& right)
    {
        return left.area > right.area;
    });
    for (int i = 0; i < closed.size(); ++i)
    {
        double bestParentArea = std::numeric_limits<double>::max();
        for (int j = 0; j < i; ++j)
        {
            if (closed.at(j).area <= closed.at(i).area + tolerance)
                continue;
            try
            {
                BRepClass_FaceClassifier classifier(closed.at(j).referenceFace,
                                                     closed.at(i).samplePoint,
                                                     tolerance);
                const TopAbs_State state = classifier.State();
                if ((state == TopAbs_IN || state == TopAbs_ON) &&
                    closed.at(j).area < bestParentArea)
                {
                    closed[i].parent = j;
                    bestParentArea = closed.at(j).area;
                }
            }
            catch (...)
            {
            }
        }
        if (closed.at(i).parent >= 0)
            closed[i].depth = closed.at(closed.at(i).parent).depth + 1;
    }

    BRep_Builder builder;
    TopoDS_Compound output;
    builder.MakeCompound(output);
    int outputCount = 0;

    for (int i = 0; i < closed.size(); ++i)
    {
        if ((closed.at(i).depth % 2) != 0)
            continue;

        BRepBuilderAPI_MakeFace faceMaker(closed.at(i).wire, Standard_True);
        for (int j = 0; j < closed.size(); ++j)
        {
            if (closed.at(j).parent == i && (closed.at(j).depth % 2) == 1)
                faceMaker.Add(closed.at(j).wire);
        }
        faceMaker.Build();
        if (faceMaker.IsDone() && !faceMaker.Face().IsNull())
            builder.Add(output, faceMaker.Face());
        else
            builder.Add(output, closed.at(i).wire);
        ++closedProfileCount;
        ++outputCount;
    }

    for (TopExp_Explorer exp(openWires, TopAbs_WIRE); exp.More(); exp.Next())
    {
        const TopoDS_Wire wire = TopoDS::Wire(exp.Current());
        if (wire.IsNull())
            continue;
        builder.Add(output, wire);
        ++openWireCount;
        ++outputCount;
    }

    if (outputCount <= 0)
        return false;
    result = output;
    return true;
}
// AutoCAD DXF header $INSUNITS. Undeclared/unitless drawings use the
// project's metre convention; a declared but unsupported physical unit must
// not silently produce a wrong-scale solver mesh.
bool dxfMetresPerDrawingUnit(const QVector<DxfPair>& pairs,
                             double& metresPerUnit,
                             QString& errorMessage)
{
    int insertionUnit = 0; // 0 = unitless; application default is metre
    bool declared = false;
    bool inHeader = false;
    for (int i = 0; i < pairs.size(); ++i)
    {
        if (pairs.at(i).code == 0 && pairs.at(i).value == QStringLiteral("SECTION") &&
            i + 1 < pairs.size() && pairs.at(i + 1).code == 2)
            inHeader = pairs.at(i + 1).value == QStringLiteral("HEADER");
        else if (pairs.at(i).code == 0 && pairs.at(i).value == QStringLiteral("ENDSEC"))
            inHeader = false;
        if (inHeader && pairs.at(i).code == 9 &&
            pairs.at(i).value == QStringLiteral("$INSUNITS") && i + 1 < pairs.size())
        {
            bool ok = false;
            insertionUnit = pairs.at(i + 1).value.toInt(&ok);
            if (!ok || (pairs.at(i + 1).code != 70 && pairs.at(i + 1).code != 280))
            {
                errorMessage = QObject::tr("DXF 文件的 $INSUNITS 字段无效，无法安全确定长度单位。");
                return false;
            }
            declared = true;
            break;
        }
    }
    switch (declared ? insertionUnit : 0)
    {
    case 0: case 6: metresPerUnit = 1.0; break;
    case 1: metresPerUnit = 0.0254; break;
    case 2: metresPerUnit = 0.3048; break;
    case 3: metresPerUnit = 1609.344; break;
    case 4: metresPerUnit = 0.001; break;
    case 5: metresPerUnit = 0.01; break;
    case 7: metresPerUnit = 1000.0; break;
    case 8: metresPerUnit = 0.0000000254; break;
    case 9: metresPerUnit = 0.0000254; break;
    case 10: metresPerUnit = 0.9144; break;
    case 11: metresPerUnit = 1.0e-10; break;
    case 12: metresPerUnit = 1.0e-9; break;
    case 13: metresPerUnit = 1.0e-6; break;
    case 14: metresPerUnit = 0.1; break;
    case 15: metresPerUnit = 10.0; break;
    case 16: metresPerUnit = 100.0; break;
    case 17: metresPerUnit = 1.0e9; break;
    case 18: metresPerUnit = 149597870700.0; break;
    case 19: metresPerUnit = 9460730472580800.0; break;
    case 20: metresPerUnit = 3.085677581491367e16; break;
    case 21: metresPerUnit = 1200.0 / 3937.0; break;
    case 22: metresPerUnit = 100.0 / 3937.0; break;
    case 23: metresPerUnit = 3600.0 / 3937.0; break;
    case 24: metresPerUnit = 6336000.0 / 3937.0; break;
    default:
        errorMessage = QObject::tr("DXF 声明了暂不支持的长度单位代码 %1，已取消导入。")
                           .arg(insertionUnit);
        return false;
    }
    return true;
}

bool readDxfFile(const QString& filePath, TopoDS_Shape& shape, QString& errorMessage)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        errorMessage = QObject::tr("无法打开 DXF 文件：%1").arg(file.errorString());
        return false;
    }

    QVector<DxfPair> allPairs;
    QTextStream stream(&file);
    while (!stream.atEnd())
    {
        const QString codeLine = stream.readLine().trimmed();
        if (stream.atEnd())
            break;
        const QString valueLine = stream.readLine().trimmed();
        bool ok = false;
        const int code = codeLine.toInt(&ok);
        if (ok)
            allPairs.push_back({code, valueLine});
    }

    double metresPerUnit = 1.0;
    if (ProjectLengthUnit::usesMetreNativeGeometry() &&
        !dxfMetresPerDrawingUnit(allPairs, metresPerUnit, errorMessage))
        return false;

    const QVector<DxfEntity> entities = dxfEntities(allPairs);
    TopoDS_Compound compound;
    BRep_Builder builder;
    builder.MakeCompound(compound);
    int edgeCount = 0;

    for (int i = 0; i < entities.size(); ++i)
    {
        const DxfEntity& entity = entities.at(i);
        if (entity.type == QStringLiteral("LINE"))
        {
            if (addDxfLine(builder, compound,
                           dxfPoint(entity.pairs, 10, 20, 30),
                           dxfPoint(entity.pairs, 11, 21, 31)))
                ++edgeCount;
        }
        else if (entity.type == QStringLiteral("CIRCLE"))
        {
            const gp_Dir normal = dxfNormal(entity.pairs);
            const gp_Pnt center = dxfOcsPoint(dxfValue(entity.pairs, 10),
                                              dxfValue(entity.pairs, 20),
                                              dxfValue(entity.pairs, 30), normal);
            if (addDxfCircle(builder, compound, center, normal, dxfValue(entity.pairs, 40)))
                ++edgeCount;
        }
        else if (entity.type == QStringLiteral("ARC"))
        {
            const gp_Dir normal = dxfNormal(entity.pairs);
            const gp_Pnt center = dxfOcsPoint(dxfValue(entity.pairs, 10),
                                              dxfValue(entity.pairs, 20),
                                              dxfValue(entity.pairs, 30), normal);
            if (addDxfArc(builder, compound, center, normal,
                          dxfValue(entity.pairs, 40),
                          dxfValue(entity.pairs, 50),
                          dxfValue(entity.pairs, 51)))
                ++edgeCount;
        }
        else if (entity.type == QStringLiteral("ELLIPSE"))
        {
            if (addDxfEllipse(builder, compound, entity.pairs))
                ++edgeCount;
        }
        else if (entity.type == QStringLiteral("SPLINE"))
        {
            if (addDxfSpline(builder, compound, entity.pairs))
                ++edgeCount;
        }
        else if (entity.type == QStringLiteral("LWPOLYLINE"))
        {
            edgeCount += addDxfLwPolyline(builder, compound, entity.pairs);
        }
        else if (entity.type == QStringLiteral("POLYLINE"))
        {
            QVector<DxfVertex> vertices;
            int j = i + 1;
            for (; j < entities.size() && entities.at(j).type != QStringLiteral("SEQEND"); ++j)
            {
                if (entities.at(j).type != QStringLiteral("VERTEX"))
                    continue;
                const QVector<DxfPair>& vertexPairs = entities.at(j).pairs;
                vertices.push_back({dxfValue(vertexPairs, 10),
                                    dxfValue(vertexPairs, 20),
                                    dxfValue(vertexPairs, 30),
                                    dxfValue(vertexPairs, 42)});
            }
            const int flags = dxfIntValue(entity.pairs, 70);
            // 16/64 分别表示多边形网格和多面体网格，不应误当作二维折线导入。
            if ((flags & (16 | 64)) == 0)
            {
                const bool useOcs = (flags & 8) == 0;
                edgeCount += addDxfPolylineVertices(builder, compound, vertices,
                                                    (flags & 1) != 0,
                                                    dxfNormal(entity.pairs), useOcs,
                                                    dxfValue(entity.pairs, 30, 0.0));
            }
            i = std::min<int>(j, static_cast<int>(entities.size() - 1));
        }
    }

    if (edgeCount <= 0)
    {
        errorMessage = QObject::tr(
            "DXF 文件中未找到可导入的 LINE、CIRCLE、ARC、ELLIPSE、SPLINE、LWPOLYLINE 或 POLYLINE 实体。");
        return false;
    }

    // Transform individual curves BEFORE the wire builder, so its join
    // tolerance is measured in metres too. All DXF geometric entity types
    // (including radii, bulges and ellipse axes) follow the same transform.
    TopoDS_Shape metreEdges = compound;
    if (metresPerUnit != 1.0)
    {
        gp_Trsf toMetres;
        toMetres.SetScale(gp_Pnt(0.0, 0.0, 0.0), metresPerUnit);
        BRepBuilderAPI_Transform conversion(compound, toMetres, Standard_True);
        if (!conversion.IsDone() || conversion.Shape().IsNull())
        {
            errorMessage = QObject::tr("DXF 几何长度转换为米失败。");
            return false;
        }
        metreEdges = conversion.Shape();
    }

    int closedProfileCount = 0;
    int openWireCount = 0;
    if (!buildConnectedDxfShape(TopoDS::Compound(metreEdges), shape,
                                closedProfileCount, openWireCount))
    {
        errorMessage = QObject::tr("DXF 边已读取，但无法连接成有效线框。");
        return false;
    }

    errorMessage = QObject::tr("已导入 %1 个闭合轮廓和 %2 条开放线框。")
                       .arg(closedProfileCount)
                       .arg(openWireCount);
    return true;
}

QString occFailureMessage(const Standard_Failure& failure)
{
    const char* message = failure.GetMessageString();
    return message ? QString::fromLocal8Bit(message) : QObject::tr("几何处理失败");
}
} // namespace

void ImportGeometryBuilder::setStepImportOptions(const QString& importUuid,
                                                     const StepImportOptions& options)
{
    if (!importUuid.isEmpty())
        stepImportOptionsRegistry().insert(importUuid, options);
}

StepImportOptions ImportGeometryBuilder::stepImportOptions(const QString& importUuid)
{
    return importUuid.isEmpty()
        ? StepImportOptions{}
        : stepImportOptionsRegistry().value(importUuid, StepImportOptions{});
}

void ImportGeometryBuilder::clearStepImportOptions(const QString& importUuid)
{
    if (!importUuid.isEmpty())
        stepImportOptionsRegistry().remove(importUuid);
}

bool ImportGeometryBuilder::recreateImportGeometry(const QString& uuid,
                                                    const QString& name,
                                                    const QString& filePath,
                                                    QString& errorMsg)
{
    errorMsg.clear();
    const QFileInfo fileInfo(filePath);
    if (uuid.isEmpty())
    {
        errorMsg = QObject::tr("几何对象标识为空。");
        return false;
    }
    if (!fileInfo.exists() || !fileInfo.isFile())
    {
        errorMsg = QObject::tr("文件不存在：%1").arg(QDir::toNativeSeparators(filePath));
        return false;
    }

    const QString suffix = fileInfo.suffix().toLower();
    const bool isStep = suffix == QStringLiteral("step") || suffix == QStringLiteral("stp");
    const auto previousStepIt = stepImportRegistry().constFind(uuid);
    const bool hadPreviousStepEntry = previousStepIt != stepImportRegistry().constEnd();
    const StepImportRegistryEntry previousStepEntry = hadPreviousStepEntry
        ? previousStepIt.value()
        : StepImportRegistryEntry{};
    const bool previousStepWasDirty = dirtyStepImports().contains(uuid);
    auto restorePreviousStepEntry = [&]
    {
        if (!isStep)
            return;
        if (hadPreviousStepEntry)
            stepImportRegistry().insert(uuid, previousStepEntry);
        else
            stepImportRegistry().remove(uuid);
        if (previousStepWasDirty)
            dirtyStepImports().insert(uuid);
        else
            dirtyStepImports().remove(uuid);
    };

    std::unique_ptr<TopoDS_Shape> shape(new TopoDS_Shape());
    bool success = false;

    try
    {
        if (isStep)
        {
            // readStepXde() 先在局部文档中完成读取，成功后才替换 registry。
            // 失败时保留旧 STEP 零件，使重新导入具备事务语义。
            success = readStepXde(uuid, filePath, *shape, errorMsg);
        }
        else if (suffix == QStringLiteral("iges") || suffix == QStringLiteral("igs"))
        {
            // IGES honours xstep.cascade.unit. Temporarily select metres
            // and restore the prior OCCT setting even on an error.
            static QMutex igesUnitMutex;
            const QMutexLocker igesUnitLock(&igesUnitMutex);
            const QByteArray previousUnit = Interface_Static::CVal("xstep.cascade.unit");
            const auto restoreUnit = qScopeGuard([previousUnit] {
                Interface_Static::SetCVal("xstep.cascade.unit",
                                          previousUnit.isEmpty() ? "MM" : previousUnit.constData());
            });
            if (ProjectLengthUnit::usesMetreNativeGeometry())
                Interface_Static::SetCVal("xstep.cascade.unit", "M");
            IGESControl_Reader reader;
            const IFSelect_ReturnStatus status = reader.ReadFile(filePath.toUtf8().constData());
            if (status != IFSelect_RetDone)
            {
                errorMsg = QObject::tr("IGES 文件读取失败，状态码：%1").arg(static_cast<int>(status));
            }
            else if (reader.TransferRoots() <= 0)
            {
                errorMsg = QObject::tr("IGES 文件中没有可转换的几何根对象。");
            }
            else
            {
                *shape = reader.OneShape();
                success = !shape->IsNull();
            }
        }
        else if (suffix == QStringLiteral("brep"))
        {
            BRep_Builder builder;
            BRepTools::Read(*shape, filePath.toUtf8().constData(), builder);
            success = !shape->IsNull();
            if (!success)
                errorMsg = QObject::tr("几何文件读取失败。");
        }
        else if (suffix == QStringLiteral("dxf"))
        {
            success = readDxfFile(filePath, *shape, errorMsg);
        }
        else
        {
            errorMsg = QObject::tr(
                "不支持的文件格式：.%1\n支持 STEP/STP、IGES/IGS、BREP 和 DXF。")
                           .arg(suffix);
        }
    }
    catch (const Standard_Failure& failure)
    {
        errorMsg = QObject::tr("几何文件解析失败：%1").arg(occFailureMessage(failure));
        success = false;
    }
    catch (const std::exception& error)
    {
        errorMsg = QObject::tr("几何文件解析失败：%1")
                       .arg(QString::fromLocal8Bit(error.what()));
        success = false;
    }
    catch (...)
    {
        errorMsg = QObject::tr("几何文件解析失败：未知异常。");
        success = false;
    }

    if (!success || shape->IsNull())
    {
        restorePreviousStepEntry();
        if (errorMsg.isEmpty())
            errorMsg = QObject::tr("几何文件中没有有效形状。");
        return false;
    }

    // STEP 根 Shape 只用于完整文件缓存和恢复。后续会按 XDE 结构创建
    // 独立实体节点，因此这里不再为根 Shape 生成一套重复的 VTK 网格。
    if (isStep)
        GeometryDisplayManager::setVisible(uuid, false, false);
    registerShape(uuid, name, shape.release(), !isStep);
    if (!validShapeObject(uuid))
    {
        restorePreviousStepEntry();
        errorMsg = QObject::tr("几何已读取，但注册到当前工程失败。");
        return false;
    }
    if (!isStep)
        clearStepImportParts(uuid);
    return true;
}

const QVector<StepImportPartInfo>& ImportGeometryBuilder::stepImportParts(const QString& importUuid)
{
    const auto it = stepImportRegistry().constFind(importUuid);
    return it == stepImportRegistry().constEnd() ? emptyStepImportParts() : it->parts;
}

bool ImportGeometryBuilder::stepImportNeedsSynchronization(const QString& importUuid)
{
    return !importUuid.isEmpty() && dirtyStepImports().contains(importUuid);
}

void ImportGeometryBuilder::markStepImportSynchronized(const QString& importUuid)
{
    if (!importUuid.isEmpty())
        dirtyStepImports().remove(importUuid);
}

bool ImportGeometryBuilder::recreateStepImportPart(const QString& uuid,
                                                   const QString& name,
                                                   const QString& importUuid,
                                                   int partIndex,
                                                   const QString& sourceKey,
                                                   const QString& originalName,
                                                   const QString& assemblyPath,
                                                   const QString& colorHex,
                                                   QString& errorMsg)
{
    errorMsg.clear();
    if (uuid.isEmpty() || importUuid.isEmpty() ||
        (partIndex < 0 && sourceKey.isEmpty() && originalName.isEmpty() && assemblyPath.isEmpty()))
    {
        errorMsg = QObject::tr("STEP 实体恢复参数无效。");
        return false;
    }

    const auto registryIt = stepImportRegistry().constFind(importUuid);
    if (registryIt == stepImportRegistry().constEnd())
    {
        errorMsg = QObject::tr("STEP 源对象尚未恢复；请重新导入源 STEP 文件。");
        return false;
    }

    const StepImportRegistryEntry& registryEntry = registryIt.value();
    const StepImportPartInfo* matchedPart = nullptr;
    if (!sourceKey.isEmpty())
    {
        const auto sourceIt = registryEntry.indexBySourceKey.constFind(sourceKey);
        if (sourceIt != registryEntry.indexBySourceKey.constEnd() &&
            sourceIt.value() >= 0 && sourceIt.value() < registryEntry.parts.size())
        {
            matchedPart = &registryEntry.parts.at(sourceIt.value());
        }
    }
    if (!matchedPart)
    {
        const QString semanticKey = stepSemanticKey(assemblyPath, originalName);
        const auto semanticIt = registryEntry.indexBySemanticKey.constFind(semanticKey);
        if (!semanticKey.isEmpty() && semanticIt != registryEntry.indexBySemanticKey.constEnd() &&
            semanticIt.value() >= 0 && semanticIt.value() < registryEntry.parts.size())
        {
            matchedPart = &registryEntry.parts.at(semanticIt.value());
        }
    }
    if (!matchedPart && partIndex >= 0 && partIndex < registryEntry.parts.size())
    {
        const StepImportPartInfo& indexedPart = registryEntry.parts.at(partIndex);
        if (originalName.trimmed().isEmpty() ||
            indexedPart.name.simplified().compare(originalName.simplified(), Qt::CaseInsensitive) == 0)
        {
            matchedPart = &indexedPart;
        }
    }
    if (!matchedPart)
    {
        errorMsg = QObject::tr("STEP 实体不存在；请重新导入源 STEP 文件。");
        return false;
    }

    const StepImportPartInfo& part = *matchedPart;
    if (part.shape.IsNull())
    {
        errorMsg = QObject::tr("STEP 实体 %1 的几何为空。")
                       .arg(part.partIndex + 1);
        return false;
    }

    registerShape(uuid, name, new TopoDS_Shape(part.shape));
    if (!validShapeObject(uuid))
    {
        errorMsg = QObject::tr("STEP 实体已识别，但注册到当前工程失败。");
        return false;
    }

    applyStepColor(uuid, colorHex.isEmpty() ? part.colorHex : colorHex);
    return true;
}

void ImportGeometryBuilder::applyStepColor(const QString& uuid, const QString& colorHex)
{
    if (uuid.isEmpty() || colorHex.trimmed().isEmpty())
        return;

    const QColor color(colorHex.trimmed());
    if (!color.isValid())
        return;

    auto* manager = GeomManager::GeomManagerInstance::getInstance();
    GeomShapeObject* object = manager ? manager->getGeomShapeObject(uuid) : nullptr;
    applyActorColor(object, color);
}

void ImportGeometryBuilder::clearStepImportParts(const QString& importUuid)
{
    if (importUuid.isEmpty())
        return;
    stepImportRegistry().remove(importUuid);
    dirtyStepImports().remove(importUuid);
}
