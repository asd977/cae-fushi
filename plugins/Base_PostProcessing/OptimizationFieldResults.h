#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

// Find actual, readable VTK series rather than assuming every optimization
// evaluation exports a combined VTK/*.vtm.series. Single- and multi-region
// ThorSwan cases may only export VTK/fluid/*.vtm.series.
namespace OptimizationFieldResults {
inline QString caseDirectoryForSource(const QString& projectDir, const QString& source)
{
    const QString project = QFileInfo(projectDir).canonicalFilePath();
    const QString path = QFileInfo(source).canonicalFilePath();
    if (project.isEmpty() || path.isEmpty() ||
        !QDir::fromNativeSeparators(path).startsWith(
            QDir::fromNativeSeparators(project) + '/', Qt::CaseInsensitive)) return {};
    QDir dir(QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath());
    while (dir.absolutePath().compare(project, Qt::CaseInsensitive) != 0) {
        if (QFileInfo(dir.filePath(QStringLiteral("case.yaml"))).isFile() ||
            QFileInfo(dir.filePath(QStringLiteral("corrosion_result.json"))).isFile())
            return dir.absolutePath();
        if (!dir.cdUp()) break;
    }
    return {};
}

inline bool containsSeries(const QString& directory)
{
    const QDir vtk(directory);
    for (const QString& indexName : vtk.entryList({QStringLiteral("*.vtm.series")}, QDir::Files)) {
        const QFileInfo indexInfo(vtk.filePath(indexName));
        if (indexInfo.isSymLink() || indexInfo.isJunction()) continue;
        QFile index(indexInfo.absoluteFilePath());
        if (!index.open(QIODevice::ReadOnly)) continue;
        const QJsonDocument doc = QJsonDocument::fromJson(index.readAll());
        if (!doc.isObject()) continue;
        for (const auto& value : doc.object().value(QStringLiteral("files")).toArray()) {
            const QString name = value.toObject().value(QStringLiteral("name")).toString();
            if (name.isEmpty() || QFileInfo(name).fileName() != name ||
                name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
                name.contains(QStringLiteral("..")) ||
                !name.endsWith(QStringLiteral(".vtm"), Qt::CaseInsensitive)) continue;
            const QString base = name.left(name.size() - 4);
            if (QFileInfo::exists(vtk.filePath(base + QStringLiteral("/internal.vtu"))) ||
                QFileInfo::exists(vtk.filePath(name))) return true;
        }
    }
    return false;
}

inline QString sourceDirectory(const QString& caseDir, const QString& field)
{
    const QDir caseRoot(caseDir);
    const QDir vtk(caseRoot.filePath(QStringLiteral("VTK")));
    if (QFileInfo::exists(caseRoot.filePath(QStringLiteral("corrosion_result.json"))))
        return caseRoot.absolutePath();
    if (!QFileInfo::exists(caseRoot.filePath(QStringLiteral("case.yaml"))))
    {
        if (vtk.exists() && !vtk.entryList({QStringLiteral("*.vtu")}, QDir::Files).isEmpty())
            return caseRoot.absolutePath();
        return {};
    }
    if (!vtk.exists() || QFileInfo(vtk.absolutePath()).isSymLink() ||
        QFileInfo(vtk.absolutePath()).isJunction()) return {};
    const QString canonicalVtk = QFileInfo(vtk.absolutePath()).canonicalFilePath();
    if (canonicalVtk.isEmpty()) return {};
    auto validRegion = [&canonicalVtk](const QString& path) {
        const QFileInfo info(path);
        const QString canonical = info.canonicalFilePath();
        return !info.isSymLink() && !info.isJunction() && !canonical.isEmpty() &&
            QDir::fromNativeSeparators(canonical).startsWith(
                QDir::fromNativeSeparators(canonicalVtk) + QLatin1Char('/'), Qt::CaseInsensitive) &&
            containsSeries(path);
    };
    const bool needsFluid = field == QStringLiteral("p") ||
        field == QStringLiteral("p_rgh") || field == QStringLiteral("U") ||
        field.startsWith(QStringLiteral("U_"));
    const QString fluid = vtk.filePath(QStringLiteral("fluid"));
    if (needsFluid) {
        // Region names are user-defined. Use the solver's region types rather
        // than assuming that every CHT case calls its fluid region "fluid".
        QFile properties(caseRoot.filePath(QStringLiteral("setup/regionProperties")));
        if (properties.open(QIODevice::ReadOnly) && properties.size() <= 1024 * 1024) {
            QString text = QString::fromUtf8(properties.readAll());
            text.remove(QRegularExpression(QStringLiteral(R"(/\*.*?\*/|//[^\n]*)"),
                        QRegularExpression::DotMatchesEverythingOption));
            const auto match = QRegularExpression(QStringLiteral(R"(\bfluid\s*\(([^)]*)\))"))
                                   .match(text);
            for (QString name : match.captured(1).split(QRegularExpression(QStringLiteral("\\s+")),
                                                       Qt::SkipEmptyParts)) {
                if (name.startsWith('"') && name.endsWith('"')) name = name.mid(1, name.size() - 2);
                if (name != QFileInfo(name).fileName() || name.contains('/') || name.contains('\\') ||
                    name == QLatin1String(".") || name == QLatin1String("..")) continue;
                const QString path = vtk.filePath(name);
                if (validRegion(path)) return path;
            }
        }
        if (validRegion(fluid)) return fluid;
        // Older or VTK-only copies may not retain regionProperties. A native
        // velocity field still identifies the fluid without naming heuristics.
        for (const QString& name : vtk.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QString path = vtk.filePath(name);
            if (QFileInfo::exists(caseRoot.filePath(QStringLiteral("0/") + name + QStringLiteral("/U"))) &&
                validRegion(path)) return path;
        }
        // VTK-only archives may have neither regionProperties nor initial
        // fields. Discover velocity from array metadata, never directory names.
        static const QRegularExpression velocityArray(
            QStringLiteral(R"(<DataArray\b[^>]*\bName\s*=\s*["']U["'])"));
        QStringList candidates;
        for (const QString& name : vtk.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            if (validRegion(vtk.filePath(name))) candidates.append(vtk.filePath(name));
        if (containsSeries(vtk.absolutePath())) candidates.append(vtk.absolutePath());
        for (const QString& path : candidates) {
            const QDir region(path);
            for (const QString& seriesName : region.entryList({QStringLiteral("*.vtm.series")}, QDir::Files)) {
                QFile index(region.filePath(seriesName));
                if (!index.open(QIODevice::ReadOnly)) continue;
                const auto frames = QJsonDocument::fromJson(index.readAll()).object()
                                        .value(QStringLiteral("files")).toArray();
                for (qsizetype i = frames.size(); i-- > 0;) {
                    const QString frame = frames.at(i).toObject().value(QStringLiteral("name")).toString();
                    if (QFileInfo(frame).fileName() != frame || frame.contains("..") ||
                        !frame.endsWith(QStringLiteral(".vtm"))) continue;
                    QFile data(region.filePath(frame.left(frame.size() - 4) + QStringLiteral("/internal.vtu")));
                    if (!data.open(QIODevice::ReadOnly)) continue;
                    QByteArray tail;
                    while (!data.atEnd()) {
                        const QByteArray chunk = tail + data.read(65536);
                        if (velocityArray.match(QString::fromLatin1(chunk)).hasMatch())
                            return path == vtk.absolutePath() ? caseRoot.absolutePath() : path;
                        tail = chunk.right(1024);
                    }
                    break;
                }
            }
        }
        if (field == QStringLiteral("U") || field.startsWith(QStringLiteral("U_"))) return {};
    }
    if (containsSeries(vtk.absolutePath())) return caseRoot.absolutePath();
    if (validRegion(fluid)) return fluid;
    // Other regions can supply temperature when no combined frame exists.
    for (const QString& name : vtk.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString path = vtk.filePath(name);
        if (validRegion(path)) return path;
    }
    return {};
}
} // namespace OptimizationFieldResults
