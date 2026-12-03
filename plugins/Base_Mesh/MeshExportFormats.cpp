// Native writers for the current vtkUnstructuredGrid. No source .msh file or
// live Gmsh model is required. Keep these independent of the import pipeline.
#include "MeshGridIO.h"
#include "MeshElementTypes.h"
#include "MeshSubEntityKey.h"
#include "core/MeshBoundaryGroupPolicy.h"

#include <vtkCell.h>
#include <vtkCellData.h>
#include <vtkCellType.h>
#include <vtkDataArray.h>
#include <vtkIdList.h>
#include <vtkIdTypeArray.h>
#include <vtkPoints.h>
#include <vtkStringArray.h>
#include <vtkUnstructuredGrid.h>

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QSaveFile>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QStringConverter>
#endif
#include <QVector>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
struct ExportFace {
    QVector<vtkIdType> nodes;
    vtkIdType owner = -1;
    vtkIdType neighbour = -1;
    int ownerLocal = -1;
    int neighbourLocal = -1;
    int patch = 0;
};
struct ExportTopology {
    int dimension = 0;
    QVector<int> region;  // original VTK cell -> physical/zone id
    QMap<int, QString> regionNames;
    QMap<int, QString> patchNames;
    QVector<ExportFace> faces;
};

QString safeName(QString name, const QString& fallback)
{
    name = name.trimmed();
    name.replace(QLatin1Char('"'), QLatin1Char('_'));
    name.replace(QLatin1Char('\n'), QLatin1Char('_'));
    name.replace(QLatin1Char('\r'), QLatin1Char('_'));
    return name.isEmpty() ? fallback : name;
}

QByteArray faceKey(const QVector<vtkIdType>& nodes)
{
    QVector<vtkIdType> sorted = nodes;
    std::sort(sorted.begin(), sorted.end());
    QByteArray key;
    key.reserve(int(sorted.size() * sizeof(vtkIdType)));
    for (vtkIdType id : sorted)
        key.append(reinterpret_cast<const char*>(&id), int(sizeof(vtkIdType)));
    return key;
}

bool validateGrid(vtkUnstructuredGrid* grid, QString* error)
{
    if (!grid || !grid->GetPoints() || grid->GetNumberOfCells() <= 0 || grid->GetNumberOfPoints() <= 0) {
        if (error) *error = QStringLiteral("当前没有有效网格可导出。");
        return false;
    }
    for (vtkIdType i = 0; i < grid->GetNumberOfPoints(); ++i) {
        double p[3]; grid->GetPoint(i, p);
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
            if (error) *error = QStringLiteral("节点 %1 含无效坐标。").arg(i);
            return false;
        }
    }
    return true;
}

bool beginFile(QSaveFile& file, QTextStream& stream, QString* error)
{
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = QStringLiteral("无法创建文件 %1：%2").arg(file.fileName(), file.errorString());
        return false;
    }
    stream.setDevice(&file);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    stream.setEncoding(QStringConverter::Utf8);
#else
    stream.setCodec("UTF-8");
#endif
    stream.setRealNumberPrecision(17);
    stream.setRealNumberNotation(QTextStream::ScientificNotation);
    return true;
}

bool finishFile(QSaveFile& file, QTextStream& stream, QString* error)
{
    stream.flush();
    if (stream.status() != QTextStream::Ok || !file.commit()) {
        if (error) *error = QStringLiteral("网格文件写入失败：%1").arg(file.fileName());
        file.cancelWriting();
        return false;
    }
    return true;
}

int cellDimension(vtkCell* cell) { return cell ? cell->GetCellDimension() : -1; }

