#pragma once

#include <QFile>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QVector>
#include <QVector3D>
#include <QtGlobal>

#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkDataSetMapper.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkSmartPointer.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <vector>

namespace PolycubeSurfaceAnalysis
{
inline QVector3D labelVector(int label)
{
    switch (label)
    {
    case 0: return QVector3D( 1, 0, 0); // +X
    case 1: return QVector3D(-1, 0, 0); // -X
    case 2: return QVector3D( 0, 1, 0); // +Y
    case 3: return QVector3D( 0,-1, 0); // -Y
    case 4: return QVector3D( 0, 0, 1); // +Z
    default:return QVector3D( 0, 0,-1); // -Z
    }
}

inline QString labelName(int label)
{
    static const char* kNames[6] = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };
    return (label >= 0 && label < 6) ? QString::fromLatin1(kNames[label]) : QStringLiteral("?");
}

struct Triangle
{
    std::array<int,3> v{{-1,-1,-1}};
    int label = -1;
    int chart = -1;
    QVector3D normal;
    QVector3D centroid;
    double area = 0.0;
    double fidelity = 0.0;
};

struct BoundaryEdge
{
    int a = -1;
    int b = -1;
    int leftLabel = -1;
    int rightLabel = -1;
};

struct Chart
{
    int id = -1;
    int label = -1;
    int triangleCount = 0;
    double area = 0.0;
    double meanFidelity = 0.0;
    QVector3D centroid;
};

struct Data
{
    bool valid = false;
    QString error;
    QVector<QVector3D> vertices;
    QVector<Triangle> triangles;
    QVector<BoundaryEdge> boundaries;
    QVector<Chart> charts;
    std::array<int,6> labelTriangleCount{{0,0,0,0,0,0}};
    std::array<double,6> labelArea{{0,0,0,0,0,0}};
    double totalArea = 0.0;
    double meanFidelity = 0.0;

    QString summary() const
    {
        if (!valid) return error;
        QStringList parts;
        for (int i=0; i<6; ++i)
        {
            const double pct = totalArea > 1e-30 ? 100.0 * labelArea[std::size_t(i)] / totalArea : 0.0;
            parts << QStringLiteral("%1=%2%(%3)")
                .arg(labelName(i)).arg(pct, 0, 'f', 1).arg(labelTriangleCount[std::size_t(i)]);
        }
        return QStringLiteral("Triangles=%1，Charts=%2，Chart边界=%3，平均方向保真度=%4；%5")
            .arg(triangles.size()).arg(charts.size()).arg(boundaries.size())
            .arg(meanFidelity, 0, 'f', 3).arg(parts.join(QStringLiteral("，")));
    }
};

class Dsu
{
public:
    explicit Dsu(int n) : p(std::size_t(n)), r(std::size_t(n), 0)
    {
        std::iota(p.begin(), p.end(), 0);
    }
    int find(int x)
    {
        if (p[std::size_t(x)] == x) return x;
        p[std::size_t(x)] = find(p[std::size_t(x)]);
        return p[std::size_t(x)];
    }
    void unite(int a, int b)
    {
        a = find(a); b = find(b);
        if (a == b) return;
        if (r[std::size_t(a)] < r[std::size_t(b)]) std::swap(a,b);
        p[std::size_t(b)] = a;
        if (r[std::size_t(a)] == r[std::size_t(b)]) ++r[std::size_t(a)];
    }
private:
    std::vector<int> p;
    std::vector<int> r;
};

inline quint64 edgeKey(int a, int b)
{
    const quint32 x = quint32(std::min(a,b));
    const quint32 y = quint32(std::max(a,b));
    return (quint64(x) << 32) | quint64(y);
}

inline int parseObjIndex(const QString& token)
{
    bool ok = false;
    int v = token.section(QLatin1Char('/'), 0, 0).toInt(&ok);
    return ok ? v - 1 : -1;
}

