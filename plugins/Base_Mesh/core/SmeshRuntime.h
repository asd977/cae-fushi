#pragma once

#include "../tools/SMESHBridgeApi.h"
#include "PublicVariables.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QProcessEnvironment>
#include <QProcess>
#include <QSaveFile>
#include <QThread>
#include <atomic>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QVector3D>
#include <QtGlobal>
#include <QVariant>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <vector>

// In-process adapter for standalone SALOME SMESH.
// This runtime is the only execution bridge used by SMESH global/sweep workflows;
// it is independent from the other meshing pipelines.
class SmeshRuntime
{
public:
    struct Request
    {
        QString brepPath;
        QVector3D volumeCenter;
        double volumeMeasure = 0.0;
        QVector3D sourceCenter;
        double sourceMeasure = 0.0;
        QVector3D targetCenter;
        double targetMeasure = 0.0;
        int layers = 10;
        double sourceSize = 5.0;
        bool quadrangleSource = true;
        double tolerance = 1.0e-6;
        int volumeShapeIndex = 0;
        int sourceShapeIndex = 0;
        int targetShapeIndex = 0;
    };

    struct ViscousWall
    {
        QVector3D center;
        double measure = 0.0;
        int shapeIndex = 0;
    };

    struct LocalSizeControl
    {
        int dimension = 2; // 2=Face, 3=Solid
        QVector3D center;
        double measure = 0.0;
        int shapeIndex = 0;
        double targetSize = 0.0;
    };

    struct EdgeSegmentsControl
    {
        QVector3D center;
        double measure = 0.0;
        int shapeIndex = 0;
        int divisions = 1;
        double bias = 1.0;
    };

    struct MixedBoundaryLayer
    {
        bool enabled = false;
        QVector<int> boundarySolidIndices;
        QVector<ViscousWall> walls;
        bool automaticWall = true;
        bool selectedWallsToIgnore = true;
        double firstHeight = 0.1;
        double totalThickness = 1.0;
        int layers = 5;
        double stretchFactor = 1.2;
        // -1 = automatic official-method fallback; 0/1/2 = explicit SMESH method.
        // The -1 value is resolved inside runMixed() before crossing the Bridge ABI.
        int extrusionMethod = -1;
    };

    struct FaceCurvatureControl
    {
        int shapeIndex = 0;
        int elementsPer2Pi = 24;
    };

    struct ScopedNetgenControl
    {
        int solidShapeIndex = 0;
        int fineness = -1;
        int surfaceCurvature = -1;
        int optimize = -1;
        int automaticMinSize = -1;
        double manualMinSize = 0.0;
        double growthRate = -1.0;
        double nbSegPerEdge = -1.0;
        double nbSegPerRadius = -1.0;
        int chordalErrorEnabled = -1;
        double chordalError = 1.0;
    };

    struct FaceMinimumControl
    {
        int shapeIndex = 0;
        int mode = -1;
        double manualSize = 0.0;
    };

    struct NetgenRequest
    {
        QString brepPath;
        QString meshSessionId; // Parent Mesh UUID, required for incremental native SubMesh calls.
        bool resetSession = false;
        bool autoPartition = false;
        double maxSize = 5.0;
        double minSize = 0.0;
        bool optimize = true;
        bool surfaceCurvature = true;
        bool chordalErrorEnabled = false;
        double chordalError = 1.0;
        int fineness = 2;
        double growthRate = 0.3;
        double nbSegPerEdge = 1.0;
        double nbSegPerRadius = 2.0;
        double tolerance = 1.0e-6;
        QVector<LocalSizeControl> localSizes;
        QVector<EdgeSegmentsControl> edgeSegments;
        QVector<FaceCurvatureControl> faceCurvatures;
        QVector<FaceMinimumControl> faceMinimums;
        bool automaticMinSize = false;
        QVector<int> selectedSolidIndices; // computed SubMesh solids
        QVector<int> mainSolidIndices; // parent Mesh Main Shape, empty = entire BREP
        QVector<ScopedNetgenControl> scopedNetgenControls;
        QVector<int> boundarySolidIndices; // Only these CAD Solid SubMeshes receive layers.
        QVector<int> surfaceSolidIndices; // Native Solid-local 2D + 3D sizing (otherwise legacy 3D only).
        bool surfaceOnly = false;
        qint64 surfaceElementLimit = 0;

        bool boundaryLayerEnabled = false;
        QVector<ViscousWall> walls;
        bool automaticWall = true;
        bool selectedWallsToIgnore = false;
        double firstHeight = 0.1;
        double totalThickness = 1.0;
        int layers = 5;
        double stretchFactor = 1.2;
        int extrusionMethod = 0;
    };

    struct ViscousRequest
    {
        QString brepPath;
        QVector<ViscousWall> walls;
        bool automaticWall = true;
        double maxSize = 5.0;
        double minSize = 0.0;
        double firstHeight = 0.1;
        double totalThickness = 1.0;
        int layers = 5;
        double stretchFactor = 1.2;
        int extrusionMethod = 0; // SURF_OFFSET_SMOOTH
        double tolerance = 1.0e-6;
    };

    struct Result
    {
        qint64 surfaceElements = 0;
        bool available = false;
        bool ok = false;
        qint64 nodes = 0;
        qint64 triangles = 0;
        qint64 quadrangles = 0;
        qint64 tetrahedra = 0;
        qint64 pyramids = 0;
        qint64 prisms = 0;
        qint64 hexahedra = 0;
        qint64 polyhedra = 0;
        qint64 volumes = 0;
        qint64 solids = 0;
        qint64 otherVolumes = 0;
        qint64 wallFaces = 0;
        qint64 boundaryLayerCells = 0;
        double actualFirstHeight = 0.0;
        QString library;
        QString vtkPath;
        QString stdOut;
        QString stdErr;
        QString message;
        QString sweepVtkPath;
        QString reportPath;
        CaeSMESHMixedResult mixed{};
    };

    static QString findLibrary()
    {
        const QString configured = QProcessEnvironment::systemEnvironment()
            .value(QStringLiteral("CAE_SMESH_BRIDGE_DLL")).trimmed();
        if (!configured.isEmpty() && QFileInfo(configured).isFile())
            return QFileInfo(configured).absoluteFilePath();

#ifdef Q_OS_WIN
        const QString name = QStringLiteral("CAE_SMESHBridge.dll");
#elif defined(Q_OS_MACOS)
        const QString name = QStringLiteral("libCAE_SMESHBridge.dylib");
#else
        const QString name = QStringLiteral("libCAE_SMESHBridge.so");
#endif
        const QString appDir = QCoreApplication::applicationDirPath();
        const QStringList candidates{
            QDir(appDir).filePath(QStringLiteral("plugins/") + name),
            QDir(appDir).filePath(name),
            QDir::current().filePath(QStringLiteral("plugins/") + name),
            QDir::current().filePath(name)};
        for (const QString& candidate : candidates)
            if (QFileInfo(candidate).isFile()) return QFileInfo(candidate).absoluteFilePath();
        return {};
    }

    // The GUI can abort a stateless NETGEN trial immediately because it runs
    // inside a separate OS process. Incremental sessions cannot be hard-killed
    // without losing their native cached Mesh; they remain cooperative.
    static std::atomic_bool& immediateCancelFlag()
    {
        static std::atomic_bool requested{false};
        return requested;
    }
    static void requestImmediateCancel(bool requested)
    {
        immediateCancelFlag().store(requested, std::memory_order_release);
    }
    static QString findTrialRunner()
    {
#ifdef Q_OS_WIN
        const QString name = QStringLiteral("CAE_SMESHNetgenRunner.exe");
#else
        const QString name = QStringLiteral("CAE_SMESHNetgenRunner");
#endif
        const QString root = QCoreApplication::applicationDirPath();
        for (const QString& path : {QDir(root).filePath(name),
                                    QDir(root).filePath(QStringLiteral("plugins/") + name)})
            if (QFileInfo(path).isFile()) return QFileInfo(path).absoluteFilePath();
        return {};
    }
    static bool supportsImmediateTetStop() { return !findTrialRunner().isEmpty(); }

    static Result runIsolatedTrial(const NetgenRequest& request, const QString& workDir,
        const std::function<void(const QString&)>& progress);