// Physical, BoundaryPatch, SolverPatch all use cell-local face/edge indices.
// Keep the highest-priority group family only, just like the polyMesh writer.
void collectGroups(const MshPickMap& pick, int boundaryDim,
                   QMap<int, QString>& names,
                   QHash<qint64, int>& subKeyToGroup,
                   QVector<QPair<int, QSet<vtkIdType>>>& pointGroups)
{
    QString category = QStringLiteral("Physical");
    for (const auto& set : pick.tagSets) {
        if (set.key.dim == boundaryDim && set.key.category == QStringLiteral("BoundaryPatch") &&
            !MeshBoundaryGroupPolicy::isTemporaryMeshingPatch(set) &&
            (!set.faceKeys.isEmpty() || !set.edgeKeys.isEmpty()))
            category = QStringLiteral("BoundaryPatch");
    }
    for (const auto& set : pick.tagSets) {
        if (set.key.dim == boundaryDim && set.key.category == QStringLiteral("SolverPatch") &&
            (!set.faceKeys.isEmpty() || !set.edgeKeys.isEmpty()))
            category = QStringLiteral("SolverPatch");
    }
    QVector<MeshTagSet> groups;
    for (const auto& set : pick.tagSets)
        if (set.key.dim == boundaryDim && set.key.category == category && set.key.id > 0 &&
            !MeshBoundaryGroupPolicy::isTemporaryMeshingPatch(set))
            groups.push_back(set);
    std::sort(groups.begin(), groups.end(), [](const MeshTagSet& a, const MeshTagSet& b) {
        return a.key.id < b.key.id;
    });
    for (const auto& set : groups) {
        names.insert(set.key.id, safeName(set.name, QStringLiteral("boundary_%1").arg(set.key.id)));
        const auto& keys = boundaryDim == 2 ? set.faceKeys : set.edgeKeys;
        for (MeshIdType raw : keys)
            if (!subKeyToGroup.contains(static_cast<qint64>(raw)))
                subKeyToGroup.insert(static_cast<qint64>(raw), set.key.id);
        // Only a group without explicit face/edge keys can be inferred from its
        // node set; explicit maps must not be overridden by a broad node match.
        if (keys.isEmpty() && !set.pointIds.isEmpty()) {
            QSet<vtkIdType> points;
            for (MeshIdType id : set.pointIds) points.insert(static_cast<vtkIdType>(id));
            pointGroups.push_back(qMakePair(set.key.id, points));
        }
    }
}

