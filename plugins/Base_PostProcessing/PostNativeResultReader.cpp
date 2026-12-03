#include "PostNativeResultReader.h"
#include <vtkActor.h>
#include <vtkAppendFilter.h>
#include <vtkCompositeDataIterator.h>
#include <vtkCompositeDataSet.h>
#include <vtkCamera.h>
#include <vtkCell.h>
#include <vtkCellType.h>
#include <vtkCellData.h>
#include <vtkCellDataToPointData.h>
#include <vtkCellPicker.h>
#include <vtkDataArray.h>
#include <vtkDataObject.h>
#include <vtkDataSet.h>
#include <vtkDataSetReader.h>
#include <vtkDoubleArray.h>
#include <vtkFloatArray.h>
#include <vtkFieldData.h>
#include <vtkDataSetMapper.h>
#include <vtkDataSetAttributes.h>
#include <vtkLookupTable.h>
#include <vtkMultiBlockDataSet.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkProperty.h>
#include <vtkRenderWindow.h>
#include <vtkRenderWindowInteractor.h>
#include <vtkRenderer.h>
#include <vtkRendererCollection.h>
#include <vtkScalarBarActor.h>
#include <vtkSmartPointer.h>
#include <vtkStringArray.h>
#include <vtkTecplotReader.h>
#include <vtkTextProperty.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLPolyDataReader.h>
#include <vtkXMLMultiBlockDataReader.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <QDebug>
#include <QElapsedTimer>
#include <QCache>
#include <QMutex>
#include <QMutexLocker>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QDesktopServices>
#include <QUrl>
#include <QMap>
#include <QPair>
#include <QRegularExpression>
#include <QTextStream>
#include <QVector>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <vector>
#include <charconv>


namespace
{
bool hasDirectReadableResultFiles(const QString& dirPath)
{
    QDir dir(dirPath);
    if (!dir.exists())
        return false;

    QDirIterator it(dirPath,
                     QStringList() << QStringLiteral("*.vtu")
                                  << QStringLiteral("*.vtk")
                                  << QStringLiteral("*.vtp")
                                  << QStringLiteral("*.vtm")
                                  << QStringLiteral("*.DAT")
                                  << QStringLiteral("*.dat")
                                  << QStringLiteral("*.txt"),
                    QDir::Files,
                    QDirIterator::Subdirectories);
    return it.hasNext();
}

bool isNumericTimeName(const QString& name, double* value = nullptr)
{
    bool ok = false;
    const double t = name.toDouble(&ok);
    ok = ok && std::isfinite(t);
    if (ok && value)
        *value = t;
    return ok;
}

QString thorMeshDir(const QString& caseDir);

bool hasThorMesh(const QString& caseDir)
{
    // ThorSwan native case mesh lives in setup/ThorMesh.
    const QDir meshDir(thorMeshDir(caseDir));
    return meshDir.exists(QStringLiteral("points")) &&
           meshDir.exists(QStringLiteral("faces")) &&
           meshDir.exists(QStringLiteral("owner")) &&
           meshDir.exists(QStringLiteral("boundary"));
}

QString thorMeshDir(const QString& caseDir)
{
    const QDir root(caseDir);
    return root.exists(QStringLiteral("网格/points")) ? root.filePath(QStringLiteral("网格"))
        : root.filePath(QStringLiteral("setup/ThorMesh"));
}

bool timeDirHasFieldFiles(const QString& timeDirPath)
{
    const QDir dir(timeDirPath);
    return dir.exists(QStringLiteral("U")) && dir.exists(QStringLiteral("p"));
}

QList<QPair<double, QString>> thorSwanTimeDirs(const QString& caseDir)
{
    QList<QPair<double, QString>> out;
    const QDir dir(caseDir);
    const QFileInfoList entries = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot,
                                                    QDir::Name);
    for (const QFileInfo& info : entries)
    {
        double t = 0.0;
        if (!isNumericTimeName(info.fileName(), &t))
            continue;
        if (!timeDirHasFieldFiles(info.absoluteFilePath()))
            continue;
        out.append(qMakePair(t, info.fileName()));
    }

    std::sort(out.begin(), out.end(), [](const QPair<double, QString>& a,
                                         const QPair<double, QString>& b) {
        return a.first < b.first;
    });
    return out;
}

bool hasReadableResultDirectory(const QString& dirPath)
{
    return (hasThorMesh(dirPath) && !thorSwanTimeDirs(dirPath).isEmpty())
        || hasDirectReadableResultFiles(dirPath);
}

int dataSetDimension(vtkDataSet* dataSet)
{
    if (!dataSet)
        return -1;

    int dimension = -1;
    const vtkIdType cellCount = dataSet->GetNumberOfCells();
    for (vtkIdType cellId = 0; cellId < cellCount && dimension < 3; ++cellId)
    {
        if (vtkCell* cell = dataSet->GetCell(cellId))
            dimension = std::max(dimension, cell->GetCellDimension());
    }
    return dimension;
}

int highestDataSetDimension(vtkDataObject* object)
{
    if (!object)
        return -1;

    if (auto* dataSet = vtkDataSet::SafeDownCast(object))
        return dataSetDimension(dataSet);

    int dimension = -1;
    if (auto* composite = vtkCompositeDataSet::SafeDownCast(object))
    {
        vtkSmartPointer<vtkCompositeDataIterator> iter;
        iter.TakeReference(composite->NewIterator());
        for (iter->InitTraversal(); !iter->IsDoneWithTraversal(); iter->GoToNextItem())
        {
            dimension = std::max(
                dimension, highestDataSetDimension(iter->GetCurrentDataObject()));
        }
    }
    return dimension;
}

void addDataObjectToAppender(vtkDataObject* object, vtkAppendFilter* appender,
                             int targetDimension, int& added)
{
    if (!object || !appender)
        return;

    if (auto* dataSet = vtkDataSet::SafeDownCast(object))
    {
        if (dataSet->GetNumberOfPoints() > 0 &&
            dataSetDimension(dataSet) == targetDimension)
        {
            appender->AddInputData(dataSet);
            ++added;
        }
        return;
    }

    if (auto* composite = vtkCompositeDataSet::SafeDownCast(object))
    {
        vtkSmartPointer<vtkCompositeDataIterator> iter;
        iter.TakeReference(composite->NewIterator());
        for (iter->InitTraversal(); !iter->IsDoneWithTraversal(); iter->GoToNextItem())
        {
            addDataObjectToAppender(iter->GetCurrentDataObject(), appender,
                                    targetDimension, added);
        }
    }
}

vtkSmartPointer<vtkUnstructuredGrid> dataObjectToUnstructuredGrid(vtkDataObject* object)
{
    if (!object)
        return nullptr;

    if (auto* grid = vtkUnstructuredGrid::SafeDownCast(object))
        return grid;

    auto appender = vtkSmartPointer<vtkAppendFilter>::New();
    const int targetDimension = highestDataSetDimension(object);
    if (targetDimension < 0)
        return nullptr;

    int added = 0;
    addDataObjectToAppender(object, appender, targetDimension, added);
    if (added <= 0)
        return nullptr;

    appender->Update();
    return appender->GetOutput();
}


