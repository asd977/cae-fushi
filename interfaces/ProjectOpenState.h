#pragma once
#include <PublicVariables.h>

namespace ProjectOpenState {
inline constexpr char activeKey[]="project.open.active";
inline constexpr char finishedEvent[]="project_open_finished";
inline bool active() { return PublicVariables::instance().get(QString::fromLatin1(activeKey)).toBool(); }
inline void setActive(bool active) {
    PublicVariables::instance().set(QString::fromLatin1(activeKey),active,QStringLiteral("project-open"));
}
}
