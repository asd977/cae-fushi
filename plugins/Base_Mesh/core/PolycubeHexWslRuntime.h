#pragma once

#include "PolycubeWslRuntime.h"
#include "PolycubeBlockModel.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTextStream>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <vector>
#include <utility>

// Test-only bridge for the *actual* polycube hex pipeline:
// surface + automatic_polycube labeling -> robustPolycube rb_fromscratch -> Hex mesh.
//
// Important: robustPolycube is AGPLv3.  This runtime intentionally treats it as an
// external WSL executable for algorithm validation only; no robustPolycube source is
// compiled or linked into Base_Mesh.
namespace PolycubeHexWslRuntime
{
struct SurfaceInfo
{
    bool ok = false;
    QString message;
    int vertexCount = 0;
    int triangleCount = 0;
    double averageEdgeLength = 0.0;
    bool reversedForOutwardOrientation = false;
};

struct RunResult
{
    bool ok = false;
    QString message;
    QString executable;
    QString distro;
    QString output;
    QString inputMeshPath;
    QString outputMeshPath;
    double elementSizing = 1.0;
    qint64 elapsedMs = 0;
};


struct BlockRunResult
{
    bool ok = false;
    QString message;
    QString executable;
    QString distro;
    QString output;
    QString outputBlockPath;
    qint64 elapsedMs = 0;
};

struct HexMesh
{
    std::vector<std::array<double, 3>> points;
    std::vector<std::array<int, 8>> hexes; // zero-based
};

inline QString configuredExecutable()
{
    return QString::fromLocal8Bit(qgetenv("CAE_ROBUST_POLYCUBE_WSL_EXE")).trimmed();
}

inline QString detectExecutable(const QString& distro, QString* errorText = nullptr)
{
    const QString configured = configuredExecutable();
    if (!configured.isEmpty())
    {
        if (PolycubeWslRuntime::runWsl(
                QStringList{QStringLiteral("test"), QStringLiteral("-x"), configured},
                nullptr, nullptr, 10000, distro, nullptr))
            return configured;
        if (errorText)
            *errorText = QStringLiteral("CAE_ROBUST_POLYCUBE_WSL_EXE 指向的程序不存在或不可执行：%1")
                .arg(configured);
        return QString();
    }

    QByteArray out, err;
    if (PolycubeWslRuntime::runWsl(
            QStringList{QStringLiteral("sh"), QStringLiteral("-lc"),
                        QStringLiteral("command -v rb_fromscratch 2>/dev/null")},
            &out, &err, 10000, distro, nullptr))
    {
        const QString path = QString::fromUtf8(out).trimmed();
        if (!path.isEmpty())
            return path;
    }

    out.clear();
    err.clear();
    QString localError;
    const QStringList findArgs{
        QStringLiteral("find"), QStringLiteral("-L"),
        QStringLiteral("/usr/local/bin"), QStringLiteral("/opt"),
        QStringLiteral("/root"), QStringLiteral("/home"),
        QStringLiteral("-maxdepth"), QStringLiteral("8"),
        QStringLiteral("-type"), QStringLiteral("f"),
        QStringLiteral("-name"), QStringLiteral("rb_fromscratch"),
        QStringLiteral("-perm"), QStringLiteral("-u+x"),
        QStringLiteral("-print"), QStringLiteral("-quit")};
    if (PolycubeWslRuntime::runWsl(findArgs, &out, &err, 20000, distro, &localError))
    {
        const QString path = QString::fromUtf8(out).trimmed();
        if (!path.isEmpty())
            return path;
    }

    if (errorText)
        *errorText = QStringLiteral(
            "WSL 中未检测到 robustPolycube 的 rb_fromscratch。"
            "请先运行 tools/install_robust_polycube_wsl.sh，或设置 CAE_ROBUST_POLYCUBE_WSL_EXE。%1")
            .arg(localError.isEmpty() ? QString() : QStringLiteral(" ") + localError);
    return QString();
}

inline QString configuredBlockExecutable()
{
    return QString::fromLocal8Bit(qgetenv("CAE_ROBUST_POLYCUBE_BLOCK_WSL_EXE")).trimmed();
}

inline QString detectBlockExecutable(const QString& distro, QString* errorText = nullptr)
{
    const QString configured = configuredBlockExecutable();
    if (!configured.isEmpty())
    {
        if (PolycubeWslRuntime::runWsl(
                QStringList{QStringLiteral("test"), QStringLiteral("-x"), configured},
                nullptr, nullptr, 10000, distro, nullptr))
            return configured;
        if (errorText)
            *errorText = QStringLiteral("CAE_ROBUST_POLYCUBE_BLOCK_WSL_EXE 指向的程序不存在或不可执行：%1")
                .arg(configured);
        return QString();
    }

    // First look next to rb_fromscratch. This is the normal install-script layout.
    QString robustError;
    const QString robust = detectExecutable(distro, &robustError);
    if (!robust.isEmpty())
    {
        const int slash = robust.lastIndexOf(QLatin1Char('/'));
        if (slash > 0)
        {
            const QString sibling = robust.left(slash + 1) + QStringLiteral("rb_cae_export_blocks");
            if (PolycubeWslRuntime::runWsl(
                    QStringList{QStringLiteral("test"), QStringLiteral("-x"), sibling},
                    nullptr, nullptr, 10000, distro, nullptr))
                return sibling;
        }
    }

    QByteArray out, err;
    if (PolycubeWslRuntime::runWsl(
            QStringList{QStringLiteral("sh"), QStringLiteral("-lc"),
                        QStringLiteral("command -v rb_cae_export_blocks 2>/dev/null")},
            &out, &err, 10000, distro, nullptr))
    {
        const QString path = QString::fromUtf8(out).trimmed();
        if (!path.isEmpty()) return path;
    }

    out.clear(); err.clear();
    QString localError;
    const QStringList findArgs{
        QStringLiteral("find"), QStringLiteral("-L"),
        QStringLiteral("/usr/local/bin"), QStringLiteral("/opt"),
        QStringLiteral("/root"), QStringLiteral("/home"),
        QStringLiteral("-maxdepth"), QStringLiteral("8"),
        QStringLiteral("-type"), QStringLiteral("f"),
        QStringLiteral("-name"), QStringLiteral("rb_cae_export_blocks"),
        QStringLiteral("-perm"), QStringLiteral("-u+x"),
        QStringLiteral("-print"), QStringLiteral("-quit")};
    if (PolycubeWslRuntime::runWsl(findArgs, &out, &err, 20000, distro, &localError))
    {
        const QString path = QString::fromUtf8(out).trimmed();
        if (!path.isEmpty()) return path;
    }

    if (errorText)
        *errorText = QStringLiteral(
            "WSL 中未检测到 Polycube Block 导出器 rb_cae_export_blocks。"
            "请重新运行更新后的 tools/install_robust_polycube_wsl.sh。%1")
            .arg(localError.isEmpty() ? QString() : QStringLiteral(" ") + localError);
    return QString();
}

inline QString configuredEditedExecutable()
{
    return QString::fromLocal8Bit(qgetenv("CAE_ROBUST_POLYCUBE_EDIT_WSL_EXE")).trimmed();
}

inline QString detectEditedExecutable(const QString& distro, QString* errorText = nullptr)
{
    const QString configured = configuredEditedExecutable();
    if (!configured.isEmpty())
    {
        if (PolycubeWslRuntime::runWsl(QStringList{QStringLiteral("test"), QStringLiteral("-x"), configured},
                                       nullptr, nullptr, 10000, distro, nullptr))
            return configured;
        if (errorText) *errorText = QStringLiteral("CAE_ROBUST_POLYCUBE_EDIT_WSL_EXE 无效：%1").arg(configured);
        return QString();
    }

    QString robustError;
    const QString robust = detectExecutable(distro, &robustError);
    if (!robust.isEmpty())
    {
        const int slash = robust.lastIndexOf(QLatin1Char('/'));
        if (slash > 0)
        {
            const QString sibling = robust.left(slash + 1) + QStringLiteral("rb_cae_generate_edited");
            if (PolycubeWslRuntime::runWsl(QStringList{QStringLiteral("test"), QStringLiteral("-x"), sibling},
                                           nullptr, nullptr, 10000, distro, nullptr))
                return sibling;
        }
    }

    QByteArray out, err;
    if (PolycubeWslRuntime::runWsl(
            QStringList{QStringLiteral("sh"), QStringLiteral("-lc"),
                        QStringLiteral("command -v rb_cae_generate_edited 2>/dev/null")},
            &out, &err, 10000, distro, nullptr))
    {
        const QString path = QString::fromUtf8(out).trimmed();
        if (!path.isEmpty()) return path;
    }

    if (errorText)
        *errorText = QStringLiteral(
            "WSL 中未检测到 Block Editor 生成器 rb_cae_generate_edited。"
            "请重新运行 tools/install_robust_polycube_wsl.sh。%1")
            .arg(robustError.isEmpty() ? QString() : QStringLiteral(" ") + robustError);
    return QString();
}

inline bool isEditedAvailable(QString* executable = nullptr, QString* detail = nullptr)
{
    const QString distro = PolycubeWslRuntime::configuredDistro();
    QString error;
    const QString exe = detectEditedExecutable(distro, &error);
    if (executable) *executable = exe;
    if (detail) *detail = error;
    return !exe.isEmpty();
}

inline bool isBlockPreviewAvailable(QString* executable = nullptr, QString* detail = nullptr)
{
    const QString distro = PolycubeWslRuntime::configuredDistro();
    QString error;
    const QString exe = detectBlockExecutable(distro, &error);
    if (executable) *executable = exe;
    if (detail) *detail = error;
    return !exe.isEmpty();
}

inline bool isAvailable(QString* executable = nullptr, QString* detail = nullptr)
{
    const QString distro = PolycubeWslRuntime::configuredDistro();
    QString error;
    const QString exe = detectExecutable(distro, &error);
    if (executable) *executable = exe;
    if (detail) *detail = error;
    return !exe.isEmpty();
}

inline bool readObjSurface(const QString& objPath,
                           std::vector<std::array<double, 3>>& points,
                           std::vector<std::array<int, 3>>& triangles,
                           QString* errorText = nullptr)
{
    points.clear();
    triangles.clear();

    QFile f(objPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorText) *errorText = QStringLiteral("无法读取 Polycube surface.obj：%1").arg(objPath);
        return false;
    }