inline Data load(const QString& objPath, const QString& labelingPath)
{
    Data out;
    QFile obj(objPath), labelsFile(labelingPath);
    if (!obj.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        out.error = QStringLiteral("无法读取 Polycube OBJ：%1").arg(objPath);
        return out;
    }
    if (!labelsFile.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        out.error = QStringLiteral("无法读取 Polycube labeling：%1").arg(labelingPath);
        return out;
    }

    QVector<std::array<int,3>> faceIndices;
    QTextStream is(&obj);
    while (!is.atEnd())
    {
        const QString line = is.readLine().trimmed();
        if (line.startsWith(QStringLiteral("v ")))
        {
            const QStringList p = line.simplified().split(QLatin1Char(' '));
            if (p.size() >= 4)
                out.vertices.push_back(QVector3D(float(p[1].toDouble()), float(p[2].toDouble()), float(p[3].toDouble())));
        }
        else if (line.startsWith(QStringLiteral("f ")))
        {
            const QStringList p = line.simplified().split(QLatin1Char(' '));
            if (p.size() >= 4)
                faceIndices.push_back({parseObjIndex(p[1]), parseObjIndex(p[2]), parseObjIndex(p[3])});
        }
    }

    QVector<int> labels;
    QTextStream ls(&labelsFile);
    while (!ls.atEnd())
    {
        const QString line = ls.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        bool ok = false;
        const int label = line.toInt(&ok);
        if (ok && label >= 0 && label < 6) labels.push_back(label);
    }

    if (faceIndices.isEmpty() || out.vertices.isEmpty())
    {
        out.error = QStringLiteral("Polycube OBJ 中没有有效三角面");
        return out;
    }
    if (labels.size() != faceIndices.size())
    {
        out.error = QStringLiteral("labeling 行数(%1)与 OBJ 三角形数(%2)不一致")
            .arg(labels.size()).arg(faceIndices.size());
        return out;
    }

    out.triangles.resize(faceIndices.size());
    double weightedFidelity = 0.0;
    for (int i=0; i<faceIndices.size(); ++i)
    {
        Triangle& t = out.triangles[i];
        t.v = faceIndices[i];
        t.label = labels[i];
        if (t.v[0] < 0 || t.v[1] < 0 || t.v[2] < 0 ||
            t.v[0] >= out.vertices.size() || t.v[1] >= out.vertices.size() || t.v[2] >= out.vertices.size())
        {
            out.error = QStringLiteral("OBJ 三角形索引越界");
            return out;
        }
        const QVector3D& p0 = out.vertices[t.v[0]];
        const QVector3D& p1 = out.vertices[t.v[1]];
        const QVector3D& p2 = out.vertices[t.v[2]];
        QVector3D cross = QVector3D::crossProduct(p1-p0, p2-p0);
        const double crossLen = double(cross.length());
        t.area = 0.5 * crossLen;
        if (crossLen > 1e-20) cross /= float(crossLen);
        t.normal = cross;
        t.centroid = (p0+p1+p2) / 3.0f;
        t.fidelity = std::max(-1.0, std::min(1.0, double(QVector3D::dotProduct(t.normal, labelVector(t.label)))));
        ++out.labelTriangleCount[std::size_t(t.label)];
        out.labelArea[std::size_t(t.label)] += t.area;
        out.totalArea += t.area;
        weightedFidelity += t.area * t.fidelity;
    }
    out.meanFidelity = out.totalArea > 1e-30 ? weightedFidelity / out.totalArea : 0.0;

    struct EdgeUse { int tri=-1; int a=-1; int b=-1; };
    QHash<quint64, EdgeUse> edges;
    Dsu dsu(out.triangles.size());
    for (int ti=0; ti<out.triangles.size(); ++ti)
    {
        const Triangle& t = out.triangles[ti];
        for (int e=0; e<3; ++e)
        {
            const int a = t.v[std::size_t(e)];
            const int b = t.v[std::size_t((e+1)%3)];
            const quint64 key = edgeKey(a,b);
            auto it = edges.find(key);
            if (it == edges.end())
            {
                edges.insert(key, EdgeUse{ti,a,b});
                continue;
            }
            const int tj = it.value().tri;
            if (tj < 0 || tj >= out.triangles.size()) continue;
            const int la = out.triangles[tj].label;
            const int lb = t.label;
            if (la == lb)
                dsu.unite(ti, tj);
            else
                out.boundaries.push_back(BoundaryEdge{a,b,la,lb});
        }
    }

    std::map<std::pair<int,int>, int> rootLabelToChart;
    for (int ti=0; ti<out.triangles.size(); ++ti)
    {
        Triangle& t = out.triangles[ti];
        const std::pair<int,int> key{dsu.find(ti), t.label};
        auto it = rootLabelToChart.find(key);
        int ci = -1;
        if (it == rootLabelToChart.end())
        {
            ci = out.charts.size();
            rootLabelToChart.emplace(key, ci);
            Chart c; c.id = ci; c.label = t.label;
            out.charts.push_back(c);
        }
        else ci = it->second;
        t.chart = ci;
        Chart& c = out.charts[ci];
        ++c.triangleCount;
        c.area += t.area;
        c.centroid += t.centroid * float(std::max(t.area, 1e-30));
        c.meanFidelity += t.fidelity * std::max(t.area, 1e-30);
    }
    for (Chart& c : out.charts)
    {
        if (c.area > 1e-30)
        {
            c.centroid /= float(c.area);
            c.meanFidelity /= c.area;
        }
    }

    out.valid = true;
    return out;
}