QStringList splitWords(const QString& line)
{
    return line.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

int gmshElementDim(int type)
{
    switch (type)
    {
    case 1:
    case 8:
        return 1;
    case 2:
    case 3:
    case 9:
    case 10:
    case 16:
        return 2;
    case 4:
    case 5:
    case 6:
    case 7:
    case 11:
    case 17:
        return 3;
    default:
        return -1;
    }
}

int vtkTypeForGmshElement(int gmshType, int& nodeCount)
{
    nodeCount = 0;
    switch (gmshType)
    {
    case 1:
        nodeCount = 2;
        return VTK_LINE;
    case 2:
        nodeCount = 3;
        return VTK_TRIANGLE;
    case 3:
        nodeCount = 4;
        return VTK_QUAD;
    case 4:
        nodeCount = 4;
        return VTK_TETRA;
    case 5:
        nodeCount = 8;
        return VTK_HEXAHEDRON;
    case 6:
        nodeCount = 6;
        return VTK_WEDGE;
    case 7:
        nodeCount = 5;
        return VTK_PYRAMID;
    case 9:
        nodeCount = 6;
        return VTK_QUADRATIC_TRIANGLE;
    case 11:
        nodeCount = 10;
        return VTK_QUADRATIC_TETRA;
    default:
        return VTK_EMPTY_CELL;
    }
}

struct GmshElementRecord
{
    int gmshType = 0;
    int dim = -1;
    QVector<qint64> nodeTags;
};

void addGmshElement(QVector<GmshElementRecord>& elements, int gmshType,
                    const QVector<qint64>& nodeTags)
{
    int requiredNodeCount = 0;
    const int vtkType = vtkTypeForGmshElement(gmshType, requiredNodeCount);
    if (vtkType == VTK_EMPTY_CELL || requiredNodeCount <= 0 || nodeTags.size() < requiredNodeCount)
        return;

    GmshElementRecord elem;
    elem.gmshType = gmshType;
    elem.dim = gmshElementDim(gmshType);
    elem.nodeTags = nodeTags.mid(0, requiredNodeCount);
    elements.push_back(elem);
}

bool readGmshNodesAndElements(const QString& mshPath,
                              vtkPoints* points,
                              QMap<qint64, vtkIdType>& nodeIdToPointId,
                              QVector<GmshElementRecord>& elements)
{
    QFile file(mshPath);
    if (!file.open(QIODevice::ReadOnly))
    {
        qWarning() << "Unable to open msh file:" << mshPath;
        return false;
    }

    QTextStream in(&file);
    const QString text = in.readAll();
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                         Qt::SkipEmptyParts);
    if (lines.isEmpty())
        return false;

    QString version = QStringLiteral("2");
    for (int i = 0; i + 1 < lines.size(); ++i)
    {
        if (lines.at(i).trimmed() == QStringLiteral("$MeshFormat"))
        {
            const QStringList fmt = splitWords(lines.at(i + 1));
            if (!fmt.isEmpty())
                version = fmt.first();
            break;
        }
    }

    const bool isV4 = version.startsWith(QLatin1Char('4'));

    if (!isV4)
    {
        for (int i = 0; i < lines.size(); ++i)
        {
            const QString tag = lines.at(i).trimmed();
            if (tag == QStringLiteral("$Nodes") && i + 1 < lines.size())
            {
                bool ok = false;
                const int nodeCount = lines.at(++i).trimmed().toInt(&ok);
                if (!ok || nodeCount <= 0)
                    return false;

                for (int n = 0; n < nodeCount && i + 1 < lines.size(); ++n)
                {
                    const QStringList parts = splitWords(lines.at(++i));
                    if (parts.size() < 4)
                        continue;
                    const qint64 nodeId = parts.at(0).toLongLong();
                    const double x = parts.at(1).toDouble();
                    const double y = parts.at(2).toDouble();
                    const double z = parts.at(3).toDouble();
                    const vtkIdType pointId = points->InsertNextPoint(x, y, z);
                    nodeIdToPointId.insert(nodeId, pointId);
                }
            }
            else if (tag == QStringLiteral("$Elements") && i + 1 < lines.size())
            {
                bool ok = false;
                const int elemCount = lines.at(++i).trimmed().toInt(&ok);
                if (!ok || elemCount <= 0)
                    continue;

                for (int e = 0; e < elemCount && i + 1 < lines.size(); ++e)
                {
                    const QStringList parts = splitWords(lines.at(++i));
                    if (parts.size() < 4)
                        continue;

                    const int gmshType = parts.at(1).toInt();
                    const int tagCount = parts.at(2).toInt();
                    const int nodeStart = 3 + tagCount;
                    if (nodeStart >= parts.size())
                        continue;

                    QVector<qint64> nodeTags;
                    for (int p = nodeStart; p < parts.size(); ++p)
                        nodeTags.push_back(parts.at(p).toLongLong());
                    addGmshElement(elements, gmshType, nodeTags);
                }
            }
        }
        return points->GetNumberOfPoints() > 0 && !elements.isEmpty();
    }

    for (int i = 0; i < lines.size(); ++i)
    {
        const QString tag = lines.at(i).trimmed();
        if (tag == QStringLiteral("$Nodes") && i + 1 < lines.size())
        {
            const QStringList header = splitWords(lines.at(++i));
            if (header.size() < 4)
                return false;

            const int blockCount = header.at(0).toInt();
            for (int b = 0; b < blockCount && i + 1 < lines.size(); ++b)
            {
                const QStringList blockHeader = splitWords(lines.at(++i));
                if (blockHeader.size() < 4)
                    return false;

                const int parametric = blockHeader.at(2).toInt();
                const int nodesInBlock = blockHeader.at(3).toInt();

                QVector<qint64> nodeTags;
                while (nodeTags.size() < nodesInBlock && i + 1 < lines.size())
                {
                    const QStringList tagParts = splitWords(lines.at(++i));
                    for (const QString& one : tagParts)
                    {
                        if (nodeTags.size() >= nodesInBlock)
                            break;
                        nodeTags.push_back(one.toLongLong());
                    }
                }

                for (int n = 0; n < nodesInBlock && i + 1 < lines.size(); ++n)
                {
                    const QStringList coordParts = splitWords(lines.at(++i));
                    if (coordParts.size() < 3)
                        continue;

                    const double x = coordParts.at(0).toDouble();
                    const double y = coordParts.at(1).toDouble();
                    const double z = coordParts.at(2).toDouble();
                    const vtkIdType pointId = points->InsertNextPoint(x, y, z);
                    nodeIdToPointId.insert(nodeTags.value(n), pointId);

                    Q_UNUSED(parametric);
                }
            }
        }
        else if (tag == QStringLiteral("$Elements") && i + 1 < lines.size())
        {
            const QStringList header = splitWords(lines.at(++i));
            if (header.size() < 4)
                continue;

            const int blockCount = header.at(0).toInt();
            for (int b = 0; b < blockCount && i + 1 < lines.size(); ++b)
            {
                const QStringList blockHeader = splitWords(lines.at(++i));
                if (blockHeader.size() < 4)
                    break;

                const int gmshType = blockHeader.at(2).toInt();
                const int elemsInBlock = blockHeader.at(3).toInt();

                for (int e = 0; e < elemsInBlock && i + 1 < lines.size(); ++e)
                {
                    const QStringList parts = splitWords(lines.at(++i));
                    if (parts.size() < 2)
                        continue;

                    QVector<qint64> nodeTags;
                    for (int p = 1; p < parts.size(); ++p)
                        nodeTags.push_back(parts.at(p).toLongLong());
                    addGmshElement(elements, gmshType, nodeTags);
                }
            }
        }
    }

    return points->GetNumberOfPoints() > 0 && !elements.isEmpty();
}