// Rebuild the shared-face topology from the *current* VTK cells, rather than
// copying a stale Gmsh snapshot. Used by Fluent and the Gmsh surface writer.
bool buildTopology(vtkUnstructuredGrid* grid, const MshPickMap& pick,
                   ExportTopology& out, QString* error)
{
    if (!validateGrid(grid, error)) return false;
    const vtkIdType count = grid->GetNumberOfCells();
    int dim = -1;
    for (vtkIdType c = 0; c < count; ++c)
        dim = std::max(dim, cellDimension(grid->GetCell(c)));
    if (dim < 1 || dim > 3) {
        if (error) *error = QStringLiteral("当前网格不是支持的 1D/2D/3D 单元网格。");
        return false;
    }
    out.dimension = dim;
    out.region.fill(0, int(count));
    vtkDataArray* regions = grid->GetCellData() ? grid->GetCellData()->GetArray("RegionId") : nullptr;
    auto* savedRegionNames = grid->GetCellData() ? vtkStringArray::SafeDownCast(
        grid->GetCellData()->GetAbstractArray("RegionName")) : nullptr;
    for (vtkIdType c = 0; c < count; ++c)
        if (regions && c < regions->GetNumberOfTuples() && regions->GetTuple1(c) > 0)
            out.region[int(c)] = int(regions->GetTuple1(c));
    for (const MeshTagSet& set : pick.physicalTagSets(dim)) {
        if (set.key.id <= 0) continue;
        out.regionNames.insert(set.key.id, safeName(set.name, QStringLiteral("region_%1").arg(set.key.id)));
        for (MeshIdType c : set.cellIds)
            if (c >= 0 && c < count && cellDimension(grid->GetCell(static_cast<vtkIdType>(c))) == dim)
                out.region[int(c)] = set.key.id;
    }
    for (auto it = pick.tagSets.constBegin(); it != pick.tagSets.constEnd(); ++it) {
        const MeshTagSet& set = it.value();
        if (set.key.dim != dim || set.key.id <= 0) continue;
        if (set.key.category != QStringLiteral("CellZone") &&
            set.key.category != QStringLiteral("Region") &&
            set.key.category != QStringLiteral("SolverRegion"))
            continue;
        if (!out.regionNames.contains(set.key.id))
            out.regionNames.insert(set.key.id, safeName(set.name, QStringLiteral("region_%1").arg(set.key.id)));
        for (MeshIdType c : set.cellIds)
            if (c >= 0 && c < count && out.region[int(c)] <= 0 &&
                cellDimension(grid->GetCell(static_cast<vtkIdType>(c))) == dim)
                out.region[int(c)] = set.key.id;
    }
    for (vtkIdType c = 0; c < count; ++c) {
        if (cellDimension(grid->GetCell(c)) != dim) continue;
        if (out.region[int(c)] <= 0) out.region[int(c)] = 1;
        const int id = out.region[int(c)];
        if (!out.regionNames.contains(id)) {
            QString name = pick.physicalName(id, dim);
            if (name.isEmpty() && savedRegionNames && c < savedRegionNames->GetNumberOfValues())
                name = QString::fromUtf8(savedRegionNames->GetValue(c).c_str());
            out.regionNames[id] = safeName(name, QStringLiteral("region_%1").arg(id));
        }
    }
    if (dim == 1) return true;

    QHash<qint64, int> groupFromSubKey;
    QVector<QPair<int, QSet<vtkIdType>>> pointGroups;
    collectGroups(pick, dim - 1, out.patchNames, groupFromSubKey, pointGroups);
    int defaultPatch = 1;
    while (out.patchNames.contains(defaultPatch)) ++defaultPatch;

    vtkDataArray* sourceIds = grid->GetCellData() ? grid->GetCellData()->GetArray("vtkOriginalCellIds") : nullptr;
    QHash<QByteArray, int> faceLookup;
    for (vtkIdType c = 0; c < count; ++c) {
        vtkCell* cell = grid->GetCell(c);
        if (cellDimension(cell) != dim) continue;
        const int nSub = dim == 3 ? cell->GetNumberOfFaces() : cell->GetNumberOfEdges();
        if (nSub <= 0) {
            if (error) *error = QStringLiteral("单元 %1 无法提取边/面拓扑。").arg(c);
            return false;
        }
        for (int local = 0; local < nSub; ++local) {
            vtkCell* sub = dim == 3 ? cell->GetFace(local) : cell->GetEdge(local);
            if (!sub || !sub->GetPointIds()) return false;
            QVector<vtkIdType> pts;
            for (vtkIdType p = 0; p < sub->GetNumberOfPoints(); ++p)
                pts.push_back(sub->GetPointId(p));
            if (pts.size() < (dim == 3 ? 3 : 2)) {
                if (error) *error = QStringLiteral("单元 %1 的局部面 %2 不合法。").arg(c).arg(local);
                return false;
            }
            const QByteArray key = faceKey(pts);
            auto it = faceLookup.constFind(key);
            if (it == faceLookup.constEnd()) {
                ExportFace f;
                f.nodes = pts;
                f.owner = c;
                f.ownerLocal = local;
                const int index = out.faces.size();
                out.faces.push_back(f);
                faceLookup.insert(key, index);
            } else {
                ExportFace& existing = out.faces[it.value()];
                if (existing.neighbour != -1) {
                    if (error) *error = QStringLiteral("存在非流形共享面：至少三个单元共用一个面。");
                    return false;
                }
                existing.neighbour = c;
                existing.neighbourLocal = local;
            }
        }
    }
    auto resolveOriginalCellId = [&](vtkIdType cid) -> vtkIdType {
        if (cid >= 0 && sourceIds && cid < sourceIds->GetNumberOfTuples()) {
            if (auto* exactIds = vtkIdTypeArray::SafeDownCast(sourceIds))
                return exactIds->GetValue(cid);
            return static_cast<vtkIdType>(sourceIds->GetTuple1(cid));
        }
        return cid;
    };
    for (ExportFace& face : out.faces) {
        const bool isExterior = (face.neighbour == -1);
        const bool isCrossRegionInterface =
            (face.neighbour != -1 && out.region[face.owner] != out.region[face.neighbour]);
        if (!isExterior && !isCrossRegionInterface) continue;

        const vtkIdType origOwner = resolveOriginalCellId(face.owner);
        int match = groupFromSubKey.value(MeshSubEntityKey::encode(origOwner, face.ownerLocal),
                    groupFromSubKey.value(MeshSubEntityKey::encode(face.owner, face.ownerLocal), 0));
        if (!match && face.neighbour >= 0 && face.neighbourLocal >= 0) {
            const vtkIdType origNeigh = resolveOriginalCellId(face.neighbour);
            match = groupFromSubKey.value(MeshSubEntityKey::encode(origNeigh, face.neighbourLocal),
                    groupFromSubKey.value(MeshSubEntityKey::encode(face.neighbour, face.neighbourLocal), 0));
        }
        if (!match) {
            for (const auto& group : pointGroups) {
                bool allIn = true;
                for (vtkIdType node : face.nodes)
                    if (!group.second.contains(node)) { allIn = false; break; }
                if (allIn) {
                    if (match) { match = 0; break; } // ambiguous
                    match = group.first;
                }
            }
        }
        if (!match && isExterior) match = defaultPatch;
        face.patch = match;
    }
    bool usedDefault = false;
    for (const auto& f : out.faces)
        if (f.neighbour == -1 && f.patch == defaultPatch) { usedDefault = true; break; }
    if (usedDefault) out.patchNames.insert(defaultPatch, QStringLiteral("defaultFaces"));
    return true;
}

