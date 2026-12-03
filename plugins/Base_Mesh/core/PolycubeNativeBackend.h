#pragma once

// Native, commercially-friendly Polycube backend used by Base_Mesh.
//
// Design goals:
// 1) no WSL/QProcess and no gco/robustPolycube/HexEx dependency;
// 2) keep the product-facing workflow already validated by the reference backend:
//      six-axis labeling -> charts -> coarse editable Blocks -> conformal HEX8;
// 3) use only STL/Qt and the application's existing mesh stack.
//
// This is intentionally an independent implementation.  It does not copy the
// implementation of the research reference backends.  The current native V1
// uses graph-regularized axis labeling, chart-plane lattice voxelisation and a
// shared-node trilinear block mapper with conservative CAD-surface projection.

#include "PolycubeBackend.h"
#include "PolycubeBlockModel.h"
#include "PolycubeSurfaceAnalysis.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QTextStream>
#include <QVector3D>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace PolycubeNativeBackend
{
struct Options
{
    int smoothingPasses = 10;
    double smoothWeight = 0.62;
    double featureAngleDeg = 52.0;
    double tinyChartAreaFraction = 0.0035;
    int maxCoordinatePlanesPerAxis = 28;
    long long maxCoarseBlocks = 50000;
    // Hard safety guard before allocating the final shared-node HEX8 grid.
    long long maxFinalHexCells = 3000000;
    double chartPlaneMergeFraction = 0.004;
    double boundaryProjectionRelaxation = 0.85;
};

struct SurfaceMesh
{
    QVector<QVector3D> vertices;
    QVector<std::array<int, 3>> triangles;
};

struct LabelResult : PolycubeBackend::Diagnostics
{
    QVector<int> labels;
    int changedByRegularization = 0;
    int changedByTinyChartCleanup = 0;
};

struct BlockResult : PolycubeBackend::Diagnostics
{
    PolycubeBlockModel::Model model;
    std::array<int, 3> planeCounts{{0, 0, 0}};
    long long candidateCells = 0;
};

struct HexResult : PolycubeBackend::Diagnostics
{
    PolycubeBackend::HexMesh mesh;
    std::array<int, 3> globalIntervals{{0, 0, 0}};
    long long projectedBoundaryNodes = 0;
    long long limitedBoundaryNodes = 0;
    long long estimatedHexCells = 0;
    double projectionRelaxationUsed = 0.0;
};

struct Vec3
{
    double x = 0.0, y = 0.0, z = 0.0;
};

inline Vec3 toVec(const QVector3D& p) { return {p.x(), p.y(), p.z()}; }
inline Vec3 add(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
inline Vec3 sub(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline Vec3 mul(Vec3 a, double s) { return {a.x*s, a.y*s, a.z*s}; }
inline double dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
inline double norm2(Vec3 a) { return dot(a,a); }
inline double norm(Vec3 a) { return std::sqrt(std::max(0.0, norm2(a))); }
inline Vec3 normalized(Vec3 a)
{
    const double n = norm(a);
    return n > 1e-30 ? mul(a, 1.0/n) : Vec3{};
}

inline int parseObjIndex(const QString& token, int vertexCount)
{
    bool ok = false;
    QString idText = token.section(QLatin1Char('/'), 0, 0);
    int id = idText.toInt(&ok);
    if (!ok || id == 0) return -1;
    if (id < 0) id = vertexCount + id + 1;
    return id - 1;
}

inline bool readObj(const QString& path, SurfaceMesh& mesh, QString* errorText = nullptr)
{
    mesh = SurfaceMesh{};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorText) *errorText = QStringLiteral("无法读取 Native Polycube surface.obj：%1").arg(path);
        return false;
    }
    QTextStream in(&f);
    while (!in.atEnd())
    {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        if (line.startsWith(QStringLiteral("v ")))
        {
            const QStringList t = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (t.size() < 4) continue;
            bool ox=false, oy=false, oz=false;
            const double x=t[1].toDouble(&ox), y=t[2].toDouble(&oy), z=t[3].toDouble(&oz);
            if (ox && oy && oz) mesh.vertices.push_back(QVector3D(float(x),float(y),float(z)));
        }
        else if (line.startsWith(QStringLiteral("f ")))
        {
            const QStringList t = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (t.size() != 4)
            {
                if (errorText) *errorText = QStringLiteral("Native Polycube 目前要求纯三角 OBJ：%1").arg(line);
                return false;
            }
            std::array<int,3> tri{};
            for (int k=0;k<3;++k)
            {
                tri[k] = parseObjIndex(t[k+1], mesh.vertices.size());
                if (tri[k] < 0 || tri[k] >= mesh.vertices.size())
                {
                    if (errorText) *errorText = QStringLiteral("surface.obj 三角形索引无效：%1").arg(line);
                    return false;
                }
            }
            mesh.triangles.push_back(tri);
        }
    }
    if (mesh.vertices.isEmpty() || mesh.triangles.isEmpty())
    {
        if (errorText) *errorText = QStringLiteral("surface.obj 没有有效三角曲面。");
        return false;
    }
    return true;
}

inline int nearestAxisLabel(const QVector3D& n)
{
    const double ax=std::abs(double(n.x())), ay=std::abs(double(n.y())), az=std::abs(double(n.z()));
    if (ax >= ay && ax >= az) return n.x() >= 0.0f ? 0 : 1;
    if (ay >= ax && ay >= az) return n.y() >= 0.0f ? 2 : 3;
    return n.z() >= 0.0f ? 4 : 5;
}

inline double labelDataCost(const QVector3D& n, int label)
{
    const double d = double(QVector3D::dotProduct(n, PolycubeSurfaceAnalysis::labelVector(label)));
    // Opposite hemisphere is deliberately expensive; small off-axis deviations are cheap.
    if (d < 0.0) return 4.0 + 3.0 * (-d);
    return 1.0 - d;
}

struct TriGeom
{
    QVector3D normal;
    QVector3D centroid;
    double area = 0.0;
};

struct Neighbor
{
    int tri = -1;
    double weight = 1.0;
    bool feature = false;
};

inline void buildGeometry(const SurfaceMesh& mesh,
                          QVector<TriGeom>& geom,
                          QVector<QVector<Neighbor>>& adjacency,
                          double featureAngleDeg)
{
    geom.resize(mesh.triangles.size());
    adjacency.clear(); adjacency.resize(mesh.triangles.size());
    for (int i=0;i<mesh.triangles.size();++i)
    {
        const auto& t=mesh.triangles[i];
        const QVector3D p0=mesh.vertices[t[0]], p1=mesh.vertices[t[1]], p2=mesh.vertices[t[2]];
        QVector3D c=QVector3D::crossProduct(p1-p0,p2-p0);
        const double len=double(c.length());
        geom[i].area=0.5*len;
        geom[i].normal = len>1e-20 ? c/float(len) : QVector3D();
        geom[i].centroid=(p0+p1+p2)/3.0f;
    }

    struct Use { int tri=-1; int a=-1; int b=-1; };
    QHash<quint64,Use> edges;
    auto key=[](int a,int b)->quint64 {
        quint32 x=quint32(std::min(a,b)), y=quint32(std::max(a,b));
        return (quint64(x)<<32)|quint64(y);
    };
    const double cosFeature=std::cos(featureAngleDeg * 3.14159265358979323846 / 180.0);
    for (int ti=0;ti<mesh.triangles.size();++ti)
    {
        const auto& t=mesh.triangles[ti];
        for (int e=0;e<3;++e)
        {
            const int a=t[e], b=t[(e+1)%3];
            const quint64 k=key(a,b);
            auto it=edges.find(k);
            if (it==edges.end()) { edges.insert(k,Use{ti,a,b}); continue; }
            const int tj=it.value().tri;
            if (tj<0) continue;
            const double len=double((mesh.vertices[a]-mesh.vertices[b]).length());
            const double dn=double(QVector3D::dotProduct(geom[ti].normal,geom[tj].normal));
            const bool feature=dn<cosFeature;
            adjacency[ti].push_back(Neighbor{tj,std::max(1e-12,len),feature});
            adjacency[tj].push_back(Neighbor{ti,std::max(1e-12,len),feature});
        }
    }
}

inline QVector<int> readInitialLabels(const QString& path, int n)
{
    QVector<int> out;
    if (path.isEmpty()) return out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly|QIODevice::Text)) return out;
    QTextStream in(&f);
    while (!in.atEnd())
    {
        const QString s=in.readLine().trimmed();
        if (s.isEmpty() || s.startsWith(QLatin1Char('#'))) continue;
        bool ok=false; int v=s.toInt(&ok);
        if (ok && v>=0 && v<6) out.push_back(v);
    }
    if (out.size()!=n) out.clear();
    return out;
}

