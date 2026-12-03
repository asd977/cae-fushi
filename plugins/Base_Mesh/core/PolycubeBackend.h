#pragma once

#include <QString>
#include <QtGlobal>
#include <QStringList>
#include <QVector>
#include <array>
#include <vector>

#ifndef CAE_ENABLE_POLYCUBE_REFERENCE_BACKEND
// Production default: completely compile out the WSL/AGPL/research reference path.
// Developers can explicitly define this to 1 in a private comparison build.
#define CAE_ENABLE_POLYCUBE_REFERENCE_BACKEND 0
#endif

namespace PolycubeBackend
{
enum class Kind
{
    NativeCommercial = 0,
    ReferenceWsl = 1
};

inline QString kindName(Kind kind)
{
    return kind == Kind::NativeCommercial
        ? QStringLiteral("Native（商用路线）")
        : QStringLiteral("WSL Reference（仅开发对照）");
}

inline constexpr bool referenceBackendCompiled()
{
#if CAE_ENABLE_POLYCUBE_REFERENCE_BACKEND
    return true;
#else
    return false;
#endif
}

struct HexMesh
{
    std::vector<std::array<double, 3>> points;
    // Gmsh HEX8 order: 000,100,110,010,001,101,111,011
    std::vector<std::array<int, 8>> hexes;
};

struct Diagnostics
{
    bool ok = false;
    QString message;
    QStringList warnings;
    qint64 elapsedMs = 0;
};
}