vtkSmartPointer<vtkUnstructuredGrid> loadGmshVolumeGrid(const QString& mshPath)
{
    auto points = vtkSmartPointer<vtkPoints>::New();
    QMap<qint64, vtkIdType> nodeIdToPointId;
    QVector<GmshElementRecord> elements;

    if (!readGmshNodesAndElements(mshPath, points, nodeIdToPointId, elements))
        return nullptr;

    int targetDim = -1;
    for (const GmshElementRecord& elem : elements)
        targetDim = std::max(targetDim, elem.dim);

    if (targetDim < 0)
        return nullptr;

    auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
    grid->SetPoints(points);

    for (const GmshElementRecord& elem : elements)
    {
        if (elem.dim != targetDim)
            continue;

        int nodeCount = 0;
        const int vtkType = vtkTypeForGmshElement(elem.gmshType, nodeCount);
        if (vtkType == VTK_EMPTY_CELL || nodeCount <= 0 || elem.nodeTags.size() < nodeCount)
            continue;

        QVector<vtkIdType> ids;
        ids.reserve(nodeCount);
        bool ok = true;
        for (int i = 0; i < nodeCount; ++i)
        {
            const qint64 nodeTag = elem.nodeTags.at(i);
            if (!nodeIdToPointId.contains(nodeTag))
            {
                ok = false;
                break;
            }
            ids.push_back(nodeIdToPointId.value(nodeTag));
        }
        if (!ok)
            continue;

        grid->InsertNextCell(vtkType, ids.size(), ids.constData());
    }

    if (grid->GetNumberOfCells() <= 0)
    {
        qWarning() << "No supported cells found in msh file:" << mshPath;
        return nullptr;
    }

    grid->Squeeze();
    return grid;
}


QString removeLineComments(QString text)
{
    // Keep line boundaries without allocating a QString for every mesh row.
    static const QRegularExpression comment(QStringLiteral("//[^\\r\\n]*"));
    if(text.contains(QStringLiteral("//"))) text.remove(comment);
    return text;
}

class ThorAsciiCursor
{
public:
    explicit ThorAsciiCursor(const QString& source) : bytes(source.toLatin1()), current(bytes.constData()), end(current+bytes.size()) {}
    void whitespace() { while(current<end && (*current==' ' || *current=='\t' || *current=='\r' || *current=='\n')) ++current; }
    bool token(char expected) { whitespace(); if(current==end || *current!=expected) return false; ++current; return true; }
    template<class T> bool number(T& value) {
        whitespace(); if(current==end) return false;
        if(*current=='+') ++current;
        const auto result=std::from_chars(current,end,value);
        if(result.ec!=std::errc() || result.ptr==current) return false;
        current=result.ptr; return true;
    }
    bool done() { whitespace(); return current==end; }
private:
    QByteArray bytes;
    const char* current;
    const char* end;
};

bool extractThorPrimitiveList(const QString& filePath, QString& body, int* declaredCount = nullptr)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        qWarning() << "Unable to open polyMesh file:" << filePath;
        return false;
    }

    const QByteArray bytes=file.readAll();
    QString text=QString::fromUtf8(bytes.left(65536));

    // ThorSwan list 文件格式为：header ... n ( ... )。
    // 不能简单找第一个数字，因为 ThorFile 头里也有 version 2.0。
    static const QRegularExpression countRe(QStringLiteral("(?:^|\\n)\\s*(\\d+)\\s*(?:\\r?\\n)\\s*\\("));
    QRegularExpressionMatch m = countRe.match(text);
    if(!m.hasMatch()) { text=QString::fromUtf8(bytes); m=countRe.match(text); }
    if (!m.hasMatch())
    {
        qWarning() << "No primitive list found in:" << filePath;
        return false;
    }

    if (declaredCount)
        *declaredCount = m.captured(1).toInt();

    const qsizetype begin=text.left(m.capturedEnd()).toUtf8().size();
    int depth=1; qsizetype end=begin;
    for(;end<bytes.size();++end) {
        if(bytes[end]=='(') ++depth;
        else if(bytes[end]==')' && --depth==0) break;
    }
    if(depth || end>=bytes.size()) return false;
    body=removeLineComments(QString::fromUtf8(bytes.constData()+begin,end-begin));
    return true;
}

bool readPolyMeshPoints(const QString& path, vtkPoints* points)
{
    QElapsedTimer timer; timer.start();
    QString body; int count=0;
    if(!points || !extractThorPrimitiveList(path,body,&count) || count<=0) return false;
    if(count>1000000) qInfo()<<"[Post] Point list input"<<timer.elapsed()<<"ms";
    ThorAsciiCursor input(body);
    points->SetNumberOfPoints(count);
    for(int i=0;i<count;++i) {
        double xyz[3];
        if(!input.token('(') || !input.number(xyz[0]) || !input.number(xyz[1]) || !input.number(xyz[2]) || !input.token(')')) return false;
        for(double value:xyz) if(!std::isfinite(value)) return false;
        points->SetPoint(i,xyz);
    }
    return input.done();
}
bool readPolyMeshFaces(const QString& path, QVector<QVector<vtkIdType>>& faces)
{
    QString body; int count=0;
    if(!extractThorPrimitiveList(path,body,&count) || count<=0 || count>body.size()) return false;
    ThorAsciiCursor input(body); faces.reserve(count);
    for(int i=0;i<count;++i) {
        int vertices=0;
        if(!input.number(vertices) || vertices<=0 || vertices>body.size() || !input.token('(')) return false;
        QVector<vtkIdType> polygon; polygon.reserve(vertices);
        for(int j=0;j<vertices;++j) { vtkIdType id=0; if(!input.number(id)) return false; polygon.push_back(id); }
        if(!input.token(')')) return false;
        faces.push_back(polygon);
    }
    return input.done();
}
bool readPolyMeshLabelList(const QString& path, QVector<int>& labels)
{
    QString body; int count=0;
    if(!extractThorPrimitiveList(path,body,&count) || count<0 || count>body.size()) return false;
    ThorAsciiCursor input(body); labels.reserve(count);
    for(int i=0;i<count;++i) { int value=0; if(!input.number(value)) return false; labels.push_back(value); }
    return input.done();
}

vtkSmartPointer<vtkUnstructuredGrid> loadThorMeshVolumeGrid(const QString& caseDir)
{
    const QString meshDir = thorMeshDir(caseDir);

    auto points = vtkSmartPointer<vtkPoints>::New();
    if (!readPolyMeshPoints(QDir(meshDir).filePath(QStringLiteral("points")), points))
        return nullptr;

    QVector<QVector<vtkIdType>> faces;
    if (!readPolyMeshFaces(QDir(meshDir).filePath(QStringLiteral("faces")), faces))
        return nullptr;

    QVector<int> owner;
    if (!readPolyMeshLabelList(QDir(meshDir).filePath(QStringLiteral("owner")), owner))
        return nullptr;

    QVector<int> neighbour;
    const QString neighbourPath = QDir(meshDir).filePath(QStringLiteral("neighbour"));
    if (QFileInfo::exists(neighbourPath))
        readPolyMeshLabelList(neighbourPath, neighbour);

    int cellCount = 0;
    for (int c : owner)
        cellCount = std::max(cellCount, c + 1);
    for (int c : neighbour)
        cellCount = std::max(cellCount, c + 1);

    if (cellCount <= 0)
    {
        qWarning() << "ThorMesh has no cells:" << meshDir;
        return nullptr;
    }

    QVector<QVector<int>> cellFaceIds(cellCount);
    const int faceCount = std::min(faces.size(), owner.size());
    for (int faceId = 0; faceId < faceCount; ++faceId)
    {
        const int own = owner.value(faceId, -1);
        if (own >= 0 && own < cellFaceIds.size())
            cellFaceIds[own].push_back(faceId);

        if (faceId < neighbour.size())
        {
            const int nei = neighbour.value(faceId, -1);
            if (nei >= 0 && nei < cellFaceIds.size())
                cellFaceIds[nei].push_back(faceId);
        }
    }

    auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
    grid->SetPoints(points);

    int insertedCells = 0;
    for (const QVector<int>& faceIds : cellFaceIds)
    {
        if (faceIds.size() < 4)
            continue;

        std::vector<vtkIdType> faceStream;
        faceStream.reserve(1 + static_cast<size_t>(faceIds.size()) * 5);
        faceStream.push_back(static_cast<vtkIdType>(faceIds.size()));
        for (int faceId : faceIds)
        {
            if (faceId < 0 || faceId >= faces.size())
                continue;

            const QVector<vtkIdType>& pts = faces.at(faceId);
            if (pts.size() < 3)
                continue;

            faceStream.push_back(static_cast<vtkIdType>(pts.size()));
            for (vtkIdType pid : pts)
                faceStream.push_back(pid);
        }

        if (faceStream.size() > 1)
        {
            grid->InsertNextCell(VTK_POLYHEDRON,
                                 static_cast<vtkIdType>(faceStream.size()),
                                 faceStream.data());
            ++insertedCells;
        }
    }

    if (insertedCells <= 0)
    {
        qWarning() << "Failed to reconstruct cells from ThorMesh:" << meshDir;
        return nullptr;
    }

    grid->Squeeze();
    return grid;
}