    QTextStream in(&f);
    while (!in.atEnd())
    {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;

        if (line.startsWith(QStringLiteral("v ")))
        {
            const QStringList t = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (t.size() < 4) continue;
            bool ox = false, oy = false, oz = false;
            const double x = t[1].toDouble(&ox);
            const double y = t[2].toDouble(&oy);
            const double z = t[3].toDouble(&oz);
            if (ox && oy && oz) points.push_back({x, y, z});
        }
        else if (line.startsWith(QStringLiteral("f ")))
        {
            const QStringList t = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (t.size() != 4)
            {
                if (errorText) *errorText = QStringLiteral("surface.obj 不是纯三角面：%1").arg(line);
                return false;
            }
            std::array<int, 3> tri{};
            bool ok = true;
            for (int k = 0; k < 3; ++k)
            {
                QString token = t[k + 1];
                const int slash = token.indexOf(QLatin1Char('/'));
                if (slash >= 0) token = token.left(slash);
                bool oi = false;
                int id = token.toInt(&oi);
                if (!oi || id == 0)
                {
                    ok = false;
                    break;
                }
                if (id < 0) id = int(points.size()) + id + 1;
                tri[k] = id - 1;
                if (tri[k] < 0 || tri[k] >= int(points.size())) ok = false;
            }
            if (!ok)
            {
                if (errorText) *errorText = QStringLiteral("surface.obj 三角形索引无效：%1").arg(line);
                return false;
            }
            triangles.push_back(tri);
        }
    }