inline bool writeLabels(const QString& path, const QVector<int>& labels, QString* errorText=nullptr)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly|QIODevice::Text|QIODevice::Truncate))
    {
        if (errorText) *errorText=QStringLiteral("无法写入 Native Polycube labeling：%1").arg(path);
        return false;
    }
    QTextStream out(&f);
    for (int v:labels) out<<v<<'\n';
    return true;
}

inline LabelResult labelSurfaceMesh(const SurfaceMesh& mesh,
                                    const Options& opt=Options{},
                                    const QVector<int>& initial=QVector<int>(),
                                    const QVector<char>& locked=QVector<char>())
{
    LabelResult r;
    QElapsedTimer timer; timer.start();
    QVector<TriGeom> geom;
    QVector<QVector<Neighbor>> adjacency;
    buildGeometry(mesh,geom,adjacency,opt.featureAngleDeg);

    QVector<int> labels(mesh.triangles.size(),0);
    for (int i=0;i<labels.size();++i)
        labels[i]=(initial.size()==labels.size() ? initial[i] : nearestAxisLabel(geom[i].normal));

    const bool hasLocks=locked.size()==labels.size();
    for (int pass=0;pass<std::max(0,opt.smoothingPasses);++pass)
    {
        int changed=0;
        QVector<int> next=labels;
        for (int ti=0;ti<labels.size();++ti)
        {
            if (hasLocks && locked[ti]) continue;
            double best=std::numeric_limits<double>::max();
            int bestLabel=labels[ti];
            for (int cand=0;cand<6;++cand)
            {
                double e=std::max(1e-12,geom[ti].area)*labelDataCost(geom[ti].normal,cand);
                for (const Neighbor& nb:adjacency[ti])
                {
                    if (cand==labels[nb.tri]) continue;
                    const double featureScale=nb.feature ? 0.08 : 1.0;
                    const bool opposite=(cand/2==labels[nb.tri]/2) && (cand!=labels[nb.tri]);
                    e += opt.smoothWeight*featureScale*nb.weight*(opposite?1.35:1.0);
                }
                if (e<best) { best=e; bestLabel=cand; }
            }
            if (bestLabel!=labels[ti]) { next[ti]=bestLabel; ++changed; }
        }
        labels.swap(next);
        r.changedByRegularization += changed;
        if (!changed) break;
    }

    // Remove very small connected charts unless they are explicitly locked by an edit.
    double totalArea=0.0;
    for (const auto& g:geom) totalArea+=g.area;
    const double tinyArea=std::max(1e-18,totalArea*opt.tinyChartAreaFraction);
    QVector<int> comp(labels.size(),-1);
    int compCount=0;
    for (int seed=0;seed<labels.size();++seed)
    {
        if (comp[seed]>=0) continue;
        const int lab=labels[seed];
        QVector<int> q{seed}; comp[seed]=compCount;
        for (int qi=0;qi<q.size();++qi)
            for (const Neighbor& nb:adjacency[q[qi]])
                if (comp[nb.tri]<0 && labels[nb.tri]==lab) { comp[nb.tri]=compCount; q.push_back(nb.tri); }
        ++compCount;
    }
    QVector<double> compArea(compCount,0.0);
    QVector<QVector<int>> compTris(compCount);
    for (int i=0;i<labels.size();++i) { compArea[comp[i]]+=geom[i].area; compTris[comp[i]].push_back(i); }
    for (int c=0;c<compCount;++c)
    {
        bool containsLocked=false;
        if (hasLocks) for (int ti:compTris[c]) if (locked[ti]) { containsLocked=true; break; }
        if (containsLocked || compArea[c]>=tinyArea || compTris[c].size()>2) continue;
        std::array<double,6> score{}; score.fill(0.0);
        for (int ti:compTris[c])
            for (const Neighbor& nb:adjacency[ti])
                if (comp[nb.tri]!=c) score[labels[nb.tri]] += nb.weight;
        int target=-1; double best=0.0;
        for (int l=0;l<6;++l) if (score[l]>best) { best=score[l]; target=l; }
        if (target>=0)
            for (int ti:compTris[c]) if (labels[ti]!=target) { labels[ti]=target; ++r.changedByTinyChartCleanup; }
    }

    r.labels=labels;
    r.ok=true;
    r.elapsedMs=timer.elapsed();
    r.message=QStringLiteral("Native labeling 完成：Tri=%1，正则调整=%2，小Chart清理=%3，用时=%4 ms")
        .arg(labels.size()).arg(r.changedByRegularization).arg(r.changedByTinyChartCleanup).arg(r.elapsedMs);
    return r;
}

