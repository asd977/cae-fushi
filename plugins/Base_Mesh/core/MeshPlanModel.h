#pragma once

#include <QString>
#include <QtGlobal>

// V8.9 mesh-configuration model.
//
// Product model:
//   one Mesh configuration for the current project
//     + one base meshing method for the whole model
//     + optional scoped methods (currently SMESH Sweep)
//     + optional local controls
//     + one final mesh result
//
// "global / mixed / single" are not parallel mesh-plan types anymore.
// Mixed meshing is simply the result of adding scoped Sweep methods on top of
// the base volume method. Legacy "single meshing" is no longer part of the
// product UI; its old event/code path is retained only for compatibility.
enum class MeshEngine
{
    None = 0,
    Gmsh,
    Smesh,
    Imported = 4
};

enum class MeshCapability : quint32
{
    Generate      = 1u << 0,
    Partition     = 1u << 1,
    Sweep         = 1u << 2,
    VolumeSize    = 1u << 3,
    SurfaceSize   = 1u << 4,
    EdgeSize      = 1u << 5,
    BoundaryLayer = 1u << 6
};

using MeshCapabilities = quint32;

inline constexpr MeshCapabilities meshCapabilityBit(MeshCapability capability)
{
    return static_cast<MeshCapabilities>(capability);
}

inline constexpr MeshCapabilities operator|(MeshCapability a, MeshCapability b)
{
    return meshCapabilityBit(a) | meshCapabilityBit(b);
}

inline constexpr MeshCapabilities operator|(MeshCapabilities a, MeshCapability b)
{
    return a | meshCapabilityBit(b);
}

struct MeshConfigurationDescriptor
{
    QString uuid;
    QString name = QStringLiteral("网格");
    MeshEngine engine = MeshEngine::None;
    MeshCapabilities capabilities = 0;
    int dimension = 3;
    int backend = 0;
    int elementType = 3;

    bool isValid() const
    {
        return !uuid.trimmed().isEmpty() && engine != MeshEngine::None;
    }

    bool supports(MeshCapability capability) const
    {
        return (capabilities & meshCapabilityBit(capability)) != 0;
    }
};

namespace MeshConfigurationFactory
{
inline MeshConfigurationDescriptor current(const QString& uuid, int dimension, int backend, int elementType)
{
    MeshConfigurationDescriptor cfg;
    cfg.uuid = uuid.trimmed();
    cfg.dimension = dimension;
    cfg.backend = backend;
    cfg.elementType = elementType;
    cfg.capabilities = meshCapabilityBit(MeshCapability::Generate);

    // Legacy cfMesh projects must be migrated before routing. Do not
    // silently interpret removed element type 5 as Gmsh or SMESH.
    if (elementType == 5) {
        cfg.engine = MeshEngine::None;
        cfg.capabilities = 0;
        return cfg;
    }

    if (dimension == 3 && backend == 0)
    {
        cfg.engine = MeshEngine::Smesh;
        cfg.capabilities = cfg.capabilities |
            MeshCapability::Partition |
            MeshCapability::Sweep |
            MeshCapability::VolumeSize |
            MeshCapability::SurfaceSize |
            MeshCapability::EdgeSize |
            MeshCapability::BoundaryLayer;
        return cfg;
    }

    cfg.engine = MeshEngine::Gmsh;
    cfg.capabilities = cfg.capabilities |
        MeshCapability::VolumeSize |
        MeshCapability::SurfaceSize |
        MeshCapability::EdgeSize;
    return cfg;
}

inline QString engineDisplayName(MeshEngine engine)
{
    switch (engine)
    {
    case MeshEngine::Smesh: return QStringLiteral("SMESH / NETGEN");
    case MeshEngine::Gmsh: return QStringLiteral("Gmsh");
    case MeshEngine::Imported: return QStringLiteral("导入网格");
    default: return QString();
    }
}
} // namespace MeshConfigurationFactory

// Source-compatibility alias for existing controller signatures. Product semantics
// use one MeshConfiguration; the old Global/Mixed/Single plan taxonomy is retired.
using MeshPlanDescriptor = MeshConfigurationDescriptor;