    if (points.empty() || triangles.empty())
    {
        if (errorText) *errorText = QStringLiteral("surface.obj 没有有效顶点/三角形。");
        return false;
    }
    return true;
}

inline SurfaceInfo writeMeditSurfaceFromObj(const QString& objPath, const QString& meshPath)
{
    SurfaceInfo info;
    std::vector<std::array<double, 3>> points;
    std::vector<std::array<int, 3>> triangles;
    QString error;
    if (!readObjSurface(objPath, points, triangles, &error))
    {
        info.message = error;
        return info;
    }

    // Ensure a closed surface is outward-oriented.  automatic_polycube internally
    // flips inward facets before labeling; keep the exact triangle order but reverse
    // each triangle when the OBJ orientation is globally inward, so the label index
    // still maps 1:1 to the robustPolycube surface facet.
    double signed6Volume = 0.0;
    for (const auto& tri : triangles)
    {
        const auto& a = points[std::size_t(tri[0])];
        const auto& b = points[std::size_t(tri[1])];
        const auto& c = points[std::size_t(tri[2])];
        const double cx = b[1] * c[2] - b[2] * c[1];
        const double cy = b[2] * c[0] - b[0] * c[2];
        const double cz = b[0] * c[1] - b[1] * c[0];
        signed6Volume += a[0] * cx + a[1] * cy + a[2] * cz;
    }
    if (signed6Volume < 0.0)
    {
        for (auto& tri : triangles) std::swap(tri[1], tri[2]);
        info.reversedForOutwardOrientation = true;
    }

    std::set<std::pair<int, int>> edges;
    double sumLength = 0.0;
    for (const auto& tri : triangles)
    {
        for (int e = 0; e < 3; ++e)
        {
            int a = tri[e], b = tri[(e + 1) % 3];
            if (a > b) std::swap(a, b);
            if (!edges.insert({a, b}).second) continue;
            const auto& p = points[std::size_t(a)];
            const auto& q = points[std::size_t(b)];
            const double dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
            sumLength += std::sqrt(dx*dx + dy*dy + dz*dz);
        }
    }

    QFile out(meshPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
    {
        info.message = QStringLiteral("无法写入 robustPolycube 输入：%1").arg(meshPath);
        return info;
    }
    QTextStream ts(&out);
    ts.setRealNumberNotation(QTextStream::ScientificNotation);
    ts.setRealNumberPrecision(17);
    ts << "MeshVersionFormatted 1\n\nDimension 3\n\n";
    ts << "Vertices\n" << points.size() << "\n";
    for (const auto& p : points)
        ts << p[0] << ' ' << p[1] << ' ' << p[2] << " 0\n";
    ts << "\nTriangles\n" << triangles.size() << "\n";
    for (const auto& t : triangles)
        ts << (t[0] + 1) << ' ' << (t[1] + 1) << ' ' << (t[2] + 1) << " 0\n";
    ts << "\nEnd\n";
    out.close();

    info.ok = true;
    info.vertexCount = int(points.size());
    info.triangleCount = int(triangles.size());
    info.averageEdgeLength = edges.empty() ? 0.0 : sumLength / double(edges.size());
    info.message = QStringLiteral("Medit surface：V=%1，Tri=%2，平均边长=%3%4")
        .arg(info.vertexCount).arg(info.triangleCount)
        .arg(info.averageEdgeLength, 0, 'g', 8)
        .arg(info.reversedForOutwardOrientation ? QStringLiteral("，已修正为外法向") : QString());
    return info;
}

inline RunResult run(const QString& surfaceMeshWindowsPath,
                     const QString& labelingWindowsPath,
                     const QString& outputHexMeshWindowsPath,
                     double elementSizing,
                     int timeoutMs = 600000)
{
    RunResult r;
    r.distro = PolycubeWslRuntime::configuredDistro();
    r.inputMeshPath = surfaceMeshWindowsPath;
    r.outputMeshPath = outputHexMeshWindowsPath;
    r.elementSizing = elementSizing;

    QString error;
    r.executable = detectExecutable(r.distro, &error);
    if (r.executable.isEmpty())
    {
        r.message = error;
        return r;
    }

    const QString input = PolycubeWslRuntime::toWslPath(
        QFileInfo(surfaceMeshWindowsPath).absoluteFilePath(), r.distro, &error);
    if (input.isEmpty())
    {
        r.message = QStringLiteral("无法转换 robustPolycube 输入路径：%1").arg(error);
        return r;
    }
    const QString labels = PolycubeWslRuntime::toWslPath(
        QFileInfo(labelingWindowsPath).absoluteFilePath(), r.distro, &error);
    if (labels.isEmpty())
    {
        r.message = QStringLiteral("无法转换 Polycube labeling 路径：%1").arg(error);
        return r;
    }
    const QString output = PolycubeWslRuntime::toWslPath(
        QFileInfo(outputHexMeshWindowsPath).absoluteFilePath(), r.distro, &error);
    if (output.isEmpty())
    {
        r.message = QStringLiteral("无法转换 robustPolycube 输出路径：%1").arg(error);
        return r;
    }

    QFile::remove(outputHexMeshWindowsPath);

    QProcess p;
    PolycubeWslRuntime::configureWslProcess(p);
    QStringList args = PolycubeWslRuntime::wslPrefix(r.distro);
    args << r.executable
         << input
         << QString::number(elementSizing, 'g', 12)
         << output
         << labels;

    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    p.start(QStringLiteral("wsl.exe"), args);
    if (!p.waitForStarted(5000))
    {
        r.message = QStringLiteral("无法启动 robustPolycube：%1").arg(p.errorString());
        return r;
    }
    if (!p.waitForFinished(timeoutMs))
    {
        p.kill();
        p.waitForFinished(2000);
        r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
        r.message = QStringLiteral("robustPolycube 执行超时（%1 ms）。").arg(r.elapsedMs);
        return r;
    }

    r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
    r.output = QString::fromUtf8(p.readAllStandardOutput());
    const QString stdErr = QString::fromUtf8(p.readAllStandardError());
    if (!stdErr.trimmed().isEmpty())
    {
        if (!r.output.isEmpty()) r.output += QLatin1Char('\n');
        r.output += stdErr;
    }

    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
    {
        r.message = QStringLiteral("robustPolycube rb_fromscratch 失败(exit=%1)：%2")
            .arg(p.exitCode()).arg(r.output.trimmed());
        return r;
    }
    if (!QFileInfo::exists(outputHexMeshWindowsPath) || QFileInfo(outputHexMeshWindowsPath).size() <= 0)
    {
        r.message = QStringLiteral("rb_fromscratch 已结束，但没有生成 Hex mesh。输出：%1")
            .arg(r.output.trimmed());
        return r;
    }

    r.ok = true;
    r.message = QStringLiteral("robustPolycube 完成，用时 %1 ms，elementSizing=%2。")
        .arg(r.elapsedMs).arg(elementSizing, 0, 'g', 6);
    return r;
}

inline RunResult runEdited(const QString& surfaceMeshWindowsPath,
                                  const QString& labelingWindowsPath,
                                  const QString& outputHexMeshWindowsPath,
                                  double elementSizing,
                                  const QString& editSpecWindowsPath,
                                  int timeoutMs = 600000)
{
    RunResult r;
    r.distro = PolycubeWslRuntime::configuredDistro();
    r.inputMeshPath = surfaceMeshWindowsPath;
    r.outputMeshPath = outputHexMeshWindowsPath;
    r.elementSizing = elementSizing;

    QString error;
    r.executable = detectEditedExecutable(r.distro, &error);
    if (r.executable.isEmpty())
    {
        r.message = error;
        return r;
    }
    const QString input = PolycubeWslRuntime::toWslPath(QFileInfo(surfaceMeshWindowsPath).absoluteFilePath(), r.distro, &error);
    const QString labels = PolycubeWslRuntime::toWslPath(QFileInfo(labelingWindowsPath).absoluteFilePath(), r.distro, &error);
    const QString output = PolycubeWslRuntime::toWslPath(QFileInfo(outputHexMeshWindowsPath).absoluteFilePath(), r.distro, &error);
    const QString edits = PolycubeWslRuntime::toWslPath(QFileInfo(editSpecWindowsPath).absoluteFilePath(), r.distro, &error);
    if (input.isEmpty() || labels.isEmpty() || output.isEmpty() || edits.isEmpty())
    {
        r.message = QStringLiteral("无法转换 Polycube Block Editor 路径：%1").arg(error);
        return r;
    }

    QFile::remove(outputHexMeshWindowsPath);
    QProcess p;
    PolycubeWslRuntime::configureWslProcess(p);
    QStringList args = PolycubeWslRuntime::wslPrefix(r.distro);
    args << r.executable << input << labels << output
         << QString::number(elementSizing, 'g', 12) << edits;

    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    p.start(QStringLiteral("wsl.exe"), args);
    if (!p.waitForStarted(5000))
    {
        r.message = QStringLiteral("无法启动 Polycube Block Editor 生成器：%1").arg(p.errorString());
        return r;
    }
    if (!p.waitForFinished(timeoutMs))
    {
        p.kill(); p.waitForFinished(2000);
        r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
        r.message = QStringLiteral("Polycube Block Editor 生成超时（%1 ms）。").arg(r.elapsedMs);
        return r;
    }
    r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
    r.output = QString::fromUtf8(p.readAllStandardOutput());
    const QString stdErr = QString::fromUtf8(p.readAllStandardError());
    if (!stdErr.trimmed().isEmpty())
    {
        if (!r.output.isEmpty()) r.output += QLatin1Char('\n');
        r.output += stdErr;
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
    {
        r.message = QStringLiteral("rb_cae_generate_edited 失败(exit=%1)：%2")
            .arg(p.exitCode()).arg(r.output.trimmed());
        return r;
    }
    if (!QFileInfo::exists(outputHexMeshWindowsPath) || QFileInfo(outputHexMeshWindowsPath).size() <= 0)
    {
        r.message = QStringLiteral("Block Editor 后端已结束，但没有生成 Hex mesh。输出：%1").arg(r.output.trimmed());
        return r;
    }
    r.ok = true;
    r.message = QStringLiteral("Polycube Block Editor Hex 完成，用时 %1 ms，elementSizing=%2。")
        .arg(r.elapsedMs).arg(elementSizing, 0, 'g', 6);
    return r;
}

inline BlockRunResult runBlockPreview(const QString& surfaceMeshWindowsPath,
                                      const QString& labelingWindowsPath,
                                      const QString& outputBlockWindowsPath,
                                      int timeoutMs = 600000)
{
    BlockRunResult r;
    r.distro = PolycubeWslRuntime::configuredDistro();
    r.outputBlockPath = outputBlockWindowsPath;

    QString error;
    r.executable = detectBlockExecutable(r.distro, &error);
    if (r.executable.isEmpty())
    {
        r.message = error;
        return r;
    }

    const QString input = PolycubeWslRuntime::toWslPath(
        QFileInfo(surfaceMeshWindowsPath).absoluteFilePath(), r.distro, &error);
    const QString labels = PolycubeWslRuntime::toWslPath(
        QFileInfo(labelingWindowsPath).absoluteFilePath(), r.distro, &error);
    const QString output = PolycubeWslRuntime::toWslPath(
        QFileInfo(outputBlockWindowsPath).absoluteFilePath(), r.distro, &error);
    if (input.isEmpty() || labels.isEmpty() || output.isEmpty())
    {
        r.message = QStringLiteral("无法转换 Polycube Block 预览路径：%1").arg(error);
        return r;
    }

    QFile::remove(outputBlockWindowsPath);
    QProcess p;
    PolycubeWslRuntime::configureWslProcess(p);
    QStringList args = PolycubeWslRuntime::wslPrefix(r.distro);
    args << r.executable << input << labels << output;

    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    p.start(QStringLiteral("wsl.exe"), args);
    if (!p.waitForStarted(5000))
    {
        r.message = QStringLiteral("无法启动 Polycube Block 导出器：%1").arg(p.errorString());
        return r;
    }
    if (!p.waitForFinished(timeoutMs))
    {
        p.kill(); p.waitForFinished(2000);
        r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
        r.message = QStringLiteral("Polycube Block extraction 超时（%1 ms）。").arg(r.elapsedMs);
        return r;
    }

    r.elapsedMs = QDateTime::currentMSecsSinceEpoch() - started;
    r.output = QString::fromUtf8(p.readAllStandardOutput());
    const QString stdErr = QString::fromUtf8(p.readAllStandardError());
    if (!stdErr.trimmed().isEmpty())
    {
        if (!r.output.isEmpty()) r.output += QLatin1Char('\n');
        r.output += stdErr;
    }

    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
    {
        r.message = QStringLiteral("Polycube Block extraction 失败(exit=%1)：%2")
            .arg(p.exitCode()).arg(r.output.trimmed());
        return r;
    }
    if (!QFileInfo::exists(outputBlockWindowsPath) || QFileInfo(outputBlockWindowsPath).size() <= 0)
    {
        r.message = QStringLiteral("Block extraction 已结束，但没有生成 Block_decomposition 文件。输出：%1")
            .arg(r.output.trimmed());
        return r;
    }

    r.ok = true;
    r.message = QStringLiteral("Polycube Block_decomposition 完成，用时 %1 ms。").arg(r.elapsedMs);
    return r;
}

inline bool readBlockModel(const QString& path, PolycubeBlockModel::Model& model, QString* errorText = nullptr)
{
    using namespace PolycubeBlockModel;
    model = Model{};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorText) *errorText = QStringLiteral("无法读取 Polycube Block 文件：%1").arg(path);
        return false;
    }

    QTextStream in(&f);
    QString magic;
    int version = 0;
    in >> magic >> version;
    if (magic != QStringLiteral("POLYCUBE_BLOCKS") || version != 1)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block 文件头无效。");
        return false;
    }

    QString section;
    int n = 0;
    in >> section >> n;
    if (section != QStringLiteral("POINTS") || n <= 0)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block POINTS 段无效。");
        return false;
    }
    model.points.resize(n);
    for (int i = 0; i < n; ++i)
    {
        Point& p = model.points[i];
        in >> p.x >> p.y >> p.z
           >> p.blockCoord[0] >> p.blockCoord[1] >> p.blockCoord[2]
           >> p.floatCoord[0] >> p.floatCoord[1] >> p.floatCoord[2]
           >> p.intCoord[0] >> p.intCoord[1] >> p.intCoord[2];
    }

    in >> section >> n;
    if (section != QStringLiteral("BLOCKS") || n <= 0)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block BLOCKS 段无效。");
        return false;
    }
    model.blocks.resize(n);
    for (int i = 0; i < n; ++i)
    {
        Block& b = model.blocks[i];
        for (int k = 0; k < 8; ++k) in >> b.vertices[k];
        in >> b.volume;
    }

    int faceRows = 0;
    in >> section >> faceRows;
    if (section != QStringLiteral("FACES") || faceRows != model.blocks.size() * 6)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block FACES 段无效。");
        return false;
    }
    for (int row = 0; row < faceRows; ++row)
    {
        int c = -1, cf = -1, bnd = -1, issuing = -1;
        in >> c >> cf >> bnd >> issuing;
        if (c < 0 || c >= model.blocks.size() || cf < 0 || cf >= 6)
        {
            if (errorText) *errorText = QStringLiteral("Polycube Block face 索引越界。");
            return false;
        }
        model.blocks[c].boundaryChart[cf] = bnd;
        model.blocks[c].issuingChart[cf] = issuing;
    }

    in >> section >> n;
    if (section != QStringLiteral("CHARTS") || n < 0)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block CHARTS 段无效。");
        return false;
    }
    model.charts.resize(n);
    for (int i = 0; i < n; ++i)
    {
        Chart& c = model.charts[i];
        in >> c.id >> c.dim >> c.value;
    }

    for (const Block& b : model.blocks)
        for (int v : b.vertices)
            if (v < 0 || v >= model.points.size())
            {
                if (errorText) *errorText = QStringLiteral("Polycube Block 顶点索引越界。");
                return false;
            }

    model.valid = !model.points.isEmpty() && !model.blocks.isEmpty();
    if (!model.valid)
    {
        model.error = QStringLiteral("Polycube Block_decomposition 为空。");
        if (errorText) *errorText = model.error;
        return false;
    }
    return true;
}

