#pragma once

// Writable, per-project meshing workspace.  The installation directory contains
// binaries and must never be used as a scratch/output directory.
// The same deterministic paths are used by Base_Geometry and Base_Mesh,
// including their separately loaded plugin DLLs.
#include <PublicConstants.h>
#include <PublicVariables.h>
#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#include <QString>

namespace MeshWorkingPaths {
inline QString root()
{
    const QString project = PublicVariables::instance()
        .get(PublicConstants::kProjectDirectoryKey).toString().trimmed();
    // The active project is the authoritative owner of CAD snapshots and mesh
    // scratch files.  Do not send a saved project's data to AppData: another
    // install or machine should not silently reuse a stale CAD snapshot.
    if (!project.isEmpty()) {
        const QString runName = QStringLiteral("run-%1")
            .arg(QCoreApplication::applicationPid());
        return QDir(QDir(project).absolutePath())
            .filePath(QStringLiteral(".meshing-cache/%1").arg(runName));
    }

    // There is no project directory during startup/tests.  Use an isolated
    // unsaved-session scratch location only until a project is opened.
    QString local = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    if (local.isEmpty())
        local = QDir::tempPath();
    return QDir(local).filePath(QStringLiteral("CAE-unsaved-meshing/run-%1")
        .arg(QCoreApplication::applicationPid()));
}
inline QString dataDir() { return QDir(root()).filePath(QStringLiteral("data")); }
inline QString tempGridDir() { return QDir(root()).filePath(QStringLiteral("tempGrid")); }
inline QString brepPath() { return QDir(dataDir()).filePath(QStringLiteral("ExportedModel.brep")); }
inline QString stepPath() { return QDir(dataDir()).filePath(QStringLiteral("ExportedModel.step")); }
} // namespace MeshWorkingPaths
