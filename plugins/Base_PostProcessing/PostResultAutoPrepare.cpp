#include "PostResultAutoPrepare.h"
#include <AnalysisDisplayName.h>

#include "PostResultGenerator.h"
#include "PostNativeResultReader.h"
#include "OptimizationResultCatalog.h"
#include <PublicConstants.h>

#include <QDateTime>
#include <QElapsedTimer>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>

#include <algorithm>
#include <cmath>

namespace
{
QVector<PostResultAutoPrepare::ResultFile> corrosionResultFiles(const QString& sourceDir)
{
    const QDir source(QDir::fromNativeSeparators(sourceDir.trimmed()));
    if (!source.exists())
        return {};

    QStringList candidateRelPaths;
    const QFileInfo metaInfo(source.filePath(QStringLiteral("corrosion_result.json")));
    const bool hasMeta = metaInfo.isFile();
    if (hasMeta)
    {
        QFile metaFile(metaInfo.absoluteFilePath());
        if (metaFile.open(QIODevice::ReadOnly))
        {
            const QJsonDocument doc = QJsonDocument::fromJson(metaFile.readAll());
            if (doc.isObject())
            {
                for (const QJsonValue& val : doc.object().value(QStringLiteral("vtuFiles")).toArray())
                {
                    const QString rel = val.toString().trimmed();
                    if (!rel.isEmpty() && !rel.contains(QStringLiteral("..")))
                        candidateRelPaths.push_back(rel);
                }
            }
        }
    }

    if (candidateRelPaths.isEmpty())
    {
        // Only treat VTK/*.vtu as corrosion results when no OpenFOAM case.yaml exists
        if (!QFileInfo::exists(source.filePath(QStringLiteral("case.yaml"))))
        {
            const QDir vtkDir(source.filePath(QStringLiteral("VTK")));
            if (vtkDir.exists())
            {
                for (const QString& f : vtkDir.entryList({QStringLiteral("*.vtu")}, QDir::Files, QDir::Name))
                    candidateRelPaths.push_back(QStringLiteral("VTK/%1").arg(f));
            }
        }
    }

    QVector<PostResultAutoPrepare::ResultFile> files;
    const int total = candidateRelPaths.size();
    for (int i = 0; i < total; ++i)
    {
        const QString absPath = QDir::cleanPath(source.filePath(candidateRelPaths[i]));
        const QFileInfo fi(absPath);
        if (!fi.isFile() || fi.size() <= 0)
            continue;
        PostResultAutoPrepare::ResultFile rf;
        rf.filePath = fi.absoluteFilePath();
        rf.kind = QStringLiteral("flow");
        rf.format = QStringLiteral("vtu");
        rf.frameValue = static_cast<double>(i);
        rf.frameKey = fi.completeBaseName();
        rf.frameOrder = files.size();
        rf.frameUnit = QStringLiteral("步");
        rf.frameLabel = (total == 1)
                            ? QStringLiteral("稳态求解结果")
                            : QStringLiteral("时间步 %1").arg(i + 1);
        rf.displayName = QStringLiteral("电化学腐蚀场");
        files.push_back(rf);
    }
    return files;
}
} // namespace