inline LabelResult runLabeling(const QString& objPath,
                               const QString& outputLabelPath,
                               const Options& opt=Options{},
                               const QString& initialLabelPath=QString())
{
    SurfaceMesh mesh; QString error;
    if (!readObj(objPath,mesh,&error)) { LabelResult r; r.message=error; return r; }
    const QVector<int> init=readInitialLabels(initialLabelPath,mesh.triangles.size());
    LabelResult r=labelSurfaceMesh(mesh,opt,init);
    if (!r.ok) return r;
    if (!writeLabels(outputLabelPath,r.labels,&error)) { r.ok=false; r.message=error; return r; }
    return r;
}

inline LabelResult relabelChart(const PolycubeSurfaceAnalysis::Data& data,
                                int chartId, int newLabel,
                                const QString& outputLabelPath,
                                const Options& opt=Options{})
{
    LabelResult bad;
    if (!data.valid || chartId<0 || chartId>=data.charts.size() || newLabel<0 || newLabel>=6)
    { bad.message=QStringLiteral("Native Chart 调整参数无效。"); return bad; }
    SurfaceMesh mesh; mesh.vertices=data.vertices; mesh.triangles.reserve(data.triangles.size());
    QVector<int> init; init.reserve(data.triangles.size());
    QVector<char> locked(data.triangles.size(),0);
    for (int i=0;i<data.triangles.size();++i)
    {
        mesh.triangles.push_back(data.triangles[i].v);
        int l=data.triangles[i].label;
        if (data.triangles[i].chart==chartId) { l=newLabel; locked[i]=1; }
        init.push_back(l);
    }
    LabelResult r=labelSurfaceMesh(mesh,opt,init,locked);
    if (!r.ok) return r;
    QString error;
    if (!writeLabels(outputLabelPath,r.labels,&error)) { r.ok=false; r.message=error; }
    return r;
}

inline double solidAngle(Vec3 a, Vec3 b, Vec3 c)
{
    const double la=norm(a), lb=norm(b), lc=norm(c);
    if (la<1e-18 || lb<1e-18 || lc<1e-18) return 0.0;
    const double num=dot(a,cross(b,c));
    const double den=la*lb*lc + dot(a,b)*lc + dot(b,c)*la + dot(c,a)*lb;
    return 2.0*std::atan2(num,den);
}

inline bool pointInsideClosedSurface(const PolycubeSurfaceAnalysis::Data& data, Vec3 p)
{
    double sum=0.0;
    for (const auto& t:data.triangles)
    {
        const Vec3 a=sub(toVec(data.vertices[t.v[0]]),p);
        const Vec3 b=sub(toVec(data.vertices[t.v[1]]),p);
        const Vec3 c=sub(toVec(data.vertices[t.v[2]]),p);
        sum += solidAngle(a,b,c);
    }
    return std::abs(sum) > 6.0; // inside winding is approximately 4*pi
}

