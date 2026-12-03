#pragma once

#include "PolycubeBlockModel.h"
#include <QVector>
#include <QVector3D>
#include <QPair>
#include <QStringList>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <vector>
#include <tuple>

// Product-side bridge between Polycube coarse blocking and the CAD/Gmsh Region pipeline.
// Polycube only proposes finite INTERNAL partition patches and optional structured sizing
// references. The original OCC CAD remains the authoritative exterior boundary.
namespace PolycubeRegionBlocking
{
struct Patch
{
    int chartId = -1;
    int axis = -1;           // 0=X, 1=Y, 2=Z
    double coordinate = 0.0; // planar chart coordinate
    QVector<QVector<int>> loops; // global Polycube point ids; first loop is outer, others holes
    QVector<int> sourceBlocks;
    // Every entry is the two coarse Blocks separated by one source shared face.
    // This is topology metadata only; the final cutter geometry is reconstructed
    // in physical CAD coordinates from the original OCC body.
    QVector<std::array<int, 2>> sourceBlockPairs;
    int sourceFaceCount = 0;
};

struct PhysicalFrame
{
    bool valid = false;
    QVector3D origin;
    QVector3D normal;
    QVector3D u;
    QVector3D v;
    double uMin = 0.0;
    double uMax = 0.0;
    double vMin = 0.0;
    double vMax = 0.0;

    double span() const
    {
        const double du = std::max(0.0, uMax - uMin);
        const double dv = std::max(0.0, vMax - vMin);
        return std::sqrt(du * du + dv * dv);
    }
};

struct IntervalHint
{
    int axis = -1;
    double lo = 0.0;
    double hi = 0.0;
    int cells = 0;
    std::array<double, 6> bounds{{0,0,0,0,0,0}}; // physical coarse-block bounds
    int blockIndex = -1;
};

struct BlockRegionSeed
{
    int blockIndex = -1;
    QVector3D center;
    std::array<double, 6> bounds{{0,0,0,0,0,0}};
    double radius = 0.0;
};

struct Result
{
    bool ok = false;
    QString error;
    QStringList warnings;
    QVector<Patch> patches;
    QVector<IntervalHint> intervalHints;
    int sharedFaceCount = 0;
};

namespace detail
{
inline const int* faceLocal(int face)
{
    // Tensor-product block order: 000,100,010,110,001,101,011,111.
    static const int fv[6][4] = {
        {0,4,6,2}, {1,3,7,5},
        {0,1,5,4}, {2,6,7,3},
        {0,2,3,1}, {4,5,7,6}
    };
    return (face >= 0 && face < 6) ? fv[face] : nullptr;
}

inline std::array<int,4> orderedFaceVertices(const PolycubeBlockModel::Block& b, int face)
{
    std::array<int,4> out{{-1,-1,-1,-1}};
    const int* fv = faceLocal(face);
    if (!fv) return out;
    for (int i=0;i<4;++i) out[i] = b.vertices[fv[i]];
    return out;
}

inline std::array<int,4> sortedFaceKey(const std::array<int,4>& v)
{
    std::array<int,4> k=v;
    std::sort(k.begin(), k.end());
    return k;
}

inline std::pair<int,int> edgeKey(int a, int b)
{
    return a < b ? std::make_pair(a,b) : std::make_pair(b,a);
}

inline QVector3D physicalPoint(const PolycubeBlockModel::Point& p)
{
    return QVector3D(static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z));
}

inline QVector3D blockCenter(const PolycubeBlockModel::Model& model, int blockIndex)
{
    if (blockIndex < 0 || blockIndex >= model.blocks.size()) return QVector3D();
    QVector3D c;
    int n = 0;
    for (int id : model.blocks[blockIndex].vertices)
    {
        if (id < 0 || id >= model.points.size()) continue;
        c += physicalPoint(model.points[id]);
        ++n;
    }
    return n > 0 ? c / float(n) : QVector3D();
}

// Loop ordering belongs to Polycube PARAMETER space. Do not mix Chart coordinates
// with physical OCC coordinates: reference exporters keep chart values normalized,
// while Point::x/y/z are already scaled back to the CAD coordinate system.
inline double signedAreaParam(const PolycubeBlockModel::Model& model, const QVector<int>& loop,
                              int axis)
{
    if (loop.size() < 3 || axis < 0 || axis > 2) return 0.0;
    auto uv = [&](int id, double& u, double& v)
    {
        const auto& p = model.points[id];
        if (axis == 0) { u = p.blockCoord[1]; v = p.blockCoord[2]; }
        else if (axis == 1) { u = p.blockCoord[0]; v = p.blockCoord[2]; }
        else { u = p.blockCoord[0]; v = p.blockCoord[1]; }
    };
    double area = 0.0;
    for (int i = 0; i < loop.size(); ++i)
    {
        double u0=0,v0=0,u1=0,v1=0;
        uv(loop[i],u0,v0); uv(loop[(i+1)%loop.size()],u1,v1);
        area += u0*v1-u1*v0;
    }
    return 0.5*area;
}

struct FaceRef
{
    int block=-1;
    int otherBlock=-1;
    int face=-1;
    int chart=-1;
    int axis=-1;
    double coordinate=0.0;
    std::array<int,4> vertices{{-1,-1,-1,-1}};
};

struct Dsu
{
    std::vector<int> p;
    explicit Dsu(int n=0):p(std::max(0,n)) { for(int i=0;i<n;++i)p[i]=i; }
    int find(int x){ return p[x]==x?x:(p[x]=find(p[x])); }
    void unite(int a,int b){ a=find(a); b=find(b); if(a!=b)p[b]=a; }
};
}