inline bool nextToken(QTextStream& in, QString& token)
{
    while (!in.atEnd())
    {
        in >> token;
        if (token.isEmpty()) continue;
        if (token.startsWith(QLatin1Char('#')))
        {
            in.readLine();
            continue;
        }
        return true;
    }
    return false;
}

inline bool readMeditHexMesh(const QString& path, HexMesh& mesh, QString* errorText = nullptr)
{
    mesh.points.clear();
    mesh.hexes.clear();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorText) *errorText = QStringLiteral("无法读取 robustPolycube 输出：%1").arg(path);
        return false;
    }

    QTextStream in(&f);
    QString token;
    while (nextToken(in, token))
    {
        if (token.compare(QStringLiteral("Vertices"), Qt::CaseInsensitive) == 0)
        {
            int n = 0; in >> n;
            if (n <= 0) continue;
            mesh.points.reserve(std::size_t(n));
            for (int i = 0; i < n; ++i)
            {
                double x = 0, y = 0, z = 0; int ref = 0;
                in >> x >> y >> z >> ref;
                mesh.points.push_back({x, y, z});
            }
        }
        else if (token.compare(QStringLiteral("Hexahedra"), Qt::CaseInsensitive) == 0 ||
                 token.compare(QStringLiteral("Hexaedra"), Qt::CaseInsensitive) == 0)
        {
            int n = 0; in >> n;
            if (n <= 0) continue;
            mesh.hexes.reserve(std::size_t(n));
            for (int i = 0; i < n; ++i)
            {
                std::array<int, 8> h{};
                int ref = 0;
                for (int k = 0; k < 8; ++k) in >> h[k];
                in >> ref;
                for (int& id : h) --id;
                mesh.hexes.push_back(h);
            }
        }
    }

    if (mesh.points.empty() || mesh.hexes.empty())
    {
        if (errorText) *errorText = QStringLiteral("robustPolycube 输出中没有 Vertices/Hexahedra。");
        return false;
    }
    for (const auto& h : mesh.hexes)
        for (int id : h)
            if (id < 0 || id >= int(mesh.points.size()))
            {
                if (errorText) *errorText = QStringLiteral("robustPolycube 输出 Hex 顶点索引越界。");
                return false;
            }
    return true;
}