QString thorDictionary(const QString& text, const QString& key)
{
    const QRegularExpression re(QStringLiteral("(?:^|[\\s;])\"?%1\"?\\s*\\{")
        .arg(QRegularExpression::escape(key)));
    const auto match = re.match(text);
    if (!match.hasMatch()) return {};
    const int begin = text.indexOf('{', match.capturedStart());
    int depth = 1;
    for (int i = begin + 1; i < text.size(); ++i) {
        if (text[i] == '{') ++depth;
        else if (text[i] == '}' && --depth == 0)
            return text.mid(begin + 1, i - begin - 1);
    }
    return {};
}
struct ThorPatch { QString name; int start = 0; int count = 0; };
QVector<ThorPatch> readThorPatches(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QString text = removeLineComments(QString::fromUtf8(file.readAll()));
    QVector<ThorPatch> patches;
    const QRegularExpression block(QStringLiteral("([A-Za-z_][A-Za-z0-9_]*)\\s*\\{([^{}]*)\\}"));
    const QRegularExpression start(QStringLiteral("\\bstartFace\\s+(\\d+)\\s*;"));
    const QRegularExpression count(QStringLiteral("\\bnFaces\\s+(\\d+)\\s*;"));
    auto matches = block.globalMatch(text);
    while (matches.hasNext()) {
        const auto m = matches.next();
        const auto a = start.match(m.captured(2)), b = count.match(m.captured(2));
        if (a.hasMatch() && b.hasMatch())
            patches.append({m.captured(1), a.captured(1).toInt(), b.captured(1).toInt()});
    }
    return patches;
}

struct ThorSurfaceMesh
{
    vtkSmartPointer<vtkUnstructuredGrid> grid;
    QVector<int> faceIds;
    QVector<ThorPatch> patches;
    QVector<int> sourceCellIds; // 每个显示面对应的原始体单元编号，用于把 cellField 映射到表面
    int sourceCellCount = 0;
};

ThorSurfaceMesh readThorMeshSurfaceGrid(const QString& caseDir)
{
    ThorSurfaceMesh out;

    const QString meshDir = thorMeshDir(caseDir);

    auto points = vtkSmartPointer<vtkPoints>::New();
    if (!readPolyMeshPoints(QDir(meshDir).filePath(QStringLiteral("points")), points))
        return out;

    QVector<QVector<vtkIdType>> faces;
    if (!readPolyMeshFaces(QDir(meshDir).filePath(QStringLiteral("faces")), faces))
        return out;

    QVector<int> owner;
    if (!readPolyMeshLabelList(QDir(meshDir).filePath(QStringLiteral("owner")), owner))
        return out;

    QVector<int> neighbour;
    const QString neighbourPath = QDir(meshDir).filePath(QStringLiteral("neighbour"));
    if (QFileInfo::exists(neighbourPath))
        readPolyMeshLabelList(neighbourPath, neighbour);

    int cellCount = 0;
    for (int c : owner)
        cellCount = std::max(cellCount, c + 1);
    for (int c : neighbour)
        cellCount = std::max(cellCount, c + 1);

    if (cellCount <= 0)
    {
        qWarning() << "ThorMesh has no cells:" << meshDir;
        return out;
    }

    out.sourceCellCount = cellCount;

    auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
    out.patches = readThorPatches(QDir(meshDir).filePath(QStringLiteral("boundary")));
    if (out.patches.isEmpty()) return out;
    auto displayPoints = vtkSmartPointer<vtkPoints>::New();
    displayPoints->SetDataTypeToDouble();
    grid->SetPoints(displayPoints);
    QMap<QPair<int, vtkIdType>, vtkIdType> patchPoints;

    const vtkIdType pointCount = points->GetNumberOfPoints();

    // ThorMesh 的约定：前 neighbour.size() 个是内部面，后面是边界面。
    // 这里后处理只构造外表面网格，避免直接构造 VTK_POLYHEDRON 时由于面方向/复杂多面体导致崩溃。
    const int firstBoundaryFace = std::min(neighbour.size(), faces.size());
    const int lastFace = std::min(faces.size(), owner.size());

    QVector<int> patchOrder;
    for(int p=0;p<out.patches.size();++p) patchOrder.append(p);
    std::sort(patchOrder.begin(),patchOrder.end(),[&](int a,int b){return out.patches[a].start<out.patches[b].start;});
    int currentPatch=0;
    int insertedFaces = 0;
    for (int faceId = firstBoundaryFace; faceId < lastFace; ++faceId)
    {
        const QVector<vtkIdType>& pts = faces.at(faceId);
        if (pts.size() < 3)
            continue;

        bool valid = true;
        std::set<vtkIdType> uniquePts;
        for (vtkIdType pid : pts)
        {
            if (pid < 0 || pid >= pointCount)
            {
                valid = false;
                break;
            }
            uniquePts.insert(pid);
        }
        if (!valid || uniquePts.size() < 3)
            continue;

        int patchId = -1;
        while(currentPatch<patchOrder.size() && faceId>=out.patches[patchOrder[currentPatch]].start+out.patches[patchOrder[currentPatch]].count) ++currentPatch;
        if(currentPatch<patchOrder.size()) {
            const int p=patchOrder[currentPatch];
            if(faceId>=out.patches[p].start) patchId=p;
        }
        if (patchId < 0) return ThorSurfaceMesh{};
        // Separate patch vertices so interpolation cannot blend inlet and wall values.
        QVector<vtkIdType> displayIds;
        for (vtkIdType pid : pts) {
            const auto key = qMakePair(patchId, pid);
            if (!patchPoints.contains(key))
                patchPoints.insert(key, displayPoints->InsertNextPoint(points->GetPoint(pid)));
            displayIds.append(patchPoints.value(key));
        }
        grid->InsertNextCell(VTK_POLYGON, static_cast<vtkIdType>(displayIds.size()), displayIds.constData());
        out.faceIds.push_back(faceId);

        out.sourceCellIds.push_back(owner.value(faceId, -1));
        ++insertedFaces;
    }

    if (insertedFaces <= 0)
    {
        qWarning() << "Failed to reconstruct boundary surface from ThorMesh:" << meshDir;
        return out;
    }

    grid->Squeeze();
    out.grid = grid;
    return out;
}


