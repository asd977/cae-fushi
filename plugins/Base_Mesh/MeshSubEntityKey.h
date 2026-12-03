#pragma once

#include <QtGlobal>
#include <vtkType.h>

// Stable 64-bit key for a local edge/face of a VTK cell.
//
// Legacy Base_Mesh used (cellId << 4) | localId, which silently collides for
// polyhedra with more than 16 faces/edges. OpenFOAM polyhedral meshes can easily
// exceed that limit. New keys use a marker bit + 31-bit cell id + 32-bit local
// id. Decoders still accept the old non-negative 4-bit format so saved projects
// can be opened during migration.
namespace MeshSubEntityKey
{
    inline qint64 encode(vtkIdType cellId, int localId)
    {
        if (cellId < 0 || localId < 0)
            return -1;
        const quint64 marker = quint64(1) << 63;
        const quint64 c = static_cast<quint64>(cellId) & 0x7fffffffULL;
        const quint64 l = static_cast<quint32>(localId);
        return static_cast<qint64>(marker | (c << 32) | l);
    }

    inline bool isExtended(qint64 key)
    {
        return key < 0;
    }

    inline vtkIdType cellId(qint64 key)
    {
        if (isExtended(key))
        {
            const quint64 raw = static_cast<quint64>(key);
            return static_cast<vtkIdType>((raw >> 32) & 0x7fffffffULL);
        }
        return static_cast<vtkIdType>(key >> 4);
    }

    inline int localId(qint64 key)
    {
        if (isExtended(key))
            return static_cast<int>(static_cast<quint64>(key) & 0xffffffffULL);
        return static_cast<int>(key & 0xF);
    }
}