// The native VTK face ordering can be inward for some cell types. Fluent
// requires the face normal to point away from the owner cell.
void orientOutward(vtkUnstructuredGrid* grid, const ExportFace& face, QVector<vtkIdType>& nodes)
{
    nodes = face.nodes;
    if (nodes.size() < 2) return;
    vtkCell* cell = grid->GetCell(face.owner);
    if (!cell || !cell->GetPointIds()) return;
    double centre[3] = {0,0,0};
    for (vtkIdType i = 0; i < cell->GetNumberOfPoints(); ++i) {
        double p[3]; grid->GetPoint(cell->GetPointId(i), p);
        for (int j=0; j<3; ++j) centre[j] += p[j];
    }
    for (int j=0; j<3; ++j) centre[j] /= double(cell->GetNumberOfPoints());
    if (nodes.size() == 2) {
        double a[3], b[3];
        grid->GetPoint(nodes[0], a); grid->GetPoint(nodes[1], b);
        const double midX = (a[0]+b[0])*0.5, midY = (a[1]+b[1])*0.5;
        // Clockwise rotation gives the outward normal of a CCW cell edge.
        const double nx = b[1]-a[1], ny = a[0]-b[0];
        if (nx*(centre[0]-midX) + ny*(centre[1]-midY) > 0)
            std::reverse(nodes.begin(), nodes.end());
        return;
    }
    double fc[3] = {0,0,0}, norm[3] = {0,0,0};
    for (int i=0; i<nodes.size(); ++i) {
        double a[3], b[3];
        grid->GetPoint(nodes[i], a);
        grid->GetPoint(nodes[(i + 1) % nodes.size()], b);
        for (int j=0; j<3; ++j) fc[j] += a[j];
        norm[0] += (a[1]-b[1])*(a[2]+b[2]);
        norm[1] += (a[2]-b[2])*(a[0]+b[0]);
        norm[2] += (a[0]-b[0])*(a[1]+b[1]);
    }
    for (int j=0; j<3; ++j) fc[j] /= nodes.size();
    if (norm[0]*(centre[0]-fc[0]) + norm[1]*(centre[1]-fc[1]) + norm[2]*(centre[2]-fc[2]) > 0)
        std::reverse(nodes.begin(), nodes.end());
}

const char* ensightType(int type, int n)
{
    switch (type) {
    case VTK_VERTEX: return n == 1 ? "point" : nullptr;
    case VTK_LINE: return n == 2 ? "bar2" : nullptr;
    case VTK_QUADRATIC_EDGE: return n == 3 ? "bar3" : nullptr;
    case VTK_TRIANGLE: return n == 3 ? "tria3" : nullptr;
    case VTK_QUADRATIC_TRIANGLE: return n == 6 ? "tria6" : nullptr;
    case VTK_QUAD: return n == 4 ? "quad4" : nullptr;
    case VTK_QUADRATIC_QUAD: return n == 8 ? "quad8" : nullptr;
    case VTK_TETRA: return n == 4 ? "tetra4" : nullptr;
    case VTK_QUADRATIC_TETRA: return n == 10 ? "tetra10" : nullptr;
    case VTK_PYRAMID: return n == 5 ? "pyramid5" : nullptr;
    case VTK_QUADRATIC_PYRAMID: return n == 13 ? "pyramid13" : nullptr;
    case VTK_WEDGE: return n == 6 ? "penta6" : nullptr;
    case VTK_QUADRATIC_WEDGE: return n == 15 ? "penta15" : nullptr;
    case VTK_HEXAHEDRON: return n == 8 ? "hexa8" : nullptr;
    case VTK_QUADRATIC_HEXAHEDRON: return n == 20 ? "hexa20" : nullptr;
    case VTK_POLYHEDRON: return "nfaced";
    case VTK_POLYGON: return "nsided";
    default: return nullptr;
    }
}

int fluentCellType(int type)
{
    switch (type) {
    case VTK_TRIANGLE: return 1;
    case VTK_TETRA: return 2;
    case VTK_QUAD: return 3;
    case VTK_HEXAHEDRON: return 4;
    case VTK_PYRAMID: return 5;
    case VTK_WEDGE: return 6;
    case VTK_POLYHEDRON: return 7;
    case VTK_POLYGON: return 7;
    default: return 0;
    }
}

int fluentFaceBc(const QString& name)
{
    const QString lower = name.toLower();
    if (lower.contains(QStringLiteral("inlet"))) return 10;
    if (lower.contains(QStringLiteral("outlet"))) return 5;
    if (lower.contains(QStringLiteral("symmetry"))) return 7;
    return 3; // wall is safe until users assign their actual Fluent BCs
}

QString hexNumber(qint64 number) { return QString::number(number, 16); }
} // namespace