    // The button is enabled only for rebuilt bridge DLLs exporting these
    // optional cancellation functions. Old ABI v9 DLLs remain loadable.
    static bool supportsTetCancellation()
    {
        const QString path = findLibrary();
        if (path.isEmpty()) return false;
        QLibrary library(path);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load()) return false;
        const bool supported = library.resolve("cae_smesh_request_cancel") &&
                               library.resolve("cae_smesh_reset_cancel");
        library.unload();
        return supported;
    }

    static bool setTetCancellation(bool requested)
    {
        const QString path = findLibrary();
        if (path.isEmpty()) return false;
        QLibrary library(path);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load()) return false;
        using CancelFn = void (*)();
        const char* name = requested ? "cae_smesh_request_cancel" : "cae_smesh_reset_cancel";
        const auto fn = reinterpret_cast<CancelFn>(library.resolve(name));
        if (fn) fn();
        library.unload();
        return fn != nullptr;
    }

    static bool isAvailable(QString* libraryPath = nullptr)
    {
        const QString path = findLibrary();
        if (libraryPath) *libraryPath = path;
        if (path.isEmpty()) return false;

        QLibrary library(path);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load()) return false;
        using AbiVersionFn = std::uint32_t (*)();
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const bool valid = abiVersion && abiVersion() == 14 && library.resolve("cae_smesh_sweep");
        library.unload();
        return valid;
    }

    static Result run(const Request& request, const QString& workDir, int timeoutMs = 180000)
    {
        Q_UNUSED(timeoutMs);
        Result result;
        result.library = findLibrary();
        if (result.library.isEmpty())
        {
            result.message = QStringLiteral(
                "未找到 CAE_SMESHBridge 动态库。请重新编译 Base_Mesh，"
                "或设置 CAE_SMESH_BRIDGE_DLL 指向该 DLL。");
            return result;
        }
        if (!QFileInfo(request.brepPath).isFile())
        {
            result.message = QStringLiteral("SMESH 找不到 BREP：%1").arg(request.brepPath);
            return result;
        }

        QDir dir(workDir);
        if (!dir.exists() && !QDir().mkpath(workDir))
        {
            result.message = QStringLiteral("无法创建 SMESH 网格目录：%1").arg(workDir);
            return result;
        }
        result.vtkPath = dir.filePath(QStringLiteral("smesh_existing_volume_sweep.vtk"));

        QLibrary library(result.library);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load())
        {
            result.message = QStringLiteral("CAE_SMESHBridge 加载失败：%1").arg(library.errorString());
            return result;
        }
        using AbiVersionFn = std::uint32_t (*)();
        using SweepFn = int (*)(const CaeSMESHSweepRequest*, CaeSMESHSweepResult*, char*, std::size_t);
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const auto sweep = reinterpret_cast<SweepFn>(library.resolve("cae_smesh_sweep"));
        if (!abiVersion || abiVersion() != 14 || !sweep)
        {
            result.message = QStringLiteral("CAE_SMESHBridge ABI 不兼容或缺少入口函数");
            return result;
        }
        result.available = true;

        const QByteArray brep = QDir::toNativeSeparators(request.brepPath).toUtf8();
        const QByteArray vtk = QDir::toNativeSeparators(result.vtkPath).toUtf8();
        CaeSMESHSweepRequest bridgeRequest{};
        bridgeRequest.brepPathUtf8 = brep.constData();
        bridgeRequest.vtkPathUtf8 = vtk.constData();
        bridgeRequest.volumeCenter = {request.volumeCenter.x(), request.volumeCenter.y(), request.volumeCenter.z()};
        bridgeRequest.volumeMeasure = request.volumeMeasure;
        bridgeRequest.sourceCenter = {request.sourceCenter.x(), request.sourceCenter.y(), request.sourceCenter.z()};
        bridgeRequest.sourceMeasure = request.sourceMeasure;
        bridgeRequest.targetCenter = {request.targetCenter.x(), request.targetCenter.y(), request.targetCenter.z()};
        bridgeRequest.targetMeasure = request.targetMeasure;
        bridgeRequest.volumeShapeIndex = request.volumeShapeIndex;
        bridgeRequest.sourceShapeIndex = request.sourceShapeIndex;
        bridgeRequest.targetShapeIndex = request.targetShapeIndex;
        bridgeRequest.layers = qMax(1, request.layers);
        bridgeRequest.sourceSize = qMax(1.0e-12, request.sourceSize);
        bridgeRequest.quadrangleSource = request.quadrangleSource ? 1 : 0;
        bridgeRequest.tolerance = qMax(1.0e-12, request.tolerance);

        QByteArray error(8192, '\0');
        CaeSMESHSweepResult bridgeResult{};
        const int rc = sweep(&bridgeRequest, &bridgeResult, error.data(),
                             static_cast<std::size_t>(error.size()));
        result.nodes = bridgeResult.nodes;
        result.triangles = bridgeResult.triangles;
        result.quadrangles = bridgeResult.quadrangles;
        result.tetrahedra = bridgeResult.tetrahedra;
        result.pyramids = bridgeResult.pyramids;
        result.prisms = bridgeResult.prisms;
        result.hexahedra = bridgeResult.hexahedra;
        result.ok = rc == 0;
        if (result.ok)
        {
            result.message = QStringLiteral(
                "SMESH DLL 已直接在现有 CAD Volume 上完成 Prism_3D Sweep："
                "Nodes=%1, Hex=%2, Prism=%3, Tet=%4, Pyramid=%5。网格：%6")
                .arg(result.nodes).arg(result.hexahedra).arg(result.prisms)
                .arg(result.tetrahedra).arg(result.pyramids)
                .arg(QDir::toNativeSeparators(result.vtkPath));
        }
        else
        {
            result.stdErr = QString::fromUtf8(error.constData()).trimmed();
            result.message = QStringLiteral("SMESH DLL Existing-Volume Sweep 失败(rc=%1)：%2")
                .arg(rc).arg(result.stdErr);
        }
        return result;
    }

    static bool isNetgenAvailable(QString* libraryPath = nullptr)
    {
        const QString path = findLibrary();
        if (libraryPath) *libraryPath = path;
        if (path.isEmpty()) return false;
        QLibrary library(path);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load()) return false;
        using AbiVersionFn = std::uint32_t (*)();
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const bool valid = abiVersion && abiVersion() == 14 && library.resolve("cae_smesh_netgen");
        library.unload();
        return valid;
    }

    static Result runNetgen(const NetgenRequest& request, const QString& workDir,
                           const std::function<void(const QString&)>& progress = {})
    {
        // Stateless previews use a killable helper process, not the parent UI
        // process. Native incremental sessions deliberately stay in-process.
        if (request.meshSessionId.isEmpty() &&
            qEnvironmentVariableIsEmpty("CAE_SMESH_RUNNER_CHILD") &&
            supportsImmediateTetStop())
            return runIsolatedTrial(request, workDir, progress);
        if (request.meshSessionId.isEmpty() &&
            qEnvironmentVariableIsEmpty("CAE_SMESH_RUNNER_CHILD") &&
            !supportsImmediateTetStop() && progress)
            progress(QStringLiteral("[SMESH终止] 未部署 CAE_SMESHNetgenRunner；本次将退回旧的进程内计算，不能立即停止当前 NETGEN 实体。"));
        // SMESH_Mesh is mutable: a failing Compute can leave an incomplete submesh.
        // Keep a journal of completed native Compute requests, NOT merged VTK cells.
        // On the next attempt replay the last committed batches into a fresh
        // SMESH_Mesh, then continue. Successful normal calls never replay.
        struct RecoveryJournal {
            QVector<NetgenRequest> committed;
            QByteArray geometryDigest;
            QVector<int> mainSolids;
            bool autoPartition = false;
            bool needsReplay = false;
        };
        static QMutex recoveryMutex;
        static QHash<QString, RecoveryJournal> recoveryByMesh;
        static thread_local bool replaying = false;
        const QString sessionKey = request.meshSessionId;
        QByteArray geometryDigest;
        if (!replaying && !sessionKey.isEmpty()) {
            const QFileInfo cad(request.brepPath);
            if (cad.isFile() && cad.size() > 0)
                geometryDigest = (cad.absoluteFilePath() + QLatin1Char('|') +
                    QString::number(cad.size()) + QLatin1Char('|') +
                    QString::number(cad.lastModified().toMSecsSinceEpoch())).toUtf8();
            if (geometryDigest.isEmpty()) {
                Result failed;
                failed.message = QStringLiteral("无法读取 CAD 文件状态，增量网格会话未继续。");
                return failed;
            }
            RecoveryJournal checkpoint;
            {
                QMutexLocker locker(&recoveryMutex);
                checkpoint = recoveryByMesh.value(sessionKey);
            }
            if (checkpoint.needsReplay && !request.resetSession && !checkpoint.committed.isEmpty()) {
                if (checkpoint.geometryDigest != geometryDigest ||
                    checkpoint.mainSolids != request.mainSolidIndices ||
                    checkpoint.autoPartition != request.autoPartition) {
                    Result failed;
                    failed.message = QStringLiteral("CAD、Mesh 主几何或 Partition 选项已变化，无法恢复旧 SubMesh；请从 Mesh 总节点重新生成。");
                    return failed;
                }
                if (progress) progress(QStringLiteral("[SMESH恢复] 上次计算失败；正在根据 %1 个成功批次恢复原生 Mesh。")
                    .arg(checkpoint.committed.size()));
                // Cancellation from the failed task must not poison the replay.
                setTetCancellation(false);
                for (int i = 0; i < checkpoint.committed.size(); ++i) {
                    NetgenRequest committed = checkpoint.committed.at(i);
                    committed.resetSession = (i == 0);
                    const QString replayDir = QDir(workDir).filePath(QStringLiteral(".smesh_recovery"));
                    struct Guard { bool& active; explicit Guard(bool& a) : active(a) { active = true; }
                        ~Guard() { active = false; } } guard(replaying);
                    const Result replayResult = runNetgen(committed, replayDir, progress);
                    if (!replayResult.ok) {
                        Result failed;
                        failed.message = QStringLiteral("恢复第 %1 批原生 SubMesh 失败：%2。旧网格快照仍保留，请从 Mesh 总节点重建。")
                            .arg(i + 1).arg(replayResult.message);
                        return failed;
                    }
                }
                {
                    QMutexLocker locker(&recoveryMutex);
                    recoveryByMesh[sessionKey].needsReplay = false;
                }
                if (progress) progress(QStringLiteral("[SMESH恢复] 已恢复先前成功的 SubMesh，继续计算新区域。"));
            }
        }
        Result result;
        result.library = findLibrary();
        if (result.library.isEmpty())
        {
            result.message = QStringLiteral("未找到 CAE_SMESHBridge 动态库。");
            return result;
        }
        if (!QFileInfo(request.brepPath).isFile())
        {
            result.message = QStringLiteral("SMESH NETGEN 找不到 BREP：%1").arg(request.brepPath);
            return result;
        }
        if (!(request.maxSize > 0.0) || request.minSize < 0.0 || request.minSize > request.maxSize)
        {
            result.message = QStringLiteral("SMESH NETGEN 全局尺寸参数无效。");
            return result;
        }
        if (request.boundaryLayerEnabled &&
            (!(request.firstHeight > 0.0) || !(request.totalThickness > 0.0) ||
             request.layers < 1 || !(request.stretchFactor >= 1.0)))
        {
            result.message = QStringLiteral("SMESH ViscousLayers 参数无效。");
            return result;
        }
        if (request.boundaryLayerEnabled && !request.automaticWall && request.walls.isEmpty())
        {
            result.message = QStringLiteral("SMESH ViscousLayers 手动模式没有 Wall 面。");
            return result;
        }

        QDir dir(workDir);
        if (!dir.exists() && !QDir().mkpath(workDir))
        {
            result.message = QStringLiteral("无法创建 SMESH NETGEN 输出目录：%1").arg(workDir);
            return result;
        }
        result.vtkPath = dir.filePath(QStringLiteral("mesh.vtk"));

        QLibrary library(result.library);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load())
        {
            result.message = QStringLiteral("CAE_SMESHBridge 加载失败：%1").arg(library.errorString());
            return result;
        }
        using AbiVersionFn = std::uint32_t (*)();
        using Fn = int (*)(const CaeSMESHNetgenCurvatureRequest*, CaeSMESHNetgenResult*, char*, std::size_t,
                          CaeSMESHProgress, void*);
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const auto netgen = reinterpret_cast<Fn>(library.resolve("cae_smesh_netgen_with_curvature"));
        using FaceSizingFn = int (*)(const CaeSMESHNetgenFaceSizingRequest*, CaeSMESHNetgenResult*, char*, std::size_t, CaeSMESHProgress, void*);
        const auto faceSizing = reinterpret_cast<FaceSizingFn>(library.resolve("cae_smesh_netgen_with_face_sizing"));
        using SurfacePrecisionFn = int (*)(const CaeSMESHNetgenSurfacePrecisionRequest*, CaeSMESHNetgenResult*, char*, std::size_t, CaeSMESHProgress, void*);
        const auto surfacePrecision = reinterpret_cast<SurfacePrecisionFn>(library.resolve("cae_smesh_netgen_with_surface_precision"));
        using BoundaryScopeFn = int (*)(const CaeSMESHNetgenBoundaryScopeRequest*, CaeSMESHNetgenResult*, char*, std::size_t, CaeSMESHProgress, void*);
        const auto boundaryScope = reinterpret_cast<BoundaryScopeFn>(library.resolve("cae_smesh_netgen_with_boundary_scope"));
        using DomainSizingFn = int (*)(const CaeSMESHNetgenDomainSizingRequest*, CaeSMESHNetgenResult*, char*, std::size_t, CaeSMESHProgress, void*);
        const auto domainSizing = reinterpret_cast<DomainSizingFn>(library.resolve("cae_smesh_netgen_with_domain_sizing"));
        using ScopedPrecisionFn = int (*)(const CaeSMESHNetgenScopedPrecisionRequest*, CaeSMESHNetgenResult*, char*, std::size_t, CaeSMESHProgress, void*);
        const auto scopedPrecision = reinterpret_cast<ScopedPrecisionFn>(library.resolve("cae_smesh_netgen_with_scoped_precision"));
        const bool hasScopedPrecision = std::any_of(request.scopedNetgenControls.begin(), request.scopedNetgenControls.end(),
            [](const auto& c) { return c.chordalErrorEnabled >= 0; });
        if (hasScopedPrecision && !scopedPrecision) {
            result.message = QStringLiteral("已加载的 SMESH Bridge 缺少分域弦高接口，请更新动态库。文件：%1").arg(result.library);
            return result;
        }
        if ((!request.surfaceSolidIndices.isEmpty() || request.surfaceOnly || request.surfaceElementLimit>0) && !domainSizing) {
            result.message = QStringLiteral("已加载的 SMESH Bridge 缺少整域尺寸接口，请更新动态库。文件：%1").arg(result.library);
            return result;
        }
        if (!request.boundarySolidIndices.isEmpty() && !boundaryScope) {
            result.message = QStringLiteral("已加载的 SMESH Bridge 缺少单侧边界层接口，请更新动态库。文件：%1").arg(result.library);
            return result;
        }
        if (request.chordalErrorEnabled && !surfacePrecision) {
            result.message = QStringLiteral("已加载的 SMESH Bridge 缺少曲面弦高误差接口，请更新动态库。文件：%1").arg(result.library);
            return result;
        }
        if (!request.faceMinimums.isEmpty() && !faceSizing) {
            result.message = QStringLiteral("已加载的 SMESH Bridge 缺少面级最小尺寸接口，请更新动态库。文件：%1").arg(result.library);
            return result;
        }
        if (!abiVersion || abiVersion() != 14 || !netgen)
        {
            result.message = QStringLiteral("SMESH Bridge 不兼容：需要接口版本 14，实际版本 %1；NETGEN 入口%2。\n已加载文件：%3")
                .arg(abiVersion ? QString::number(abiVersion()) : QStringLiteral("未知"))
                .arg(netgen ? QStringLiteral("存在") : QStringLiteral("缺失"))
                .arg(QDir::toNativeSeparators(result.library));
            return result;
        }
        result.available = true;

        std::vector<CaeSMESHLocalSizeControl> localSizes;
        localSizes.reserve(static_cast<std::size_t>(request.localSizes.size()));
        for (const LocalSizeControl& c : request.localSizes)
        {
            CaeSMESHLocalSizeControl v{};
            v.dimension = c.dimension;
            v.center = {c.center.x(), c.center.y(), c.center.z()};
            v.measure = c.measure;
            v.targetSize = c.targetSize;
            v.shapeIndex = c.shapeIndex;
            localSizes.push_back(v);
        }

        std::vector<CaeSMESHEdgeSegmentsControl> edgeSegments;
        edgeSegments.reserve(static_cast<std::size_t>(request.edgeSegments.size()));
        for (const EdgeSegmentsControl& c : request.edgeSegments)
        {
            CaeSMESHEdgeSegmentsControl v{};
            v.center = {c.center.x(), c.center.y(), c.center.z()};
            v.measure = c.measure;
            v.divisions = c.divisions;
            v.bias = c.bias;
            v.shapeIndex = c.shapeIndex;
            edgeSegments.push_back(v);
        }

        std::vector<CaeSMESHViscousFace> walls;
        walls.reserve(static_cast<std::size_t>(request.walls.size()));
        for (const ViscousWall& wall : request.walls)
        {
            CaeSMESHViscousFace w{};
            w.center = {wall.center.x(), wall.center.y(), wall.center.z()};
            w.measure = wall.measure;
            w.shapeIndex = wall.shapeIndex;
            walls.push_back(w);
        }

        const QByteArray brep = QDir::toNativeSeparators(request.brepPath).toUtf8();
        const QByteArray vtk = QDir::toNativeSeparators(result.vtkPath).toUtf8();
        CaeSMESHNetgenCurvatureRequest curvatureRequest{};
        auto& bridgeRequest = curvatureRequest.parameters;
        bridgeRequest.brepPathUtf8 = brep.constData();
        bridgeRequest.vtkPathUtf8 = vtk.constData();
        bridgeRequest.maxSize = request.maxSize;
        bridgeRequest.minSize = request.minSize;
        bridgeRequest.optimize = request.optimize ? 1 : 0;
        bridgeRequest.surfaceCurvature = request.surfaceCurvature ? 1 : 0;
        bridgeRequest.tolerance = request.tolerance;
        bridgeRequest.localSizes = localSizes.empty() ? nullptr : localSizes.data();
        bridgeRequest.localSizeCount = static_cast<std::int32_t>(localSizes.size());
        bridgeRequest.edgeSegments = edgeSegments.empty() ? nullptr : edgeSegments.data();
        bridgeRequest.edgeSegmentCount = static_cast<std::int32_t>(edgeSegments.size());
        bridgeRequest.boundaryLayerEnabled = request.boundaryLayerEnabled ? 1 : 0;
        bridgeRequest.walls = walls.empty() ? nullptr : walls.data();
        bridgeRequest.wallCount = static_cast<std::int32_t>(walls.size());
        bridgeRequest.firstHeight = request.firstHeight;
        bridgeRequest.totalThickness = request.totalThickness;
        bridgeRequest.layers = request.layers;
        bridgeRequest.stretchFactor = request.stretchFactor;
        bridgeRequest.automaticWall = request.automaticWall ? 1 : 0;
        bridgeRequest.extrusionMethod = request.extrusionMethod;
        bridgeRequest.selectedWallsToIgnore = request.selectedWallsToIgnore ? 1 : 0;
        bridgeRequest.fineness = request.fineness;
        bridgeRequest.growthRate = request.growthRate;
        bridgeRequest.nbSegPerEdge = request.nbSegPerEdge;
        bridgeRequest.nbSegPerRadius = request.nbSegPerRadius;
        std::vector<CaeSMESHFaceCurvatureControl> faceCurvatures;
        faceCurvatures.reserve(static_cast<std::size_t>(request.faceCurvatures.size()));
        for (const auto& control : request.faceCurvatures)
            faceCurvatures.push_back({control.shapeIndex, control.elementsPer2Pi});
        curvatureRequest.faceCurvatures = faceCurvatures.empty() ? nullptr : faceCurvatures.data();
        curvatureRequest.faceCurvatureCount = static_cast<std::int32_t>(faceCurvatures.size());
        curvatureRequest.automaticMinSize = request.automaticMinSize ? 1 : 0;
        std::vector<std::int32_t> selectedSolidIndices;
        selectedSolidIndices.reserve(static_cast<std::size_t>(request.selectedSolidIndices.size()));
        for (int index : request.selectedSolidIndices) selectedSolidIndices.push_back(index);
        curvatureRequest.selectedSolidIndices = selectedSolidIndices.empty() ? nullptr : selectedSolidIndices.data();
        curvatureRequest.selectedSolidCount = static_cast<std::int32_t>(selectedSolidIndices.size());
        std::vector<std::int32_t> mainIndices;
        mainIndices.reserve(static_cast<std::size_t>(request.mainSolidIndices.size()));
        for (int index : request.mainSolidIndices) mainIndices.push_back(index);
        curvatureRequest.mainSolidIndices = mainIndices.empty() ? nullptr : mainIndices.data();
        curvatureRequest.mainSolidCount = static_cast<std::int32_t>(mainIndices.size());
        const QByteArray sessionId = request.meshSessionId.toUtf8();
        curvatureRequest.meshSessionUtf8 = sessionId.isEmpty() ? nullptr : sessionId.constData();
        curvatureRequest.resetSession = request.resetSession ? 1 : 0;
        curvatureRequest.autoPartition = request.autoPartition ? 1 : 0;
        std::vector<CaeSMESHScopedNetgenControl> scopedNetgen;
        scopedNetgen.reserve(static_cast<std::size_t>(request.scopedNetgenControls.size()));
        for (const auto& settings : request.scopedNetgenControls)
            scopedNetgen.push_back({settings.solidShapeIndex, settings.fineness,
                settings.surfaceCurvature, settings.optimize, settings.automaticMinSize,
                settings.manualMinSize, settings.growthRate,
                settings.nbSegPerEdge, settings.nbSegPerRadius});
        curvatureRequest.scopedNetgenControls = scopedNetgen.empty() ? nullptr : scopedNetgen.data();
        curvatureRequest.scopedNetgenCount = static_cast<std::int32_t>(scopedNetgen.size());

        QByteArray error(16384, '\0');
        CaeSMESHNetgenResult bridgeResult{};
        const auto callback = [](void* context, const char* message) {
            try {
                const auto& fn = *static_cast<const std::function<void(const QString&)>*>(context);
                if (fn) fn(QString::fromUtf8(message));
            } catch (...) {}
        };
        std::vector<CaeSMESHFaceMinimumControl> faceMinimums;
        for (const auto& c : request.faceMinimums) faceMinimums.push_back({c.shapeIndex,c.mode,c.manualSize});
        CaeSMESHNetgenFaceSizingRequest faceRequest{curvatureRequest,
            faceMinimums.empty() ? nullptr : faceMinimums.data(),static_cast<std::int32_t>(faceMinimums.size())};
        void* callbackContext = const_cast<void*>(static_cast<const void*>(&progress));
        CaeSMESHNetgenSurfacePrecisionRequest precisionRequest{faceRequest,
            request.chordalErrorEnabled ? 1 : 0, request.chordalError};
        std::vector<std::int32_t> boundaryIndices(request.boundarySolidIndices.begin(),request.boundarySolidIndices.end());
        CaeSMESHNetgenBoundaryScopeRequest scopeRequest{precisionRequest,
            boundaryIndices.empty()?nullptr:boundaryIndices.data(),static_cast<std::int32_t>(boundaryIndices.size())};
        std::vector<std::int32_t> surfaceIndices(request.surfaceSolidIndices.begin(), request.surfaceSolidIndices.end());
        CaeSMESHNetgenDomainSizingRequest domainRequest{scopeRequest,
            surfaceIndices.empty()?nullptr:surfaceIndices.data(),static_cast<std::int32_t>(surfaceIndices.size())};
        std::int64_t actualSurfaceElements=0;
        domainRequest.surfaceOnly=request.surfaceOnly?1:0;
        domainRequest.surfaceElementLimit=request.surfaceElementLimit;
        domainRequest.surfaceElements=&actualSurfaceElements;
        std::vector<CaeSMESHScopedSurfacePrecision> precisionControls;
        for (const auto& c : request.scopedNetgenControls)
            if (c.chordalErrorEnabled >= 0)
                precisionControls.push_back({c.solidShapeIndex,c.chordalErrorEnabled,c.chordalError});
        CaeSMESHNetgenScopedPrecisionRequest scopedRequest{domainRequest,
            precisionControls.empty()?nullptr:precisionControls.data(),static_cast<std::int32_t>(precisionControls.size())};
        const int rc = hasScopedPrecision
            ? scopedPrecision(&scopedRequest, &bridgeResult, error.data(), static_cast<std::size_t>(error.size()), callback, callbackContext)
            : (!surfaceIndices.empty() || request.surfaceOnly || request.surfaceElementLimit>0)
            ? domainSizing(&domainRequest, &bridgeResult, error.data(), static_cast<std::size_t>(error.size()), callback, callbackContext)
            : !boundaryIndices.empty()
            ? boundaryScope(&scopeRequest, &bridgeResult, error.data(), static_cast<std::size_t>(error.size()), callback, callbackContext)
            : request.chordalErrorEnabled
            ? surfacePrecision(&precisionRequest, &bridgeResult, error.data(), static_cast<std::size_t>(error.size()), callback, callbackContext)
            : faceMinimums.empty()
            ? netgen(&curvatureRequest, &bridgeResult, error.data(), static_cast<std::size_t>(error.size()),callback,callbackContext)
            : faceSizing(&faceRequest, &bridgeResult, error.data(), static_cast<std::size_t>(error.size()),callback,callbackContext);
        result.nodes = bridgeResult.nodes;
        result.surfaceElements = actualSurfaceElements;
        result.solids = bridgeResult.solids;
        result.wallFaces = bridgeResult.wallFaces;
        result.volumes = bridgeResult.volumes;
        result.tetrahedra = bridgeResult.tetrahedra;
        result.prisms = bridgeResult.prisms;
        result.boundaryLayerCells = request.boundaryLayerEnabled ? bridgeResult.prisms : 0;
        result.pyramids = bridgeResult.pyramids;
        result.hexahedra = bridgeResult.hexahedra;
        result.otherVolumes = bridgeResult.otherVolumes;
        result.actualFirstHeight = bridgeResult.actualFirstHeight;
        result.ok = rc == 0;
        if (!replaying && !sessionKey.isEmpty()) {
            QMutexLocker locker(&recoveryMutex);
            RecoveryJournal& journal = recoveryByMesh[sessionKey];
            if (result.ok) {
                if (request.resetSession || journal.geometryDigest != geometryDigest ||
                    journal.mainSolids != request.mainSolidIndices ||
                    journal.autoPartition != request.autoPartition)
                    journal.committed.clear();
                journal.geometryDigest = geometryDigest;
                journal.mainSolids = request.mainSolidIndices;
                journal.autoPartition = request.autoPartition;
                journal.committed.push_back(request);
                journal.needsReplay = false;
            } else if (!journal.committed.isEmpty()) {
                // The previous published VTK is intact; repair the native
                // state lazily, only if the user starts another incremental run.
                journal.needsReplay = true;
            }
        }
        if (result.ok)
        {
            result.message = request.boundaryLayerEnabled
                ? QStringLiteral("SMESH NETGEN + ViscousLayers 完成：Solid=%1，Nodes=%2，Volumes=%3；Prism=%4，Tet=%5；局部SubMesh Edge=%6 Face=%7 Solid=%8。")
                    .arg(result.solids).arg(result.nodes).arg(result.volumes).arg(result.prisms).arg(result.tetrahedra)
                    .arg(bridgeResult.localEdges).arg(bridgeResult.localFaces).arg(bridgeResult.localVolumes)
                : QStringLiteral("SMESH NETGEN 完成：Solid=%1，Nodes=%2，Tet=%3；局部SubMesh Edge=%4 Face=%5 Solid=%6。")
                    .arg(result.solids).arg(result.nodes).arg(result.tetrahedra)
                    .arg(bridgeResult.localEdges).arg(bridgeResult.localFaces).arg(bridgeResult.localVolumes);
        }
        else
        {
            result.stdErr = QString::fromUtf8(error.constData()).trimmed();
            result.message = QStringLiteral("SMESH NETGEN 失败(rc=%1)：%2").arg(rc).arg(result.stdErr);
        }
        return result;
    }

    static bool isViscousLayersAvailable(QString* libraryPath = nullptr)
    {
        const QString path = findLibrary();
        if (libraryPath) *libraryPath = path;
        if (path.isEmpty()) return false;
        QLibrary library(path);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load()) return false;
        using AbiVersionFn = std::uint32_t (*)();
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const bool valid = abiVersion && abiVersion() == 14 && library.resolve("cae_smesh_viscous_layers");
        library.unload();
        return valid;
    }

    static Result runViscousLayers(const ViscousRequest& request, const QString& workDir)
    {
        Result result;
        result.library = findLibrary();
        if (result.library.isEmpty())
        {
            result.message = QStringLiteral("未找到 CAE_SMESHBridge 动态库。");
            return result;
        }
        if (!QFileInfo(request.brepPath).isFile())
        {
            result.message = QStringLiteral("SMESH ViscousLayers 找不到 BREP：%1").arg(request.brepPath);
            return result;
        }
        if (!(request.maxSize > 0.0) || request.minSize < 0.0 || request.minSize > request.maxSize ||
            !(request.firstHeight > 0.0) || !(request.totalThickness > 0.0) || request.layers < 1 ||
            !(request.stretchFactor >= 1.0))
        {
            result.message = QStringLiteral("SMESH ViscousLayers 参数无效。");
            return result;
        }
        if (!request.automaticWall && request.walls.isEmpty())
        {
            result.message = QStringLiteral("SMESH ViscousLayers 手动模式没有 Wall 面。");
            return result;
        }

        QDir dir(workDir);
        if (!dir.exists() && !QDir().mkpath(workDir))
        {
            result.message = QStringLiteral("无法创建 SMESH 边界层输出目录：%1").arg(workDir);
            return result;
        }
        result.vtkPath = dir.filePath(QStringLiteral("mesh.vtk"));

        QLibrary library(result.library);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load())
        {
            result.message = QStringLiteral("CAE_SMESHBridge 加载失败：%1").arg(library.errorString());
            return result;
        }
        using AbiVersionFn = std::uint32_t (*)();
        using Fn = int (*)(const CaeSMESHViscousRequest*, CaeSMESHViscousResult*, char*, std::size_t);
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const auto viscous = reinterpret_cast<Fn>(library.resolve("cae_smesh_viscous_layers"));
        if (!abiVersion || abiVersion() != 14 || !viscous)
        {
            result.message = QStringLiteral("当前 CAE_SMESHBridge 未包含 ViscousLayers 入口，请重新编译 DLL 并重启程序。");
            return result;
        }
        result.available = true;

        std::vector<CaeSMESHViscousFace> walls;
        walls.reserve(static_cast<std::size_t>(request.walls.size()));
        for (const ViscousWall& wall : request.walls)
        {
            CaeSMESHViscousFace w{};
            w.center = {wall.center.x(), wall.center.y(), wall.center.z()};
            w.measure = wall.measure;
            w.shapeIndex = wall.shapeIndex;
            walls.push_back(w);
        }

        const QByteArray brep = QDir::toNativeSeparators(request.brepPath).toUtf8();
        const QByteArray vtk = QDir::toNativeSeparators(result.vtkPath).toUtf8();
        CaeSMESHViscousRequest bridgeRequest{};
        bridgeRequest.brepPathUtf8 = brep.constData();
        bridgeRequest.vtkPathUtf8 = vtk.constData();
        bridgeRequest.walls = walls.empty() ? nullptr : walls.data();
        bridgeRequest.wallCount = static_cast<std::int32_t>(walls.size());
        bridgeRequest.maxSize = request.maxSize;
        bridgeRequest.minSize = request.minSize;
        bridgeRequest.firstHeight = request.firstHeight;
        bridgeRequest.totalThickness = request.totalThickness;
        bridgeRequest.layers = request.layers;
        bridgeRequest.stretchFactor = request.stretchFactor;
        bridgeRequest.automaticWall = request.automaticWall ? 1 : 0;
        bridgeRequest.extrusionMethod = request.extrusionMethod;
        bridgeRequest.tolerance = request.tolerance;

        QByteArray error(16384, '\0');
        CaeSMESHViscousResult bridgeResult{};
        const int rc = viscous(&bridgeRequest, &bridgeResult, error.data(), static_cast<std::size_t>(error.size()));
        result.nodes = bridgeResult.nodes;
        result.solids = bridgeResult.solids;
        result.wallFaces = bridgeResult.wallFaces;
        result.volumes = bridgeResult.volumes;
        result.tetrahedra = bridgeResult.tetrahedra;
        result.prisms = bridgeResult.prisms;
        result.boundaryLayerCells = bridgeResult.prisms;
        result.pyramids = bridgeResult.pyramids;
        result.hexahedra = bridgeResult.hexahedra;
        result.otherVolumes = bridgeResult.otherVolumes;
        result.actualFirstHeight = bridgeResult.actualFirstHeight;
        result.ok = rc == 0;
        if (result.ok)
        {
            result.message = QStringLiteral(
                "SMESH ViscousLayers 完成：Solid=%1，Wall=%2，Nodes=%3，Volumes=%4；Prism边界层=%5，Tet=%6，Pyramid=%7，Hex=%8，Other=%9；实际第一层=%10。")
                .arg(result.solids).arg(result.wallFaces).arg(result.nodes).arg(result.volumes)
                .arg(result.prisms).arg(result.tetrahedra).arg(result.pyramids)
                .arg(result.hexahedra).arg(result.otherVolumes)
                .arg(result.actualFirstHeight, 0, 'g', 10);
        }
        else
        {
            result.stdErr = QString::fromUtf8(error.constData()).trimmed();
            result.message = QStringLiteral("SMESH ViscousLayers 失败(rc=%1)：%2").arg(rc).arg(result.stdErr);
        }
        return result;
    }

    static bool isBodyFittedAvailable(QString* libraryPath = nullptr)
    {
        const QString path = findLibrary();
        if (libraryPath) *libraryPath = path;
        if (path.isEmpty()) return false;
        QLibrary library(path);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load()) return false;
        using AbiVersionFn = std::uint32_t (*)();
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const bool valid = abiVersion && abiVersion() == 14 && library.resolve("cae_smesh_body_fitted");
        library.unload();
        return valid;
    }

    static Result runBodyFitted(const QString& brepPath, const QString& workDir,
                                double cellSize, double sizeThreshold = 4.0,
                                bool optimalAxes = true, bool addGeometryEdges = true,
                                bool considerInternalFaces = true, bool createFaces = false)
    {
        Result result;
        result.library = findLibrary();
        if (result.library.isEmpty())
        {
            result.message = QStringLiteral("未找到 CAE_SMESHBridge 动态库。");
            return result;
        }
        if (!QFileInfo(brepPath).isFile())
        {
            result.message = QStringLiteral("SMESH Body Fitting 找不到 BREP：%1").arg(brepPath);
            return result;
        }
        if (!(cellSize > 0.0))
        {
            result.message = QStringLiteral("Body Fitting 网格尺寸必须大于 0。");
            return result;
        }

        QDir dir(workDir);
        if (!dir.exists() && !QDir().mkpath(workDir))
        {
            result.message = QStringLiteral("无法创建 SMESH Body Fitting 输出目录：%1").arg(workDir);
            return result;
        }
        result.vtkPath = dir.filePath(QStringLiteral("smesh_body_fitted_hex_dominant.vtk"));

        QLibrary library(result.library);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load())
        {
            result.message = QStringLiteral("CAE_SMESHBridge 加载失败：%1").arg(library.errorString());
            return result;
        }
        using AbiVersionFn = std::uint32_t (*)();
        using Fn = int (*)(const CaeSMESHBodyFittedRequest*, CaeSMESHBodyFittedResult*, char*, std::size_t);
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const auto bodyFitted = reinterpret_cast<Fn>(library.resolve("cae_smesh_body_fitted"));
        if (!abiVersion || abiVersion() != 14 || !bodyFitted)
        {
            result.message = QStringLiteral("当前 CAE_SMESHBridge 未包含 Body Fitting 入口，请重新编译 Base_Mesh 并重启程序。");
            return result;
        }
        result.available = true;

        const QByteArray brep = QDir::toNativeSeparators(brepPath).toUtf8();
        const QByteArray vtk = QDir::toNativeSeparators(result.vtkPath).toUtf8();
        CaeSMESHBodyFittedRequest request{};
        request.brepPathUtf8 = brep.constData();
        request.vtkPathUtf8 = vtk.constData();
        request.cellSize = cellSize;
        request.sizeThreshold = sizeThreshold;
        request.optimalAxes = optimalAxes ? 1 : 0;
        request.addGeometryEdges = addGeometryEdges ? 1 : 0;
        request.considerInternalFaces = considerInternalFaces ? 1 : 0;
        request.createFaces = createFaces ? 1 : 0;

        QByteArray error(16384, '\0');
        CaeSMESHBodyFittedResult bridgeResult{};
        const int rc = bodyFitted(&request, &bridgeResult, error.data(), static_cast<std::size_t>(error.size()));
        result.nodes = bridgeResult.nodes;
        result.solids = bridgeResult.solids;
        result.volumes = bridgeResult.volumes;
        result.hexahedra = bridgeResult.hexahedra;
        result.polyhedra = bridgeResult.polyhedra;
        result.tetrahedra = bridgeResult.tetrahedra;
        result.pyramids = bridgeResult.pyramids;
        result.prisms = bridgeResult.prisms;
        result.otherVolumes = bridgeResult.otherVolumes;
        result.ok = rc == 0;
        if (result.ok)
        {
            result.message = QStringLiteral(
                "SMESH Body Fitting 完成：Solid=%1，Nodes=%2，Volumes=%3；Hex=%4，Polyhedron=%5，Tet=%6，Pyramid=%7，Prism=%8，Other=%9。\n网格：%10")
                .arg(result.solids).arg(result.nodes).arg(result.volumes)
                .arg(result.hexahedra).arg(result.polyhedra).arg(result.tetrahedra)
                .arg(result.pyramids).arg(result.prisms).arg(result.otherVolumes)
                .arg(QDir::toNativeSeparators(result.vtkPath));
        }
        else
        {
            result.stdErr = QString::fromUtf8(error.constData()).trimmed();
            result.message = QStringLiteral("SMESH Body Fitting 失败(rc=%1)：%2").arg(rc).arg(result.stdErr);
        }
        return result;
    }

    static Result runMixed(const QVector<Request>& requests, const QVector<int>& volumeIds,
                           const QString& workDir, double meshSize, bool neighboursOnly,
                           const std::function<void(const QString&)>& progress, bool preferHex,
                           const QVector<LocalSizeControl>& localSizes,
                           const QVector<EdgeSegmentsControl>& edgeSegments,
                           const MixedBoundaryLayer& boundaryLayer,
                           const QVector<QPair<int,int>>& faceIndexUiPairs = {},
                           const QVector<int>& tetShapeIndices = {}, bool restrictTet = false,
                           const QVector<ScopedNetgenControl>& scopedNetgenControls = {},
                           const QVector<int>& mainSolidIndices = {})
    {
        Result result;
        result.library = findLibrary();
        if (requests.isEmpty() || requests.size() != volumeIds.size())
        {
            result.message = QStringLiteral("SMESH 混合剖分任务为空或编号不匹配");
            return result;
        }
        if (result.library.isEmpty())
        {
            result.message = QStringLiteral("未找到 CAE_SMESHBridge 动态库；SMESH Sweep 无法启动。");
            return result;
        }
        for (const Request& request : requests)
        {
            if (!QFileInfo(request.brepPath).isFile())
            {
                result.message = QStringLiteral("SMESH Sweep 找不到工作 BREP：%1").arg(request.brepPath);
                return result;
            }
            if (request.brepPath != requests.front().brepPath)
            {
                result.message = QStringLiteral("同一次 SMESH Sweep 必须共享同一份 OCC 工作 BREP。");
                return result;
            }
        }
        QDir dir(workDir);
        if (!QDir().mkpath(workDir)) { result.message = QStringLiteral("无法创建 SMESH 输出目录"); return result; }
        result.vtkPath = dir.filePath(preferHex ? QStringLiteral("smesh_hex_tet.vtk") : QStringLiteral("smesh_mixed.vtk"));
        result.sweepVtkPath = dir.filePath(QStringLiteral("smesh_sweep_preview.vtk"));
        result.reportPath = dir.filePath(QStringLiteral("conformity_report.txt"));
        QLibrary library(result.library);
        library.setLoadHints(QLibrary::PreventUnloadHint);
        if (!library.load())
        {
            result.message = QStringLiteral("CAE_SMESHBridge 加载失败：%1").arg(library.errorString());
            return result;
        }
        using AbiVersionFn = std::uint32_t (*)();
        using Fn = int (*)(const CaeSMESHMixedRequest*, CaeSMESHMixedResult*, char*, std::size_t);
        const auto abiVersion = reinterpret_cast<AbiVersionFn>(library.resolve("cae_smesh_abi_version"));
        const auto mixed = reinterpret_cast<Fn>(library.resolve(preferHex ? "cae_smesh_hex_tet" : "cae_smesh_mixed"));
        using ScopedFn = int (*)(const CaeSMESHScopedMixedRequest*, CaeSMESHMixedResult*, char*, std::size_t);
        const auto mixedScoped = reinterpret_cast<ScopedFn>(library.resolve("cae_smesh_mixed_with_scoped"));
        if (!abiVersion || abiVersion() != 14 || !mixed)
        {
            result.message = QStringLiteral("当前 CAE_SMESHBridge 版本不支持“扫掠 + 尺寸控制 + 边界层”组合；请重新编译本版本的 Bridge 后重启程序。");
            return result;
        }
        using PrecisionFn = int (*)(const CaeSMESHPrecisionMixedRequest*, CaeSMESHMixedResult*, char*, std::size_t);
        const auto mixedPrecision = reinterpret_cast<PrecisionFn>(library.resolve("cae_smesh_mixed_with_precision"));
        using BoundaryScopeFn = int (*)(const CaeSMESHBoundaryScopedMixedRequest*, CaeSMESHMixedResult*, char*, std::size_t);
        const auto mixedBoundaryScope = reinterpret_cast<BoundaryScopeFn>(library.resolve("cae_smesh_mixed_with_boundary_scope"));
        using MainScopeFn = int (*)(const CaeSMESHMainScopedMixedRequest*, CaeSMESHMixedResult*, char*, std::size_t);
        const auto mixedMainScope = reinterpret_cast<MainScopeFn>(library.resolve("cae_smesh_mixed_with_main_scope"));
        if (!mainSolidIndices.isEmpty() && !mixedMainScope) {
            result.message = QStringLiteral("当前 SMESH Bridge 缺少指定实体混合网格接口，请重新编译并更新动态库。");
            return result;
        }
        if (boundaryLayer.enabled && !boundaryLayer.boundarySolidIndices.isEmpty() && !mixedBoundaryScope) {
            result.message=QStringLiteral("当前 SMESH Bridge 缺少扫掠混合网格的单侧边界层接口，请更新动态库后重试；未忽略指定域。");
            return result;
        }
        const bool parentChordal=PublicVariables::instance().get(QStringLiteral("mesh.smesh.netgen.chordalErrorEnabled")).toBool();
        const QVariant parentErrorValue=PublicVariables::instance().get(QStringLiteral("mesh.smesh.netgen.chordalError"));
        const double parentError=parentErrorValue.isValid()?parentErrorValue.toDouble():1.0;
        const bool hasPrecision=parentChordal || std::any_of(scopedNetgenControls.begin(),scopedNetgenControls.end(),
            [](const auto& c){return c.chordalErrorEnabled>=0;});
        if(hasPrecision && !mixedPrecision) {
            result.message=QStringLiteral("当前 SMESH Bridge 缺少混合网格弦高接口，请更新动态库；未忽略设置。");
            return result;
        }
        if(!scopedNetgenControls.isEmpty() && !mixedScoped) {
            result.message=QStringLiteral("当前 SMESH Bridge 不支持混合网格的独立 SubMesh 参数，请重新编译并重启；未忽略节点设置。");
            return result;
        }
        result.available = true;
        const QByteArray brep = requests.front().brepPath.toUtf8();
        const QByteArray vtk = result.vtkPath.toUtf8();
        const QByteArray preview = result.sweepVtkPath.toUtf8();
        const QByteArray report = result.reportPath.toUtf8();
        std::vector<CaeSMESHSweepRequest> tasks;
        std::vector<std::int32_t> ids;
        for (int i = 0; i < requests.size(); ++i)
        {
            const auto& r = requests[i];
            CaeSMESHSweepRequest s{};
            s.volumeCenter = {r.volumeCenter.x(), r.volumeCenter.y(), r.volumeCenter.z()}; s.volumeMeasure = r.volumeMeasure;
            s.sourceCenter = {r.sourceCenter.x(), r.sourceCenter.y(), r.sourceCenter.z()}; s.sourceMeasure = r.sourceMeasure;
            s.targetCenter = {r.targetCenter.x(), r.targetCenter.y(), r.targetCenter.z()}; s.targetMeasure = r.targetMeasure;
            s.layers = r.layers; s.sourceSize = r.sourceSize; s.quadrangleSource = r.quadrangleSource; s.tolerance = r.tolerance;
            s.volumeShapeIndex = r.volumeShapeIndex;
            s.sourceShapeIndex = r.sourceShapeIndex;
            s.targetShapeIndex = r.targetShapeIndex;
            tasks.push_back(s); ids.push_back(volumeIds[i]);
        }
        std::vector<CaeSMESHLocalSizeControl> localPayload;
        localPayload.reserve(localSizes.size());
        for (const auto& c : localSizes)
        {
            CaeSMESHLocalSizeControl out{};
            out.dimension = c.dimension;
            out.center = {c.center.x(), c.center.y(), c.center.z()};
            out.measure = c.measure;
            out.targetSize = c.targetSize;
            out.shapeIndex = c.shapeIndex;
            localPayload.push_back(out);
        }
        std::vector<CaeSMESHEdgeSegmentsControl> edgePayload;
        edgePayload.reserve(edgeSegments.size());
        for (const auto& c : edgeSegments)
        {
            CaeSMESHEdgeSegmentsControl out{};
            out.center = {c.center.x(), c.center.y(), c.center.z()};
            out.measure = c.measure;
            out.divisions = c.divisions;
            out.bias = c.bias;
            out.shapeIndex = c.shapeIndex;
            edgePayload.push_back(out);
        }
        std::vector<CaeSMESHViscousFace> wallPayload;
        wallPayload.reserve(boundaryLayer.walls.size());
        for (const auto& wall : boundaryLayer.walls)
        {
            CaeSMESHViscousFace out{};
            out.center = {wall.center.x(), wall.center.y(), wall.center.z()};
            out.measure = wall.measure;
            out.shapeIndex = wall.shapeIndex;
            wallPayload.push_back(out);
        }

        std::vector<std::int32_t> sourceFacePairs;
        sourceFacePairs.reserve(faceIndexUiPairs.size() * 2);
        for (const auto& pair : faceIndexUiPairs)
        {
            if (pair.first <= 0 || pair.second <= 0) continue;
            sourceFacePairs.push_back(pair.first);
            sourceFacePairs.push_back(pair.second);
        }
        CaeSMESHMixedRequest req{};
        req.brepPathUtf8 = brep.constData(); req.vtkPathUtf8 = vtk.constData();
        req.sweepVtkPathUtf8 = preview.constData(); req.reportPathUtf8 = report.constData();
        req.sweeps = tasks.data(); req.volumeUiIds = ids.data(); req.sweepCount = int(tasks.size());
        req.meshSize = meshSize; req.tolerance = requests.front().tolerance;
        // Reuse NETGEN controls for all mixed non-Sweep regions and source faces.
        // Keep the Sweep source size itself independent from the Tet target size.
        auto config = [](const char* name, const QVariant& fallback) {
            const QVariant stored = PublicVariables::instance().get(QString::fromLatin1(name));
            return stored.isValid() ? stored : fallback;
        };
        const int fineness = config("mesh.smesh.netgen.fineness", 2).toInt();
        const bool automaticMin = config("mesh.smesh.netgen.automaticMinSize", true).toBool();
        const double globalMin = config("mesh.global.lenMin", 0.0).toDouble();
        req.netgenMinSize = automaticMin ? 0.0 : std::min(meshSize, globalMin);
        req.netgenFineness = std::clamp(fineness, 0, 5);
        req.netgenSurfaceCurvature = config("mesh.smesh.netgen.surfaceCurvature", true).toBool() ? 1 : 0;
        req.netgenOptimize = config("mesh.smesh.netgen.optimize", true).toBool() ? 1 : 0;
        req.netgenGrowthRate = config("mesh.smesh.netgen.growthRate", 0.3).toDouble();
        req.netgenNbSegPerEdge = config("mesh.smesh.netgen.nbSegPerEdge", 1.0).toDouble();
        req.netgenNbSegPerRadius = config("mesh.smesh.netgen.nbSegPerRadius", 2.0).toDouble();
        req.localSizes = localPayload.empty() ? nullptr : localPayload.data();
        req.localSizeCount = int(localPayload.size());
        req.edgeSegments = edgePayload.empty() ? nullptr : edgePayload.data();
        req.edgeSegmentCount = int(edgePayload.size());
        req.faceIndexUiPairs = sourceFacePairs.empty() ? nullptr : sourceFacePairs.data();
        req.faceIndexUiPairCount = int(sourceFacePairs.size() / 2);
        std::vector<std::int32_t> tetIndices;
        tetIndices.reserve(tetShapeIndices.size());
        for (int index : tetShapeIndices) tetIndices.push_back(index);
        req.tetShapeIndices = tetIndices.empty() ? nullptr : tetIndices.data();
        req.tetShapeIndexCount = static_cast<std::int32_t>(tetIndices.size());
        req.restrictTetToSelection = restrictTet ? 1 : 0;
        req.boundaryLayerEnabled = boundaryLayer.enabled ? 1 : 0;
        req.walls = wallPayload.empty() ? nullptr : wallPayload.data();
        req.wallCount = int(wallPayload.size());
        req.firstHeight = boundaryLayer.firstHeight;
        req.totalThickness = boundaryLayer.totalThickness;
        req.boundaryLayers = boundaryLayer.layers;
        req.stretchFactor = boundaryLayer.stretchFactor;
        req.automaticWall = boundaryLayer.automaticWall ? 1 : 0;
        req.selectedWallsToIgnore = boundaryLayer.selectedWallsToIgnore ? 1 : 0;
        req.neighboursOnly = neighboursOnly;
        req.progressContext = const_cast<std::function<void(const QString&)>*>(&progress);
        req.progress = [](void* context, const char* message) {
            try { const auto& fn = *static_cast<std::function<void(const QString&)>*>(context); if (fn) fn(QString::fromUtf8(message)); }
            catch (...) { /* Never unwind across the DLL's C callback. */ }
        };

        auto extrusionMethodName = [](int method) -> QString
        {
            switch (method)
            {
            case 0: return QStringLiteral("Surface Offset + Smooth");
            case 1: return QStringLiteral("Face Offset");
            case 2: return QStringLiteral("Node Offset");
            default: return QStringLiteral("自动");
            }
        };
        auto isViscousConstructionFailure = [](const QString& message)
        {
            const QString m = message.toLower();
            return m.contains(QStringLiteral("viscous")) ||
                   m.contains(QStringLiteral("not yet supported case")) ||
                   m.contains(QStringLiteral("can't shrink")) ||
                   m.contains(QStringLiteral("cannot shrink")) ||
                   m.contains(QStringLiteral("boundary mesh is overlapping"));
        };

        QByteArray error(16384, '\0');
        std::vector<CaeSMESHScopedNetgenControl> scopedPayload;
        for(const auto& c:scopedNetgenControls) {
            CaeSMESHScopedNetgenControl out{};out.solidShapeIndex=c.solidShapeIndex;
            out.fineness=c.fineness;out.surfaceCurvature=c.surfaceCurvature;out.optimize=c.optimize;
            out.automaticMinSize=c.automaticMinSize;out.manualMinSize=c.manualMinSize;out.growthRate=c.growthRate;out.nbSegPerEdge=c.nbSegPerEdge;out.nbSegPerRadius=c.nbSegPerRadius;
            scopedPayload.push_back(out);
        }
        std::vector<CaeSMESHScopedSurfacePrecision> precisionPayload;
        for(const auto& c:scopedNetgenControls)if(c.chordalErrorEnabled>=0)
            precisionPayload.push_back({c.solidShapeIndex,c.chordalErrorEnabled,c.chordalError});
        QStringList autoDiagnostics;
        int usedExtrusionMethod = boundaryLayer.extrusionMethod;
        std::vector<std::int32_t> boundaryIndices(boundaryLayer.boundarySolidIndices.begin(),
                                                 boundaryLayer.boundarySolidIndices.end());
        std::vector<std::int32_t> mainIndices(mainSolidIndices.begin(), mainSolidIndices.end());

        auto invokeMixed = [&](int method) -> bool
        {
            req.extrusionMethod = method; // Bridge ABI only receives concrete 0/1/2 values.
            error.fill('\0');
            result.mixed = CaeSMESHMixedResult{};
            QFile::remove(result.vtkPath);
            QFile::remove(result.sweepVtkPath);
            QFile::remove(result.reportPath);
            if (!mainIndices.empty()) {
                CaeSMESHMainScopedMixedRequest scoped{};
                auto& b = scoped.boundary;
                auto& precise = b.precision;
                precise.scoped.parameters = req;
                precise.scoped.scopedNetgenControls = scopedPayload.empty() ? nullptr : scopedPayload.data();
                precise.scoped.scopedNetgenCount = int(scopedPayload.size());
                precise.scoped.preferHex = preferHex ? 1 : 0;
                precise.chordalErrorEnabled = parentChordal ? 1 : 0;
                precise.chordalError = parentError;
                precise.controls = precisionPayload.empty() ? nullptr : precisionPayload.data();
                precise.controlCount = int(precisionPayload.size());
                b.boundarySolidIndices = boundaryIndices.empty() ? nullptr : boundaryIndices.data();
                b.boundarySolidCount = int(boundaryIndices.size());
                scoped.mainSolidIndices = mainIndices.data();
                scoped.mainSolidCount = int(mainIndices.size());
                return mixedMainScope(&scoped, &result.mixed, error.data(), error.size()) == 0;
            }
            if(boundaryLayer.enabled && !boundaryIndices.empty()) {
                CaeSMESHBoundaryScopedMixedRequest scoped{};
                auto& precise=scoped.precision;precise.scoped.parameters=req;
                precise.scoped.scopedNetgenControls=scopedPayload.empty()?nullptr:scopedPayload.data();
                precise.scoped.scopedNetgenCount=int(scopedPayload.size());precise.scoped.preferHex=preferHex?1:0;
                precise.chordalErrorEnabled=parentChordal?1:0;precise.chordalError=parentError;
                precise.controls=precisionPayload.empty()?nullptr:precisionPayload.data();precise.controlCount=int(precisionPayload.size());
                scoped.boundarySolidIndices=boundaryIndices.data();scoped.boundarySolidCount=int(boundaryIndices.size());
                return mixedBoundaryScope(&scoped,&result.mixed,error.data(),error.size())==0;
            }
            if(hasPrecision) {
                CaeSMESHPrecisionMixedRequest precise{};precise.scoped.parameters=req;
                precise.scoped.scopedNetgenControls=scopedPayload.empty()?nullptr:scopedPayload.data();
                precise.scoped.scopedNetgenCount=int(scopedPayload.size());precise.scoped.preferHex=preferHex?1:0;
                precise.chordalErrorEnabled=parentChordal?1:0;precise.chordalError=parentError;
                precise.controls=precisionPayload.empty()?nullptr:precisionPayload.data();precise.controlCount=int(precisionPayload.size());
                return mixedPrecision(&precise,&result.mixed,error.data(),error.size())==0;
            }
            if(!scopedPayload.empty()) {
                CaeSMESHScopedMixedRequest scoped{};scoped.parameters=req;
                scoped.scopedNetgenControls=scopedPayload.data();scoped.scopedNetgenCount=int(scopedPayload.size());
                scoped.preferHex=preferHex?1:0;
                return mixedScoped(&scoped,&result.mixed,error.data(),error.size())==0;
            }
            return mixed(&req, &result.mixed, error.data(), error.size()) == 0;
        };

        if (boundaryLayer.enabled && boundaryLayer.extrusionMethod < 0)
        {
            const int methods[] = {0, 1, 2};
            result.ok = false;
            for (int method : methods)
            {
                if (progress)
                    progress(QStringLiteral("[边界层] 混合网格尝试官方挤出方法：%1")
                                 .arg(extrusionMethodName(method)));
                result.ok = invokeMixed(method);
                const QString diagnostic = QString::fromUtf8(error.constData()).trimmed();
                if (result.ok)
                {
                    usedExtrusionMethod = method;
                    if (progress)
                        progress(QStringLiteral("[边界层] 自动模式成功，采用：%1")
                                     .arg(extrusionMethodName(method)));
                    break;
                }

                autoDiagnostics << QStringLiteral("%1: %2")
                                       .arg(extrusionMethodName(method), diagnostic);
                if (progress)
                    progress(QStringLiteral("[边界层][诊断] %1 失败：%2")
                                 .arg(extrusionMethodName(method), diagnostic));

                // Only retry failures that can reasonably depend on the viscous
                // extrusion method. Geometry mapping, DLL and generic Sweep/Tet
                // failures should not be hidden by two expensive full reruns.
                if (!isViscousConstructionFailure(diagnostic))
                    break;
            }
        }
        else
        {
            usedExtrusionMethod = boundaryLayer.extrusionMethod;
            result.ok = invokeMixed(boundaryLayer.extrusionMethod);
        }

        const auto& counts = result.mixed.elements;
        result.nodes = counts.nodes; result.hexahedra = counts.hexahedra; result.prisms = counts.prisms;
        result.tetrahedra = counts.tetrahedra; result.pyramids = counts.pyramids;
        result.message = result.ok
            ? QStringLiteral("SMESH 混合网格：Sweep=%1，Tet 区=%2；Hex=%3，Prism=%4，Tet=%5，Pyramid=%6。\n接口面=%7，匹配面单元=%8/%9，异常=%10。")
              .arg(result.mixed.sweptVolumes).arg(result.mixed.tetVolumes).arg(result.hexahedra).arg(result.prisms)
              .arg(result.tetrahedra).arg(result.pyramids).arg(result.mixed.interfaceFaces)
              .arg(result.mixed.matchedInterfaceElements).arg(result.mixed.interfaceElements).arg(result.mixed.badInterfaceElements)
            : QStringLiteral("SMESH 混合剖分失败：%1\n原生计算完成的子域：Sweep=%2，Tet=%3；整体未通过验收，未发布正式网格。")
                .arg(QString::fromUtf8(error.constData())).arg(result.mixed.sweptVolumes).arg(result.mixed.tetVolumes);
        if (boundaryLayer.enabled && boundaryLayer.extrusionMethod < 0)
        {
            if (result.ok)
                result.message += QStringLiteral("\n边界层自动挤出：采用 %1。").arg(extrusionMethodName(usedExtrusionMethod));
            else if (!autoDiagnostics.isEmpty())
                result.message += QStringLiteral("\n边界层自动挤出已尝试：%1。详细失败原因见日志。")
                                      .arg(autoDiagnostics.size() == 3
                                               ? QStringLiteral("Surface Offset + Smooth / Face Offset / Node Offset")
                                               : QStringLiteral("%1 种官方方法").arg(autoDiagnostics.size()));
        }
        if (result.ok && !result.mixed.interfaceElements)
            result.message += QStringLiteral("\n当前范围没有共享接口，不能据此证明 Sweep/Tet 共形。");
        if (preferHex && result.ok)
            result.message += QStringLiteral("\n起始面四边形扫掠生成六面体，三角形扫掠生成棱柱；剩余域使用四面体，接口允许金字塔过渡。");
        if (result.ok && boundaryLayer.enabled)
            result.message += QStringLiteral("\n边界层：已与 Sweep/Tet 在同一次混合网格任务中生成。");
        result.message += QStringLiteral("\n报告：%1").arg(QDir::toNativeSeparators(result.reportPath));
        return result;
    }
};