QString numberRegexPattern()
{
    return QStringLiteral("[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?");
}

ThorSurfaceMesh loadThorMeshSurfaceGrid(const QString& caseDir)
{
    static QMutex mutex;
    static QCache<QString, ThorSurfaceMesh> cache(256*1024);
    const QDir mesh(thorMeshDir(caseDir));
    QString key=mesh.absolutePath();
    for(const auto& name:{"points","faces","owner","neighbour","boundary"}) {
        const QFileInfo file(mesh.filePath(name));
        key+=QStringLiteral("|%1:%2:%3").arg(name).arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch());
    }
    auto clone=[](ThorSurfaceMesh value) {
        if(value.grid) {
            auto grid=vtkSmartPointer<vtkUnstructuredGrid>::New(); grid->ShallowCopy(value.grid); value.grid=grid;
        }
        return value;
    };
    { QMutexLocker guard(&mutex); if(auto* found=cache.object(key)) return clone(*found); }
    auto value=readThorMeshSurfaceGrid(caseDir);
    if(value.grid) {
        const int cost=qMax(1,int(value.grid->GetActualMemorySize()+(value.faceIds.size()+value.sourceCellIds.size())*sizeof(int)/1024));
        QMutexLocker guard(&mutex); cache.insert(key,new ThorSurfaceMesh(value),cost);
    }
    return clone(value);
}

struct ThorInternalField
{
    QString name;
    int components = 0;
    bool uniform = false;
    QVector<double> values; // flattened tuple values
    QString boundaryText;
};

bool parseThorFieldText(const QString& text, const QString& name, ThorInternalField& field)
{
    if (!text.contains(QStringLiteral("internalField"))) return false;
    field = ThorInternalField();
    field.name = name;

    const QString num = numberRegexPattern();
    const QRegularExpression nonUniformRe(
        QStringLiteral("internalField\\s+nonuniform\\s+List<([^>]+)>\\s+(\\d+)\\s*\\("));
    QRegularExpressionMatch m=nonUniformRe.match(text);
    if(m.hasMatch()) {
        const QString type=m.captured(1).trimmed().toLower();
        field.components=type==QStringLiteral("vector") ? 3 : type==QStringLiteral("scalar") ? 1 : 0;
        bool ok=false; const int count=m.captured(2).toInt(&ok);
        if(!ok || count<=0 || !field.components || qint64(count)*field.components>text.size()) return false;
        ThorAsciiCursor input(text.mid(m.capturedEnd()));
        field.values.reserve(qsizetype(count)*field.components);
        for(int i=0;i<count;++i) {
            if(field.components==3 && !input.token('(')) return false;
            for(int component=0;component<field.components;++component) {
                double value=0; if(!input.number(value) || !std::isfinite(value)) return false;
                field.values.push_back(value);
            }
            if(field.components==3 && !input.token(')')) return false;
        }
        return input.token(')') && input.token(';');
    }

    const QRegularExpression uniformVecRe(
        QStringLiteral("internalField\\s+uniform\\s*\\(\\s*(%1)\\s+(%1)\\s+(%1)\\s*\\)\\s*;").arg(num));
    m = uniformVecRe.match(text);
    if (m.hasMatch())
    {
        field.components = 3;
        field.uniform = true;
        field.values << m.captured(1).toDouble()
                     << m.captured(2).toDouble()
                     << m.captured(3).toDouble();
        return std::all_of(field.values.cbegin(), field.values.cend(),
            [](double value) { return std::isfinite(value); });
    }

    const QRegularExpression uniformScalarRe(
        QStringLiteral("internalField\\s+uniform\\s+(%1)\\s*;").arg(num));
    m = uniformScalarRe.match(text);
    if (m.hasMatch())
    {
        field.components = 1;
        field.uniform = true;
        field.values << m.captured(1).toDouble();
        return std::isfinite(field.values.first());
    }

    return false;
}

bool parseThorInternalFieldFile(const QString& filePath, ThorInternalField& field)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QString text = removeLineComments(QString::fromUtf8(file.readAll()));
    // Face fluxes are not cell fields even if their tuple counts happen to match.
    if (!text.contains(QRegularExpression(QStringLiteral("class\\s+(?:cell|vol)(?:Scalar|Vector)Field\\s*;"))))
        return false;
    if(!parseThorFieldText(text, QFileInfo(filePath).fileName(), field)) return false;
    field.boundaryText=thorDictionary(text,QStringLiteral("boundaryField"));
    return true;
}

bool attachThorFieldToGrid(vtkUnstructuredGrid* grid, const ThorInternalField& field)
{
    if (!grid || field.components <= 0 || field.values.isEmpty())
        return false;

    const vtkIdType cellCount = grid->GetNumberOfCells();
    const vtkIdType pointCount = grid->GetNumberOfPoints();
    vtkDataSetAttributes* target = nullptr;
    vtkIdType tupleCount = 0;

    if (field.uniform)
    {
        target = grid->GetCellData();
        tupleCount = cellCount;
    }
    else
    {
        const vtkIdType parsedTuples = field.values.size() / field.components;
        if (parsedTuples == cellCount)
        {
            target = grid->GetCellData();
            tupleCount = cellCount;
        }
        else if (parsedTuples == pointCount)
        {
            target = grid->GetPointData();
            tupleCount = pointCount;
        }
        else
        {
            // 例如 phi 是面通量，数量通常对应 face，不对应 cell/point，云图这里先跳过。
            qWarning() << "Skip field because tuple count does not match cells or points:"
                       << field.name << "tuples" << parsedTuples
                       << "cells" << cellCount << "points" << pointCount;
            return false;
        }
    }

    auto array = vtkSmartPointer<vtkDoubleArray>::New();
    array->SetName(field.name.toUtf8().constData());
    array->SetNumberOfComponents(field.components);
    array->SetNumberOfTuples(tupleCount);

    for (vtkIdType tupleId = 0; tupleId < tupleCount; ++tupleId)
    {
        for (int c = 0; c < field.components; ++c)
        {
            const double value = field.uniform ? field.values.value(c)
                                               : field.values.value(tupleId * field.components + c);
            array->SetComponent(tupleId, c, value);
        }
    }

    target->AddArray(array);
    if (field.components == 1)
        target->SetScalars(array);
    else
        target->SetVectors(array);
    return true;
}