inline PhysicalFrame physicalFrame(const PolycubeBlockModel::Model& model, const Patch& patch)
{
    PhysicalFrame frame;
    if (!model.valid || patch.loops.isEmpty()) return frame;

    std::set<int> uniqueIds;
    QVector<QVector3D> boundary;
    for (const auto& loop : patch.loops)
    {
        for (int id : loop)
        {
            if (id < 0 || id >= model.points.size()) continue;
            if (uniqueIds.insert(id).second)
                boundary.push_back(detail::physicalPoint(model.points[id]));
        }
    }
    if (boundary.size() < 3) return frame;

    QVector3D origin;
    for (const QVector3D& p : boundary) origin += p;
    origin /= float(boundary.size());

    // The most reliable physical normal is the direction between the two Blocks
    // sharing each source face. Unlike Chart::dim/value, this stays in CAD units
    // and also works when a reference Polycube was scaled/deformed.
    QVector3D normal;
    QVector3D reference;
    for (const auto& pair : patch.sourceBlockPairs)
    {
        if (pair[0] < 0 || pair[1] < 0) continue;
        QVector3D d = detail::blockCenter(model, pair[1]) - detail::blockCenter(model, pair[0]);
        if (d.lengthSquared() <= 1e-16f) continue;
        d.normalize();
        if (reference.lengthSquared() <= 1e-16f) reference = d;
        if (QVector3D::dotProduct(d, reference) < 0.0f) d = -d;
        normal += d;
    }

    // Fallback for old/sparse block files: infer a local face normal from physical
    // boundary edges. It is still a LOCAL CAD-coordinate plane, never a Chart plane.
    if (normal.lengthSquared() <= 1e-16f)
    {
        for (const auto& loop : patch.loops)
        {
            if (loop.size() < 3) continue;
            const QVector3D a = detail::physicalPoint(model.points[loop[0]]);
            for (int i = 1; i + 1 < loop.size(); ++i)
            {
                const QVector3D b = detail::physicalPoint(model.points[loop[i]]);
                const QVector3D c = detail::physicalPoint(model.points[loop[i+1]]);
                QVector3D n = QVector3D::crossProduct(b-a, c-a);
                if (n.lengthSquared() > 1e-16f)
                {
                    normal = n;
                    break;
                }
            }
            if (normal.lengthSquared() > 1e-16f) break;
        }
    }
    if (normal.lengthSquared() <= 1e-16f) return frame;
    normal.normalize();

    // Choose u from the longest projected boundary edge; this is much more stable
    // than assuming logical X/Y/Z is physical X/Y/Z on a bent CAD model.
    QVector3D u;
    float bestLen2 = 0.0f;
    for (const auto& loop : patch.loops)
    {
        for (int i = 0; i < loop.size(); ++i)
        {
            const int ia = loop[i], ib = loop[(i+1)%loop.size()];
            if (ia < 0 || ia >= model.points.size() || ib < 0 || ib >= model.points.size()) continue;
            QVector3D e = detail::physicalPoint(model.points[ib]) - detail::physicalPoint(model.points[ia]);
            e -= normal * QVector3D::dotProduct(e, normal);
            if (e.lengthSquared() > bestLen2)
            {
                bestLen2 = e.lengthSquared();
                u = e;
            }
        }
    }
    if (u.lengthSquared() <= 1e-16f)
    {
        QVector3D ref = std::abs(normal.z()) < 0.9f ? QVector3D(0,0,1) : QVector3D(0,1,0);
        u = QVector3D::crossProduct(ref, normal);
        if (u.lengthSquared() <= 1e-16f) u = QVector3D::crossProduct(QVector3D(1,0,0), normal);
    }
    if (u.lengthSquared() <= 1e-16f) return frame;
    u.normalize();
    QVector3D v = QVector3D::crossProduct(normal, u);
    if (v.lengthSquared() <= 1e-16f) return frame;
    v.normalize();

    double uMin=1e300,uMax=-1e300,vMin=1e300,vMax=-1e300;
    for (const QVector3D& p : boundary)
    {
        const QVector3D d = p-origin;
        const double pu = QVector3D::dotProduct(d,u);
        const double pv = QVector3D::dotProduct(d,v);
        uMin=std::min(uMin,pu); uMax=std::max(uMax,pu);
        vMin=std::min(vMin,pv); vMax=std::max(vMax,pv);
    }
    const double scale = std::max({1.0, std::abs(uMin), std::abs(uMax), std::abs(vMin), std::abs(vMax)});
    if (!(uMax-uMin > 1e-10*scale) || !(vMax-vMin > 1e-10*scale)) return frame;

    frame.valid=true; frame.origin=origin; frame.normal=normal; frame.u=u; frame.v=v;
    frame.uMin=uMin; frame.uMax=uMax; frame.vMin=vMin; frame.vMax=vMax;
    return frame;
}

