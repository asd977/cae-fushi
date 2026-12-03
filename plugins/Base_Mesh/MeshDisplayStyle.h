#pragma once

#include <PublicVariables.h>
#include <QString>
#include <QVariant>

namespace MeshDisplayStyle
{
inline QString edgesVisibleKey()
{
    return QStringLiteral("mesh.display.edges.visible");
}

inline bool edgesVisible()
{
    const QVariant value = PublicVariables::instance().get(edgesVisibleKey());
    return !value.isValid() || value.toBool();
}

inline void setEdgesVisible(bool visible)
{
    PublicVariables::instance().set(edgesVisibleKey(), visible, QStringLiteral("project_dir"));
}
}