bool MeshGridIO::exportGmshMsh(const QString& fileName, vtkUnstructuredGrid* grid,
                               const MshPickMap& pickMap, QString* error)
{
    if (error) error->clear();
    ExportTopology topo;
    if (!buildTopology(grid, pickMap, topo, error)) return false;
    struct Element { int type, phys, dim; QVector<vtkIdType> points; };
    QVector<Element> elements;
    elements.reserve(int(grid->GetNumberOfCells()) + topo.faces.size());
    for (vtkIdType c = 0; c < grid->GetNumberOfCells(); ++c) {
        vtkCell* cell = grid->GetCell(c);
        if (cellDimension(cell) != topo.dimension) continue;
        int type = 0;
        if (!MeshElementTypes::gmshTypeFromVtk(cell->GetCellType(), int(cell->GetNumberOfPoints()), type)) {
            if (error) *error = QStringLiteral("Gmsh MSH 2.2 不支持当前单元 %1（VTK type %2）。多面体请导出 polyMesh、VTK 或 Fluent MSH。")
                .arg(c).arg(cell->GetCellType());
            return false;
        }
        Element e; e.type = type; e.phys = topo.region[int(c)]; e.dim = topo.dimension;
        MeshElementTypes::Info info;
        MeshElementTypes::fromGmsh(type, info);
        for (int j=0; j<info.gmshNodeCount; ++j)
            e.points.push_back(cell->GetPointId(MeshElementTypes::vtkNodeIndexForGmsh(type, j)));
        elements.push_back(e);
    }
    if (topo.dimension >= 2) {
        for (const auto& face : topo.faces) {
            const bool isExterior = (face.neighbour < 0);
            const bool isNamedCrossInterface =
                (face.neighbour >= 0 && face.patch > 0 &&
                 topo.region[face.owner] != topo.region[face.neighbour]);
            if (!isExterior && !isNamedCrossInterface) continue;
            const int n = face.nodes.size();
            const int gmshType = topo.dimension == 3
                ? (n==3 ? 2 : n==4 ? 3 : n==6 ? 9 : n==8 ? 16 : 0)
                : (n==2 ? 1 : n==3 ? 8 : 0);
            if (!gmshType) {
                if (error) *error = QStringLiteral("MSH 2.2 不支持 %1 个节点的边界面（多面体面）。").arg(n);
                return false;
            }
            elements.push_back(Element{gmshType, face.patch, topo.dimension-1, face.nodes});
        }
    }
    QSaveFile file(fileName);
    QTextStream out;
    if (!beginFile(file, out, error)) return false;
    out << "$MeshFormat\n2.2 0 8\n$EndMeshFormat\n";
    int nNames = topo.regionNames.size() + topo.patchNames.size();
    out << "$PhysicalNames\n" << nNames << '\n';
    for (auto it=topo.regionNames.cbegin(); it!=topo.regionNames.cend(); ++it)
        out << topo.dimension << ' ' << it.key() << " \"" << safeName(it.value(), QStringLiteral("region")) << "\"\n";
    for (auto it=topo.patchNames.cbegin(); it!=topo.patchNames.cend(); ++it)
        out << (topo.dimension-1) << ' ' << it.key() << " \"" << safeName(it.value(), QStringLiteral("boundary")) << "\"\n";
    out << "$EndPhysicalNames\n$Nodes\n" << grid->GetNumberOfPoints() << '\n';
    for (vtkIdType p=0; p<grid->GetNumberOfPoints(); ++p) {
        double xyz[3]; grid->GetPoint(p, xyz);
        out << (p+1) << ' ' << xyz[0] << ' ' << xyz[1] << ' ' << xyz[2] << '\n';
    }
    out << "$EndNodes\n$Elements\n" << elements.size() << '\n';
    for (int i=0; i<elements.size(); ++i) {
        const auto& e = elements[i];
        out << (i+1) << ' ' << e.type << " 2 " << e.phys << ' ' << e.phys;
        for (vtkIdType node : e.points) out << ' ' << (node+1);
        out << '\n';
    }
    out << "$EndElements\n";
    return finishFile(file, out, error);
}