bool attachThorFieldToSurfaceGrid(vtkUnstructuredGrid* grid,
                                  const ThorInternalField& field,
                                  const QVector<int>& sourceCellIds,
                                  int sourceCellCount)
{
    if (!grid || field.components <= 0 || field.values.isEmpty())
        return false;

    const vtkIdType surfaceCellCount = grid->GetNumberOfCells();
    const vtkIdType pointCount = grid->GetNumberOfPoints();
    if (surfaceCellCount <= 0)
        return false;

    vtkDataSetAttributes* target = nullptr;
    vtkIdType tupleCount = 0;
    const vtkIdType parsedTuples = field.uniform ? 1 : field.values.size() / field.components;

    auto array = vtkSmartPointer<vtkDoubleArray>::New();
    array->SetName(field.name.toUtf8().constData());
    array->SetNumberOfComponents(field.components);

    if (field.uniform)
    {
        target = grid->GetCellData();
        tupleCount = surfaceCellCount;
        array->SetNumberOfTuples(tupleCount);

        for (vtkIdType tupleId = 0; tupleId < tupleCount; ++tupleId)
        {
            for (int c = 0; c < field.components; ++c)
                array->SetComponent(tupleId, c, field.values.value(c));
        }
    }
    else if (parsedTuples == sourceCellCount && sourceCellIds.size() == surfaceCellCount)
    {
        // ThorSwan 的 U、p 是体单元场。
        // 当前显示的是边界表面，所以把每个边界面的 owner 单元值映射到这个面上。
        target = grid->GetCellData();
        tupleCount = surfaceCellCount;
        array->SetNumberOfTuples(tupleCount);

        for (vtkIdType faceTupleId = 0; faceTupleId < tupleCount; ++faceTupleId)
        {
            const int sourceCellId = sourceCellIds.value(static_cast<int>(faceTupleId), -1);
            if (sourceCellId < 0 || sourceCellId >= parsedTuples)
                return false;

            for (int c = 0; c < field.components; ++c)
                array->SetComponent(faceTupleId, c,
                                    field.values.value(sourceCellId * field.components + c));
        }
    }
    else if (parsedTuples == surfaceCellCount)
    {
        target = grid->GetCellData();
        tupleCount = surfaceCellCount;
        array->SetNumberOfTuples(tupleCount);

        for (vtkIdType tupleId = 0; tupleId < tupleCount; ++tupleId)
        {
            for (int c = 0; c < field.components; ++c)
                array->SetComponent(tupleId, c,
                                    field.values.value(tupleId * field.components + c));
        }
    }
    else if (parsedTuples == pointCount)
    {
        target = grid->GetPointData();
        tupleCount = pointCount;
        array->SetNumberOfTuples(tupleCount);

        for (vtkIdType tupleId = 0; tupleId < tupleCount; ++tupleId)
        {
            for (int c = 0; c < field.components; ++c)
                array->SetComponent(tupleId, c,
                                    field.values.value(tupleId * field.components + c));
        }
    }
    else
    {
        qWarning() << "Skip field because tuple count does not match source cells, surface cells or points:"
                   << field.name << "tuples" << parsedTuples
                   << "sourceCells" << sourceCellCount
                   << "surfaceCells" << surfaceCellCount
                   << "points" << pointCount;
        return false;
    }

    if (!target || tupleCount <= 0)
        return false;

    target->AddArray(array);
    if (field.components == 1)
        target->SetScalars(array);
    else
        target->SetVectors(array);
    return true;
}


// Use stored boundary values when present. Owner values are valid only for
// supported extrapolated conditions; never substitute them for an unknown patch.
bool applyThorBoundaryField(const QString& filePath, const ThorSurfaceMesh& surface,
    const ThorInternalField& internal)
{
    Q_UNUSED(filePath);
    const QString& boundary=internal.boundaryText;
    auto* array = surface.grid->GetCellData()->GetArray(internal.name.toUtf8().constData());
    if (!array || boundary.isEmpty()) return false;
    QHash<QString,QString> patchBodies;
    const QRegularExpression headers(QStringLiteral("([A-Za-z_][A-Za-z0-9_]*)\\s*\\{"));
    qsizetype offset=0;
    while(offset<boundary.size()) {
        const auto header=headers.match(boundary,offset); if(!header.hasMatch()) break;
        const qsizetype begin=header.capturedEnd(); qsizetype end=begin; int depth=1;
        for(;end<boundary.size();++end) {
            if(boundary[end]=='{') ++depth;
            else if(boundary[end]=='}' && --depth==0) break;
        }
        if(depth) return false;
        patchBodies.insert(header.captured(1),boundary.mid(begin,end-begin)); offset=end+1;
    }
    for (const auto& patch : surface.patches) {
        if (patch.count == 0) continue;
        const QString body = patchBodies.value(patch.name);
        const QRegularExpression typeRe(QStringLiteral("\\btype\\s+(\\w+)\\s*;"));
        const QString type = typeRe.match(body).captured(1);
        if (type.isEmpty()) {
            qWarning() << "Missing or invalid boundary field type:"
                       << internal.name << patch.name;
            return false;
        }
        // An empty patch is the front/back face of a 2D thin-layer case.
        // It intentionally contains no boundary "value". The surface grid
        // already carries the neighbouring volume cell's internal value;
        // retain that value to display the 2D solution on these faces.
        if (type == QStringLiteral("empty"))
            continue;
        ThorInternalField values;
        const QString valueText = QString(body).replace(
            QRegularExpression(QStringLiteral("\\bvalue\\s+")), QStringLiteral("internalField "));
        const bool hasValues = parseThorFieldText(valueText, internal.name, values);
        if (!hasValues && body.contains(QRegularExpression(QStringLiteral("\\bvalue\\s+"))))
            return false;
        if (hasValues && (values.components != internal.components
            || (!values.uniform && values.values.size() / values.components != patch.count))) return false;
        const bool zero = type == QStringLiteral("noSlip") && internal.components == 3;
        const bool extrapolate = type == QStringLiteral("zeroGradient");
        if (!hasValues && !zero && !extrapolate) {
            qWarning() << "Boundary field has no readable values:" << internal.name << patch.name << type;
            return false;
        }
        const auto first=std::lower_bound(surface.faceIds.cbegin(),surface.faceIds.cend(),patch.start);
        const auto last=std::lower_bound(first,surface.faceIds.cend(),patch.start+patch.count);
        for (auto id=first; id!=last; ++id) {
            const int face=int(id-surface.faceIds.cbegin());
            const int local=*id-patch.start;
            for (int c = 0; c < internal.components; ++c) {
                if (hasValues)
                    array->SetComponent(face, c, values.values[(values.uniform ? 0 : local) * values.components + c]);
                else if (zero)
                    array->SetComponent(face, c, 0.0);
            }
        }
    }
    return true;
}

QString timeDirNameForValue(const QString& caseDir, double timeValue)
{
    const auto times = thorSwanTimeDirs(caseDir);
    if (times.isEmpty())
        return QString();

    QString bestName = times.first().second;
    double bestDiff = std::abs(times.first().first - timeValue);
    for (const auto& item : times)
    {
        const double diff = std::abs(item.first - timeValue);
        if (diff < bestDiff)
        {
            bestDiff = diff;
            bestName = item.second;
        }
    }
    return bestName;
}

void addMagnitudeArrays(vtkUnstructuredGrid* grid);

vtkSmartPointer<vtkUnstructuredGrid> loadThorMeshCaseGrid(const QString& caseDir,
                                                           double timeValue,
                                                           PostNativeResultReader::SurfaceFieldSource source)
{
    // 直接重建 VTK_POLYHEDRON 对面方向和复杂单元很敏感，
    // 容易在渲染阶段崩溃。这里改为构造边界表面网格，并把体单元场通过 owner 映射到表面面元。
    // 对云图显示来说，这和 ParaView 默认显示外表面更接近，也更稳定。
    ThorSurfaceMesh surface = loadThorMeshSurfaceGrid(caseDir);
    auto grid = surface.grid;
    if (!grid)
        return nullptr;

    const QString timeName = timeDirNameForValue(caseDir, timeValue);
    if (timeName.isEmpty())
        return grid;

    const QDir timeDir(QDir(caseDir).filePath(timeName));
    const QFileInfoList fieldFiles = timeDir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot,
                                                           QDir::Name);
    int addedFields = 0;
    for (const QFileInfo& info : fieldFiles)
    {
        ThorInternalField field;
        if (!parseThorInternalFieldFile(info.absoluteFilePath(), field))
            continue;
        if (attachThorFieldToSurfaceGrid(grid, field,
                                         surface.sourceCellIds,
                                         surface.sourceCellCount)) {
            if (source == PostNativeResultReader::SurfaceFieldSource::InternalCells ||
                applyThorBoundaryField(info.absoluteFilePath(), surface, field))
                ++addedFields;
            else
                grid->GetCellData()->RemoveArray(field.name.toUtf8().constData());
        }
    }

    if (addedFields <= 0)
    {
        qWarning() << "ThorMesh surface was read, but no fields were attached from:"
                   << timeDir.absolutePath();
    }

    if (addedFields <= 0) return nullptr;
    // Interpolate only for presentation; retain the raw face values in CellData.
    // Vertices are shared within each patch, never across distinct boundaries.
    auto interpolate = vtkSmartPointer<vtkCellDataToPointData>::New();
    interpolate->SetInputData(grid);
    interpolate->PassCellDataOn();
    interpolate->Update();
    auto displayGrid = vtkSmartPointer<vtkUnstructuredGrid>::New();
    displayGrid->ShallowCopy(interpolate->GetOutput());
    addMagnitudeArrays(displayGrid);
    return displayGrid;
}