inline Vec3 closestPointTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c)
{
    // Real-Time Collision Detection, region tests; compact independent implementation.
    const Vec3 ab=sub(b,a), ac=sub(c,a), ap=sub(p,a);
    const double d1=dot(ab,ap), d2=dot(ac,ap);
    if (d1<=0.0 && d2<=0.0) return a;
    const Vec3 bp=sub(p,b); const double d3=dot(ab,bp), d4=dot(ac,bp);
    if (d3>=0.0 && d4<=d3) return b;
    const double vc=d1*d4-d3*d2;
    if (vc<=0.0 && d1>=0.0 && d3<=0.0) { const double v=d1/(d1-d3); return add(a,mul(ab,v)); }
    const Vec3 cp=sub(p,c); const double d5=dot(ab,cp), d6=dot(ac,cp);
    if (d6>=0.0 && d5<=d6) return c;
    const double vb=d5*d2-d1*d6;
    if (vb<=0.0 && d2>=0.0 && d6<=0.0) { const double w=d2/(d2-d6); return add(a,mul(ac,w)); }
    const double va=d3*d6-d5*d4;
    if (va<=0.0 && (d4-d3)>=0.0 && (d5-d6)>=0.0)
    { const double w=(d4-d3)/((d4-d3)+(d5-d6)); return add(b,mul(sub(c,b),w)); }
    const double inv=1.0/(va+vb+vc); const double v=vb*inv, w=vc*inv;
    return add(a,add(mul(ab,v),mul(ac,w)));
}

inline Vec3 nearestSurfacePoint(const PolycubeSurfaceAnalysis::Data& data,
                                Vec3 p, int labelMask=-1, double* distanceOut=nullptr)
{
    double best2=std::numeric_limits<double>::max(); Vec3 best=p;
    for (const auto& t:data.triangles)
    {
        if (labelMask>=0 && (labelMask&(1<<t.label))==0) continue;
        const Vec3 q=closestPointTriangle(p,toVec(data.vertices[t.v[0]]),toVec(data.vertices[t.v[1]]),toVec(data.vertices[t.v[2]]));
        const double d2=norm2(sub(q,p));
        if (d2<best2) { best2=d2; best=q; }
    }
    if (!std::isfinite(best2) || best2==std::numeric_limits<double>::max())
    {
        if (labelMask>=0) return nearestSurfacePoint(data,p,-1,distanceOut);
        if (distanceOut) *distanceOut=0.0; return p;
    }
    if (distanceOut) *distanceOut=std::sqrt(best2);
    return best;
}

inline void addMergedPlane(std::vector<double>& values, double v, double tol)
{
    for (double& x:values) if (std::abs(x-v)<=tol) { x=0.5*(x+v); return; }
    values.push_back(v);
}