bool MeshGridIO::exportFluentMsh(const QString& fileName, vtkUnstructuredGrid* grid,
                                 const MshPickMap& pickMap, QString* error)
{
    if (error) error->clear();
    ExportTopology topo;
    if (!buildTopology(grid, pickMap, topo, error)) return false;
    if (topo.dimension != 2 && topo.dimension != 3) {
        if (error) *error = QStringLiteral("Fluent MSH 仅支持二维或三维网格。");
        return false;
    }
    for (vtkIdType c=0; c<grid->GetNumberOfCells(); ++c) {
        vtkCell* cell = grid->GetCell(c);
        if (cellDimension(cell) != topo.dimension) continue;
        if (!fluentCellType(cell->GetCellType())) {
            if (error) *error = QStringLiteral("Fluent ASCII 导出当前只支持一阶 Tri/Quad/Tet/Hex/Prism/Pyramid/Polyhedron。单元 %1（VTK type %2）不能无损导出。")
                .arg(c).arg(cell->GetCellType());
            return false;
        }
    }
    if (topo.dimension == 2) {
        for (vtkIdType p=0; p<grid->GetNumberOfPoints(); ++p) {
            double xyz[3]; grid->GetPoint(p, xyz);
            if (std::abs(xyz[2]) > 1e-10) {
                if (error) *error = QStringLiteral("Fluent 二维网格必须位于 XY 平面（z=0）。");
                return false;
            }
        }
    }
    QMap<int, QVector<vtkIdType>> regionCells;
    for (vtkIdType c=0; c<grid->GetNumberOfCells(); ++c)
        if (cellDimension(grid->GetCell(c)) == topo.dimension)
            regionCells[topo.region[int(c)]].push_back(c);
    QHash<vtkIdType, int> fluentId;
    QMap<int, QPair<int,int>> cellZones;
    int nextCell = 1, zoneId = 2;
    for (auto it=regionCells.cbegin(); it!=regionCells.cend(); ++it) {
        const int first = nextCell;
        for (vtkIdType c : it.value()) fluentId.insert(c, nextCell++);
        cellZones.insert(it.key(), qMakePair(zoneId++, first));
    }
    if (fluentId.isEmpty()) {
        if (error) *error = QStringLiteral("没有可导出的 Fluent 体/面单元。");
        return false;
    }
    // Each zone must have a contiguous range of face IDs, starting with interiors.
    QMap<int, QVector<int>> patchFaces;
    QVector<int> internal;
    for (int f=0; f<topo.faces.size(); ++f) {
        if (topo.faces[f].neighbour >= 0) internal.push_back(f);
        else patchFaces[topo.faces[f].patch].push_back(f);
    }
    QSaveFile file(fileName);
    QTextStream out;
    if (!beginFile(file, out, error)) return false;
    out << "(0 \"CAE Fluent ASCII grid\")\n(2 " << topo.dimension << ")\n";
    out << "(10 (0 1 " << hexNumber(grid->GetNumberOfPoints()) << " 0))\n";
    out << "(13 (0 1 " << hexNumber(topo.faces.size()) << " 0))\n";
    out << "(12 (0 1 " << hexNumber(fluentId.size()) << " 0))\n";
    out << "(10 (1 1 " << hexNumber(grid->GetNumberOfPoints()) << " 1 " << topo.dimension << ")(\n";
    for (vtkIdType p=0; p<grid->GetNumberOfPoints(); ++p) {
        double xyz[3]; grid->GetPoint(p, xyz);
        out << xyz[0] << ' ' << xyz[1];
        if (topo.dimension==3) out << ' ' << xyz[2];
        out << '\n';
    }
    out << "))\n";
    for (auto it=regionCells.cbegin(); it!=regionCells.cend(); ++it) {
        const int id = cellZones.value(it.key()).first;
        const int first = cellZones.value(it.key()).second;
        const int last = first + it.value().size() - 1;
        int type = fluentCellType(grid->GetCell(it.value().first())->GetCellType());
        for (vtkIdType c : it.value())
            if (fluentCellType(grid->GetCell(c)->GetCellType()) != type) {type=0; break;}
        out << "(12 (" << hexNumber(id) << ' ' << hexNumber(first) << ' '
            << hexNumber(last) << " 1 " << hexNumber(type) << ')';
        if (type==0) {
            out << "(\n";
            for (vtkIdType c : it.value()) out << hexNumber(fluentCellType(grid->GetCell(c)->GetCellType())) << '\n';
            out << ")";
        }
        out << ")\n";
    }
    auto writeFaces = [&](int id, int bc, const QVector<int>& faceIds, int first) {
        if (faceIds.isEmpty()) return;
        int faceSize = topo.faces[faceIds.first()].nodes.size();
        for (int index : faceIds)
            if (topo.faces[index].nodes.size() != faceSize) {faceSize=0; break;}
        // Fluent type 5 is polygonal (each row starts with its node count).
        // Type 0 is mixed and likewise requires the per-face count.
        if (faceSize > 4) faceSize = 5;
        out << "(13 (" << hexNumber(id) << ' ' << hexNumber(first) << ' '
            << hexNumber(first + faceIds.size() - 1) << ' ' << hexNumber(bc)
            << ' ' << hexNumber(faceSize) << ")(\n";
        for (int index : faceIds) {
            const auto& face = topo.faces[index];
            QVector<vtkIdType> nodes;
            orientOutward(grid, face, nodes);
            if (faceSize==0 || faceSize==5) out << hexNumber(nodes.size()) << ' ';
            for (vtkIdType node : nodes) out << hexNumber(node+1) << ' ';
            out << hexNumber(fluentId.value(face.owner)) << ' '
                << hexNumber(face.neighbour == -1 ? 0 : fluentId.value(face.neighbour)) << '\n';
        }
        out << "))\n";
    };
    int nextFace = 1;
    int interiorZone = 0;
    if (!internal.isEmpty()) {
        interiorZone = zoneId++;
        writeFaces(interiorZone, 2, internal, nextFace);
        nextFace += internal.size();
    }
    QMap<int,int> patchZones;
    for (auto it=patchFaces.cbegin(); it!=patchFaces.cend(); ++it) {
        const int id = zoneId++;
        patchZones.insert(it.key(), id);
        writeFaces(id, fluentFaceBc(topo.patchNames.value(it.key())), it.value(), nextFace);
        nextFace += it.value().size();
    }
    for (auto it=regionCells.cbegin(); it!=regionCells.cend(); ++it) {
        const QString name = safeName(topo.regionNames.value(it.key()), QStringLiteral("fluid_%1").arg(it.key())).replace(QLatin1Char(' '), QLatin1Char('_'));
        out << "(45 (" << cellZones.value(it.key()).first << " fluid " << name << ")())\n";
    }
    if (interiorZone) out << "(45 (" << interiorZone << " interior interior)())\n";
    for (auto it=patchZones.cbegin(); it!=patchZones.cend(); ++it) {
        const QString rawName = topo.patchNames.value(it.key());
        const int bc = fluentFaceBc(rawName);
        const QString type = bc==10 ? QStringLiteral("velocity-inlet") : bc==5 ? QStringLiteral("pressure-outlet") : bc==7 ? QStringLiteral("symmetry") : QStringLiteral("wall");
        const QString name = safeName(rawName, QStringLiteral("boundary_%1").arg(it.key())).replace(QLatin1Char(' '), QLatin1Char('_'));
        out << "(45 (" << it.value() << ' ' << type << ' ' << name << ")())\n";
    }
    return finishFile(file, out, error);
}