vtkSmartPointer<vtkUnstructuredGrid> loadThorSwanCaseGrid(const QString& caseDir,
                                                           double timeValue,
                                                           PostNativeResultReader::SurfaceFieldSource source)
{
    if (!hasThorMesh(caseDir))
    {
        qWarning() << "ThorSwan case has no setup/ThorMesh:" << caseDir;
        return nullptr;
    }
    return loadThorMeshCaseGrid(caseDir, timeValue, source);
}

void appendArrayNames(vtkFieldData* fieldData, QStringList& names)
{
    if (!fieldData)
        return;

    const int n = fieldData->GetNumberOfArrays();
    for (int i = 0; i < n; ++i)
    {
        auto* array = fieldData->GetArray(i);
        if (!array || array->GetNumberOfComponents() != 1)
            continue;
        const char* name = array->GetName();
        if (!name || !*name)
            continue;

        const QString qName = QString::fromUtf8(name);
        if (!names.contains(qName))
            names << qName;
    }
}

QStringList scalarArrayNames(vtkUnstructuredGrid* grid)
{
    QStringList names;
    if (!grid)
        return names;

    appendArrayNames(grid->GetPointData(), names);
    appendArrayNames(grid->GetCellData(), names);
    return names;
}

void addMagnitudeArraysToFieldData(vtkFieldData* fieldData)
{
    if (!fieldData)
        return;

    const int n = fieldData->GetNumberOfArrays();
    for (int i = 0; i < n; ++i)
    {
        vtkDataArray* arr = fieldData->GetArray(i);
        if (!arr || arr->GetNumberOfComponents() <= 1)
            continue;

        const char* rawName = arr->GetName();
        if (!rawName || !*rawName)
            continue;

        const QString magName = QString::fromUtf8(rawName) + QStringLiteral("_mag");
        if (fieldData->GetArray(magName.toUtf8().constData()))
            continue;

        const vtkIdType numTuples = arr->GetNumberOfTuples();
        auto mag = vtkSmartPointer<vtkDoubleArray>::New();
        mag->SetName(magName.toUtf8().constData());
        mag->SetNumberOfComponents(1);
        mag->SetNumberOfTuples(numTuples);
        double* dst = mag->GetPointer(0);

        const int compCount = arr->GetNumberOfComponents();
        if (auto* dbl = vtkDoubleArray::SafeDownCast(arr))
        {
            const double* src = dbl->GetPointer(0);
            for (vtkIdType tupleId = 0; tupleId < numTuples; ++tupleId)
            {
                const double* base = src + tupleId * compCount;
                double sum = 0.0;
                for (int c = 0; c < compCount; ++c)
                    sum += base[c] * base[c];
                dst[tupleId] = std::sqrt(sum);
            }
        }
        else if (auto* flt = vtkFloatArray::SafeDownCast(arr))
        {
            const float* src = flt->GetPointer(0);
            for (vtkIdType tupleId = 0; tupleId < numTuples; ++tupleId)
            {
                const float* base = src + tupleId * compCount;
                double sum = 0.0;
                for (int c = 0; c < compCount; ++c)
                {
                    const double v = static_cast<double>(base[c]);
                    sum += v * v;
                }
                dst[tupleId] = std::sqrt(sum);
            }
        }
        else
        {
            for (vtkIdType tupleId = 0; tupleId < numTuples; ++tupleId)
            {
                double sum = 0.0;
                for (int c = 0; c < compCount; ++c)
                {
                    const double v = arr->GetComponent(tupleId, c);
                    sum += v * v;
                }
                dst[tupleId] = std::sqrt(sum);
            }
        }
        fieldData->AddArray(mag);
    }
}

