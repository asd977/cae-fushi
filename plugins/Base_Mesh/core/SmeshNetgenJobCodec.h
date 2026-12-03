#pragma once

// File-based wire format between the CAE GUI and its *isolated* NETGEN worker.
// Use only for stateless independent trials. Incremental Mesh sessions stay in
// the original process: a killed worker cannot preserve its native SMESH_Mesh.
#include "SmeshRuntime.h"
#include <QDataStream>
#include <QFile>
#include <QSaveFile>

namespace SmeshNetgenJobCodec {
constexpr quint32 magic = 0x534E4A31U; // SNJ1
constexpr quint32 version = 8U;

template<typename T, typename Write>
void writeList(QDataStream& out, const QVector<T>& list, Write write)
{
    out << quint32(list.size());
    for (const auto& item : list) write(out, item);
}
template<typename T, typename Read>
void readList(QDataStream& in, QVector<T>& list, Read read)
{
    quint32 size = 0;
    in >> size;
    if (size > 1000000U) { in.setStatus(QDataStream::ReadCorruptData); return; }
    list.clear(); list.reserve(int(size));
    for (quint32 i = 0; i < size && in.status() == QDataStream::Ok; ++i) {
        T item{}; read(in, item); list.push_back(item);
    }
}
inline void serialize(QDataStream& out, const SmeshRuntime::NetgenRequest& r)
{
    // Preserve interoperability with older runners when no new field is used.
    // Versions 6 and 7 encoded an unsupported proximity extension. Do not
    // produce it again; keep the reader tolerant of archived v6/v7 jobs.
    const bool scopedPrecision = std::any_of(r.scopedNetgenControls.begin(), r.scopedNetgenControls.end(),
        [](const auto& c) { return c.chordalErrorEnabled >= 0; });
    const quint32 requestVersion=scopedPrecision?8U:(r.surfaceOnly || r.surfaceElementLimit>0)?5U:
        (!r.surfaceSolidIndices.isEmpty()?4U:
        (!r.boundarySolidIndices.isEmpty()?3U:(r.chordalErrorEnabled?2U:1U)));
    out << magic << requestVersion << r.brepPath << r.meshSessionId
        << r.resetSession << r.autoPartition << r.maxSize << r.minSize
        << r.optimize << r.surfaceCurvature << qint32(r.fineness)
        << r.growthRate << r.nbSegPerEdge << r.nbSegPerRadius << r.tolerance
        << r.automaticMinSize << r.boundaryLayerEnabled << r.automaticWall
        << r.selectedWallsToIgnore << r.firstHeight << r.totalThickness
        << qint32(r.layers) << r.stretchFactor << qint32(r.extrusionMethod);
    writeList(out, r.localSizes, [](auto& s, const auto& c) {
        s << qint32(c.dimension) << c.center << c.measure << qint32(c.shapeIndex) << c.targetSize;
    });
    writeList(out, r.edgeSegments, [](auto& s, const auto& c) {
        s << c.center << c.measure << qint32(c.shapeIndex) << qint32(c.divisions) << c.bias;
    });
    writeList(out, r.faceCurvatures, [](auto& s, const auto& c) {
        s << qint32(c.shapeIndex) << qint32(c.elementsPer2Pi);
    });
    writeList(out, r.faceMinimums, [](auto& s, const auto& c) {
        s << qint32(c.shapeIndex) << qint32(c.mode) << c.manualSize;
    });
    writeList(out, r.selectedSolidIndices, [](auto& s, int v) { s << qint32(v); });
    writeList(out, r.mainSolidIndices, [](auto& s, int v) { s << qint32(v); });
    writeList(out, r.scopedNetgenControls, [](auto& s, const auto& c) {
        s << qint32(c.solidShapeIndex) << qint32(c.fineness)
            << qint32(c.surfaceCurvature) << qint32(c.optimize)
            << qint32(c.automaticMinSize) << c.manualMinSize
            << c.growthRate << c.nbSegPerEdge << c.nbSegPerRadius;
    });
    writeList(out, r.walls, [](auto& s, const auto& c) {
        s << c.center << c.measure << qint32(c.shapeIndex);
    });
    if(requestVersion>=2U) out << r.chordalErrorEnabled << r.chordalError;
    if(requestVersion>=3U) writeList(out,r.boundarySolidIndices,[](auto& s,int v){s<<qint32(v);});
    if(requestVersion>=4U) writeList(out,r.surfaceSolidIndices,[](auto& s,int v){s<<qint32(v);});
    if(requestVersion>=5U) out<<r.surfaceOnly<<r.surfaceElementLimit;
    if(requestVersion>=6U) out<<qint32(-1);
    if(requestVersion>=7U) out<<double(2.0);
    if(requestVersion>=8U) for(const auto& c:r.scopedNetgenControls)
        out<<qint32(c.chordalErrorEnabled)<<c.chordalError;
}
inline bool deserialize(QDataStream& in, SmeshRuntime::NetgenRequest& r)
{
    quint32 id = 0, v = 0;
    qint32 fineness = 0, layers = 0, extrusion = 0;
    in >> id >> v;
    if (id != magic || v < 1U || v > version) return false;
    in >> r.brepPath >> r.meshSessionId >> r.resetSession >> r.autoPartition
       >> r.maxSize >> r.minSize >> r.optimize >> r.surfaceCurvature >> fineness
       >> r.growthRate >> r.nbSegPerEdge >> r.nbSegPerRadius >> r.tolerance
       >> r.automaticMinSize >> r.boundaryLayerEnabled >> r.automaticWall
       >> r.selectedWallsToIgnore >> r.firstHeight >> r.totalThickness
       >> layers >> r.stretchFactor >> extrusion;
    r.fineness = fineness; r.layers = layers; r.extrusionMethod = extrusion;
    readList(in, r.localSizes, [](auto& s, auto& c) {
        qint32 dim, shape; s >> dim >> c.center >> c.measure >> shape >> c.targetSize;
        c.dimension = dim; c.shapeIndex = shape;
    });
    readList(in, r.edgeSegments, [](auto& s, auto& c) {
        qint32 shape, divisions;
        s >> c.center >> c.measure >> shape >> divisions >> c.bias;
        c.shapeIndex = shape; c.divisions = divisions;
    });
    readList(in, r.faceCurvatures, [](auto& s, auto& c) {
        qint32 shape, value; s >> shape >> value;
        c.shapeIndex = shape; c.elementsPer2Pi = value;
    });
    readList(in, r.faceMinimums, [](auto& s, auto& c) {
        qint32 shape, mode; s >> shape >> mode >> c.manualSize;
        c.shapeIndex = shape; c.mode = mode;
    });
    readList(in, r.selectedSolidIndices, [](auto& s, int& value) { qint32 n; s >> n; value = n; });
    readList(in, r.mainSolidIndices, [](auto& s, int& value) { qint32 n; s >> n; value = n; });
    readList(in, r.scopedNetgenControls, [](auto& s, auto& c) {
        qint32 solid, fin, curvature, optimize, automin;
        s >> solid >> fin >> curvature >> optimize >> automin >> c.manualMinSize
          >> c.growthRate >> c.nbSegPerEdge >> c.nbSegPerRadius;
        c.solidShapeIndex = solid; c.fineness = fin; c.surfaceCurvature = curvature;
        c.optimize = optimize; c.automaticMinSize = automin;
    });
    readList(in, r.walls, [](auto& s, auto& c) {
        qint32 shape; s >> c.center >> c.measure >> shape; c.shapeIndex = shape;
    });
    r.chordalErrorEnabled = false;
    r.chordalError = 1.0;
    if (v >= 2U) in >> r.chordalErrorEnabled >> r.chordalError;
    r.boundarySolidIndices.clear();
    if(v>=3U) readList(in,r.boundarySolidIndices,[](auto& s,int& value){qint32 n;s>>n;value=n;});
    r.surfaceSolidIndices.clear();
    if(v>=4U) readList(in,r.surfaceSolidIndices,[](auto& s,int& value){qint32 n;s>>n;value=n;});
    r.surfaceOnly=false;r.surfaceElementLimit=0;
    if(v>=5U)in>>r.surfaceOnly>>r.surfaceElementLimit;
    // Compatibility only: ignore removed, nonfunctional proximity fields
    // from previously serialized v6/v7 requests.
    if(v>=6U){qint32 discardedProximitySwitch=0;in>>discardedProximitySwitch;}
    if(v>=7U){double discardedProximityFactor=0.0;in>>discardedProximityFactor;}
    if(v>=8U) for(auto& c:r.scopedNetgenControls) {
        qint32 enabled;in>>enabled>>c.chordalError;c.chordalErrorEnabled=enabled;
    }
    return in.status() == QDataStream::Ok;
}
inline bool saveRequest(const QString& file, const SmeshRuntime::NetgenRequest& r)
{
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly)) return false;
    QDataStream s(&out); s.setVersion(QDataStream::Qt_6_0);
    serialize(s, r);
    return s.status() == QDataStream::Ok && out.commit();
}
inline bool loadRequest(const QString& file, SmeshRuntime::NetgenRequest& r)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly)) return false;
    QDataStream s(&in); s.setVersion(QDataStream::Qt_6_0);
    return deserialize(s, r);
}
inline bool saveResult(const QString& file, const SmeshRuntime::Result& r)
{
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly)) return false;
    QDataStream s(&out); s.setVersion(QDataStream::Qt_6_0);
    const quint32 resultVersion=r.surfaceElements>0?2U:1U;
    s << magic << resultVersion << r.available << r.ok << r.message << r.stdOut << r.stdErr
      << r.vtkPath << r.library << r.nodes << r.triangles << r.quadrangles
      << r.tetrahedra << r.pyramids << r.prisms << r.hexahedra << r.polyhedra
      << r.volumes << r.solids << r.otherVolumes << r.wallFaces
      << r.boundaryLayerCells << r.actualFirstHeight;
    if(resultVersion>=2U)s<<r.surfaceElements;
    return s.status() == QDataStream::Ok && out.commit();
}
inline bool loadResult(const QString& file, SmeshRuntime::Result& r)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly)) return false;
    QDataStream s(&in); s.setVersion(QDataStream::Qt_6_0);
    quint32 id = 0, v = 0;
    s >> id >> v;
    if (id != magic || v < 1U || v > 2U) return false;
    s >> r.available >> r.ok >> r.message >> r.stdOut >> r.stdErr
      >> r.vtkPath >> r.library >> r.nodes >> r.triangles >> r.quadrangles
      >> r.tetrahedra >> r.pyramids >> r.prisms >> r.hexahedra >> r.polyhedra
      >> r.volumes >> r.solids >> r.otherVolumes >> r.wallFaces
      >> r.boundaryLayerCells >> r.actualFirstHeight;
    r.surfaceElements=0;
    if(v>=2U)s>>r.surfaceElements;
    return s.status() == QDataStream::Ok;
}
} // namespace SmeshNetgenJobCodec