// The runner codec is included *after* the complete SmeshRuntime type. Keeping
// this in the header avoids adding a new static library to the existing plugin.
#include "SmeshNetgenJobCodec.h"

inline SmeshRuntime::Result SmeshRuntime::runIsolatedTrial(
    const NetgenRequest& request, const QString& workDir,
    const std::function<void(const QString&)>& progress)
{
    Result failed;
    failed.vtkPath = QDir(workDir).filePath(QStringLiteral("mesh.vtk"));
    const QString runner = findTrialRunner();
    if (runner.isEmpty()) {
        failed.message = QStringLiteral("未找到 NETGEN 独立计算进程，请重新编译并部署 CAE_SMESHNetgenRunner。");
        return failed;
    }
    if (!QDir().mkpath(workDir)) {
        failed.message = QStringLiteral("无法建立局部试划分目录");
        return failed;
    }
    const QString requestPath = QDir(workDir).filePath(QStringLiteral("smesh.trial.request.bin"));
    const QString resultPath = QDir(workDir).filePath(QStringLiteral("smesh.trial.result.bin"));
    QFile::remove(resultPath);
    if (!SmeshNetgenJobCodec::saveRequest(requestPath, request)) {
        failed.message = QStringLiteral("无法保存 NETGEN 试划分请求");
        return failed;
    }
    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.setWorkingDirectory(QCoreApplication::applicationDirPath());
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("CAE_SMESH_RUNNER_CHILD"), QStringLiteral("1"));
    env.insert(QStringLiteral("CAE_SMESH_BRIDGE_DLL"), findLibrary());
    proc.setProcessEnvironment(env);
    proc.start(runner, {requestPath, resultPath, workDir});
    if (!proc.waitForStarted(10000)) {
        failed.message = QStringLiteral("NETGEN 独立计算进程启动失败：%1").arg(proc.errorString());
        return failed;
    }
    if (progress) progress(QStringLiteral("[SMESH终止] 此次独立试划分在子进程中执行，可随时终止，不会杀死主程序。"));
    QByteArray output;
    auto drain = [&] {
        output += proc.readAll();
        int end = 0;
        while ((end = output.indexOf('\n')) >= 0) {
            const QByteArray row = output.left(end).trimmed();
            output.remove(0, end + 1);
            if (!row.isEmpty() && progress) progress(QString::fromUtf8(row));
        }
        if (output.size() > 1024 * 1024) output.clear();
    };
    while (proc.state() != QProcess::NotRunning) {
        if (immediateCancelFlag().load(std::memory_order_acquire)) {
            proc.kill();
            proc.waitForFinished(5000);
            QFile::remove(resultPath);
            failed.message = QStringLiteral("SMESH_CANCELLED: 已立即结束独立 NETGEN 计算进程；未发布本次结果");
            return failed;
        }
        proc.waitForReadyRead(100);
        drain();
    }
    drain();
    if (!output.trimmed().isEmpty() && progress) progress(QString::fromUtf8(output.trimmed()));
    Result result;
    if (!SmeshNetgenJobCodec::loadResult(resultPath, result)) {
        failed.message = QStringLiteral("NETGEN 子进程退出但未返回有效计算结果（退出码 %1）。")
            .arg(proc.exitCode());
        return failed;
    }
    if (immediateCancelFlag().load(std::memory_order_acquire)) {
        failed.message = QStringLiteral("SMESH_CANCELLED: 用户终止了试划分，未发布结果");
        return failed;
    }
    return result;
}