bool MeshGridIO::exportEnsightGold(const QString& casePath, vtkUnstructuredGrid* grid,
                                   const MshPickMap& pickMap, QString* error)
{
    if (error) error->clear();
    ExportTopology topo;
    if (!buildTopology(grid, pickMap, topo, error)) return false;
    if (grid->GetNumberOfPoints() > std::numeric_limits<int>::max()) {
        if (error) *error = QStringLiteral("EnSight Gold 单个 Part 不支持超过 32 位索引范围的节点数。");
        return false;
    }
    // Volume/surface domain parts preserve RegionId/Physical naming; separate
    // lower-dimensional parts preserve boundary group geometry and names.
    struct Part {QString name; QVector<vtkIdType> cells; QVector<int> faces;};
    QMap<int, Part> volumes;
    for (vtkIdType c=0; c<grid->GetNumberOfCells(); ++c) {
        if (cellDimension(grid->GetCell(c)) != topo.dimension) continue;
        vtkCell* cell = grid->GetCell(c);
        if (!ensightType(cell->GetCellType(), int(cell->GetNumberOfPoints()))) {
            if (error) *error = QStringLiteral("EnSight Gold 不支持单元 %1（VTK type %2）。").arg(c).arg(cell->GetCellType());
            return false;
        }
        auto& p = volumes[topo.region[int(c)]];
        p.name = topo.regionNames.value(topo.region[int(c)]);
        p.cells.push_back(c);
    }
    QMap<int, Part> boundaries;
    for (int f=0; f<topo.faces.size(); ++f) {
        if (topo.faces[f].neighbour >= 0) continue;
        const auto& face = topo.faces[f];
        if (topo.dimension == 3 && face.nodes.size() < 3) continue;
        auto& p = boundaries[face.patch];
        p.name = topo.patchNames.value(face.patch, QStringLiteral("boundary"));
        p.faces.push_back(f);
    }
    if (volumes.size() + boundaries.size() > 32769) {
        if (error) *error = QStringLiteral("EnSight Part 数量超过上限。");
        return false;
    }
    const QFileInfo info(casePath);
    // The importer reads the geometry token as one word; keep the sibling
    // filename free of whitespace even if the .case filename contains spaces.
    QString geometryBase = info.completeBaseName();
    geometryBase.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral("_"));
    const QString geometryName = geometryBase + QStringLiteral(".geo");
    const QString geometryPath = info.dir().filePath(geometryName);
    QSaveFile geo(geometryPath);
    QTextStream out;
    if (!beginFile(geo, out, error)) return false;
    out << "CAE mesh export\nEnSight Gold geometry\nnode id assign\nelement id assign\n";
    auto writePartCoordinates = [&](int id, const QString& name) {
        out << "part\n" << id << '\n' << safeName(name, QStringLiteral("Part")) << "\ncoordinates\n";
        out << grid->GetNumberOfPoints() << '\n';
        for (int axis=0; axis<3; ++axis)
            for (vtkIdType point=0; point<grid->GetNumberOfPoints(); ++point) {
                double xyz[3]; grid->GetPoint(point, xyz);
                out << xyz[axis] << '\n';
            }
    };
    int partId = 0;
    for (const Part& p : volumes) {
        writePartCoordinates(++partId, p.name);
        QMap<QString, QVector<vtkIdType>> byType;
        for (vtkIdType cellId : p.cells) {
            vtkCell* c = grid->GetCell(cellId);
            byType[QString::fromLatin1(ensightType(c->GetCellType(), int(c->GetNumberOfPoints())))].push_back(cellId);
        }
        for (auto it=byType.cbegin(); it!=byType.cend(); ++it) {
            const auto& ids = it.value();
            out << it.key() << '\n' << ids.size() << '\n';
            if (it.key() == QStringLiteral("nfaced")) {
                for (vtkIdType cellId : ids) out << grid->GetCell(cellId)->GetNumberOfFaces() << '\n';
                for (vtkIdType cellId : ids) {
                    vtkCell* c = grid->GetCell(cellId);
                    for (int f=0; f<c->GetNumberOfFaces(); ++f) out << c->GetFace(f)->GetNumberOfPoints() << '\n';
                }
                for (vtkIdType cellId : ids) {
                    vtkCell* c = grid->GetCell(cellId);
                    for (int f=0; f<c->GetNumberOfFaces(); ++f) {
                        vtkCell* face = c->GetFace(f);
                        for (vtkIdType n=0; n<face->GetNumberOfPoints(); ++n) {
                            if (n) out << ' ';
                            out << face->GetPointId(n)+1;
                        }
                        out << '\n';
                    }
                }
            } else if (it.key() == QStringLiteral("nsided")) {
                for (vtkIdType cellId : ids) out << grid->GetCell(cellId)->GetNumberOfPoints() << '\n';
                for (vtkIdType cellId : ids) {
                    vtkCell* c = grid->GetCell(cellId);
                    for (vtkIdType n=0; n<c->GetNumberOfPoints(); ++n) out << c->GetPointId(n)+1 << ' ';
                    out << '\n';
                }
            } else {
                for (vtkIdType cellId : ids) {
                    vtkCell* c = grid->GetCell(cellId);
                    for (vtkIdType n=0; n<c->GetNumberOfPoints(); ++n) {
                        if (n) out << ' ';
                        out << c->GetPointId(n)+1;
                    }
                    out << '\n';
                }
            }
        }
    }
    // Boundary groups are separate Parts, never duplicate volume cells.
    for (const Part& p : boundaries) {
        writePartCoordinates(++partId, p.name);
        QMap<QString, QVector<int>> byType;
        for (int faceIndex : p.faces) {
            const int n = topo.faces[faceIndex].nodes.size();
            const QString type = topo.dimension == 3
                ? (n==3 ? QStringLiteral("tria3") : n==4 ? QStringLiteral("quad4")
                   : n==6 ? QStringLiteral("tria6") : n==8 ? QStringLiteral("quad8") : QStringLiteral("nsided"))
                : (n==3 ? QStringLiteral("bar3") : QStringLiteral("bar2"));
            byType[type].push_back(faceIndex);
        }
        for (auto it=byType.cbegin(); it!=byType.cend(); ++it) {
            out << it.key() << '\n' << it.value().size() << '\n';
            if (it.key() == QStringLiteral("nsided"))
                for (int id : it.value()) out << topo.faces[id].nodes.size() << '\n';
            for (int id : it.value()) {
                for (vtkIdType node : topo.faces[id].nodes) out << (node+1) << ' ';
                out << '\n';
            }
        }
    }
    if (!finishFile(geo, out, error)) return false;
    QSaveFile cas(casePath);
    QTextStream caseOut;
    if (!beginFile(cas, caseOut, error)) return false;
    caseOut << "FORMAT\ntype: ensight gold\n\nGEOMETRY\nmodel: " << geometryName << '\n';
    return finishFile(cas, caseOut, error);
}
