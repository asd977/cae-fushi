#pragma once

#include "../MeshSubEntityKey.h"
#include <QByteArray>
#include <QHash>
#include <QVector>
#include <vtkCell.h>
#include <vtkTetra.h>
#include <vtkUnstructuredGrid.h>
#include <vtkUnsignedCharArray.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace MeshBoundaryIndex
{
inline quint64 edgeKey(int a, int b)
{
    return (quint64(quint32(std::min(a, b))) << 32) | quint32(std::max(a, b));
}
inline QByteArray faceKey(QVector<int> points)
{
    std::sort(points.begin(), points.end());
    return QByteArray(reinterpret_cast<const char*>(points.constData()), points.size() * int(sizeof(int)));
}

// Store only subentities referenced by boundary groups, keeping the same first
// owner as the old full-volume index, including internal material interfaces.
inline bool build(vtkUnstructuredGrid* grid,
    const QHash<int, QVector<QVector<int>>>& edgeElements,
    const QHash<int, QVector<QVector<int>>>& faceElements,
    QHash<quint64, qint64>& edges, QHash<QByteArray, qint64>& faces)
{
    edges.clear(); faces.clear();
    if (!grid || grid->GetNumberOfPoints() > std::numeric_limits<int>::max()) return false;
    for (const auto& elements : edgeElements)
        for (const auto& ids : elements)
            if (ids.size() == 2) edges.insert(edgeKey(ids[0], ids[1]), -1);
    for (const auto& elements : faceElements)
        for (const auto& ids : elements)
            if (ids.size() >= 3) faces.insert(faceKey(ids), -1);
    qsizetype edgeRemaining = edges.size(), faceRemaining = faces.size();
    auto matchEdge = [&](int a, int b, vtkIdType cid, int local) {
        auto found = edges.find(edgeKey(a, b));
        if (found != edges.end() && found.value() == -1)
        {
            found.value() = MeshSubEntityKey::encode(cid, local);
            --edgeRemaining;
        }
    };
    auto matchFace = [&](const QVector<int>& ids, vtkIdType cid, int local) {
        auto found = faces.find(faceKey(ids));
        if (found != faces.end() && found.value() == -1)
        {
            found.value() = MeshSubEntityKey::encode(cid, local);
            --faceRemaining;
        }
    };
    // Three 21-bit point ids fit in a collision-free 63-bit key. Most multi-
    // million Tet4 grids fit this point limit. Use integer lookups rather than
    // allocate/sort Qt vectors and byte arrays for every interior triangle.
    auto* types = grid->GetCellTypesArray();
    bool packedTets = grid->GetNumberOfPoints() <= (vtkIdType(1) << 21) && types &&
        types->GetNumberOfValues() == grid->GetNumberOfCells();
    for (vtkIdType cid = 0; packedTets && cid < grid->GetNumberOfCells(); ++cid)
        packedTets = types->GetValue(cid) == VTK_TETRA;
    auto packTriangle = [](int a, int b, int c) {
        if (a > b) std::swap(a, b);
        if (b > c) std::swap(b, c);
        if (a > b) std::swap(a, b);
        return (quint64(a) << 42) | (quint64(b) << 21) | quint64(c);
    };
    QHash<quint64, qint64> triangles;
    if (packedTets)
    {
        triangles.reserve(faces.size());
        for (auto it = faces.cbegin(); it != faces.cend(); ++it)
        {
            if (it.key().size() != 3 * sizeof(int)) { packedTets = false; break; }
            std::array<int, 3> ids;
            std::memcpy(ids.data(), it.key().constData(), 3 * sizeof(int));
            if (ids[0] < 0 || ids[2] >= grid->GetNumberOfPoints()) { packedTets = false; break; }
            triangles.insert(packTriangle(ids[0], ids[1], ids[2]), -1);
        }
    }
    if (packedTets)
    {
        for (vtkIdType cid = 0; cid < grid->GetNumberOfCells() && (edgeRemaining || faceRemaining); ++cid)
        {
            vtkIdType count;
            const vtkIdType* ids;
            grid->GetCellPoints(cid, count, ids);
            if (count != 4) return false;
            if (edgeRemaining)
                for (int local = 0; local < 6; ++local)
                {
                    const auto* edge = vtkTetra::GetEdgeArray(local);
                    matchEdge(int(ids[edge[0]]), int(ids[edge[1]]), cid, local);
                }
            if (faceRemaining)
                for (int local = 0; local < 4; ++local)
                {
                    const auto* face = vtkTetra::GetFaceArray(local);
                    auto hit = triangles.find(packTriangle(int(ids[face[0]]), int(ids[face[1]]), int(ids[face[2]])));
                    if (hit != triangles.end() && hit.value() == -1)
                    {
                        hit.value() = MeshSubEntityKey::encode(cid, local);
                        --faceRemaining;
                    }
                }
        }
        for (auto it = faces.begin(); it != faces.end(); ++it)
        {
            std::array<int, 3> ids;
            std::memcpy(ids.data(), it.key().constData(), 3 * sizeof(int));
            it.value() = triangles.value(packTriangle(ids[0], ids[1], ids[2]), -1);
        }
        return true;
    }
    triangles.clear();
    for (vtkIdType cid = 0; cid < grid->GetNumberOfCells() && (edgeRemaining || faceRemaining); ++cid)
    {
        if (grid->GetCellType(cid) == VTK_TETRA)
        {
            vtkIdType count;
            const vtkIdType* ids = nullptr;
            grid->GetCellPoints(cid, count, ids);
            if (count != 4) return false;
            if (edgeRemaining)
                for (int local = 0; local < 6; ++local)
                {
                    const auto* edge = vtkTetra::GetEdgeArray(local);
                    matchEdge(int(ids[edge[0]]), int(ids[edge[1]]), cid, local);
                }
            if (faceRemaining)
                for (int local = 0; local < 4; ++local)
                {
                    const auto* face = vtkTetra::GetFaceArray(local);
                    matchFace({int(ids[face[0]]), int(ids[face[1]]), int(ids[face[2]])}, cid, local);
                }
        }
        else
        {
            auto* cell = grid->GetCell(cid);
            if (!cell) continue;
            if (edgeRemaining)
                for (int local = 0; local < cell->GetNumberOfEdges(); ++local)
                {
                    auto* edge = cell->GetEdge(local);
                    if (edge && edge->GetNumberOfPoints() >= 2)
                        matchEdge(int(edge->GetPointId(0)), int(edge->GetPointId(1)), cid, local);
                }
            if (faceRemaining)
                for (int local = 0; local < cell->GetNumberOfFaces(); ++local)
                {
                    auto* face = cell->GetFace(local);
                    if (!face || face->GetNumberOfPoints() < 3) continue;
                    QVector<int> ids;
                    for (vtkIdType i = 0; i < face->GetNumberOfPoints(); ++i) ids.append(int(face->GetPointId(i)));
                    matchFace(ids, cid, local);
                }
        }
    }
    return true;
}
}