inline BlockResult buildBlocks(const PolycubeSurfaceAnalysis::Data& data, const Options& opt=Options{})
{
    BlockResult r; QElapsedTimer timer; timer.start();
    if (!data.valid || data.vertices.isEmpty() || data.triangles.isEmpty())
    { r.message=QStringLiteral("Native Block extraction 缺少有效 surface labeling。"); return r; }

    // Winding-based occupancy requires a closed 2-manifold triangle surface.
    QHash<quint64, int> edgeUse;
    auto edgeKey=[](int a,int b)->quint64 {
        quint32 x=quint32(std::min(a,b)), y=quint32(std::max(a,b));
        return (quint64(x)<<32)|quint64(y);
    };
    for (const auto& t:data.triangles) for (int e=0;e<3;++e) ++edgeUse[edgeKey(t.v[e],t.v[(e+1)%3])];
    int openEdges=0, nonManifoldEdges=0;
    for (auto it=edgeUse.cbegin();it!=edgeUse.cend();++it)
    {
        if (it.value()==1) ++openEdges;
        else if (it.value()!=2) ++nonManifoldEdges;
    }
    if (openEdges>0 || nonManifoldEdges>0)
    {
        r.message=QStringLiteral("Native Block extraction 要求闭合流形表面：openEdge=%1，nonManifoldEdge=%2。")
            .arg(openEdges).arg(nonManifoldEdges);
        return r;
    }

    double lo[3]={1e100,1e100,1e100}, hi[3]={-1e100,-1e100,-1e100};
    for (const QVector3D& p:data.vertices)
    {
        const double a[3]={p.x(),p.y(),p.z()};
        for (int d=0;d<3;++d) { lo[d]=std::min(lo[d],a[d]); hi[d]=std::max(hi[d],a[d]); }
    }
    std::array<std::vector<double>,3> planes;
    for (int d=0;d<3;++d)
    {
        const double ext=std::max(1e-12,hi[d]-lo[d]);
        const double tol=std::max(1e-10,ext*opt.chartPlaneMergeFraction);
        addMergedPlane(planes[d],lo[d],tol); addMergedPlane(planes[d],hi[d],tol);
        for (const auto& chart:data.charts)
        {
            if (chart.label/2!=d) continue;
            const double v = d==0?chart.centroid.x():(d==1?chart.centroid.y():chart.centroid.z());
            if (v>lo[d]+tol && v<hi[d]-tol) addMergedPlane(planes[d],v,tol);
        }
        std::sort(planes[d].begin(),planes[d].end());
        if (int(planes[d].size())>opt.maxCoordinatePlanesPerAxis)
        {
            // Preserve endpoints and uniformly sample the sorted chart planes.
            std::vector<double> reduced; const int n=opt.maxCoordinatePlanesPerAxis;
            for (int i=0;i<n;++i)
            {
                const double u=double(i)/double(n-1);
                const int id=int(std::round(u*double(planes[d].size()-1)));
                if (reduced.empty() || std::abs(reduced.back()-planes[d][id])>tol) reduced.push_back(planes[d][id]);
            }
            planes[d].swap(reduced);
            r.warnings<<QStringLiteral("%1 方向 Chart 平面过多，已压缩为 %2 个。")
                .arg(d==0?QStringLiteral("X"):d==1?QStringLiteral("Y"):QStringLiteral("Z")).arg(planes[d].size());
        }
        if (planes[d].size()<2) { r.message=QStringLiteral("Native Block extraction 的坐标平面不足。"); return r; }
        r.planeCounts[d]=int(planes[d].size());
    }

    const long long nx=static_cast<long long>(planes[0].size()-1), ny=static_cast<long long>(planes[1].size()-1), nz=static_cast<long long>(planes[2].size()-1);
    r.candidateCells=nx*ny*nz;
    if (r.candidateCells>opt.maxCoarseBlocks)
    {
        r.message=QStringLiteral("Native Block 候选=%1，超过安全上限 %2；请减少 Chart 或先简化模型。")
            .arg(r.candidateCells).arg(opt.maxCoarseBlocks);
        return r;
    }

    auto occIndex=[&](int i,int j,int k)->std::size_t { return std::size_t((i*int(ny)+j)*int(nz)+k); };
    std::vector<unsigned char> occupied(std::size_t(r.candidateCells),0);
    long long occupiedCount=0;
    for (int i=0;i<int(nx);++i) for (int j=0;j<int(ny);++j) for (int k=0;k<int(nz);++k)
    {
        const Vec3 c{0.5*(planes[0][i]+planes[0][i+1]),0.5*(planes[1][j]+planes[1][j+1]),0.5*(planes[2][k]+planes[2][k+1])};
        bool inside=pointInsideClosedSurface(data,c);
        // Thin-feature safety: if center misses, probe six quarter-offset samples.
        if (!inside)
        {
            const double dx=0.24*(planes[0][i+1]-planes[0][i]);
            const double dy=0.24*(planes[1][j+1]-planes[1][j]);
            const double dz=0.24*(planes[2][k+1]-planes[2][k]);
            const Vec3 probe[6]={{c.x+dx,c.y,c.z},{c.x-dx,c.y,c.z},{c.x,c.y+dy,c.z},{c.x,c.y-dy,c.z},{c.x,c.y,c.z+dz},{c.x,c.y,c.z-dz}};
            int hit=0; for (const Vec3& p:probe) if (pointInsideClosedSurface(data,p)) ++hit;
            inside=hit>=2;
        }
        if (inside) { occupied[occIndex(i,j,k)]=1; ++occupiedCount; }
    }
    if (!occupiedCount) { r.message=QStringLiteral("Native Block voxelisation 没有识别到内部 Block。"); return r; }

    PolycubeBlockModel::Model model;
    std::array<std::vector<int>,3> chartId;
    for (int d=0;d<3;++d)
    {
        chartId[d].resize(planes[d].size(),-1);
        for (int q=0;q<int(planes[d].size());++q)
        {
            PolycubeBlockModel::Chart c; c.id=model.charts.size(); c.dim=d; c.value=planes[d][q];
            chartId[d][q]=c.id; model.charts.push_back(c);
        }
    }

    std::map<std::tuple<int,int,int>,int> vertexIds;
    auto vertexId=[&](int i,int j,int k)->int {
        const auto key=std::make_tuple(i,j,k); auto it=vertexIds.find(key); if (it!=vertexIds.end()) return it->second;
        PolycubeBlockModel::Point p; p.x=planes[0][i]; p.y=planes[1][j]; p.z=planes[2][k];
        p.blockCoord={double(i),double(j),double(k)}; p.floatCoord={p.x,p.y,p.z}; p.intCoord=p.blockCoord;
        const int id=model.points.size(); model.points.push_back(p); vertexIds.emplace(key,id); return id;
    };
    auto isOcc=[&](int i,int j,int k)->bool {
        if (i<0||j<0||k<0||i>=int(nx)||j>=int(ny)||k>=int(nz)) return false;
        return occupied[occIndex(i,j,k)]!=0;
    };

    // Tensor-product order 000,100,010,110,001,101,011,111.
    for (int i=0;i<int(nx);++i) for (int j=0;j<int(ny);++j) for (int k=0;k<int(nz);++k)
    {
        if (!isOcc(i,j,k)) continue;
        PolycubeBlockModel::Block b;
        b.vertices={vertexId(i,j,k),vertexId(i+1,j,k),vertexId(i,j+1,k),vertexId(i+1,j+1,k),
                    vertexId(i,j,k+1),vertexId(i+1,j,k+1),vertexId(i,j+1,k+1),vertexId(i+1,j+1,k+1)};
        b.volume=(planes[0][i+1]-planes[0][i])*(planes[1][j+1]-planes[1][j])*(planes[2][k+1]-planes[2][k]);
        b.issuingChart={chartId[0][i],chartId[0][i+1],chartId[1][j],chartId[1][j+1],chartId[2][k],chartId[2][k+1]};
        if (!isOcc(i-1,j,k)) b.boundaryChart[0]=b.issuingChart[0];
        if (!isOcc(i+1,j,k)) b.boundaryChart[1]=b.issuingChart[1];
        if (!isOcc(i,j-1,k)) b.boundaryChart[2]=b.issuingChart[2];
        if (!isOcc(i,j+1,k)) b.boundaryChart[3]=b.issuingChart[3];
        if (!isOcc(i,j,k-1)) b.boundaryChart[4]=b.issuingChart[4];
        if (!isOcc(i,j,k+1)) b.boundaryChart[5]=b.issuingChart[5];
        model.blocks.push_back(b);
    }

    // Snap coarse boundary vertices to matching signed-axis surface charts.  This is
    // deliberately conservative: interior vertices never move and boundary corners
    // remain shared by every adjacent Block.
    QVector<int> boundaryMask(model.points.size(),0);
    static const int faceLocal[3][2][4]={{{0,4,6,2},{1,3,7,5}},{{0,1,5,4},{2,6,7,3}},{{0,2,3,1},{4,5,7,6}}};
    for (const auto& b:model.blocks) for (int face=0;face<6;++face)
    {
        if (b.boundaryChart[face]<0) continue;
        const int d=face/2, side=face%2; const int label=2*d+(side?0:1);
        for (int q=0;q<4;++q) boundaryMask[b.vertices[faceLocal[d][side][q]]] |= (1<<label);
    }
    const double diag=std::sqrt((hi[0]-lo[0])*(hi[0]-lo[0])+(hi[1]-lo[1])*(hi[1]-lo[1])+(hi[2]-lo[2])*(hi[2]-lo[2]));
    QVector<std::array<double,3>> unsnapped(model.points.size());
    for (int vi=0;vi<model.points.size();++vi) unsnapped[vi]={model.points[vi].x,model.points[vi].y,model.points[vi].z};
    for (int vi=0;vi<model.points.size();++vi)
    {
        if (!boundaryMask[vi]) continue;
        auto& p=model.points[vi]; const Vec3 x{p.x,p.y,p.z}; double dist=0.0;
        const Vec3 q=nearestSurfacePoint(data,x,boundaryMask[vi],&dist);
        const double cap=std::max(1e-12,0.22*diag);
        const double alpha=dist>cap ? cap/dist : 1.0;
        const Vec3 s=add(x,mul(sub(q,x),alpha*opt.boundaryProjectionRelaxation));
        p.x=s.x; p.y=s.y; p.z=s.z;
    }

    auto coarsePositive=[&]()->bool {
        for (const auto& b:model.blocks)
        {
            const auto& p0=model.points[b.vertices[0]];
            const auto& p1=model.points[b.vertices[1]];
            const auto& p2=model.points[b.vertices[2]];
            const auto& p4=model.points[b.vertices[4]];
            const Vec3 a{p0.x,p0.y,p0.z}, x{p1.x,p1.y,p1.z}, y{p2.x,p2.y,p2.z}, z{p4.x,p4.y,p4.z};
            if (!(dot(sub(x,a),cross(sub(y,a),sub(z,a)))>1e-15)) return false;
        }
        return true;
    };
    double coarseRelax=1.0;
    for (int attempt=0;attempt<6 && !coarsePositive();++attempt)
    {
        coarseRelax*=0.5;
        for (int vi=0;vi<model.points.size();++vi)
        {
            const auto base=unsnapped[vi]; auto& p=model.points[vi];
            p.x=base[0]+coarseRelax*(p.x-base[0]);
            p.y=base[1]+coarseRelax*(p.y-base[1]);
            p.z=base[2]+coarseRelax*(p.z-base[2]);
        }
    }
    if (!coarsePositive())
    {
        for (int vi=0;vi<model.points.size();++vi)
        { const auto base=unsnapped[vi]; model.points[vi].x=base[0]; model.points[vi].y=base[1]; model.points[vi].z=base[2]; }
        r.warnings<<QStringLiteral("粗 Block 边界拟合可能导致倒置，已恢复安全的未投影 Block；最终 Hex 阶段仍会做受限边界投影。");
    }

    model.valid=!model.points.isEmpty()&&!model.blocks.isEmpty();
    if (!model.valid) { r.message=QStringLiteral("Native Block_decomposition 为空。"); return r; }
    r.model=std::move(model); r.ok=true; r.elapsedMs=timer.elapsed();
    r.message=QStringLiteral("Native Block extraction 完成：候选=%1，Blocks=%2，Planes=[%3,%4,%5]，用时=%6 ms")
        .arg(r.candidateCells).arg(r.model.blocks.size()).arg(r.planeCounts[0]).arg(r.planeCounts[1]).arg(r.planeCounts[2]).arg(r.elapsedMs);
    return r;
}