inline std::array<unsigned char,3> labelColor(int label)
{
    // Six clearly different signed-axis colors.  The exact RGB values are display-only.
    static const std::array<std::array<unsigned char,3>,6> colors{{
        {{225, 70, 70}}, {{145, 42, 42}},
        {{70, 190, 95}}, {{38, 120, 60}},
        {{72, 125, 235}}, {{48, 72, 155}}
    }};
    return colors[std::size_t(std::clamp(label, 0, 5))];
}

inline vtkSmartPointer<vtkActor> makeLabelActor(const Data& data, double opacity = 0.78)
{
    if (!data.valid || data.vertices.isEmpty() || data.triangles.isEmpty()) return nullptr;
    auto points = vtkSmartPointer<vtkPoints>::New();
    points->SetNumberOfPoints(data.vertices.size());
    for (vtkIdType i=0; i<data.vertices.size(); ++i)
    {
        const QVector3D& p = data.vertices[int(i)];
        points->SetPoint(i, p.x(), p.y(), p.z());
    }
    auto cells = vtkSmartPointer<vtkCellArray>::New();
    auto colors = vtkSmartPointer<vtkUnsignedCharArray>::New();
    colors->SetName("PolycubeLabelColor");
    colors->SetNumberOfComponents(3);
    for (const Triangle& t : data.triangles)
    {
        vtkIdType ids[3] = {vtkIdType(t.v[0]), vtkIdType(t.v[1]), vtkIdType(t.v[2])};
        cells->InsertNextCell(3, ids);
        const auto c = labelColor(t.label);
        unsigned char rgb[3] = {c[0], c[1], c[2]};
        colors->InsertNextTypedTuple(rgb);
    }
    auto poly = vtkSmartPointer<vtkPolyData>::New();
    poly->SetPoints(points);
    poly->SetPolys(cells);
    poly->GetCellData()->SetScalars(colors);

    auto mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    mapper->SetInputData(poly);
    mapper->SetColorModeToDirectScalars();
    mapper->SetScalarModeToUseCellData();
    mapper->ScalarVisibilityOn();
    mapper->SetResolveCoincidentTopologyToPolygonOffset();

    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->PickableOff();
    actor->GetProperty()->SetOpacity(opacity);
    actor->GetProperty()->LightingOff();
    return actor;
}

inline vtkSmartPointer<vtkActor> makeBoundaryActor(const Data& data)
{
    if (!data.valid || data.boundaries.isEmpty()) return nullptr;
    auto points = vtkSmartPointer<vtkPoints>::New();
    points->SetNumberOfPoints(data.vertices.size());
    for (vtkIdType i=0; i<data.vertices.size(); ++i)
    {
        const QVector3D& p = data.vertices[int(i)];
        points->SetPoint(i, p.x(), p.y(), p.z());
    }
    auto lines = vtkSmartPointer<vtkCellArray>::New();
    for (const BoundaryEdge& e : data.boundaries)
    {
        vtkIdType ids[2] = {vtkIdType(e.a), vtkIdType(e.b)};
        lines->InsertNextCell(2, ids);
    }
    auto poly = vtkSmartPointer<vtkPolyData>::New();
    poly->SetPoints(points);
    poly->SetLines(lines);
    auto mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
    mapper->SetInputData(poly);
    mapper->ScalarVisibilityOff();
    mapper->SetResolveCoincidentTopologyToPolygonOffset();
    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->PickableOff();
    actor->GetProperty()->SetColor(0.08, 0.08, 0.08);
    actor->GetProperty()->SetLineWidth(3.0);
    actor->GetProperty()->LightingOff();
    return actor;
}

} // namespace PolycubeSurfaceAnalysis