// Reconstruct a LOCAL planar cutter in physical CAD coordinates. The coarse block
// vertices only define topology/extent; Chart::coordinate is deliberately NOT copied
// into x/y/z. The outer loop is expanded slightly so the exact OCC intersection can
// trim it back to the CAD cross-section without leaving a tiny edge gap.
inline QVector<QVector<QVector3D>> patchPointLoops(const PolycubeBlockModel::Model& model,
                                                    const Patch& patch,
                                                    double outerMargin = 0.06)
{
    QVector<QVector<QVector3D>> out;
    const PhysicalFrame frame = physicalFrame(model, patch);
    if (!frame.valid) return out;

    out.reserve(patch.loops.size());
    for (int li = 0; li < patch.loops.size(); ++li)
    {
        const auto& loop = patch.loops[li];
        if (loop.size() < 3) continue;

        QVector<QPair<double,double>> uv;
        uv.reserve(loop.size());
        double cu=0.0,cv=0.0;
        for (int id : loop)
        {
            if (id < 0 || id >= model.points.size()) { uv.clear(); break; }
            const QVector3D d = detail::physicalPoint(model.points[id]) - frame.origin;
            const double pu = QVector3D::dotProduct(d, frame.u);
            const double pv = QVector3D::dotProduct(d, frame.v);
            uv.push_back(qMakePair(pu,pv)); cu += pu; cv += pv;
        }
        if (uv.size() < 3) continue;
        cu /= double(uv.size()); cv /= double(uv.size());

        // Only enlarge the outer boundary. Holes keep their original topology.
        const double scale = li == 0 ? std::clamp(1.0 + outerMargin, 1.0, 1.25) : 1.0;
        QVector<QVector3D> pts;
        pts.reserve(uv.size());
        for (const auto& q : uv)
        {
            const double pu = cu + (q.first-cu)*scale;
            const double pv = cv + (q.second-cv)*scale;
            pts.push_back(frame.origin + frame.u*float(pu) + frame.v*float(pv));
        }
        out.push_back(std::move(pts));
    }
    return out;
}