inline Vec3 trilinear(const PolycubeBlockModel::Model& model,
                      const PolycubeBlockModel::Block& b,double u,double v,double w)
{
    Vec3 out{};
    for (int iz=0;iz<2;++iz) for (int iy=0;iy<2;++iy) for (int ix=0;ix<2;++ix)
    {
        const int local=ix+2*iy+4*iz; const auto& p=model.points[b.vertices[local]];
        const double wx=ix?u:1.0-u, wy=iy?v:1.0-v, wz=iz?w:1.0-w, a=wx*wy*wz;
        out.x+=a*p.x; out.y+=a*p.y; out.z+=a*p.z;
    }
    return out;
}

inline double blockAverageEdgeLength(const PolycubeBlockModel::Model& model,
                                     const PolycubeBlockModel::Block& b,int dim)
{
    static const int pairs[3][4][2]={{{0,1},{2,3},{4,5},{6,7}},{{0,2},{1,3},{4,6},{5,7}},{{0,4},{1,5},{2,6},{3,7}}};
    double s=0.0;
    for (int e=0;e<4;++e)
    {
        const auto& a=model.points[b.vertices[pairs[dim][e][0]]]; const auto& c=model.points[b.vertices[pairs[dim][e][1]]];
        const double dx=a.x-c.x,dy=a.y-c.y,dz=a.z-c.z; s+=std::sqrt(dx*dx+dy*dy+dz*dz);
    }
    return s/4.0;
}