namespace
{
constexpr char kLegacyPostResultRoot[] = "post";
constexpr char kManifestName[] = "manifest.json";
constexpr char kLegacyAnalysisManifestFileName[] = "analysis.json";
// v26: 强度折减结果把折减系数从“结果文件”提升到第三层结果选择器；
// 同时继续沿用原生 VTM/MATYPE Block 缓存。旧 manifest 需要重建。
constexpr int kManifestVersion = 26;

// 原生多区案例既支持合并温度结果，也支持各区域自己的速度等字段。
QString nativeVtkDirectory(const QString& sourceDir)
{
    QDir source(sourceDir);
    if (QFileInfo(source.filePath(QStringLiteral("case.yaml"))).isFile())
        return source.filePath(QStringLiteral("VTK"));
    QDir parent(source.absolutePath());
    if (parent.cdUp() && parent.dirName() == QStringLiteral("VTK"))
    {
        QDir owner(parent);
        if (owner.cdUp() && QFileInfo(owner.filePath(QStringLiteral("case.yaml"))).isFile())
            return source.absolutePath();
    }
    return {};
}

bool resultPackageExists(const QFileInfo& info)
{
    if (!info.exists() || !info.isFile() || info.size() <= 0)
        return false;
    if (info.suffix().compare(QStringLiteral("vtm"), Qt::CaseInsensitive) != 0)
        return true;
    return QFileInfo(info.dir().filePath(info.completeBaseName())).isDir();
}

struct GeneratedFileInfo
{
    QString displayName;
    QString kind;
    QString frameKey;
    QString frameLabel;
    double frameValue = 0.0;
    QString frameUnit;
    int frameOrder = -1;
};

struct AnalysisIdentity
{
    QString uuid;
    QString name;
    QString kind;
    QString analysisType;
    QString workspacePath;
};

struct RecentlyFreshManifest
{
    qint64 size = -1;
    qint64 modifiedMs = -1;
    qint64 validUntilMs = 0;
};

QMutex& preparationMutex()
{
    // 结果生成会删除/重写 prepared 目录中的 Tecplot 与 manifest。
    // UI 查询与求解完成后的后台准备必须串行，绝不能同时改同一套缓存。
    static QMutex mutex;
    return mutex;
}

QMutex& recentFreshMutex()
{
    static QMutex mutex;
    return mutex;
}

QHash<QString, RecentlyFreshManifest>& recentFreshManifests()
{
    static QHash<QString, RecentlyFreshManifest> cache;
    return cache;
}

QString manifestCacheKey(const QDir& preparedDir)
{
    return QDir::fromNativeSeparators(
               preparedDir.filePath(QString::fromLatin1(kManifestName)))
        .toCaseFolded();
}

bool isRecentlyValidatedFresh(const QDir& preparedDir)
{
    const QFileInfo info(preparedDir.filePath(QString::fromLatin1(kManifestName)));
    if (!info.exists() || !info.isFile())
        return false;

    const QString key = manifestCacheKey(preparedDir);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QMutexLocker locker(&recentFreshMutex());
    const auto it = recentFreshManifests().constFind(key);
    return it != recentFreshManifests().constEnd() &&
           it->validUntilMs >= now &&
           it->size == info.size() &&
           it->modifiedMs == info.lastModified().toMSecsSinceEpoch();
}

void markRecentlyValidatedFresh(const QDir& preparedDir)
{
    const QFileInfo info(preparedDir.filePath(QString::fromLatin1(kManifestName)));
    if (!info.exists() || !info.isFile())
        return;

    RecentlyFreshManifest entry;
    entry.size = info.size();
    entry.modifiedMs = info.lastModified().toMSecsSinceEpoch();
    entry.validUntilMs = QDateTime::currentMSecsSinceEpoch() + 300;

    QMutexLocker locker(&recentFreshMutex());
    recentFreshManifests().insert(manifestCacheKey(preparedDir), entry);
}

void clearRecentlyValidatedFresh(const QDir& preparedDir)
{
    QMutexLocker locker(&recentFreshMutex());
    recentFreshManifests().remove(manifestCacheKey(preparedDir));
}

QString normalizeRelativePath(QString path)
{
    path = QDir::fromNativeSeparators(path.trimmed());
    while (path.startsWith(QLatin1Char('/')))
        path.remove(0, 1);
    while (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    return path;
}

QString sourceRelativePath(const QDir& projectDir, const QString& sourceDir)
{
    const QString relative = normalizeRelativePath(
        projectDir.relativeFilePath(QDir(sourceDir).absolutePath()));
    return relative.startsWith(QStringLiteral("..")) ? QString() : relative;
}

AnalysisIdentity analysisIdentityForSource(const QDir& projectDir, const QDir& sourceDir)
{
    const QStringList manifestNames = {
        QString::fromUtf8(PublicConstants::kSolverAnalysisManifestFileName),
        QString::fromLatin1(kLegacyAnalysisManifestFileName)};

    const QString projectPath = QDir::fromNativeSeparators(
        projectDir.absolutePath()).toCaseFolded();
    QString currentPath = QDir(sourceDir.absolutePath()).absolutePath();
    while (!currentPath.isEmpty())
    {
        const QString folded = QDir::fromNativeSeparators(currentPath).toCaseFolded();
        if (folded != projectPath && !folded.startsWith(projectPath + QLatin1Char('/')))
            break;

        const QDir workspace(currentPath);
        for (const QString& manifestName : manifestNames)
        {
            QFile file(workspace.filePath(manifestName));
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
                continue;

            const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
            if (!document.isObject())
                continue;

            const QJsonObject object = document.object();
            AnalysisIdentity identity;
            identity.uuid = object.value(QStringLiteral("analysisUuid")).toString().trimmed();
            identity.name = object.value(QStringLiteral("analysisName")).toString().trimmed();
            identity.kind = object.value(QStringLiteral("analysisKind")).toString().trimmed();
            identity.analysisType =
                object.value(QStringLiteral("lastAnalysisType")).toString().trimmed();
            if (identity.analysisType.isEmpty())
                identity.analysisType =
                    object.value(QStringLiteral("analysisType")).toString().trimmed();
            identity.workspacePath = workspace.absolutePath();
            return identity;
        }

        if (folded == projectPath)
            break;
        QDir parent(currentPath);
        if (!parent.cdUp())
            break;
        const QString parentPath = parent.absolutePath();
        if (parentPath.compare(currentPath, Qt::CaseInsensitive) == 0)
            break;
        currentPath = parentPath;
    }
    return {};
}

QDir generationProjectDir(const QDir& projectDir, const QDir& sourceDir)
{
    const AnalysisIdentity identity = analysisIdentityForSource(projectDir, sourceDir);
    return identity.workspacePath.isEmpty() ? projectDir : QDir(identity.workspacePath);
}

QString cacheDirName(const QString& relativePath)
{
    QString name = normalizeRelativePath(relativePath);
    name.replace(QLatin1Char('/'), QStringLiteral("__"));
    name.replace(QLatin1Char('\\'), QStringLiteral("__"));
    name.replace(QLatin1Char(':'), QLatin1Char('_'));
    return name.isEmpty() ? QStringLiteral("root") : name;
}

bool pathIsWithin(const QString& rootPath, const QString& candidatePath)
{
    const QString root = QDir::fromNativeSeparators(
        QDir(rootPath).absolutePath()).toCaseFolded();
    const QString candidate = QDir::fromNativeSeparators(
        QDir(candidatePath).absolutePath()).toCaseFolded();
    return candidate == root || candidate.startsWith(root + QLatin1Char('/'));
}

QDir postRootDirForSource(const QDir& projectDir, const QDir& sourceDir)
{
    const AnalysisIdentity identity = analysisIdentityForSource(projectDir, sourceDir);
    const QDir owner(identity.workspacePath.isEmpty() ? projectDir.absolutePath()
                                                      : identity.workspacePath);
    return QDir(owner.filePath(
        QString::fromUtf8(PublicConstants::kPostResultDirectoryName)));
}

bool isPreparedResultPath(const QDir& projectDir, const QString& path)
{
    const QString legacyPostRoot = projectDir.filePath(
        QString::fromLatin1(kLegacyPostResultRoot));
    if (pathIsWithin(legacyPostRoot, path))
        return true;

    const AnalysisIdentity identity = analysisIdentityForSource(projectDir, QDir(path));
    if (identity.workspacePath.isEmpty())
        return false;
    const QString resultRoot = QDir(identity.workspacePath).filePath(
        QString::fromUtf8(PublicConstants::kPostResultDirectoryName));
    return pathIsWithin(resultRoot, path);
}

QStringList analysisWorkspaceDirectories(const QDir& projectDir)
{
    QStringList result;
    QSet<QString> seen;
    const QStringList manifestNames = {
        QString::fromUtf8(PublicConstants::kSolverAnalysisManifestFileName),
        QString::fromLatin1(kLegacyAnalysisManifestFileName)};
    const QString optimizationRoot = QDir(projectDir.filePath(QStringLiteral("optimization")))
                                         .absolutePath();
    QStringList pending{projectDir.absolutePath()};
    // Scan workspace MANIFESTS, not solver/optimization evaluation payloads.
    // QDirIterator::Subdirectories could not prune optimization/runs and
    // descended into every saved VTK time step on every cloud-page visit.
    while (!pending.isEmpty())
    {
        const QString currentPath = pending.takeLast();
        if (currentPath == optimizationRoot ||
            currentPath.startsWith(optimizationRoot + QLatin1Char('/'),
                                   Qt::CaseInsensitive) ||
            isPreparedResultPath(projectDir, currentPath))
            continue;
        const QDir folder(currentPath);
        for (const QString& manifestName : manifestNames)
        {
            if (!QFileInfo(folder.filePath(manifestName)).isFile()) continue;
            const QString key = QDir::fromNativeSeparators(currentPath).toCaseFolded();
            if (!seen.contains(key))
            {
                seen.insert(key);
                result.push_back(currentPath);
            }
            break;
        }
        for (const QFileInfo& entry : folder.entryInfoList(
                 QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name))
            pending.push_back(entry.absoluteFilePath());
    }
    std::sort(result.begin(), result.end(), [](const QString& left, const QString& right)
    {
        return left.compare(right, Qt::CaseInsensitive) < 0;
    });
    return result;
}

bool findFileInfo(const QDir& dir, const QString& name, QFileInfo* out = nullptr)
{
    const QFileInfo exact(dir.filePath(name));
    if (exact.exists() && exact.isFile())
    {
        if (out)
            *out = exact;
        return true;
    }

    const QFileInfoList entries = dir.entryInfoList(QDir::Files);
    for (const QFileInfo& info : entries)
    {
        if (QString::compare(info.fileName(), name, Qt::CaseInsensitive) == 0)
        {
            if (out)
                *out = info;
            return true;
        }
    }
    return false;
}

bool hasMeshFile(const QString& absolutePath)
{
    const QDir dir(absolutePath);
    return findFileInfo(dir, QStringLiteral("IIIN.TXT")) ||
           findFileInfo(dir, QStringLiteral("IIIN.DAT"));
}

bool isSupportedFieldName(const QString& fileName)
{
    // Keep this list aligned with PostResultGenerator::generate().  Otherwise a
    // directory containing only a plastic-strain or failure-zone result is skipped,
    // and changes to those files do not invalidate the prepared-result cache.
    static const QRegularExpression expression(
        QStringLiteral(
            "^(?:STEP\\d+[-_])?"
            "(?:INVELO|IIDISP|MODPRI|MODRAI_PLS|MODRAP_PLS|NODCMM|IIICMM)"
            "(?:[-_](?:METHOD\\d+|CZ[^.]*))?\\.TXT$"),
        QRegularExpression::CaseInsensitiveOption);
    return expression.match(fileName).hasMatch();
}

bool hasSupportedFieldData(const QDir& dir)
{
    const QFileInfoList files = dir.entryInfoList(QDir::Files);
    return std::any_of(files.cbegin(), files.cend(), [](const QFileInfo& info)
    {
        return isSupportedFieldName(info.fileName());
    });
}

bool hasFile(const QDir& dir, const QString& name)
{
    return findFileInfo(dir, name);
}

bool hasFilePrefix(const QDir& dir, const QString& prefix)
{
    const QFileInfoList files = dir.entryInfoList(QDir::Files);
    return std::any_of(files.cbegin(), files.cend(), [&](const QFileInfo& info)
    {
        return info.fileName().startsWith(prefix, Qt::CaseInsensitive);
    });
}

bool usesStrengthReduction(const QDir& sourceDir)
{
    // NASGE uses the CZ/CB filename pair for both ordinary/overload steps and
    // strength-reduction steps.  IKEY.LX_CUBEI is the solver's discriminator.
    QFileInfo keyInfo;
    if (!findFileInfo(sourceDir, QStringLiteral("IKEY.DAT"), &keyInfo) &&
        !findFileInfo(sourceDir, QStringLiteral("IKEY.TXT"), &keyInfo))
        return false;

    QFile file(keyInfo.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;

    QTextStream in(&file);
    while (!in.atEnd())
    {
        const QString header = in.readLine();
        if (!header.contains(QStringLiteral("LX_CUBEI"), Qt::CaseInsensitive))
            continue;

        while (!in.atEnd())
        {
            const QString valuesLine = in.readLine().trimmed();
            if (valuesLine.isEmpty())
                continue;
            const QStringList values = valuesLine.simplified().split(
                QLatin1Char(' '), Qt::SkipEmptyParts);
            bool ok = false;
            const int mode = values.value(2).toInt(&ok);
            return ok && mode != 0;
        }
    }
    return false;
}

void appendUnique(QStringList& paths, QSet<QString>& seen, const QString& relativePath)
{
    const QString normalized = normalizeRelativePath(relativePath);
    const QString key = normalized.toLower();
    if (normalized.isEmpty() || seen.contains(key))
        return;
    seen.insert(key);
    paths.push_back(normalized);
}

QList<QFileInfo> sourceFiles(const QDir& sourceDir)
{
    QList<QFileInfo> files;
    const QFileInfoList entries = sourceDir.entryInfoList(QDir::Files);
    for (const QFileInfo& info : entries)
    {
        const QString name = info.fileName();
        if (isSupportedFieldName(name) ||
            name.compare(QStringLiteral("IIIN.TXT"), Qt::CaseInsensitive) == 0 ||
            name.compare(QStringLiteral("IIIN.DAT"), Qt::CaseInsensitive) == 0 ||
            name.compare(QStringLiteral("MAFILESET.DAT"), Qt::CaseInsensitive) == 0 ||
            name.compare(QStringLiteral("MA_MASK.DAT"), Qt::CaseInsensitive) == 0 ||
            name.compare(QStringLiteral("MA_MASK_CMM.DAT"), Qt::CaseInsensitive) == 0 ||
            name.compare(QStringLiteral("IKEY.DAT"), Qt::CaseInsensitive) == 0 ||
            name.compare(QStringLiteral("IKEY.TXT"), Qt::CaseInsensitive) == 0 ||
            (name.startsWith(QStringLiteral("ZONE"), Qt::CaseInsensitive) &&
             name.endsWith(QStringLiteral(".DAT"), Qt::CaseInsensitive)))
            files.push_back(info);
    }
    return files;
}

QList<QFileInfo> generationInputFiles(const QDir& projectDir, const QDir& sourceDir)
{
    QList<QFileInfo> files = sourceFiles(sourceDir);
    const QDir inputProject = generationProjectDir(projectDir, sourceDir);
    const QStringList inputDirectories = {
        inputProject.filePath(QString::fromUtf8(PublicConstants::kAnalysisInputDirectoryName)),
        inputProject.filePath(QString::fromUtf8(PublicConstants::kProjectInputDirectoryName)),
        inputProject.filePath(QString::fromLatin1(PublicConstants::kLegacyInputDirectoryName))};
    for (const QString& inputDirectory : inputDirectories)
    {
        const QDir inputDir(inputDirectory);
        if (!inputDir.exists())
            continue;
        const QFileInfoList inputFiles = inputDir.entryInfoList(QDir::Files);
        for (const QFileInfo& info : inputFiles)
        {
            const QString name = info.fileName();
            if (name.compare(QStringLiteral("IIIN.DAT"), Qt::CaseInsensitive) == 0 ||
                name.compare(QStringLiteral("MAFILESET.DAT"), Qt::CaseInsensitive) == 0 ||
                name.compare(QStringLiteral("MA_MASK.DAT"), Qt::CaseInsensitive) == 0 ||
                name.compare(QStringLiteral("MA_MASK_CMM.DAT"), Qt::CaseInsensitive) == 0 ||
                name.compare(QStringLiteral("HWDROP_UP.DAT"), Qt::CaseInsensitive) == 0 ||
                name.compare(QStringLiteral("HWDROP_DW.DAT"), Qt::CaseInsensitive) == 0 ||
                (name.startsWith(QStringLiteral("ZONE"), Qt::CaseInsensitive) &&
                 name.endsWith(QStringLiteral(".DAT"), Qt::CaseInsensitive)))
                files.push_back(info);
        }
    }

    std::sort(files.begin(), files.end(), [&](const QFileInfo& left, const QFileInfo& right)
    {
        const QString leftPath = projectDir.relativeFilePath(left.absoluteFilePath());
        const QString rightPath = projectDir.relativeFilePath(right.absoluteFilePath());
        return leftPath.compare(rightPath, Qt::CaseInsensitive) < 0;
    });
    return files;
}

QJsonArray inputSnapshot(const QDir& projectDir, const QDir& sourceDir)
{
    QJsonArray inputs;
    for (const QFileInfo& info : generationInputFiles(projectDir, sourceDir))
    {
        QJsonObject input;
        input.insert(QStringLiteral("path"), normalizeRelativePath(
                         projectDir.relativeFilePath(info.absoluteFilePath())));
        input.insert(QStringLiteral("size"), static_cast<double>(info.size()));
        input.insert(QStringLiteral("modified"), static_cast<double>(
                         info.lastModified().toMSecsSinceEpoch()));
        inputs.append(input);
    }
    return inputs;
}

QString baseDisplayName(const QString& kind)
{
    const QString normalized = kind.toLower();
    if (normalized == QStringLiteral("head_pressure"))
        return QStringLiteral("水头渗压");
    if (normalized == QStringLiteral("velocity"))
        return QStringLiteral("渗流速度");
    if (normalized == QStringLiteral("displacement"))
        return QStringLiteral("位移");
    if (normalized == QStringLiteral("principal_stress"))
        return QStringLiteral("主应力");
    if (normalized == QStringLiteral("plastic_zone_stress"))
        return QStringLiteral("最大塑性应力");
    if (normalized == QStringLiteral("plastic_strain"))
        return QStringLiteral("塑性应变");
    if (normalized == QStringLiteral("principal_plastic_strain"))
        return QStringLiteral("主塑性应变");
    if (normalized == QStringLiteral("stress_level"))
        return QStringLiteral("应力水平");
    if (normalized == QStringLiteral("failure_zone"))
        return QStringLiteral("破坏区");
    if (normalized == QStringLiteral("vtu") || normalized == QStringLiteral("vtm"))
        return QStringLiteral("网格结果");
    return QStringLiteral("其他结果");
}

QString suffixDisplayName(const QString& suffix, bool strengthReduction)
{
    if (suffix.isEmpty())
        return QString();

    static const QRegularExpression methodExpression(
        QStringLiteral("^method(\\d+)$"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch methodMatch = methodExpression.match(suffix);
    if (methodMatch.hasMatch())
        return QStringLiteral("方法 %1").arg(methodMatch.captured(1));

    static const QRegularExpression czCbExpression(
        QStringLiteral("^cz(\\d+)cb(\\d+)$"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch czCbMatch = czCbExpression.match(suffix);
    if (czCbMatch.hasMatch())
    {
        const int capture = strengthReduction ? 2 : 1;
        const double factor = czCbMatch.captured(capture).toDouble() / 100.0;
        if (strengthReduction)
            return QStringLiteral("强度储备 %1").arg(factor, 0, 'f', 2);
        const QString factorName = factor > 1.000001 ? QStringLiteral("超载系数")
                                                     : QStringLiteral("荷载系数");
        return QStringLiteral("%1 %2").arg(factorName).arg(factor, 0, 'f', 2);
    }
    return QStringLiteral("派生工况");
}


struct TimeSequenceInfo
{
    bool valid = false;
    double start = 0.0;
    double increment = 0.0;
    QString unit = QStringLiteral("s");
};

struct WaterLevelCurve
{
    QVector<QPair<double, double>> samples;
};

QString displayNumber(double value)
{
    const double rounded = std::round(value);
    return std::abs(value - rounded) < 1.0e-9
               ? QString::number(static_cast<qint64>(rounded))
               : QString::number(value, 'g', 12);
}

WaterLevelCurve readWaterLevelCurve(const QDir& projectDir, const QDir& sourceDir,
                                    const QString& fileName)
{
    const QDir inputProject = generationProjectDir(projectDir, sourceDir);
    const QStringList inputDirectories = {
        inputProject.filePath(QString::fromUtf8(PublicConstants::kAnalysisInputDirectoryName)),
        inputProject.filePath(QString::fromUtf8(PublicConstants::kProjectInputDirectoryName)),
        inputProject.filePath(QString::fromLatin1(PublicConstants::kLegacyInputDirectoryName))};

    QFileInfo curveInfo;
    for (const QString& inputDirectory : inputDirectories)
    {
        if (findFileInfo(QDir(inputDirectory), fileName, &curveInfo))
            break;
    }
    if (!curveInfo.isFile())
        return {};

    QFile file(curveInfo.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};

    WaterLevelCurve curve;
    QTextStream in(&file);
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    while (!in.atEnd())
    {
        const QStringList values =
            in.readLine().trimmed().split(whitespace, Qt::SkipEmptyParts);
        if (values.size() < 2)
            continue;
        bool timeOk = false;
        bool levelOk = false;
        const double time = values.at(0).toDouble(&timeOk);
        const double level = values.at(1).toDouble(&levelOk);
        if (timeOk && levelOk && std::isfinite(time) && std::isfinite(level))
            curve.samples.push_back(qMakePair(time, level));
    }
    std::sort(curve.samples.begin(), curve.samples.end(),
              [](const auto& left, const auto& right) { return left.first < right.first; });
    return curve;
}

bool waterLevelAt(const WaterLevelCurve& curve, double time, double* level)
{
    if (!level || curve.samples.isEmpty() || !std::isfinite(time))
        return false;
    constexpr double tolerance = 1.0e-9;
    if (time < curve.samples.first().first - tolerance ||
        time > curve.samples.last().first + tolerance)
        return false;

    if (time <= curve.samples.first().first + tolerance)
    {
        *level = curve.samples.first().second;
        return true;
    }
    for (int i = 1; i < curve.samples.size(); ++i)
    {
        const auto& right = curve.samples.at(i);
        if (time > right.first + tolerance)
            continue;
        const auto& left = curve.samples.at(i - 1);
        const double duration = right.first - left.first;
        if (duration <= tolerance)
            *level = right.second;
        else
            *level = left.second + (right.second - left.second) *
                                      ((time - left.first) / duration);
        return std::isfinite(*level);
    }
    return false;
}

TimeSequenceInfo readTimeSequenceInfo(const QDir& sourceDir)
{
    QFileInfo keyInfo;
    if (!findFileInfo(sourceDir, QStringLiteral("IKEY.DAT"), &keyInfo) &&
        !findFileInfo(sourceDir, QStringLiteral("IKEY.TXT"), &keyInfo))
        return {};

    QFile file(keyInfo.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};

    QTextStream in(&file);
    while (!in.atEnd())
    {
        const QString header = in.readLine().simplified();
        if (!header.contains(QStringLiteral("TSTA"), Qt::CaseInsensitive) ||
            !header.contains(QStringLiteral("DT"), Qt::CaseInsensitive))
            continue;

        const QStringList names = header.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        int startIndex = -1;
        int incrementIndex = -1;
        for (int i = 0; i < names.size(); ++i)
        {
            const QString name = names.at(i).trimmed();
            if (name.compare(QStringLiteral("TSTA"), Qt::CaseInsensitive) == 0)
                startIndex = i;
            else if (name.compare(QStringLiteral("DT"), Qt::CaseInsensitive) == 0)
                incrementIndex = i;
        }
        if (startIndex < 0 || incrementIndex < 0)
            continue;

        while (!in.atEnd())
        {
            const QString valuesLine = in.readLine().simplified();
            if (valuesLine.isEmpty())
                continue;
            const QStringList values =
                valuesLine.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (values.size() <= qMax(startIndex, incrementIndex))
                break;

            bool startOk = false;
            bool incrementOk = false;
            const double start = values.at(startIndex).toDouble(&startOk);
            const double increment = values.at(incrementIndex).toDouble(&incrementOk);
            if (!startOk || !incrementOk || !std::isfinite(start) ||
                !std::isfinite(increment) || increment <= 0.0)
                break;

            TimeSequenceInfo info;
            info.valid = true;
            info.start = start;
            info.increment = increment;
            return info;
        }
    }
    return {};
}

QString sequenceFrameLabel(int step, const TimeSequenceInfo& timeInfo,
                           const WaterLevelCurve& upstream,
                           const WaterLevelCurve& downstream)
{
    if (step < 0)
        return QStringLiteral("当前状态");
    if (!timeInfo.valid)
        return QStringLiteral("计算时刻索引 %1").arg(step);

    const double value = timeInfo.start + timeInfo.increment * step;
    QString label = QStringLiteral("计算时刻 %1 %2").arg(displayNumber(value), timeInfo.unit);
    QStringList waterLevels;
    double level = 0.0;
    if (waterLevelAt(upstream, value, &level))
        waterLevels.push_back(QStringLiteral("上游水位 %1 m").arg(displayNumber(level)));
    if (waterLevelAt(downstream, value, &level))
        waterLevels.push_back(QStringLiteral("下游水位 %1 m").arg(displayNumber(level)));
    if (!waterLevels.isEmpty())
        label += QStringLiteral("（%1）").arg(waterLevels.join(QStringLiteral("，")));
    return label;
}

GeneratedFileInfo generatedFileInfo(const QString& fileName, bool strengthReduction)
{
    const QString base = QFileInfo(fileName).completeBaseName().toLower();
    struct KindAlias
    {
        const char* prefix;
        const char* canonicalKind;
    };
    static const KindAlias aliases[] = {
        {"principal_plastic_strain", "principal_plastic_strain"},
        {"plastic_strain", "plastic_strain"},
        {"principal_stress", "principal_stress"},
        {"plastic_zone_stress", "plastic_zone_stress"},
        {"head_pressure", "head_pressure"},
        {"stress_level", "stress_level"},
        {"failure_zone", "failure_zone"},
        {"displacement", "displacement"},
        {"velocity", "velocity"},
        {"tec_rap_pls", "principal_plastic_strain"},
        {"tec_rai_pls", "plastic_strain"},
        {"tec_rupt", "failure_zone"},
        {"tec_velo", "velocity"},
        {"tec_disp", "displacement"},
        {"tec_prs", "principal_stress"},
        {"tec_pls_stress", "plastic_zone_stress"},
        {"tec_cmm", "stress_level"},
        {"tec_sl", "stress_level"},
        {"tec_hp", "head_pressure"},
    };

    for (const KindAlias& alias : aliases)
    {
        const QString prefix = QString::fromLatin1(alias.prefix);
        if (base != prefix && !base.startsWith(prefix + QLatin1Char('_')))
            continue;

        QString suffix = base == prefix ? QString() : base.mid(prefix.size() + 1);
        const QString excavatedMarker = QStringLiteral("with_excavated");
        bool includesExcavated = false;
        if (suffix == excavatedMarker)
        {
            suffix.clear();
            includesExcavated = true;
        }
        else if (suffix.endsWith(QStringLiteral("_") + excavatedMarker))
        {
            suffix.chop(excavatedMarker.size() + 1);
            includesExcavated = true;
        }

        QString frameKey;
        int frameOrder = -1;
        static const QRegularExpression stepExpression(
            QStringLiteral("^step(\\d+)(?:_(.*))?$"),
            QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch stepMatch = stepExpression.match(suffix);
        if (stepMatch.hasMatch())
        {
            frameOrder = stepMatch.captured(1).toInt();
            frameKey = QStringLiteral("step:%1").arg(frameOrder);
            suffix = stepMatch.captured(2);
        }

        const QString kind = QString::fromLatin1(alias.canonicalKind);
        const QString condition = suffixDisplayName(suffix, strengthReduction);
        QString displayName = baseDisplayName(kind);

        GeneratedFileInfo info;
        info.kind = kind;
        info.frameKey = frameKey;
        info.frameOrder = frameOrder;

        // 强度折减属于同一计算阶段下的多个结果工况，不应该把“强度储备 1.00”
        // 重复塞进“结果文件”名称。静态强度折减结果借用第三层选择器承载折减系数，
        // UI 会把“结果时刻”动态改成“折减系数”。真正的时序结果仍保持原逻辑。
        if (strengthReduction && info.frameKey.isEmpty() && !condition.isEmpty())
        {
            static const QRegularExpression strengthConditionExpression(
                QStringLiteral("^强度储备\\s+([-+]?\\d+(?:\\.\\d+)?)$"));
            const QRegularExpressionMatch strengthMatch =
                strengthConditionExpression.match(condition);
            if (strengthMatch.hasMatch())
            {
                const double factor = strengthMatch.captured(1).toDouble();
                info.frameKey = QStringLiteral("condition:strength:%1")
                                    .arg(QString::number(factor, 'f', 6));
                info.frameLabel = QString::number(factor, 'f', 2);
                info.frameValue = factor;
                info.frameUnit = QStringLiteral("strength_reduction");
                info.frameOrder = qRound(factor * 10000.0);
            }
        }

        // 非强度折减派生工况仍沿用旧的“工况 - 结果类型”命名；
        // 强度折减已经被提到折减系数选择器后，结果文件只显示“位移/主应力/…” 。
        if (!condition.isEmpty() && info.frameKey.isEmpty())
            displayName = QStringLiteral("%1 - %2").arg(condition, displayName);
        if (includesExcavated)
            displayName += QStringLiteral("（含已开挖体）");

        info.displayName = displayName;
        return info;
    }

    GeneratedFileInfo info;
    info.displayName = QStringLiteral("其他结果");
    info.kind = base;
    return info;
}

bool manifestMissingOrStale(const QDir& projectDir, const QDir& sourceDir,
                            const QDir& preparedDir)
{
    const QFileInfo manifestInfo(preparedDir.filePath(QString::fromLatin1(kManifestName)));
    if (!manifestInfo.exists() || !manifestInfo.isFile())
        return true;

    QFile manifestFile(manifestInfo.absoluteFilePath());
    if (!manifestFile.open(QIODevice::ReadOnly | QIODevice::Text))
        return true;
    const QJsonDocument document = QJsonDocument::fromJson(manifestFile.readAll());
    if (!document.isObject() ||
        document.object().value(QStringLiteral("version")).toInt() != kManifestVersion)
        return true;

    const QJsonArray storedInputs = document.object().value(QStringLiteral("inputs")).toArray();
    const QJsonArray currentInputs = inputSnapshot(projectDir, sourceDir);
    if (QJsonDocument(storedInputs).toJson(QJsonDocument::Compact) !=
        QJsonDocument(currentInputs).toJson(QJsonDocument::Compact))
        return true;

    const QJsonArray files = document.object().value(QStringLiteral("files")).toArray();
    if (files.isEmpty())
        return true;
    for (const QJsonValue& value : files)
    {
        const QString fileName = value.toObject().value(QStringLiteral("fileName")).toString();
        if (fileName.isEmpty() ||
            !resultPackageExists(QFileInfo(preparedDir.filePath(fileName))))
            return true;
    }
    return false;
}

bool writeManifest(const QDir& projectDir, const QDir& sourceDir, const QDir& preparedDir,
                   const PostResultGenerator::Result& generated)
{
    const bool strengthReduction = usesStrengthReduction(sourceDir);
    const TimeSequenceInfo timeInfo = readTimeSequenceInfo(sourceDir);
    const WaterLevelCurve upstream =
        readWaterLevelCurve(projectDir, sourceDir, QStringLiteral("HWDROP_UP.DAT"));
    const WaterLevelCurve downstream =
        readWaterLevelCurve(projectDir, sourceDir, QStringLiteral("HWDROP_DW.DAT"));
    QJsonObject root;
    root.insert(QStringLiteral("version"), kManifestVersion);
    root.insert(QStringLiteral("sourceDir"),
                sourceRelativePath(projectDir, sourceDir.absolutePath()));
    root.insert(QStringLiteral("preparedAt"),
                QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    root.insert(QStringLiteral("inputs"), inputSnapshot(projectDir, sourceDir));

    QJsonArray files;
    for (const QString& generatedPath : generated.generatedFiles)
    {
        const QFileInfo info(generatedPath);
        if (info.dir().absolutePath().compare(preparedDir.absolutePath(), Qt::CaseInsensitive) != 0)
            continue;

        const QString suffix = info.suffix().toLower();
        if (suffix != QStringLiteral("tec") && suffix != QStringLiteral("vtu") &&
            suffix != QStringLiteral("vtm"))
            continue;

        const GeneratedFileInfo metadata = generatedFileInfo(info.fileName(), strengthReduction);
        QJsonObject object;
        object.insert(QStringLiteral("displayName"), metadata.displayName);
        object.insert(QStringLiteral("fileName"), info.fileName());
        object.insert(QStringLiteral("kind"), metadata.kind);
        object.insert(QStringLiteral("format"),
                      suffix == QStringLiteral("vtm")
                          ? QStringLiteral("vtm")
                          : (suffix == QStringLiteral("vtu")
                                 ? QStringLiteral("vtu")
                                 : QStringLiteral("tecplot")));
        if (!metadata.frameKey.isEmpty())
        {
            const bool conditionFrame =
                metadata.frameKey.startsWith(QStringLiteral("condition:"));
            const double frameValue = conditionFrame
                ? metadata.frameValue
                : (timeInfo.valid
                       ? timeInfo.start + timeInfo.increment * metadata.frameOrder
                       : static_cast<double>(metadata.frameOrder));
            object.insert(QStringLiteral("frameKey"), metadata.frameKey);
            object.insert(QStringLiteral("frameLabel"),
                          conditionFrame
                              ? metadata.frameLabel
                              : sequenceFrameLabel(metadata.frameOrder, timeInfo,
                                                   upstream, downstream));
            object.insert(QStringLiteral("frameValue"), frameValue);
            object.insert(QStringLiteral("frameUnit"),
                          conditionFrame
                              ? metadata.frameUnit
                              : (timeInfo.valid ? timeInfo.unit : QString()));
            object.insert(QStringLiteral("frameOrder"), metadata.frameOrder);
            if (!conditionFrame)
            {
                double waterLevel = 0.0;
                if (waterLevelAt(upstream, frameValue, &waterLevel))
                    object.insert(QStringLiteral("upstreamWaterLevel"), waterLevel);
                if (waterLevelAt(downstream, frameValue, &waterLevel))
                    object.insert(QStringLiteral("downstreamWaterLevel"), waterLevel);
            }
        }
        object.insert(QStringLiteral("size"), static_cast<qint64>(info.size()));
        object.insert(QStringLiteral("modified"),
                      info.lastModified().toUTC().toString(Qt::ISODate));
        files.append(object);
    }
    root.insert(QStringLiteral("files"), files);

    QJsonArray warnings;
    for (const QString& warning : generated.warnings)
        warnings.append(warning);
    root.insert(QStringLiteral("warnings"), warnings);

    QFile file(preparedDir.filePath(QString::fromLatin1(kManifestName)));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
        return false;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

void sortResultFiles(QVector<PostResultAutoPrepare::ResultFile>& files);

QVector<PostResultAutoPrepare::ResultFile> readManifestFiles(const QDir& preparedDir)
{
    QFile file(preparedDir.filePath(QString::fromLatin1(kManifestName)));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};

    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return {};

    // 结果拓扑格式升级时不能继续直接复用旧网格缓存。这里只读取很小的
    // manifest 版本号，不做 inputSnapshot/目录扫描，因此不会拖慢正常加载。
    if (document.object().value(QStringLiteral("version")).toInt() != kManifestVersion)
        return {};

    QVector<PostResultAutoPrepare::ResultFile> result;
    const QJsonArray files = document.object().value(QStringLiteral("files")).toArray();
    for (const QJsonValue& value : files)
    {
        const QJsonObject object = value.toObject();
        const QString fileName = object.value(QStringLiteral("fileName")).toString();
        const QFileInfo info(preparedDir.filePath(fileName));
        if (fileName.isEmpty() || !resultPackageExists(info))
            continue;

        PostResultAutoPrepare::ResultFile entry;
        entry.kind = object.value(QStringLiteral("kind")).toString();
        entry.displayName = object.value(QStringLiteral("displayName")).toString();
        if (entry.displayName.isEmpty())
            entry.displayName = baseDisplayName(entry.kind);
        entry.filePath = info.absoluteFilePath();
        entry.format = object.value(QStringLiteral("format"))
                           .toString(QStringLiteral("tecplot"));
        entry.frameKey = object.value(QStringLiteral("frameKey")).toString();
        entry.frameLabel = object.value(QStringLiteral("frameLabel")).toString();
        entry.frameValue = object.value(QStringLiteral("frameValue")).toDouble();
        entry.frameUnit = object.value(QStringLiteral("frameUnit")).toString();
        entry.frameOrder = object.value(QStringLiteral("frameOrder")).toInt(-1);
        result.push_back(entry);
    }
    sortResultFiles(result);
    return result;
}

QVector<PostResultAutoPrepare::ResultFile> fallbackSourceFiles(const QDir& projectDir,
                                                               const QDir& sourceDir,
                                                               bool includeVtu)
{
    QVector<PostResultAutoPrepare::ResultFile> result;
    const bool strengthReduction = usesStrengthReduction(sourceDir);
    const TimeSequenceInfo timeInfo = readTimeSequenceInfo(sourceDir);
    const WaterLevelCurve upstream =
        readWaterLevelCurve(projectDir, sourceDir, QStringLiteral("HWDROP_UP.DAT"));
    const WaterLevelCurve downstream =
        readWaterLevelCurve(projectDir, sourceDir, QStringLiteral("HWDROP_DW.DAT"));
    const QStringList names = {QStringLiteral("TEC_HP.DAT"), QStringLiteral("TEC_VELO.DAT"),
                               QStringLiteral("TEC_DISP.DAT"), QStringLiteral("TEC_PRS.DAT"),
                               QStringLiteral("TEC_RAI_PLS.DAT"),
                               QStringLiteral("TEC_RAP_PLS.DAT"),
                               QStringLiteral("TEC_SL.DAT"), QStringLiteral("TEC_CMM.DAT"),
                               QStringLiteral("TEC_RUPT.DAT"), QStringLiteral("*.tec")};
    QSet<QString> seenPaths;
    for (const QString& pattern : names)
    {
        const bool wildcard = pattern.contains(QLatin1Char('*'));
        const QStringList matched = wildcard
                                        ? sourceDir.entryList({pattern}, QDir::Files, QDir::Name)
                                        : (QFileInfo::exists(sourceDir.filePath(pattern))
                                               ? QStringList{pattern} : QStringList{});
        for (const QString& fileName : matched)
        {
            const QFileInfo info(sourceDir.filePath(fileName));
            const QString pathKey = info.absoluteFilePath().toLower();
            if (seenPaths.contains(pathKey))
                continue;
            seenPaths.insert(pathKey);

            const GeneratedFileInfo metadata = generatedFileInfo(fileName, strengthReduction);
            PostResultAutoPrepare::ResultFile entry;
            entry.displayName = metadata.displayName;
            entry.filePath = info.absoluteFilePath();
            entry.kind = metadata.kind;
            entry.format = QStringLiteral("tecplot");
            entry.frameKey = metadata.frameKey;
            entry.frameOrder = metadata.frameOrder;
            if (!entry.frameKey.isEmpty())
            {
                if (entry.frameKey.startsWith(QStringLiteral("condition:")))
                {
                    entry.frameLabel = metadata.frameLabel;
                    entry.frameValue = metadata.frameValue;
                    entry.frameUnit = metadata.frameUnit;
                }
                else if (entry.frameOrder >= 0)
                {
                    entry.frameLabel = sequenceFrameLabel(entry.frameOrder, timeInfo,
                                                          upstream, downstream);
                    if (timeInfo.valid)
                    {
                        entry.frameValue = timeInfo.start + timeInfo.increment * entry.frameOrder;
                        entry.frameUnit = timeInfo.unit;
                    }
                }
            }
            result.push_back(entry);
        }
    }

    if (includeVtu)
    {
        const QStringList files =
            sourceDir.entryList({QStringLiteral("*.vtu"), QStringLiteral("*.vtm")},
                                QDir::Files, QDir::Name);
        for (int i = 0; i < files.size(); ++i)
        {
            PostResultAutoPrepare::ResultFile entry;
            entry.displayName = files.size() == 1 ? QStringLiteral("网格结果")
                                                   : QStringLiteral("网格结果 %1").arg(i + 1);
            entry.filePath = QFileInfo(sourceDir.filePath(files.at(i))).absoluteFilePath();
            const QString format = QFileInfo(files.at(i)).suffix().toLower();
            entry.kind = format;
            entry.format = format;
            result.push_back(entry);
        }
    }
    sortResultFiles(result);
    return result;
}

int resultTypeOrder(const QString& displayName)
{
    const QStringList orderedTypes = {
        QStringLiteral("水头渗压"), QStringLiteral("渗流速度"),
        QStringLiteral("位移"), QStringLiteral("主应力"),
        QStringLiteral("最大塑性应力"), QStringLiteral("塑性应变"), QStringLiteral("主塑性应变"),
        QStringLiteral("应力水平"), QStringLiteral("破坏区"),
        QStringLiteral("网格结果"), QStringLiteral("其他结果")};
    for (int index = 0; index < orderedTypes.size(); ++index)
    {
        if (displayName.contains(orderedTypes.at(index)))
            return index;
    }
    return orderedTypes.size();
}

struct ResultSortKey
{
    int conditionGroup = 0;
    double conditionValue = 0.0;
    int typeOrder = 0;
    QString text;
};

ResultSortKey resultSortKey(const QString& displayName)
{
    ResultSortKey key;
    key.typeOrder = resultTypeOrder(displayName);
    key.text = displayName;

    static const QRegularExpression factorExpression(
        QStringLiteral("^(强度储备|荷载系数|超载系数)\\s+([-+]?\\d+(?:\\.\\d+)?)\\s+-\\s+"));
    const QRegularExpressionMatch factorMatch = factorExpression.match(displayName);
    if (factorMatch.hasMatch())
    {
        const QString kind = factorMatch.captured(1);
        key.conditionGroup = kind == QStringLiteral("强度储备") ? 1 : 2;
        key.conditionValue = factorMatch.captured(2).toDouble();
        return key;
    }

    static const QRegularExpression methodExpression(
        QStringLiteral("^方法\\s+(\\d+)\\s+-\\s+"));
    const QRegularExpressionMatch methodMatch = methodExpression.match(displayName);
    if (methodMatch.hasMatch())
    {
        key.conditionGroup = 3;
        key.conditionValue = methodMatch.captured(1).toDouble();
        return key;
    }

    if (displayName.startsWith(QStringLiteral("派生工况 - ")))
        key.conditionGroup = 4;
    return key;
}

void sortResultFiles(QVector<PostResultAutoPrepare::ResultFile>& files)
{
    std::stable_sort(files.begin(), files.end(), [](const auto& left, const auto& right)
    {
        const bool leftSequence = left.frameOrder >= 0;
        const bool rightSequence = right.frameOrder >= 0;
        if (leftSequence != rightSequence)
            return !leftSequence;
        if (leftSequence && left.frameOrder != right.frameOrder)
            return left.frameOrder < right.frameOrder;

        const ResultSortKey leftKey = resultSortKey(left.displayName);
        const ResultSortKey rightKey = resultSortKey(right.displayName);
        if (leftKey.conditionGroup != rightKey.conditionGroup)
            return leftKey.conditionGroup < rightKey.conditionGroup;
        if (std::abs(leftKey.conditionValue - rightKey.conditionValue) > 1.0e-12)
            return leftKey.conditionValue < rightKey.conditionValue;
        if (leftKey.typeOrder != rightKey.typeOrder)
            return leftKey.typeOrder < rightKey.typeOrder;
        return QString::localeAwareCompare(leftKey.text, rightKey.text) < 0;
    });
}
} // namespace

namespace PostResultAutoPrepare
{
QStringList defaultResultDirectories()
{
    return {};
}

QStringList discoverResultDirectories(const QString& projectDir)
{
    const auto native = PostNativeResultReader::resultDirectories(projectDir);
    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    if (!project.exists())
        return {};

    QStringList result;
    QSet<QString> seen;
    for (const QString& nativePath : native)
        appendUnique(result, seen, project.relativeFilePath(nativePath));
    QStringList searchRoots = analysisWorkspaceDirectories(project);
    if (searchRoots.isEmpty())
        searchRoots.push_back(project.absolutePath());

    for (const QString& searchRoot : searchRoots)
    {
        const QDir root(searchRoot);
        if (!isPreparedResultPath(project, root.absolutePath()) &&
            hasMeshFile(root.absolutePath()) && hasSupportedFieldData(root))
            appendUnique(result, seen, project.relativeFilePath(root.absolutePath()));

        // A general recursive scan used to enter every evaluation case under
        // optimization/runs. For hundreds of evaluations this froze the UI just
        // by selecting a cloud node. Optimization results are indexed separately
        // by the current run of each scheme, not by recursive directory search.
        QStringList pending{root.absolutePath()};
        const QString optimizationRoot = QDir(project.filePath(QStringLiteral("optimization")))
                                             .absolutePath();
        while (!pending.isEmpty())
        {
            const QDir parent(pending.takeLast());
            for (const QFileInfo& entry : parent.entryInfoList(
                     QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name))
            {
                const QString absolutePath = entry.absoluteFilePath();
                // Archive contains previous-run VTK/time fields. It is kept
                // for recovery, not indexed as a current result source.
                if (entry.fileName() == QLatin1String(".tmsr-run-history") ||
                    absolutePath == optimizationRoot ||
                    absolutePath.startsWith(optimizationRoot + QLatin1Char('/'),
                                            Qt::CaseInsensitive) ||
                    isPreparedResultPath(project, absolutePath))
                    continue;
                const QDir source(absolutePath);
                if (QFileInfo(source.filePath(QStringLiteral("corrosion_result.json"))).isFile() ||
                    (hasMeshFile(absolutePath) && hasSupportedFieldData(source)))
                    appendUnique(result, seen, project.relativeFilePath(absolutePath));
                pending.append(absolutePath);
            }
        }
    }

    const QDir corrosionRoot(project.filePath(QStringLiteral("corrosion")));
    if (corrosionRoot.exists())
    {
        for (const QFileInfo& entry : corrosionRoot.entryInfoList(
                 QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name))
        {
            const QDir cDir(entry.absoluteFilePath());
            if (QFileInfo(cDir.filePath(QStringLiteral("corrosion_result.json"))).isFile() ||
                !QDir(cDir.filePath(QStringLiteral("VTK"))).entryList({QStringLiteral("*.vtu")}, QDir::Files).isEmpty())
            {
                appendUnique(result, seen, project.relativeFilePath(cDir.absolutePath()));
            }
        }
    }

    std::sort(result.begin(), result.end(), [](const QString& left, const QString& right)
    {
        return left.compare(right, Qt::CaseInsensitive) < 0;
    });
    return result;
}

QString firstResultDirectory(const QString& projectDir)
{
    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    if (!project.exists())
        return projectDir;
    if (hasMeshFile(project.absolutePath()) && hasSupportedFieldData(project))
        return project.absolutePath();

    const QStringList directories = discoverResultDirectories(project.absolutePath());
    return directories.isEmpty() ? project.absolutePath() : project.filePath(directories.first());
}

QString damStageDisplayName(const QString& relativePath, const QString& leafName)
{
    const QString relative = relativePath.toUpper();
    const QString leaf = leafName.toUpper();

    // CPU_AUTOPACK writes each fill layer as CASE<case>PACK<cycle><layer>.
    // The cycle number occupies two characters and the remaining suffix is
    // the actual mesh layer number.
    static const QRegularExpression packLayerExpression(
        QStringLiteral("^CASE\\d+PACK(\\d{2})(\\d+)$"));
    QRegularExpressionMatch match = packLayerExpression.match(leaf);
    if (match.hasMatch())
    {
        const int cycle = match.captured(1).toInt();
        const int layer = match.captured(2).toInt();
        return cycle > 1
                   ? QStringLiteral("第 %1 轮 - 第 %2 层填筑").arg(cycle).arg(layer)
                   : QStringLiteral("第 %1 层填筑").arg(layer);
    }

    static const QRegularExpression packCycleExpression(
        QStringLiteral("^CASE\\d+PACK(\\d+)$"));
    match = packCycleExpression.match(leaf);
    if (match.hasMatch())
        return QStringLiteral("第 %1 阶段填筑").arg(match.captured(1).toInt());

    static const QRegularExpression fillExpression(
        QStringLiteral("^CASE\\d+FILL(\\d+)$"));
    match = fillExpression.match(leaf);
    if (match.hasMatch())
        return QStringLiteral("第 %1 级蓄水").arg(match.captured(1).toInt());

    static const QRegularExpression packCreepExpression(
        QStringLiteral("^CASE\\d+PLIU(\\d+)$"));
    match = packCreepExpression.match(leaf);
    if (match.hasMatch())
        return QStringLiteral("第 %1 阶段填筑流变").arg(match.captured(1).toInt());

    static const QRegularExpression fillCreepExpression(
        QStringLiteral("^CASE\\d+FLIU(\\d+)$"));
    match = fillCreepExpression.match(leaf);
    if (match.hasMatch())
        return QStringLiteral("第 %1 阶段蓄水流变").arg(match.captured(1).toInt());

    static const QRegularExpression dropExpression(
        QStringLiteral("^CASE\\d+DROP(\\d+)$"));
    match = dropExpression.match(leaf);
    if (match.hasMatch())
        return QStringLiteral("第 %1 级降水").arg(match.captured(1).toInt());

    static const QRegularExpression iceExpression(
        QStringLiteral("^CASE\\d+DICE(\\d+)$"));
    match = iceExpression.match(leaf);
    if (match.hasMatch())
        return QStringLiteral("第 %1 阶段冻融结冰").arg(match.captured(1).toInt());

    if (leaf == QStringLiteral("DISK00"))
        return QStringLiteral("坝基自重状态");
    if (leaf == QStringLiteral("DISK01"))
        return QStringLiteral("坝体自重状态");
    if (leaf.contains(QStringLiteral("WETT")))
        return QStringLiteral("湿化变形");

    static const QRegularExpression caseSubStageExpression(
        QStringLiteral("(?:^|/)CASE(\\d+)/(CZ|ZH|CB|MODE|WAVE|SETT)$"));
    match = caseSubStageExpression.match(relative);
    if (match.hasMatch())
    {
        const QString code = match.captured(2);
        QString stage;
        if (code == QStringLiteral("CZ"))
            stage = QStringLiteral("超载分析");
        else if (code == QStringLiteral("ZH"))
            stage = QStringLiteral("综合分析");
        else if (code == QStringLiteral("CB"))
            stage = QStringLiteral("强度储备分析");
        else if (code == QStringLiteral("MODE"))
            stage = QStringLiteral("模态分析");
        else if (code == QStringLiteral("WAVE"))
            stage = QStringLiteral("动力响应");
        else if (code == QStringLiteral("SETT"))
            stage = QStringLiteral("地震永久变形");
        return stage;
    }

    if (relative.contains(QStringLiteral("PACK")))
        return QStringLiteral("填筑过程");
    if (relative.contains(QStringLiteral("FILL")))
        return QStringLiteral("蓄水过程");
    if (relative.contains(QStringLiteral("PLIU")))
        return QStringLiteral("填筑流变");
    if (relative.contains(QStringLiteral("FLIU")))
        return QStringLiteral("蓄水流变");
    if (relative.contains(QStringLiteral("DROP")))
        return QStringLiteral("降水过程");
    if (relative.contains(QStringLiteral("DICE")))
        return QStringLiteral("冻融结冰");
    return QString();
}

QString seepageStageDisplayName(const QString& relativePath, const QString& leafName)
{
    const QString relative = relativePath.toUpper();
    const QString leaf = leafName.toUpper();

    if (leaf == QStringLiteral("SEEPFREE") || relative.endsWith(QStringLiteral("/SEEPFREE")))
        return QStringLiteral("天然渗流场");

    static const QRegularExpression steadyExpression(
        QStringLiteral("^SEEPCASE\\d+$"));
    if (steadyExpression.match(leaf).hasMatch())
        return QStringLiteral("稳态渗流");

    static const QRegularExpression transientExpression(
        QStringLiteral("^SEEPDYNA\\d+$"));
    if (transientExpression.match(leaf).hasMatch())
        return QStringLiteral("非稳态渗流");

    if (relative.contains(QStringLiteral("SEEPDYNA")))
        return QStringLiteral("非稳态渗流");
    if (relative.contains(QStringLiteral("SEEPCASE")))
        return QStringLiteral("稳态渗流");
    return QString();
}

QString caveStageDisplayName(const QString& relativePath, const QString& leafName)
{
    const QString relative = relativePath.toUpper();
    const QString leaf = leafName.toUpper();

    if (leaf == QStringLiteral("GEOSTR") || relative.endsWith(QStringLiteral("/GEOSTR")))
        return QStringLiteral("地应力回归结果");

    // 洞室求解器实际输出目录形如：
    //   CASE01EXCA/E01、CASE01JACA/J01、CASE01EALL、CASE01JALL。
    // CASE 后的编号是计算 CASE 编号，不是开挖级次；真正的开挖级次来自 E01/J01。
    static const QRegularExpression eallExpression(QStringLiteral("^CASE\\d+EALL$"));
    if (leaf == QStringLiteral("EALL") || eallExpression.match(leaf).hasMatch())
        return QStringLiteral("开挖完成状态");

    static const QRegularExpression jallExpression(QStringLiteral("^CASE\\d+JALL$"));
    if (leaf == QStringLiteral("JALL") || jallExpression.match(leaf).hasMatch())
        return QStringLiteral("开挖与支护完成状态");

    static const QRegularExpression lineExpression(QStringLiteral("^CASE\\d+LINE$"));
    if (leaf == QStringLiteral("LINE") || lineExpression.match(leaf).hasMatch() ||
        relative.endsWith(QStringLiteral("/LINE")))
        return QStringLiteral("衬砌计算");

    static const QRegularExpression excavationExpression(QStringLiteral("^E(\\d+)$"));
    QRegularExpressionMatch match = excavationExpression.match(leaf);
    if (match.hasMatch())
    {
        static const QRegularExpression excavationPathExpression(
            QStringLiteral("(?:^|/)CASE\\d+EXCA/E\\d+$"));
        if (excavationPathExpression.match(relative).hasMatch() ||
            relative.contains(QStringLiteral("/EXCA/")))
            return QStringLiteral("第 %1 级开挖").arg(match.captured(1).toInt());
    }

    static const QRegularExpression supportExpression(QStringLiteral("^J(\\d+)$"));
    match = supportExpression.match(leaf);
    if (match.hasMatch())
    {
        static const QRegularExpression supportPathExpression(
            QStringLiteral("(?:^|/)CASE\\d+JACA/J\\d+$"));
        if (supportPathExpression.match(relative).hasMatch() ||
            relative.contains(QStringLiteral("/JACA/")))
            return QStringLiteral("第 %1 级开挖与支护").arg(match.captured(1).toInt());
    }

    static const QRegularExpression excaRootExpression(QStringLiteral("^CASE\\d+EXCA$"));
    if (leaf == QStringLiteral("EXCA") || excaRootExpression.match(leaf).hasMatch())
        return QStringLiteral("分级开挖");

    static const QRegularExpression jacaRootExpression(QStringLiteral("^CASE\\d+JACA$"));
    if (leaf == QStringLiteral("JACA") || jacaRootExpression.match(leaf).hasMatch())
        return QStringLiteral("分级开挖与支护");

    // CASE01 是洞室开挖计算的结果根目录，不把 01 解释为第 1 级开挖/工况 1。
    static const QRegularExpression caveCaseExpression(QStringLiteral("^CASE\\d+$"));
    if (caveCaseExpression.match(leaf).hasMatch())
        return QStringLiteral("开挖结果");

    return QString();
}

QString slopeStageDisplayName(const QString& relativePath, const QString& leafName)
{
    const QString relative = relativePath.toUpper();
    const QString leaf = leafName.toUpper();

    static const QRegularExpression dynamicExpression(
        QStringLiteral("(?:^|/)CASE(\\d+)/(MODE|WAVE)$"));
    QRegularExpressionMatch match = dynamicExpression.match(relative);
    if (match.hasMatch())
    {
        const QString stage = match.captured(2) == QStringLiteral("MODE")
                                  ? QStringLiteral("模态分析")
                                  : QStringLiteral("动力响应");
        return stage;
    }

    static const QRegularExpression caseExpression(QStringLiteral("^CASE(\\d+)$"));
    match = caseExpression.match(leaf);
    if (match.hasMatch())
        return QStringLiteral("稳定性计算");
    return QString();
}

QString blockStageDisplayName(const QString& relativePath, const QString& leafName)
{
    const QString relative = relativePath.toUpper();
    const QString leaf = leafName.toUpper();
    static const QRegularExpression caseExpression(QStringLiteral("^CASE(\\d+)$"));
    const QRegularExpressionMatch match = caseExpression.match(leaf);
    if (relative.contains(QStringLiteral("SLIDERCASE")) && match.hasMatch())
        return QStringLiteral("滑块稳定计算");
    if (leaf == QStringLiteral("SLIDERCASE") || relative.endsWith(QStringLiteral("/SLIDERCASE")))
        return QStringLiteral("块体稳定计算");
    return QString();
}

QString genericCaseStageDisplayName(const QString& relativePath, const QString& leafName)
{
    const QString relative = relativePath.toUpper();
    const QString leaf = leafName.toUpper();
    static const QRegularExpression subStageExpression(
        QStringLiteral("(?:^|/)CASE(\\d+)/(CZ|ZH|CB|MODE|WAVE|SETT)$"));
    QRegularExpressionMatch match = subStageExpression.match(relative);
    if (match.hasMatch())
    {
        const QString code = match.captured(2);
        QString stage;
        if (code == QStringLiteral("CZ"))
            stage = QStringLiteral("超载分析");
        else if (code == QStringLiteral("ZH"))
            stage = QStringLiteral("综合分析");
        else if (code == QStringLiteral("CB"))
            stage = QStringLiteral("强度储备分析");
        else if (code == QStringLiteral("MODE"))
            stage = QStringLiteral("模态分析");
        else if (code == QStringLiteral("WAVE"))
            stage = QStringLiteral("动力响应");
        else
            stage = QStringLiteral("地震永久变形");
        return stage;
    }

    static const QRegularExpression caseExpression(QStringLiteral("^CASE(\\d+)$"));
    match = caseExpression.match(leaf);
    if (match.hasMatch())
        return QStringLiteral("结构计算");
    return QString();
}

QString resultGroupDisplayName(const QString& projectDir, const QString& sourceDir)
{
    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    const QDir source(QDir::fromNativeSeparators(sourceDir.trimmed()));
    const QString relative = sourceRelativePath(project, source.absolutePath()).toUpper();
    const QString leaf = QFileInfo(source.absolutePath()).fileName().toUpper();
    const AnalysisIdentity identity = analysisIdentityForSource(project, source);
    const QString kind = identity.kind.trimmed();

    const QString sourcePath = QDir::fromNativeSeparators(source.absolutePath());
    const QString workspacePath = identity.workspacePath.isEmpty()
                                      ? QString()
                                      : QDir::fromNativeSeparators(
                                            QDir(identity.workspacePath).absolutePath());
    const bool workspaceRoot = !workspacePath.isEmpty() &&
                               sourcePath.compare(workspacePath, Qt::CaseInsensitive) == 0;

    QString stage;
    if (kind == QStringLiteral("SeepageAnalysis") ||
        relative.contains(QStringLiteral("SEEP")) ||
        hasFilePrefix(source, QStringLiteral("INVELO")))
    {
        stage = seepageStageDisplayName(relative, leaf);
        if (!stage.isEmpty())
            return stage;
        if (workspaceRoot)
            return QStringLiteral("渗流计算结果");
    }

    if (kind == QStringLiteral("CaveExcavationAnalysis") ||
        kind == QStringLiteral("GeoStressRegressionAnalysis") ||
        relative.contains(QStringLiteral("GEOSTR")) ||
        relative.contains(QStringLiteral("/EXCA")) ||
        relative.contains(QStringLiteral("/JACA")) ||
        relative.contains(QStringLiteral("EXCA/")) ||
        relative.contains(QStringLiteral("JACA/")) ||
        QRegularExpression(QStringLiteral("^CASE\\d+(?:EALL|JALL|EXCA|JACA|LINE)$")).match(leaf).hasMatch() ||
        leaf == QStringLiteral("EALL") || leaf == QStringLiteral("JALL") ||
        leaf == QStringLiteral("LINE"))
    {
        stage = caveStageDisplayName(relative, leaf);
        if (!stage.isEmpty())
            return stage;
        if (workspaceRoot)
            return kind == QStringLiteral("GeoStressRegressionAnalysis")
                       ? QStringLiteral("地应力回归结果")
                       : QStringLiteral("洞室计算汇总");
    }

    if (kind == QStringLiteral("SlopeStabilityAnalysis"))
    {
        stage = slopeStageDisplayName(relative, leaf);
        if (!stage.isEmpty())
            return stage;
        if (workspaceRoot)
            return QStringLiteral("稳定性计算");
    }

    if (kind == QStringLiteral("CaveBlockStabilityAnalysis") ||
        relative.contains(QStringLiteral("SLIDERCASE")))
    {
        stage = blockStageDisplayName(relative, leaf);
        if (!stage.isEmpty())
            return stage;
        if (workspaceRoot)
            return QStringLiteral("块体稳定计算");
    }

    const bool damPath = relative.contains(QStringLiteral("PACK")) ||
                         relative.contains(QStringLiteral("FILL")) ||
                         relative.contains(QStringLiteral("PLIU")) ||
                         relative.contains(QStringLiteral("FLIU")) ||
                         relative.contains(QStringLiteral("WETT")) ||
                         relative.contains(QStringLiteral("DROP")) ||
                         relative.contains(QStringLiteral("DICE")) ||
                         leaf == QStringLiteral("DISK00") ||
                         leaf == QStringLiteral("DISK01");
    if (kind == QStringLiteral("DamAnalysis") || damPath)
    {
        stage = damStageDisplayName(relative, leaf);
        if (!stage.isEmpty())
            return stage;
        if (workspaceRoot)
            return QStringLiteral("完工状态");
    }

    stage = genericCaseStageDisplayName(relative, leaf);
    if (!stage.isEmpty())
        return stage;

    if (workspaceRoot)
    {
        if (!identity.analysisType.isEmpty())
            return QStringLiteral("%1结果").arg(identity.analysisType);
        return QStringLiteral("计算结果");
    }

    if (hasFile(source, QStringLiteral("IIDISP.TXT")) ||
        hasFilePrefix(source, QStringLiteral("MODPRI")) ||
        hasFilePrefix(source, QStringLiteral("NODCMM")) ||
        hasFilePrefix(source, QStringLiteral("IIICMM")))
        return QStringLiteral("结构计算");
    return QStringLiteral("计算结果");
}

namespace
{
struct CaseRegionDisplayMeta
{
    QString name;
    QString type;         // "fluid" / "solid" / ""
    QString displayLabel; // e.g. "流体区 1（氟锂铍盐 (FLiBe)）"
};

QJsonObject readSmallJsonObject(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4LL * 1024 * 1024)
        return {};
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    return (err.error == QJsonParseError::NoError && doc.isObject()) ? doc.object() : QJsonObject{};
}

QVector<QPair<QString, QString>> parseCaseRegions(const QString& caseDir)
{
    QVector<QPair<QString, QString>> regions;
    QSet<QString> seen;
    auto addRegion = [&](const QString& rawName, const QString& rawType) {
        QString name = rawName.trimmed();
        QString type = rawType.trimmed().toLower();
        if (name.startsWith(QLatin1Char('"')) && name.endsWith(QLatin1Char('"')) && name.size() >= 2)
            name = name.mid(1, name.size() - 2);
        else if (name.startsWith(QLatin1Char('\'')) && name.endsWith(QLatin1Char('\'')) && name.size() >= 2)
            name = name.mid(1, name.size() - 2);
        if (name.isEmpty() || seen.contains(name))
            return;
        if (type != QLatin1String("fluid") && type != QLatin1String("solid"))
            type.clear();
        seen.insert(name);
        regions.push_back({name, type});
    };

    const QDir dir(caseDir);
    QFile yaml(dir.filePath(QStringLiteral("case.yaml")));
    if (yaml.open(QIODevice::ReadOnly) && yaml.size() <= 8LL * 1024 * 1024)
    {
        const QString text = QString::fromUtf8(yaml.readAll());
        const QStringList lines = text.split(QLatin1Char('\n'));
        static const QRegularExpression inlineItemRe(
            QStringLiteral(R"(\{[^}]*\bname\s*:\s*([^,}\s]+)[^}]*\btype\s*:\s*([^,}\s]+))"));
        static const QRegularExpression inlineItemRevRe(
            QStringLiteral(R"(\{[^}]*\btype\s*:\s*([^,}\s]+)[^}]*\bname\s*:\s*([^,}\s]+))"));

        bool inRegions = false;
        QString pendingName;
        QString pendingType;
        auto flushPending = [&]() {
            if (!pendingName.isEmpty())
                addRegion(pendingName, pendingType);
            pendingName.clear();
            pendingType.clear();
        };

        for (const QString& rawLine : lines)
        {
            const QString line = rawLine.trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
                continue;
            const bool topLevel = !rawLine.isEmpty() && !rawLine.at(0).isSpace() && rawLine.at(0) != QLatin1Char('-');
            if (topLevel)
            {
                if (inRegions)
                {
                    flushPending();
                    inRegions = false;
                }
                if (line.startsWith(QStringLiteral("regions:")))
                {
                    const QString rest = line.mid(8).trimmed();
                    if (rest.startsWith(QLatin1Char('[')))
                    {
                        auto it = inlineItemRe.globalMatch(rest);
                        while (it.hasNext())
                        {
                            const auto m = it.next();
                            addRegion(m.captured(1), m.captured(2));
                        }
                        auto itRev = inlineItemRevRe.globalMatch(rest);
                        while (itRev.hasNext())
                        {
                            const auto m = itRev.next();
                            addRegion(m.captured(2), m.captured(1));
                        }
                    }
                    else
                    {
                        inRegions = true;
                    }
                }
                continue;
            }
            if (!inRegions)
                continue;
            if (line.startsWith(QStringLiteral("- ")))
            {
                flushPending();
                const QString item = line.mid(2).trimmed();
                if (item.startsWith(QStringLiteral("name:")))
                    pendingName = item.mid(5).trimmed();
                else if (item.startsWith(QStringLiteral("type:")))
                    pendingType = item.mid(5).trimmed();
            }
            else if (line.startsWith(QStringLiteral("name:")))
            {
                pendingName = line.mid(5).trimmed();
            }
            else if (line.startsWith(QStringLiteral("type:")))
            {
                pendingType = line.mid(5).trimmed();
            }
        }
        flushPending();
    }

    if (regions.isEmpty())
    {
        QFile props(dir.filePath(QStringLiteral("setup/regionProperties")));
        if (props.open(QIODevice::ReadOnly) && props.size() <= 1024 * 1024)
        {
            QString text = QString::fromUtf8(props.readAll());
            text.remove(QRegularExpression(QStringLiteral(R"(/\*.*?\*/|//[^\n]*)"),
                                           QRegularExpression::DotMatchesEverythingOption));
            for (const QString& kind : {QStringLiteral("fluid"), QStringLiteral("solid")})
            {
                const QRegularExpression re(QStringLiteral(R"(\b%1\s*\(([^)]*)\))").arg(kind));
                const auto match = re.match(text);
                if (!match.hasMatch())
                    continue;
                for (const QString& token : match.captured(1).split(
                         QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts))
                    addRegion(token, kind);
            }
        }
    }
    return regions;
}

QHash<QString, CaseRegionDisplayMeta> loadCaseRegionDisplayMeta(const QString& caseDir,
                                                                QStringList* orderedRegionNames)
{
    QHash<QString, CaseRegionDisplayMeta> result;
    const QDir dir(caseDir);
    const QJsonObject gui = readSmallJsonObject(dir.filePath(QStringLiteral("thorswan_gui.json")));
    const QJsonObject materialRefs = gui.value(QStringLiteral("materialReferences")).toObject();
    const QJsonObject customAliases =
        readSmallJsonObject(dir.filePath(QStringLiteral("region-display-names.json")));

    const QVector<QPair<QString, QString>> parsed = parseCaseRegions(caseDir);
    int fluidIndex = 0;
    int solidIndex = 0;
    for (const auto& pair : parsed)
    {
        const QString& name = pair.first;
        const QString& type = pair.second;
        if (orderedRegionNames)
            orderedRegionNames->push_back(name);

        CaseRegionDisplayMeta meta;
        meta.name = name;
        meta.type = type;

        const QString custom = customAliases.value(name).toString().trimmed();
        const QString material = materialRefs.value(name).toString().trimmed();
        QString baseLabel = custom;
        if (baseLabel.isEmpty())
        {
            if (type == QLatin1String("fluid"))
                baseLabel = QStringLiteral("流体区 %1").arg(++fluidIndex);
            else if (type == QLatin1String("solid"))
                baseLabel = QStringLiteral("固体区 %1").arg(++solidIndex);
            else
                baseLabel = name;
        }
        else if (type == QLatin1String("fluid"))
        {
            ++fluidIndex;
        }
        else if (type == QLatin1String("solid"))
        {
            ++solidIndex;
        }

        if (!material.isEmpty() && !baseLabel.contains(material, Qt::CaseInsensitive))
            meta.displayLabel = QStringLiteral("%1（%2）").arg(baseLabel, material);
        else
            meta.displayLabel = baseLabel;

        result.insert(name, meta);
    }
    return result;
}
} // namespace

QVector<ResultGroup> resultGroups(const QString& projectDir, bool includeOptimizationEvaluations)
{
    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    if (!project.exists())
        return {};

    // 短周期（2s）结果索引缓存：快速在后处理节点间切换时不重复遍历整个工程目录和解析 case.yaml。
    struct GroupCacheEntry
    {
        QString key;
        QVector<ResultGroup> groups;
        qint64 timestampMs = 0;
    };
    static QMutex s_groupCacheMutex;
    static GroupCacheEntry s_groupCache;
    const QString cacheKey = project.absolutePath().toLower() +
                             (includeOptimizationEvaluations ? QStringLiteral("|opt") : QStringLiteral("|base"));
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    {
        QMutexLocker lock(&s_groupCacheMutex);
        if (s_groupCache.key == cacheKey && (nowMs - s_groupCache.timestampMs) < 2000)
            return s_groupCache.groups;
    }

    QElapsedTimer scanTimer;
    scanTimer.start();

    QStringList sources;
    if (hasMeshFile(project.absolutePath()) && hasSupportedFieldData(project))
        sources.push_back(project.absolutePath());
    for (const QString& relativePath : discoverResultDirectories(project.absolutePath()))
        sources.push_back(project.filePath(relativePath));

    QVector<ResultGroup> groups;
    QHash<QString, int> displayCounts;
    QSet<QString> seenPaths;
    for (const QString& sourcePath : sources)
    {
        const QString absolutePath = QDir(sourcePath).absolutePath();
        const QString pathKey = absolutePath.toLower();
        if (seenPaths.contains(pathKey))
            continue;
        seenPaths.insert(pathKey);

        const QString stageName =
            resultGroupDisplayName(project.absolutePath(), absolutePath);
        QString displayName = stageName;
        const AnalysisIdentity identity = analysisIdentityForSource(project, QDir(absolutePath));
        if (!identity.name.isEmpty())
            displayName = QStringLiteral("%1 - %2").arg(identity.name, stageName);
        const int count = displayCounts.value(displayName) + 1;
        displayCounts.insert(displayName, count);
        if (count > 1)
            displayName += QStringLiteral(" %1").arg(count);
        ResultGroup group;
        group.displayName = displayName;
        group.sourcePath = absolutePath;
        group.analysisName = identity.name;
        group.stageName = stageName;
        if (!identity.uuid.isEmpty())
            group.analysisKey = identity.uuid;
        else if (!identity.workspacePath.isEmpty())
            group.analysisKey = QDir::fromNativeSeparators(
                identity.workspacePath).toCaseFolded();
        else
            group.analysisKey = QDir::fromNativeSeparators(
                project.absolutePath()).toCaseFolded();
        group.order = groups.size();
        if (QFileInfo(QDir(absolutePath).filePath(QStringLiteral("case.yaml"))).isFile()
            && (!PostNativeResultReader::frameDirectories(absolutePath).isEmpty()
                || !QDir(QDir(absolutePath).filePath(QStringLiteral("VTK")))
                        .entryList({QStringLiteral("*.vtm.series")}, QDir::Files).isEmpty()))
        {
            group.analysisKey = QDir::fromNativeSeparators(absolutePath).toCaseFolded();
            group.analysisName = AnalysisDisplayName::fromDirectory(absolutePath);
            group.stageName = QStringLiteral("计算结果");
            group.displayName = group.analysisName + QStringLiteral(" - 计算结果");
        }
        const int combinedGroupIndex = groups.size();
        groups.push_back(group);
        if (QFileInfo(QDir(absolutePath).filePath(QStringLiteral("case.yaml"))).isFile())
        {
            const QDir vtkRoot(QDir(absolutePath).filePath(QStringLiteral("VTK")));
            QStringList orderedRegions;
            const QHash<QString, CaseRegionDisplayMeta> regionMeta =
                loadCaseRegionDisplayMeta(absolutePath, &orderedRegions);
            QStringList diskRegions =
                vtkRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
            QStringList scanOrder;
            QSet<QString> queued;
            for (const QString& region : orderedRegions)
            {
                if (diskRegions.contains(region) && !queued.contains(region))
                {
                    queued.insert(region);
                    scanOrder.push_back(region);
                }
            }
            for (const QString& region : diskRegions)
            {
                if (!queued.contains(region))
                {
                    queued.insert(region);
                    scanOrder.push_back(region);
                }
            }

            for (const QString& region : scanOrder)
            {
                const QDir regionDir(vtkRoot.filePath(region));
                if (regionDir.entryList({QStringLiteral("*.vtm.series")}, QDir::Files).isEmpty())
                    continue;
                const QString regionKey = regionDir.absolutePath().toLower();
                if (seenPaths.contains(regionKey))
                    continue;
                seenPaths.insert(regionKey);
                ResultGroup regional = group;
                regional.sourcePath = regionDir.absolutePath();
                regional.regionName = region;
                const auto metaIt = regionMeta.constFind(region);
                if (metaIt != regionMeta.cend())
                {
                    regional.regionType = metaIt->type;
                    regional.stageName = metaIt->displayLabel;
                }
                else
                {
                    regional.stageName = region;
                }
                regional.displayName = regional.analysisName + QStringLiteral(" - ") + regional.stageName;
                regional.order = groups.size();
                groups.push_back(regional);
            }
            if (groups.size() > combinedGroupIndex + 1)
            {
                groups[combinedGroupIndex].stageName = QStringLiteral("全部区域（公共字段）");
                groups[combinedGroupIndex].displayName = group.analysisName
                    + QStringLiteral(" - 全部区域（公共字段）");
            }
        }
    }
    const QVector<ResultGroup> optimizationGroups =
        OptimizationResultCatalog::latestOptimizationGroups(project, includeOptimizationEvaluations);
    for (const ResultGroup& optimized : optimizationGroups)
    {
        const QString key = optimized.sourcePath.toLower();
        if (seenPaths.contains(key)) continue;
        seenPaths.insert(key);
        groups.push_back(optimized);
    }
    if (scanTimer.elapsed() >= 100)
        qInfo() << "[PostPerf] result source index" << scanTimer.elapsed()
                << "ms; sources" << groups.size();
    {
        QMutexLocker lock(&s_groupCacheMutex);
        s_groupCache.key = cacheKey;
        s_groupCache.groups = groups;
        s_groupCache.timestampMs = QDateTime::currentMSecsSinceEpoch();
    }
    return groups;
}

QString preparedDirectory(const QString& projectDir, const QString& sourceDir)
{
    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    if (!project.exists())
        return QString();
    const QDir source(QDir::fromNativeSeparators(sourceDir.trimmed()));
    const AnalysisIdentity identity = analysisIdentityForSource(project, source);
    const QDir owner(identity.workspacePath.isEmpty() ? project.absolutePath()
                                                      : identity.workspacePath);
    QString relative = normalizeRelativePath(owner.relativeFilePath(source.absolutePath()));
    if (relative == QStringLiteral("."))
        relative = QStringLiteral("综合结果");
    if (relative.isEmpty() || relative.startsWith(QStringLiteral("..")))
        return QString();
    return postRootDirForSource(project, source).filePath(cacheDirName(relative));
}

bool prepareDirectory(const QString& projectDir, const QString& sourceDir)
{
    const QString nativeVtk = nativeVtkDirectory(sourceDir);
    if (PostNativeResultReader::isNativeCase(sourceDir)
        || (!nativeVtk.isEmpty() && !QDir(nativeVtk)
                    .entryList({QStringLiteral("*.vtm.series")}, QDir::Files).isEmpty()))
        return true;
    QMutexLocker preparationLocker(&preparationMutex());

    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    const QDir source(QDir::fromNativeSeparators(sourceDir.trimmed()));
    if (!project.exists() || !source.exists() || !hasMeshFile(source.absolutePath()) ||
        !hasSupportedFieldData(source))
        return false;

    QDir prepared(preparedDirectory(project.absolutePath(), source.absolutePath()));
    if (prepared.path().isEmpty() || (!prepared.exists() && !prepared.mkpath(QStringLiteral("."))))
        return false;

    // 同一次页面初始化会连续查询“结果时刻”和“结果文件”，旧代码会完整做两遍
    // manifestMissingOrStale()/inputSnapshot()。这里只复用刚刚完整验证过的 300 ms，
    // 不跳过首次正确性检查，也不长期记住“新鲜”状态。
    if (isRecentlyValidatedFresh(prepared))
        return true;

    if (!manifestMissingOrStale(project, source, prepared))
    {
        markRecentlyValidatedFresh(prepared);
        return true;
    }

    clearRecentlyValidatedFresh(prepared);
    const QStringList staleFiles =
        prepared.entryList({QStringLiteral("*.tec"), QStringLiteral("*.vtu"),
                            QStringLiteral("*.vtm"), QStringLiteral("*.vtp")}, QDir::Files);
    for (const QString& staleFile : staleFiles)
    {
        const QFileInfo staleInfo(prepared.filePath(staleFile));
        if (staleInfo.suffix().compare(QStringLiteral("vtm"), Qt::CaseInsensitive) == 0)
        {
            const QString leafDirectory =
                prepared.filePath(staleInfo.completeBaseName());
            if (QDir(leafDirectory).exists())
                QDir(leafDirectory).removeRecursively();
        }
        prepared.remove(staleFile);
    }
    prepared.remove(QString::fromLatin1(kManifestName));

    PostResultGenerator::Options options;
    options.projectDir = generationProjectDir(project, source).absolutePath();
    options.resultDir = source.absolutePath();
    options.outputDir = prepared.absolutePath();
    options.overwrite = true;
    options.writeLegacyAuxiliaryFiles = false;
    const PostResultGenerator::Result generated = PostResultGenerator::generate(options);
    if (!generated.ok)
    {
        qWarning().noquote()
            << QStringLiteral("__RAW__后处理结果生成失败：%1\n源目录：%2")
                   .arg(generated.error)
                   .arg(QDir::toNativeSeparators(source.absolutePath()));
        return false;
    }
    if (!writeManifest(project, source, prepared, generated))
        return false;
    markRecentlyValidatedFresh(prepared);
    for (const QString& warning : generated.warnings)
        qWarning() << "Post result preparation warning:" << warning;
    return true;
}

bool prepareResultRoot(const QString& projectDir, const QString& resultRoot)
{
    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    const QDir root(QDir::fromNativeSeparators(resultRoot.trimmed()));
    if (!project.exists() || !root.exists())
        return false;

    const QString projectPath = QDir::fromNativeSeparators(project.absolutePath()).toCaseFolded();
    const QString rootPath = QDir::fromNativeSeparators(root.absolutePath()).toCaseFolded();
    if (rootPath != projectPath && !rootPath.startsWith(projectPath + QLatin1Char('/')))
        return false;

    bool preparedAny = false;
    if (hasMeshFile(root.absolutePath()) && hasSupportedFieldData(root))
        preparedAny = prepareDirectory(project.absolutePath(), root.absolutePath());

    QDirIterator iterator(root.absolutePath(), QDir::Dirs | QDir::NoDotAndDotDot,
                          QDirIterator::Subdirectories);
    while (iterator.hasNext())
    {
        const QDir source(iterator.next());
        if (isPreparedResultPath(project, source.absolutePath()))
            continue;
        if (hasMeshFile(source.absolutePath()) && hasSupportedFieldData(source))
            preparedAny = prepareDirectory(project.absolutePath(), source.absolutePath()) ||
                          preparedAny;
    }
    return preparedAny;
}

bool prepareProject(const QString& projectDir)
{
    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    if (!project.exists())
        return false;

    bool preparedAny = false;
    for (const QString& relativePath : discoverResultDirectories(project.absolutePath()))
    {
        preparedAny = prepareDirectory(project.absolutePath(), project.filePath(relativePath)) ||
                      preparedAny;
    }
    return preparedAny;
}

PreparedResultSummary preparedResultSummary(const QString& projectDir, const QString& resultRoot)
{
    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    const QDir root(QDir::fromNativeSeparators(resultRoot.trimmed()));
    if (!project.exists() || !root.exists())
        return {};

    PreparedResultSummary summary;
    QSet<QString> seenResultTypes;
    QSet<QString> seenResultConditions;
    const QRegularExpression legacyConditionPattern(QStringLiteral(R"(^(.+?)（(.+)）$)"));
    const QRegularExpression conditionFirstPattern(
        QStringLiteral(R"(^((?:强度储备|荷载系数|超载系数)\s+[-+]?\d+(?:\.\d+)?|方法\s+\d+|派生工况)\s+-\s+(.+)$)"));
    for (const ResultGroup& group : resultGroups(project.absolutePath()))
    {
        if (!pathIsWithin(root.absolutePath(), group.sourcePath))
            continue;

        const QString preparedPath = preparedDirectory(project.absolutePath(), group.sourcePath);
        bool hasResults = false;
        QSet<QString> seenInGroup;
        for (const ResultFile& file : readManifestFiles(QDir(preparedPath)))
        {
            QString resultType = file.displayName.trimmed();
            if (resultType.isEmpty() || seenInGroup.contains(resultType))
                continue;
            seenInGroup.insert(resultType);
            hasResults = true;

            QString resultCondition;
            const QRegularExpressionMatch conditionFirstMatch =
                conditionFirstPattern.match(resultType);
            if (conditionFirstMatch.hasMatch())
            {
                resultCondition = conditionFirstMatch.captured(1).trimmed();
                resultType = conditionFirstMatch.captured(2).trimmed();
            }
            else
            {
                const QRegularExpressionMatch legacyMatch =
                    legacyConditionPattern.match(resultType);
                if (legacyMatch.hasMatch())
                {
                    resultType = legacyMatch.captured(1).trimmed();
                    resultCondition = legacyMatch.captured(2).trimmed();
                }
                else
                {
                    summary.hasRegularResults = true;
                }
            }

            if (!resultCondition.isEmpty() &&
                !seenResultConditions.contains(resultCondition))
            {
                seenResultConditions.insert(resultCondition);
                summary.resultConditions.push_back(resultCondition);
            }

            if (!resultType.isEmpty() && !seenResultTypes.contains(resultType))
            {
                seenResultTypes.insert(resultType);
                summary.resultTypes.push_back(resultType);
            }
        }
        if (hasResults)
            ++summary.groupCount;
    }
    return summary;
}

QVector<ResultFile> resultFiles(const QString& projectDir, const QString& sourceDir, bool includeVtu)
{
    QVector<ResultFile> corrosionFiles = corrosionResultFiles(sourceDir);
    if (!corrosionFiles.isEmpty())
        return corrosionFiles;

    // tmsr_ext 的 thorToVTK 序列可含单区 internal.vtu 或多区合并 .vtm；
    // 优先直接读原始结果，不复制进旧岩土求解器的 Tecplot 缓存目录。
    const QString nativeVtk = nativeVtkDirectory(sourceDir);
    if (!nativeVtk.isEmpty())
    {
        const QDir vtkRoot(nativeVtk);
        QVector<ResultFile> vtkFiles;
        const auto seriesNames = vtkRoot.entryList({QStringLiteral("*.vtm.series")},
                                                    QDir::Files, QDir::Name);
        for (const QString& seriesName : seriesNames)
        {
            QFile series(vtkRoot.filePath(seriesName));
            if (!series.open(QIODevice::ReadOnly))
                continue;
            const auto json = QJsonDocument::fromJson(series.readAll());
            if (!json.isObject())
                continue;
            const QJsonArray entries = json.object().value(QStringLiteral("files")).toArray();
            for (const QJsonValue& entry : entries)
            {
                const QJsonObject item = entry.toObject();
                const QString packageName = item.value(QStringLiteral("name")).toString();
                // 元数据可能来自外部案例，不能通过相对路径逃逸 VTK 目录。
                if (packageName.isEmpty() || packageName.contains(QLatin1Char('/'))
                    || packageName.contains(QLatin1Char('\\'))
                    || packageName.contains(QStringLiteral(".."))
                    || !packageName.endsWith(QStringLiteral(".vtm"), Qt::CaseInsensitive))
                    continue;
                const QString base = packageName.left(packageName.size() - 4);
                QString filePath = vtkRoot.filePath(base + QStringLiteral("/internal.vtu"));
                if (!QFileInfo(filePath).isFile())
                    filePath = vtkRoot.filePath(packageName);
                if (!QFileInfo(filePath).isFile())
                    continue;
                ResultFile file;
                file.filePath = filePath;
                file.kind = QStringLiteral("flow");
                file.format = QFileInfo(filePath).suffix().toLower();
                file.frameValue = item.value(QStringLiteral("time")).toDouble();
                file.frameKey = base; // 同一个时间步唯一；多次写出不会混淆
                file.frameOrder = vtkFiles.size();
                file.frameUnit = QStringLiteral("s");
                file.frameLabel = QStringLiteral("t = %1 s").arg(file.frameValue);
                file.displayName = QStringLiteral("流场结果");
                vtkFiles.push_back(file);
            }
            if (!vtkFiles.isEmpty())
                break;
        }
        if (!vtkFiles.isEmpty())
        {
            std::sort(vtkFiles.begin(), vtkFiles.end(), [](const ResultFile& a, const ResultFile& b)
            {
                return a.frameValue < b.frameValue;
            });
            for (int i = 0; i < vtkFiles.size(); ++i)
                vtkFiles[i].frameOrder = i;
            return vtkFiles;
        }
    }
    const auto nativeFrames = PostNativeResultReader::frameDirectories(sourceDir);
    if (!nativeFrames.isEmpty()) {
        QVector<ResultFile> files;
        for (const auto& path : nativeFrames) {
            ResultFile file;
            file.filePath = path;
            file.kind = QStringLiteral("flow");
            file.format = QStringLiteral("native");
            file.frameKey = QFileInfo(path).fileName();
            file.frameValue = file.frameKey.toDouble();
            file.frameUnit = QStringLiteral("步");
            file.frameOrder = files.size();
            file.frameLabel = QStringLiteral("结果步 %1").arg(file.frameKey);
            file.displayName = QStringLiteral("流场结果");
            files.push_back(file);
        }
        return files;
    }

    const QDir project(QDir::fromNativeSeparators(projectDir.trimmed()));
    const QDir source(QDir::fromNativeSeparators(sourceDir.trimmed()));
    if (!project.exists() || !source.exists())
        return {};

    auto filterBareGrid = [includeVtu](QVector<ResultFile> files)
    {
        if (!includeVtu)
        {
            // 自动准备目录内部的标准 VTM/VTU（kind=displacement/stress/...）仍保留；
            // 只过滤用户额外导入、kind 本身就是格式名的裸网格文件。
            files.erase(std::remove_if(files.begin(), files.end(), [](const ResultFile& file)
            {
                const bool bareVtu =
                    file.format.compare(QStringLiteral("vtu"), Qt::CaseInsensitive) == 0 &&
                    file.kind.compare(QStringLiteral("vtu"), Qt::CaseInsensitive) == 0;
                const bool bareVtm =
                    file.format.compare(QStringLiteral("vtm"), Qt::CaseInsensitive) == 0 &&
                    file.kind.compare(QStringLiteral("vtm"), Qt::CaseInsensitive) == 0;
                return bareVtu || bareVtm;
            }), files.end());
        }
        return files;
    };

    // 结果选择/页面加载属于纯读取路径。只要已有 manifest 对应的结果文件仍存在，
    // 立即返回，不在 GUI 线程同步做 inputSnapshot + stale 检查 + 结果重建。
    // 求解完成后由 prepareResultRootAsync() 负责刷新；没有任何已准备结果时，
    // 才保留一次同步 prepare 作为旧工程兼容兜底。
    const QString preparedPath = preparedDirectory(project.absolutePath(), source.absolutePath());
    if (!preparedPath.isEmpty())
    {
        const QDir preparedDir(preparedPath);
        QVector<ResultFile> files = filterBareGrid(readManifestFiles(preparedDir));
        if (!files.isEmpty())
            return files;

        // 已经存在 manifest 但版本不兼容/文件不完整时，说明这是一次缓存格式升级。
        // 只在这种情况下同步重建一次，避免继续读取旧拓扑缓存；重建完成以后仍然
        // 走上面的纯读取快路径，不会影响后续正常加载速度。
        if (QFileInfo::exists(preparedDir.filePath(QString::fromLatin1(kManifestName))))
        {
            prepareDirectory(project.absolutePath(), source.absolutePath());
            files = filterBareGrid(readManifestFiles(preparedDir));
            if (!files.isEmpty())
                return files;
        }
    }

    // 如果求解器目录本身已经有可直接读取的结果，也优先显示，避免为了填下拉框
    // 先同步生成缓存。
    QVector<ResultFile> directFiles =
        filterBareGrid(fallbackSourceFiles(project, source, includeVtu));
    if (!directFiles.isEmpty())
        return directFiles;

    // 只有“既没有准备缓存，也没有直接结果”时才尝试同步生成。
    prepareDirectory(project.absolutePath(), source.absolutePath());
    if (!preparedPath.isEmpty())
    {
        QVector<ResultFile> files = filterBareGrid(readManifestFiles(QDir(preparedPath)));
        if (!files.isEmpty())
            return files;
    }
    return {};
}

QVector<ResultFrame> resultFrames(const QString& projectDir, const QString& sourceDir,
                                  bool includeVtu)
{
    const QVector<ResultFile> files = resultFiles(projectDir, sourceDir, includeVtu);
    QVector<ResultFrame> frames;
    QSet<QString> seen;
    bool hasStatic = false;

    for (const ResultFile& file : files)
    {
        if (file.frameKey.isEmpty())
        {
            hasStatic = true;
            continue;
        }
        if (seen.contains(file.frameKey))
            continue;
        seen.insert(file.frameKey);

        ResultFrame frame;
        frame.key = file.frameKey;
        frame.displayName = file.frameLabel.isEmpty()
                                ? QStringLiteral("计算时刻索引 %1").arg(file.frameOrder)
                                : file.frameLabel;
        frame.value = file.frameValue;
        frame.unit = file.frameUnit;
        frame.order = file.frameOrder;
        frames.push_back(frame);
    }

    std::sort(frames.begin(), frames.end(), [](const ResultFrame& left,
                                               const ResultFrame& right)
    {
        if (left.order != right.order)
            return left.order < right.order;
        return QString::localeAwareCompare(left.displayName, right.displayName) < 0;
    });

    if (hasStatic || frames.isEmpty())
    {
        bool hasStrengthReductionFrames = false;
        for (const ResultFrame& frame : frames)
        {
            if (frame.key.startsWith(QStringLiteral("condition:strength:")))
            {
                hasStrengthReductionFrames = true;
                break;
            }
        }

        ResultFrame current;
        current.displayName = hasStrengthReductionFrames
                                  ? QStringLiteral("基准状态")
                                  : QStringLiteral("当前状态");
        current.order = -1;
        frames.prepend(current);
    }
    return frames;
}

QVector<ResultFile> resultFilesForFrame(const QString& projectDir, const QString& sourceDir,
                                        const QString& frameKey, bool includeVtu)
{
    QVector<ResultFile> files = resultFiles(projectDir, sourceDir, includeVtu);
    files.erase(std::remove_if(files.begin(), files.end(),
                               [&](const ResultFile& file)
    {
        return file.frameKey != frameKey;
    }), files.end());
    return files;
}
} // namespace PostResultAutoPrepare