inline bool writeGmsh22(const QString& path, const HexMesh& mesh, QString* errorText = nullptr)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
    {
        if (errorText) *errorText = QStringLiteral("无法写入临时 Gmsh MSH：%1").arg(path);
        return false;
    }
    QTextStream out(&f);
    out.setRealNumberNotation(QTextStream::ScientificNotation);
    out.setRealNumberPrecision(17);
    out << "$MeshFormat\n2.2 0 8\n$EndMeshFormat\n";
    out << "$PhysicalNames\n1\n3 1 \"PolycubeHex\"\n$EndPhysicalNames\n";
    out << "$Nodes\n" << mesh.points.size() << "\n";
    for (std::size_t i = 0; i < mesh.points.size(); ++i)
    {
        const auto& p = mesh.points[i];
        out << (i + 1) << ' ' << p[0] << ' ' << p[1] << ' ' << p[2] << '\n';
    }
    out << "$EndNodes\n";
    out << "$Elements\n" << mesh.hexes.size() << "\n";
    for (std::size_t i = 0; i < mesh.hexes.size(); ++i)
    {
        const auto& h = mesh.hexes[i];
        out << (i + 1) << " 5 2 1 1";
        for (int id : h) out << ' ' << (id + 1);
        out << '\n';
    }
    out << "$EndElements\n";
    return true;
}
} // namespace PolycubeHexWslRuntime