inline double signedCornerJacobian(const std::array<Vec3,8>& p)
{
    return dot(sub(p[1],p[0]),cross(sub(p[2],p[0]),sub(p[4],p[0])));
}

inline HexResult generateHex(const PolycubeBlockModel::Model& model,
                             const PolycubeSurfaceAnalysis::Data& surface,
                             double targetH,
                             const Options& opt=Options{})
{
    HexResult r; QElapsedTimer timer; timer.start();
    if (!model.valid || model.blocks.isEmpty()) { r.message=QStringLiteral("Native Hex 缺少有效 Block_decomposition。"); return r; }
    targetH=std::max(1e-9,targetH);

    int maxRank[3]={0,0,0};
    for (const auto& p:model.points) for (int d=0;d<3;++d) maxRank[d]=std::max(maxRank[d],int(std::llround(p.blockCoord[d])));
    std::array<std::vector<int>,3> counts;
    std::array<std::vector<double>,3> lenSum;
    std::array<std::vector<int>,3> lenN;
    for (int d=0;d<3;++d) { counts[d].assign(std::max(1,maxRank[d]),0); lenSum[d].assign(counts[d].size(),0.0); lenN[d].assign(counts[d].size(),0); }

    for (int bi=0;bi<model.blocks.size();++bi)
    {
        const auto& b=model.blocks[bi];
        for (int d=0;d<3;++d)
        {
            int rank=999999;
            for (int lv:b.vertices) rank=std::min(rank,int(std::llround(model.points[lv].blockCoord[d])));
            if (rank<0 || rank>=int(counts[d].size())) { r.message=QStringLiteral("Native Hex Block 参数坐标越界。"); return r; }
            const int requested=b.requestedCells[d];
            if (requested>0)
            {
                if (counts[d][rank]>0 && counts[d][rank]!=requested)
                { r.message=QStringLiteral("Native Hex：共享 %1 区间层数冲突（%2 vs %3）。")
                    .arg(d==0?QStringLiteral("X"):d==1?QStringLiteral("Y"):QStringLiteral("Z")).arg(counts[d][rank]).arg(requested); return r; }
                counts[d][rank]=requested;
            }
            lenSum[d][rank]+=blockAverageEdgeLength(model,b,d); ++lenN[d][rank];
        }
    }
    for (int d=0;d<3;++d) for (int i=0;i<int(counts[d].size());++i)
    {
        if (counts[d][i]<=0)
        {
            const double L=lenN[d][i]>0?lenSum[d][i]/double(lenN[d][i]):targetH;
            counts[d][i]=std::clamp(int(std::ceil(std::max(1e-12,L)/targetH)),1,200);
        }
        r.globalIntervals[d]+=counts[d][i];
    }
    std::array<std::vector<int>,3> offset;
    for (int d=0;d<3;++d)
    {
        offset[d].resize(counts[d].size()+1,0);
        for (int i=0;i<int(counts[d].size());++i) offset[d][i+1]=offset[d][i]+counts[d][i];
    }

    // Estimate before allocating nodes/cells. A too-small UI target size must
    // not accidentally create tens of millions of HEX8 cells.
    long long estimated = 0;
    for (const auto& b:model.blocks)
    {
        int rank[3]={999999,999999,999999};
        for (int lv:b.vertices) for (int d=0;d<3;++d)
            rank[d]=std::min(rank[d],int(std::llround(model.points[lv].blockCoord[d])));
        const long long nx=counts[0][rank[0]], ny=counts[1][rank[1]], nz=counts[2][rank[2]];
        if (nx<=0 || ny<=0 || nz<=0 ||
            nx > opt.maxFinalHexCells || ny > opt.maxFinalHexCells || nz > opt.maxFinalHexCells ||
            nx > opt.maxFinalHexCells / std::max(1LL,ny) ||
            nx*ny > opt.maxFinalHexCells / std::max(1LL,nz))
        {
            r.message=QStringLiteral("Native Hex 层数导致单个 Block 网格量超过安全上限 %1。").arg(opt.maxFinalHexCells);
            return r;
        }
        const long long add=nx*ny*nz;
        if (estimated > opt.maxFinalHexCells-add)
        {
            r.message=QStringLiteral("Native Hex 预计单元数超过安全上限 %1；请增大网格尺寸或减少 Block 层数。")
                .arg(opt.maxFinalHexCells);
            return r;
        }
        estimated += add;
    }
    r.estimatedHexCells=estimated;

    using Key=std::tuple<int,int,int>;
    std::map<Key,int> nodeMap;
    std::vector<int> boundaryMask;
    auto getNode=[&](Key key,Vec3 p)->int {
        auto it=nodeMap.find(key); if (it!=nodeMap.end()) return it->second;
        const int id=int(r.mesh.points.size()); nodeMap.emplace(key,id); r.mesh.points.push_back({p.x,p.y,p.z}); boundaryMask.push_back(0); return id;
    };

    for (const auto& b:model.blocks)
    {
        int rank[3]={999999,999999,999999};
        for (int lv:b.vertices) for (int d=0;d<3;++d) rank[d]=std::min(rank[d],int(std::llround(model.points[lv].blockCoord[d])));
        const int nx=counts[0][rank[0]],ny=counts[1][rank[1]],nz=counts[2][rank[2]];
        for (int k=0;k<nz;++k) for (int j=0;j<ny;++j) for (int i=0;i<nx;++i)
        {
            int idsTensor[8];
            for (int iz=0;iz<2;++iz) for (int iy=0;iy<2;++iy) for (int ix=0;ix<2;++ix)
            {
                const int local=ix+2*iy+4*iz;
                const int li=i+ix, lj=j+iy, lk=k+iz;
                const double u=double(li)/double(nx),v=double(lj)/double(ny),w=double(lk)/double(nz);
                const Key key{offset[0][rank[0]]+li,offset[1][rank[1]]+lj,offset[2][rank[2]]+lk};
                const int id=getNode(key,trilinear(model,b,u,v,w)); idsTensor[local]=id;
                if (li==0 && b.boundaryChart[0]>=0) boundaryMask[id]|=(1<<1);
                if (li==nx && b.boundaryChart[1]>=0) boundaryMask[id]|=(1<<0);
                if (lj==0 && b.boundaryChart[2]>=0) boundaryMask[id]|=(1<<3);
                if (lj==ny && b.boundaryChart[3]>=0) boundaryMask[id]|=(1<<2);
                if (lk==0 && b.boundaryChart[4]>=0) boundaryMask[id]|=(1<<5);
                if (lk==nz && b.boundaryChart[5]>=0) boundaryMask[id]|=(1<<4);
            }
            r.mesh.hexes.push_back({idsTensor[0],idsTensor[1],idsTensor[3],idsTensor[2],idsTensor[4],idsTensor[5],idsTensor[7],idsTensor[6]});
        }
    }

    const auto original=r.mesh.points;
    std::vector<std::array<double,3>> projected=original;
    for (int id=0;id<int(projected.size());++id)
    {
        if (!boundaryMask[id]) continue;
        const Vec3 p{original[id][0],original[id][1],original[id][2]}; double dist=0.0;
        const Vec3 q=nearestSurfacePoint(surface,p,boundaryMask[id],&dist);
        // Prevent a concave/global-nearest projection from jumping across the model.
        const double cap=std::max(1.5*targetH,1e-10);
        double a=opt.boundaryProjectionRelaxation;
        if (dist>cap) { a*=cap/dist; ++r.limitedBoundaryNodes; }
        const Vec3 s=add(p,mul(sub(q,p),a)); projected[id]={s.x,s.y,s.z}; ++r.projectedBoundaryNodes;
    }

    // Global line-search on boundary projection to avoid obvious corner inversions.
    double relax=1.0;
    for (int attempt=0;attempt<6;++attempt)
    {
        bool valid=true;
        for (const auto& h:r.mesh.hexes)
        {
            // Convert Gmsh order back to tensor positions for the corner test.
            const int inv[8]={0,1,3,2,4,5,7,6}; std::array<Vec3,8> p{};
            for (int t=0;t<8;++t)
            {
                const auto& a=projected[h[inv[t]]]; p[t]={a[0],a[1],a[2]};
            }
            if (!(signedCornerJacobian(p)>1e-15)) { valid=false; break; }
        }
        if (valid) break;
        relax*=0.5;
        for (int i=0;i<int(projected.size());++i)
            for (int d=0;d<3;++d) projected[i][d]=original[i][d]+relax*(projected[i][d]-original[i][d]);
        if (attempt==5) r.warnings<<QStringLiteral("边界投影仍存在潜在倒置，已采用最保守投影；请检查 minSJ。");
    }
    r.mesh.points.swap(projected); r.projectionRelaxationUsed=relax*opt.boundaryProjectionRelaxation;
    if (r.mesh.hexes.empty()) { r.message=QStringLiteral("Native Hex 生成结果为空。"); return r; }
    r.ok=true; r.elapsedMs=timer.elapsed();
    r.message=QStringLiteral("Native Hex 完成：Nodes=%1，HEX8=%2（预估=%3），全局整数区间=[%4,%5,%6]，边界投影=%7，用时=%8 ms")
        .arg(qulonglong(r.mesh.points.size())).arg(qulonglong(r.mesh.hexes.size())).arg(r.estimatedHexCells)
        .arg(r.globalIntervals[0]).arg(r.globalIntervals[1]).arg(r.globalIntervals[2])
        .arg(r.projectedBoundaryNodes).arg(r.elapsedMs);
    return r;
}