void addMagnitudeArrays(vtkUnstructuredGrid* grid)
{
    if (!grid)
        return;

    addMagnitudeArraysToFieldData(grid->GetPointData());
    addMagnitudeArraysToFieldData(grid->GetCellData());
}


}
namespace PostNativeResultReader {
void addDerivedMagnitudes(vtkUnstructuredGrid* grid)
{
    addMagnitudeArrays(grid);
}

bool isNativeCase(const QString& sourceDir) { return hasThorMesh(sourceDir) && !thorSwanTimeDirs(sourceDir).isEmpty(); }
QStringList frameDirectories(const QString& sourceDir) {
    QStringList paths;
    if (!hasThorMesh(sourceDir)) return paths;
    for (const auto& entry : thorSwanTimeDirs(sourceDir)) paths.push_back(QDir(sourceDir).filePath(entry.second));
    return paths;
}
QStringList resultDirectories(const QString& projectDir) {
    QStringList paths;
    if (projectDir.isEmpty()) return paths;
    QDir project(projectDir);
    for (const QString& relative : {QStringLiteral("结果"), QStringLiteral("输入/算例"),
         QStringLiteral("Base_Solver/ThorSwanCase"), QStringLiteral("Base_PostProcessing/ThorSwan")}) {
        const QString path = project.filePath(relative);
        const auto frames = frameDirectories(path);
        if (frames.isEmpty()) continue;
        // Prefer the project's exported results and fall back to the native solver case.
        paths.push_back(path);
        if (frames.size() > 1) break;
    }
    // tmsr_ext/ 下的案例由另一插件创建；扫描一层 case.yaml，而不是
    // 仅识别旧 Base_Solver/ThorSwanCase 固定路径。多区 CHT 可能只生成 VTM。
    const QDir ext(project.filePath(QStringLiteral("tmsr_ext")));
    for (const QFileInfo& entry : ext.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        const QDir caseRoot(entry.absoluteFilePath());
        if (!caseRoot.exists(QStringLiteral("case.yaml")))
            continue;
        const bool nativeReady = !frameDirectories(caseRoot.absolutePath()).isEmpty();
        const QDir vtkRoot(caseRoot.filePath(QStringLiteral("VTK")));
        const bool vtkReady = !vtkRoot.entryList(
            {QStringLiteral("*.vtm.series")}, QDir::Files).isEmpty();
        if ((nativeReady || vtkReady) && !paths.contains(caseRoot.absolutePath()))
            paths.push_back(caseRoot.absolutePath());
    }
    return paths;
}
vtkSmartPointer<vtkUnstructuredGrid> readVolumeFrame(const QString& frameDir) {
    QElapsedTimer elapsed; elapsed.start();
    const QFileInfo info(frameDir);
    if (!info.isDir()) return nullptr;
    const QString caseDir = info.dir().absolutePath();
    if (!hasThorMesh(caseDir)) return nullptr;
    QDir mesh(thorMeshDir(caseDir));
    auto points = vtkSmartPointer<vtkPoints>::New();
    points->SetDataTypeToDouble();
    QVector<QVector<vtkIdType>> faces;
    QVector<int> owner, neighbour;
    if (!readPolyMeshPoints(mesh.filePath("points"), points)) return nullptr;
    const bool large = points->GetNumberOfPoints()>1000000;
    if(large) qInfo()<<"[Post] Native points"<<elapsed.elapsed()<<"ms";
    if (!readPolyMeshFaces(mesh.filePath("faces"), faces)) return nullptr;
    if(large) qInfo()<<"[Post] Native faces"<<elapsed.elapsed()<<"ms";
    if (!readPolyMeshLabelList(mesh.filePath("owner"), owner) || faces.size()!=owner.size()) return nullptr;
    if (mesh.exists("neighbour") && !readPolyMeshLabelList(mesh.filePath("neighbour"), neighbour)) return nullptr;
    int count = 0;
    for (int id : owner) count = std::max(count, id + 1);
    for (int id : neighbour) count = std::max(count, id + 1);
    if (count <= 0 || neighbour.size() > faces.size()) return nullptr;
    QVector<QVector<int>> cellFaces(count);
    for (int i = 0; i < faces.size(); ++i) {
        if (owner[i] < 0 || owner[i] >= count) return nullptr;
        cellFaces[owner[i]].push_back(i);
        if (i < neighbour.size()) {
            if (neighbour[i] < 0 || neighbour[i] >= count) return nullptr;
            cellFaces[neighbour[i]].push_back(i);
        }
        for (auto id : faces[i]) if (id < 0 || id >= points->GetNumberOfPoints()) return nullptr;
    }
    auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
    if(large) qInfo()<<"[Post] Native topology"<<elapsed.elapsed()<<"ms";
    grid->SetPoints(points);
    grid->Allocate(count);
    QVector<int> parentCells;
    // Convex finite-volume cells are split into standard tetrahedra. Never pass
    // the legacy malformed polyhedron face stream into VTK cutter/contour filters.
    for (int cell = 0; cell < count; ++cell) {
        QSet<vtkIdType> vertices;
        for (int f : cellFaces[cell]) for (auto id : faces[f]) vertices.insert(id);
        if (vertices.size() < 4) return nullptr;
        bool tetrahedron = vertices.size()==4 && cellFaces[cell].size()==4;
        for (int f : cellFaces[cell]) tetrahedron = tetrahedron && faces[f].size()==3;
        if (tetrahedron) {
            auto ordered = vertices.values(); std::sort(ordered.begin(),ordered.end());
            vtkIdType ids[4]{ordered[0],ordered[1],ordered[2],ordered[3]};
            double origin[3],a[3],b[3],c[3]; points->GetPoint(ids[0],origin);
            points->GetPoint(ids[1],a); points->GetPoint(ids[2],b); points->GetPoint(ids[3],c);
            for(int d=0;d<3;++d){a[d]-=origin[d];b[d]-=origin[d];c[d]-=origin[d];}
            const double determinant=a[0]*(b[1]*c[2]-b[2]*c[1])-a[1]*(b[0]*c[2]-b[2]*c[0])+a[2]*(b[0]*c[1]-b[1]*c[0]);
            if (!std::isfinite(determinant) || determinant==0) return nullptr;
            if (determinant<0) std::swap(ids[2],ids[3]);
            grid->InsertNextCell(VTK_TETRA,4,ids); parentCells.push_back(cell);
            continue;
        }
        double center[3]{0,0,0};
        for (auto id : vertices) { double point[3];points->GetPoint(id,point);
            for (int d=0;d<3;++d) center[d]+=point[d]/vertices.size(); }
        vtkIdType centerId=points->InsertNextPoint(center);
        for (int f : cellFaces[cell]) {
            const auto& polygon=faces[f];
            if (polygon.size()<3) return nullptr;
            // Both incident cells split a shared polygon along identical diagonals.
            int pivot=int(std::min_element(polygon.begin(),polygon.end())-polygon.begin());
            for (int k=1;k+1<polygon.size();++k) {
                vtkIdType ids[4]{centerId,polygon[pivot],polygon[(pivot+k)%polygon.size()],polygon[(pivot+k+1)%polygon.size()]};
                double a[3],b[3],c[3];points->GetPoint(ids[1],a);points->GetPoint(ids[2],b);points->GetPoint(ids[3],c);
                for(int d=0;d<3;++d){a[d]-=center[d];b[d]-=center[d];c[d]-=center[d];}
                double determinant=a[0]*(b[1]*c[2]-b[2]*c[1])-a[1]*(b[0]*c[2]-b[2]*c[0])+a[2]*(b[0]*c[1]-b[1]*c[0]);
                if (determinant==0) continue;
                if (determinant<0) std::swap(ids[2],ids[3]);
                grid->InsertNextCell(VTK_TETRA,4,ids);parentCells.push_back(cell);
            }
        }
    }
    int fields=0;
    if(large) qInfo()<<"[Post] Native cells"<<elapsed.elapsed()<<"ms";
    for (const auto& file : QDir(frameDir).entryInfoList(QDir::Files)) {
        ThorInternalField field;
        if (parseThorInternalFieldFile(file.absoluteFilePath(),field) &&
            attachThorFieldToSurfaceGrid(grid,field,parentCells,count)) ++fields;
    }
    if (!fields) return nullptr;
    if(large) qInfo()<<"[Post] Native fields"<<elapsed.elapsed()<<"ms";
    auto interpolate=vtkSmartPointer<vtkCellDataToPointData>::New();
    interpolate->SetInputData(grid);interpolate->PassCellDataOn();interpolate->Update();
    auto output=vtkSmartPointer<vtkUnstructuredGrid>::New();output->ShallowCopy(interpolate->GetOutput());
    addMagnitudeArrays(output);
    // Component fields let the migrated vector tool select native CFD velocity.
    for (auto data : {static_cast<vtkDataSetAttributes*>(output->GetPointData()),
                      static_cast<vtkDataSetAttributes*>(output->GetCellData())}) {
        auto velocity=data->GetArray("U");
        if (!velocity || velocity->GetNumberOfComponents()!=3) continue;
        const vtkIdType numTuples = velocity->GetNumberOfTuples();
        auto* velDbl = vtkDoubleArray::SafeDownCast(velocity);
        auto* velFlt = vtkFloatArray::SafeDownCast(velocity);
        for(int component=0;component<3;++component) {
            const char* name=component==0 ? "U_x" : component==1 ? "U_y" : "U_z";
            auto array=vtkSmartPointer<vtkDoubleArray>::New();array->SetName(name);
            array->SetNumberOfTuples(numTuples);
            double* dst = array->GetPointer(0);
            if (velDbl) {
                const double* src = velDbl->GetPointer(0) + component;
                for (vtkIdType i = 0; i < numTuples; ++i) dst[i] = src[i * 3];
            } else if (velFlt) {
                const float* src = velFlt->GetPointer(0) + component;
                for (vtkIdType i = 0; i < numTuples; ++i) dst[i] = static_cast<double>(src[i * 3]);
            } else {
                for(vtkIdType i=0;i<numTuples;++i) dst[i] = velocity->GetComponent(i,component);
            }
            data->AddArray(array);
        }
    }
    return output;
}
vtkSmartPointer<vtkUnstructuredGrid> readSurfaceFrame(const QString& frameDir, SurfaceFieldSource source) {
    const QFileInfo info(frameDir);
    double value=0;
    if (!info.isDir() || !isNumericTimeName(info.fileName(), &value)) return nullptr;
    return loadThorSwanCaseGrid(info.dir().absolutePath(), value, source);
}
}