inline QVector<BlockRegionSeed> blockRegionSeeds(const PolycubeBlockModel::Model& model)
{
    QVector<BlockRegionSeed> seeds;
    if (!model.valid) return seeds;
    seeds.reserve(model.blocks.size());

    for (int bi = 0; bi < model.blocks.size(); ++bi)
    {
        const auto& block = model.blocks[bi];
        QVector3D center;
        int count = 0;
        double xmin=1e300,ymin=1e300,zmin=1e300;
        double xmax=-1e300,ymax=-1e300,zmax=-1e300;
        for (int id : block.vertices)
        {
            if (id < 0 || id >= model.points.size()) continue;
            const QVector3D q = detail::physicalPoint(model.points[id]);
            center += q;
            ++count;
            xmin = std::min(xmin, double(q.x()));
            ymin = std::min(ymin, double(q.y()));
            zmin = std::min(zmin, double(q.z()));
            xmax = std::max(xmax, double(q.x()));
            ymax = std::max(ymax, double(q.y()));
            zmax = std::max(zmax, double(q.z()));
        }
        if (count <= 0) continue;
        center /= float(count);
        const double dx = std::max(0.0, xmax-xmin);
        const double dy = std::max(0.0, ymax-ymin);
        const double dz = std::max(0.0, zmax-zmin);

        BlockRegionSeed seed;
        seed.blockIndex = bi;
        seed.center = center;
        seed.bounds = {{xmin,xmax,ymin,ymax,zmin,zmax}};
        seed.radius = std::max(1e-12, 0.5*std::sqrt(dx*dx+dy*dy+dz*dz));
        seeds.push_back(seed);
    }
    return seeds;
}

inline double blockRegionSeedScore(const BlockRegionSeed& seed, const QVector3D& point)
{
    const double dx = double(point.x()) - double(seed.center.x());
    const double dy = double(point.y()) - double(seed.center.y());
    const double dz = double(point.z()) - double(seed.center.z());
    double score = (dx*dx + dy*dy + dz*dz) / std::max(1e-24, seed.radius*seed.radius);

    // Prefer the Block whose physical coarse bounds actually contain the Region
    // center. This remains a soft penalty because deformed Polycube blocks can
    // overlap slightly in world-space AABBs.
    const double p[3] = {double(point.x()), double(point.y()), double(point.z())};
    for (int d=0; d<3; ++d)
    {
        const double lo = seed.bounds[2*d], hi = seed.bounds[2*d+1];
        const double span = std::max(1e-12, hi-lo);
        if (p[d] < lo) score += 4.0 * (lo-p[d])*(lo-p[d])/(span*span);
        else if (p[d] > hi) score += 4.0 * (p[d]-hi)*(p[d]-hi)/(span*span);
    }
    return score;
}