inline bool writeGmsh22(const QString& path,const PolycubeBackend::HexMesh& mesh,QString* errorText=nullptr)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly|QIODevice::Text|QIODevice::Truncate))
    { if (errorText) *errorText=QStringLiteral("无法写入 Native Polycube Gmsh 网格：%1").arg(path); return false; }
    QTextStream out(&f); out.setRealNumberNotation(QTextStream::ScientificNotation); out.setRealNumberPrecision(17);
    out<<"$MeshFormat\n2.2 0 8\n$EndMeshFormat\n";
    out<<"$PhysicalNames\n1\n3 1 \"NativePolycubeHex\"\n$EndPhysicalNames\n";
    out<<"$Nodes\n"<<mesh.points.size()<<"\n";
    for (std::size_t i=0;i<mesh.points.size();++i) out<<(i+1)<<' '<<mesh.points[i][0]<<' '<<mesh.points[i][1]<<' '<<mesh.points[i][2]<<'\n';
    out<<"$EndNodes\n$Elements\n"<<mesh.hexes.size()<<"\n";
    for (std::size_t i=0;i<mesh.hexes.size();++i)
    { out<<(i+1)<<" 5 2 1 1"; for (int id:mesh.hexes[i]) out<<' '<<(id+1); out<<'\n'; }
    out<<"$EndElements\n"; return true;
}
}