inline Result extract(const PolycubeBlockModel::Model& model)
{
    Result out;
    if (!model.valid || model.blocks.isEmpty() || model.points.isEmpty())
    {
        out.error = QStringLiteral("Polycube Block_decomposition 为空，无法提取 Mesh-only Region 分界。");
        return out;
    }

    std::map<int, PolycubeBlockModel::Chart> chartById;
    for (const auto& c : model.charts) chartById[c.id]=c;

    // The same 4 point ids appearing on exactly two Blocks is the authoritative
    // proof that this is a REAL shared internal Block face. Boundary faces and
    // merely coplanar but unrelated faces are deliberately ignored.
    std::map<std::array<int,4>, std::vector<detail::FaceRef>> byFace;
    for (int bi=0; bi<model.blocks.size(); ++bi)
    {
        const auto& b=model.blocks[bi];
        for (int f=0; f<6; ++f)
        {
            detail::FaceRef r;
            r.block=bi; r.face=f; r.chart=b.issuingChart[f]; r.axis=f/2;
            r.vertices=detail::orderedFaceVertices(b,f);
            auto ch=chartById.find(r.chart);
            if (ch != chartById.end()) { r.axis=ch->second.dim; r.coordinate=ch->second.value; }
            byFace[detail::sortedFaceKey(r.vertices)].push_back(r);
        }
    }

    QVector<detail::FaceRef> shared;
    for (const auto& kv : byFace)
    {
        if (kv.second.size()!=2) continue;
        const auto& a=kv.second[0]; const auto& b=kv.second[1];
        if (a.block==b.block) continue;
        if (model.blocks[a.block].boundaryChart[a.face] >= 0 ||
            model.blocks[b.block].boundaryChart[b.face] >= 0)
            continue;
        if (a.axis<0 || a.axis>2 || b.axis!=a.axis)
        {
            out.warnings << QStringLiteral("共享 Block 面方向不一致，已跳过 Block %1/%2。").arg(a.block).arg(b.block);
            continue;
        }
        const double scale=std::max({1.0,std::abs(a.coordinate),std::abs(b.coordinate)});
        if (std::abs(a.coordinate-b.coordinate) > scale*1e-8)
        {
            out.warnings << QStringLiteral("共享 Block 面 Chart 坐标不一致，已跳过 Block %1/%2。").arg(a.block).arg(b.block);
            continue;
        }
        detail::FaceRef keep=a;
        keep.otherBlock=b.block;
        if (keep.chart < 0) keep.chart=b.chart;
        keep.coordinate=0.5*(a.coordinate+b.coordinate);
        shared.push_back(keep);
    }
    out.sharedFaceCount=shared.size();

    // Group coplanar shared quads by ACTUAL shared edges. This avoids the old
    // "one Block face -> one pseudo-infinite plane" behaviour and preserves only
    // local connected internal patches.
    detail::Dsu dsu(shared.size());
    // A Region interface belongs to one UNIQUE Block-adjacency pair.  Two different
    // Block pairs may be coplanar and even touch along an edge (T-junction/cross
    // layouts); merging them would turn several logical interfaces into one cutter
    // and breaks Block -> OCC Region ownership.  Therefore the adjacency pair is part
    // of the connectivity key.
    using PatchEdgeKey = std::tuple<int,long long,int,int,std::pair<int,int>>;
    std::map<PatchEdgeKey, std::vector<int>> edgeOwners;
    auto coordKey=[](double x)->long long { return static_cast<long long>(std::llround(x*1e9)); };
    for (int i=0;i<shared.size();++i)
    {
        const auto& f=shared[i];
        const int blockLo = std::min(f.block, f.otherBlock);
        const int blockHi = std::max(f.block, f.otherBlock);
        for (int e=0;e<4;++e)
        {
            const auto ek=detail::edgeKey(f.vertices[e], f.vertices[(e+1)%4]);
            edgeOwners[std::make_tuple(f.axis,coordKey(f.coordinate),blockLo,blockHi,ek)].push_back(i);
        }
    }
    for (const auto& kv : edgeOwners)
    {
        const auto& ids=kv.second;
        for (int k=1;k<ids.size();++k) dsu.unite(ids[0],ids[k]);
    }

    std::map<int,QVector<int>> comps;
    for (int i=0;i<shared.size();++i) comps[dsu.find(i)].push_back(i);
    for (const auto& ck : comps)
    {
        const QVector<int>& ids=ck.second;
        if (ids.isEmpty()) continue;
        const auto& seed=shared[ids.front()];
        Patch patch; patch.chartId=seed.chart; patch.axis=seed.axis; patch.coordinate=seed.coordinate;
        patch.sourceFaceCount=ids.size();

        std::map<std::pair<int,int>,int> edgeCount;
        std::map<int,std::set<int>> boundaryAdj;
        std::set<int> blockSet;
        for (int idx : ids)
        {
            const auto& f=shared[idx];
            blockSet.insert(f.block);
            if (f.otherBlock >= 0) blockSet.insert(f.otherBlock);
            if (f.otherBlock >= 0) patch.sourceBlockPairs.push_back(std::array<int,2>{{f.block, f.otherBlock}});
            for (int e=0;e<4;++e) ++edgeCount[detail::edgeKey(f.vertices[e],f.vertices[(e+1)%4])];
        }
        for (const auto& e : edgeCount)
        {
            if (e.second!=1) continue;
            boundaryAdj[e.first.first].insert(e.first.second);
            boundaryAdj[e.first.second].insert(e.first.first);
        }
        for (int b:blockSet) patch.sourceBlocks.push_back(b);
        std::sort(patch.sourceBlockPairs.begin(), patch.sourceBlockPairs.end(), [](const std::array<int,2>& a, const std::array<int,2>& b)
        {
            const std::array<int,2> aa{{std::min(a[0],a[1]), std::max(a[0],a[1])}};
            const std::array<int,2> bb{{std::min(b[0],b[1]), std::max(b[0],b[1])}};
            return aa < bb;
        });
        patch.sourceBlockPairs.erase(std::unique(patch.sourceBlockPairs.begin(), patch.sourceBlockPairs.end(), [](const std::array<int,2>& a, const std::array<int,2>& b)
        {
            return std::min(a[0],a[1]) == std::min(b[0],b[1]) &&
                   std::max(a[0],a[1]) == std::max(b[0],b[1]);
        }), patch.sourceBlockPairs.end());

        bool regular=!boundaryAdj.empty();
        for (const auto& v : boundaryAdj) if (v.second.size()!=2) { regular=false; break; }
        if (regular)
        {
            std::set<std::pair<int,int>> unused;
            for (const auto& e:edgeCount) if(e.second==1) unused.insert(e.first);
            while (!unused.empty())
            {
                const auto first=*unused.begin();
                int start=first.first, prev=-1, cur=start;
                QVector<int> loop;
                int guard=0;
                do
                {
                    loop.push_back(cur);
                    const auto& ns=boundaryAdj[cur];
                    int next=-1;
                    for (int n:ns)
                    {
                        if (n==prev) continue;
                        if (unused.count(detail::edgeKey(cur,n))) { next=n; break; }
                    }
                    if (next<0)
                    {
                        // The closing edge can point back to start after every other edge was consumed.
                        if (unused.count(detail::edgeKey(cur,start))) next=start;
                    }
                    if (next<0) { regular=false; break; }
                    unused.erase(detail::edgeKey(cur,next));
                    prev=cur; cur=next;
                    if (++guard>edgeCount.size()+4) { regular=false; break; }
                } while (cur!=start);
                if (!regular) break;
                if (loop.size()>=3) patch.loops.push_back(loop);
            }
        }

        if (!regular || patch.loops.isEmpty())
        {
            // Rare non-manifold/T-junction fallback: keep finite quads rather than
            // ever expanding them to an infinite plane.
            out.warnings << QStringLiteral("Polycube 局部分界存在非规则边界，已保守拆成有限 Quad 面片。");
            for (int idx:ids)
            {
                Patch q=patch; q.loops.clear(); q.sourceFaceCount=1;
                q.sourceBlocks.clear(); q.sourceBlockPairs.clear();
                q.sourceBlocks.push_back(shared[idx].block);
                if (shared[idx].otherBlock >= 0)
                {
                    q.sourceBlocks.push_back(shared[idx].otherBlock);
                    q.sourceBlockPairs.push_back(std::array<int,2>{{shared[idx].block, shared[idx].otherBlock}});
                }
                QVector<int> loop; for(int v:shared[idx].vertices) loop.push_back(v); q.loops.push_back(loop);
                out.patches.push_back(std::move(q));
            }
            continue;
        }

        std::stable_sort(patch.loops.begin(),patch.loops.end(),[&](const QVector<int>& a,const QVector<int>& b)
        {
            return std::abs(detail::signedAreaParam(model,a,patch.axis)) >
                   std::abs(detail::signedAreaParam(model,b,patch.axis));
        });
        for (int li=0;li<patch.loops.size();++li)
        {
            const double area=detail::signedAreaParam(model,patch.loops[li],patch.axis);
            const bool wantPositive=(li==0);
            if ((wantPositive && area<0.0) || (!wantPositive && area>0.0))
                std::reverse(patch.loops[li].begin(),patch.loops[li].end());
        }
        out.patches.push_back(std::move(patch));
    }

    // Block Editor X/Y/Z values are no longer "deform the Polycube to this many cells".
    // They are merely strict reference interval counts for matching OCC curves later.
    for (int bi=0;bi<model.blocks.size();++bi)
    {
        const auto& b=model.blocks[bi];
        std::array<double,3> lo{{1e300,1e300,1e300}}, hi{{-1e300,-1e300,-1e300}};
        for(int vid:b.vertices)
        {
            if(vid<0 || vid>=model.points.size()) continue;
            const auto& p=model.points[vid];
            const double xyz[3]={p.x,p.y,p.z};
            for(int d=0;d<3;++d){ lo[d]=std::min(lo[d],xyz[d]); hi[d]=std::max(hi[d],xyz[d]); }
        }
        for(int d=0;d<3;++d)
        {
            const int cells=b.requestedCells[d];
            if(cells<=0) continue;
            // Keep the hint in PHYSICAL CAD units. Chart values can live in a
            // normalized/deformed Polycube parameter space and must never be compared
            // directly with OCC Curve coordinates.
            const double intervalLo=lo[d], intervalHi=hi[d];
            if (!(intervalHi>intervalLo)) continue;
            IntervalHint h; h.axis=d; h.lo=intervalLo; h.hi=intervalHi; h.cells=cells; h.blockIndex=bi;
            h.bounds={{lo[0],hi[0],lo[1],hi[1],lo[2],hi[2]}};
            out.intervalHints.push_back(h);
        }
    }

    out.ok=true;
    if (out.patches.isEmpty() && model.blocks.size()>1)
        out.warnings << QStringLiteral("多个 Polycube Block 中没有找到以共享顶点证明的内部公共面；不会制造无限切面。");
    return out;
}
}
