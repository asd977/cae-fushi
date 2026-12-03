#include "MeshGlobalWorker.h"
#include "NetgenSizing.h"
#include "MeshFaceSizePolicy.h"
#include "GmshSizing.h"
#include "MeshingPlan.h"
#include "SmeshRuntime.h"
#include "SmeshFailureExplanation.h"
#include "SmeshShapeIndexMap.h"
#include "../MeshElementTypes.h"
#include "../MeshGridIO.h"

#include <QByteArray>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <QVector>

#include <stdexcept>
#include <cmath>
#include <gmsh.h>

#include <TopExp.hxx>
#include <TopoDS.hxx>

#include <vtkCell.h>
#include <vtkUnstructuredGrid.h>

#include <algorithm>
#include <set>
#include <vector>


MeshGlobalWorker::MeshGlobalWorker(Params p, QObject* parent)
	: MeshWorkerBase(std::move(p), parent)
{
}

void MeshGlobalWorker::run()
{
	QElapsedTimer totalTimer;
	totalTimer.start();
	qint64 previousElapsed = 0;
	QJsonObject timings;
	auto recordStage = [&](const QString& name) {
		const qint64 elapsed = totalTimer.elapsed();
		timings[name] = elapsed - previousElapsed;
		previousElapsed = elapsed;
		emit log(QStringLiteral("[网格耗时] %1：%2 秒；累计 %3 秒")
			.arg(name).arg(timings[name].toDouble() / 1000.0, 0, 'f', 2)
			.arg(elapsed / 1000.0, 0, 'f', 2));
	};
	try
	{
		emit log("开始生成网格...");

		const MeshingPlan plan = MeshingRouter::resolveGlobal(m_p);
		if (!plan.valid)
			throw std::runtime_error(plan.error.toStdString());

		emit log(QStringLiteral("[网格参数] %1 | 后端=%2").arg(plan.methodName).arg(plan.backendName));
		emit log(QStringLiteral("[网格方案] %1").arg(plan.workflowHint));

		// Route exactly once from the resolved plan. Boundary-layer controls never
		// mutate an already generated Gmsh mesh into an SMESH mesh afterwards.
		if (plan.backend == MeshingBackendKind::SmeshNetgen &&
			plan.method == MeshingMethodKind::Global3DWithViscousLayers)
		{
			runSmeshViscousLayers();
			return;
		}
		if (plan.backend == MeshingBackendKind::SmeshNetgen &&
			plan.method == MeshingMethodKind::Global3D)
		{
			runSmeshNetgenTet();
			return;
		}
		double effectiveMinimum = 0;
		QString sizingError;
		if (!GmshSizing::resolveMinimum(m_p.gmshAutomaticMinSize, m_p.lenMin,
			m_p.lenMax, m_p.sizeFactor, m_p.gmshCurvatureElements, effectiveMinimum, sizingError))
			throw std::runtime_error(sizingError.toStdString());
		if (m_p.dimension == 3 && !GmshSizing::validSurfaceAlgorithm(m_p.gmshSurfaceAlgorithm))
			throw std::runtime_error("Gmsh boundary surface algorithm must be 1, 2, 5 or 6.");
        if (m_p.gmshExtendFromBoundary != 0 && m_p.gmshExtendFromBoundary != 1 && m_p.gmshExtendFromBoundary != -2 && m_p.gmshExtendFromBoundary != 3)
            throw std::runtime_error("Gmsh boundary size propagation must be 0, 1, -2 or 3.");
        if(m_p.gmshExtendFromBoundary==3&&(!std::isfinite(m_p.gmshTransitionDistanceFactor)||m_p.gmshTransitionDistanceFactor<=0||!std::isfinite(m_p.lenMax*m_p.gmshTransitionDistanceFactor)))
            throw std::runtime_error("Gmsh transition distance must be finite and positive.");
		m_p.lenMin = effectiveMinimum; // worker copy only; saved manual value remains intact

		// Acquire on the worker thread before the first Gmsh call. The native
		// SMESH routes above do not use this process-global runtime.
		GmshRuntime::Exclusive runtime(false);
		if (!runtime.acquired())
		{
			emit finishedFail(QStringLiteral("已有 Gmsh 网格任务正在执行，请等待当前任务结束后再试。"));
			return;
		}

		ensureGmshInitialized();
		// A failed run must never leave an old CAD->mesh mapping available for
		// accidental reuse by a later mesh import.
		QFile::remove(QDir(m_tempDirPath).filePath(QStringLiteral("mesh_geometry_binding.json")));
		QFile::remove(QDir(m_tempDirPath).filePath(QStringLiteral("mesh_topology_mapping.json")));
		recordStage(QStringLiteral("准备与初始化"));

        gmsh::clear();
        gmsh::model::add("global_mesh");
        gmsh::option::setNumber("Geometry.Tolerance", m_p.tolerance);
        importNativeGeometry(true);
        recordStage(QStringLiteral("共形拓扑与原生几何导入"));

		// 3、构建映射并创建物理组
		buildUiMappings();
		createPhysicalGroupsAllDims();
		recordStage(QStringLiteral("几何编号与分组"));

		// 4、设置 Gmsh 原生尺寸规则和局部控制。
		setupGlobalMeshOptions();
		applyGlobalLocalControls();
		recordStage(QStringLiteral("尺寸与局部控制"));

		// 5、生成网格
		generateMesh();
		recordStage(QStringLiteral("划分与质量检查"));

		// 6、导出结果
		exportResults();
		recordStage(QStringLiteral("文件导出"));
		QJsonObject report;
		report["stage_ms"] = timings;
		report["total_ms"] = totalTimer.elapsed();
		report["algorithm"] = m_p.algorithm;
		report["max_size"] = m_p.lenMax;
		report["min_size"] = m_p.lenMin;
		report["automatic_min_size"] = m_p.gmshAutomaticMinSize;
		report["curvature_elements"] = m_p.gmshCurvatureElements;
        report["surface_algorithm"] = m_p.gmshSurfaceAlgorithm;
        report["extend_from_boundary"] = m_p.gmshExtendFromBoundary;
        report["transition_distance_factor"] = m_p.gmshTransitionDistanceFactor;
		report["size_factor"] = m_p.sizeFactor;
		double threadCount = 1;
		std::string buildInfo;
		gmsh::option::getNumber("General.NumThreads", threadCount);
		gmsh::option::getString("General.BuildOptions", buildInfo);
		report["threads"] = threadCount;
		report["gmsh_build_options"] = QString::fromStdString(buildInfo);
		QSaveFile timingFile(QDir(m_tempDirPath).filePath(QStringLiteral("mesh_generation_timing.json")));
		if (timingFile.open(QIODevice::WriteOnly))
		{
			const auto bytes = QJsonDocument(report).toJson(QJsonDocument::Indented);
			if (timingFile.write(bytes) == bytes.size()) timingFile.commit();
		}

		emit log("网格生成完成");
		// Result import also uses Gmsh; release the generation gate before
		// notifying consumers, just as the single-entity worker does.
		runtime.release();
		emit finishedOK(m_tempMshPath, m_tempVtkPath, m_tempNasPath);
	}
	catch (const std::exception& e)
	{
		const QString message = QString::fromUtf8(e.what());
		if (message.startsWith(QStringLiteral("USER:")))
			emit finishedFail(message.mid(5));
		else
			emit finishedFail(QString("异常：%1").arg(message));
	}
	catch (...)
	{
		emit finishedFail("未知异常。");
	}
}

void MeshGlobalWorker::runSmeshNetgenTet()
{
    runSmeshNetgen(false);
}

void MeshGlobalWorker::runSmeshViscousLayers()
{
    runSmeshNetgen(true);
}

void MeshGlobalWorker::runSmeshNetgen(bool withBoundaryLayer)
{
    if (m_p.inputStepPath.isEmpty() || !QFileInfo::exists(m_p.inputStepPath))
        throw std::runtime_error(QString("SMESH NETGEN BREP 不存在：%1").arg(m_p.inputStepPath).toStdString());
    if (!m_p.inputStepPath.endsWith(QStringLiteral(".brep"), Qt::CaseInsensitive))
        throw std::runtime_error("SMESH NETGEN 当前要求 Base_Geometry 导出的 ExportedModel.brep");

    const SmeshShapeIndexMap shapeMap = SmeshShapeIndexMap::load(m_p.inputStepPath);
    if (!shapeMap.valid())
        throw std::runtime_error(shapeMap.error().toStdString());
    auto mappedIndex = [&](int dim, int uiId) {
        const int index = shapeMap.requireIndex(dim, uiId);
        if (!index) throw std::runtime_error(QStringLiteral("SMESH 几何 #%1（维度%2）不存在于 BREP 中，请重新选择。")
                                              .arg(uiId).arg(dim).toStdString());
        return index;
    };
    SmeshRuntime::NetgenRequest req;
    req.brepPath = m_p.inputStepPath;
    // Only pure NETGEN Tet uses the incremental native SMESH Mesh cache.
    // ViscousLayers and mixed Sweep have separate algorithms and remain stateless.
    if (!withBoundaryLayer) {
        // Standalone trial results must never seed or reuse the native
        // incremental session of a Mesh whose parent sizing is unspecified.
        req.meshSessionId = m_p.smeshIsolatedTetPreview ? QString() : m_p.meshPlanUuid;
        req.resetSession = m_p.smeshResetParentMesh;
    }
    req.selectedSolidIndices = m_p.smeshSelectedSolidIndices;
    req.mainSolidIndices = m_p.smeshMainSolidIndices;
    req.autoPartition = m_p.smeshAutoPartition;
    const double factor = std::max(1.0e-12, m_p.sizeFactor);
    req.maxSize = std::max(1.0e-12, m_p.lenMax * factor);
    QString sizingError;
    if (!NetgenSizing::resolveMinimum(m_p.netgenAutomaticMinSize, m_p.netgenFineness,
            m_p.lenMin, m_p.lenMax, m_p.sizeFactor, req.minSize, sizingError))
        throw std::runtime_error(sizingError.toStdString());
    req.optimize = m_p.netgenOptimize;
    req.surfaceCurvature = m_p.netgenSurfaceCurvature;
    req.chordalErrorEnabled = m_p.netgenChordalErrorEnabled;
    req.chordalError = m_p.netgenChordalError;
    if (req.chordalErrorEnabled) {
        if (!std::isfinite(req.chordalError) || req.chordalError <= 0.0)
            throw std::runtime_error("NETGEN 曲面弦高误差必须为有效的正数。");
        emit log(QStringLiteral("[SMESH曲面精度] 原生弦高误差=%1（模型长度单位）；最小尺寸仍可限制该条件。").arg(req.chordalError,0,'g',10));
    }
    req.automaticMinSize = m_p.netgenAutomaticMinSize;
    req.surfaceElementLimit = m_p.netgenSurfaceElementLimit;
    // Only exposed NETGENPlugin hypothesis controls enter this request.
    req.fineness = std::clamp(m_p.netgenFineness, 0, 5);
    req.growthRate = std::max(1.0e-6, m_p.netgenGrowthRate);
    req.nbSegPerEdge = std::max(1.0e-6, m_p.netgenNbSegPerEdge);
    req.nbSegPerRadius = std::max(1.0e-6, m_p.netgenNbSegPerRadius);
    req.tolerance = std::max(1.0e-12, m_p.tolerance);
    req.boundaryLayerEnabled = withBoundaryLayer;

    static const QStringList precisionNames = {QStringLiteral("很粗"), QStringLiteral("粗"),
        QStringLiteral("标准"), QStringLiteral("细"), QStringLiteral("很细"), QStringLiteral("自定义")};
    const QString rootSizingSource = m_p.netgenParentSizingExplicit
        ? QStringLiteral("父 Mesh 显式设置")
        : (m_p.smeshIsolatedTetPreview
            ? QStringLiteral("当前 SubMesh 独立试算，不提供其他实体的默认值")
            : QStringLiteral("旧版基础网格设置（请检查父 Mesh 配置）"));
    emit log(QStringLiteral("[SMESH表面尺寸来源][%6] Max=%1，Min=%2，Fineness=%3，曲率=%4，优化=%5。各 SubMesh 的实际参数请看[SMESH实际参数]。")
        .arg(req.maxSize, 0, 'g', 8).arg(m_p.netgenAutomaticMinSize
            ? QStringLiteral("自动（由网格器根据几何确定）") : QString::number(req.minSize, 'g', 8))
        .arg(precisionNames[req.fineness])
        .arg(req.surfaceCurvature ? QStringLiteral("开启") : QStringLiteral("关闭"))
        .arg(req.optimize ? QStringLiteral("开启") : QStringLiteral("关闭"))
        .arg(rootSizingSource));
    if (req.fineness == 5)
        emit log(QStringLiteral("[SMESH参数] 自定义尺寸过渡率=%1，每边分段密度=%2，每曲率半径分段=%3。")
            .arg(req.growthRate, 0, 'g', 8).arg(req.nbSegPerEdge, 0, 'g', 8).arg(req.nbSegPerRadius, 0, 'g', 8));

    // Normal UI controls always resolve via the source-BREP topology index.
    // Never integrate CAD mass properties to build redundant center/measure
    // signatures. A missing mapping is an error, not a fuzzy nearest-match.
    auto useTopology = [&](int dim, int uiId, QVector3D& center, double& measure) {
        const int brepIndex = mappedIndex(dim, uiId);
        center = QVector3D();
        measure = 0.0; // Signals "topology index only" to the SMESH bridge.
        return brepIndex;
    };

    // Edge rules -> Regular_1D + NumberOfSegments SubMesh.
    for (const auto& r : m_p.edgeRules)
    {
        const auto ids = parseIdSet(r.edgeIds);
        for (int id : ids)
        {
            SmeshRuntime::EdgeSegmentsControl c;
            c.shapeIndex = useTopology(1, id, c.center, c.measure);
            c.divisions = std::max(1, r.divisions);
            c.bias = (std::isfinite(r.bias) && r.bias > 0.0) ? r.bias : 1.0;
            req.edgeSegments.push_back(c);
        }
    }

    auto appendSizeControls = [&](int dim, const QString& idsText, double localFactor,
                                  int minimumMode = -1, double manualMinimum = 0.0)
    {
        if (!MeshFaceSizePolicy::valid(localFactor) || (dim != 2 && localFactor <= 0.0))
            throw std::runtime_error("SMESH 局部网格尺寸无效");
        if (dim == 2 && (minimumMode < -1 || minimumMode > 1))
            throw std::runtime_error("SMESH 局部面最小尺寸模式无效（仅支持继承、自动或手动）。");
        const bool absolute = dim == 2 && MeshFaceSizePolicy::absolute(localFactor);
        // A new absolute face target is in CAD coordinates and does not track
        // parent sizeFactor; old positive values retain their relative meaning.
        const double requested = absolute
            ? MeshFaceSizePolicy::target(localFactor, m_p.lenMax)
            : m_p.lenMax * factor * localFactor;
        const double domainMax = m_p.lenMax * factor;
        if (!std::isfinite(requested) || requested <= 0.0 ||
            !std::isfinite(domainMax) || domainMax <= 0.0)
            throw std::runtime_error("SMESH 局部目标尺寸必须是有限正数。");
        // A Face Hypothesis is a native geometry override, not a cap on the
        // parent 3D size. Do NOT clamp a Face target to the parent Max/Min:
        // doing so made e.g. a requested Face size 3 become 5 when parent Min=5.
        // Native NETGEN may still introduce transition elements nearby.
        const double target = dim == 2 ? requested
            : std::max(1.0e-12, std::min(domainMax, requested));
        if (dim == 2 && minimumMode == 1 &&
            (!std::isfinite(manualMinimum) || manualMinimum <= 0.0 ||
             !std::isfinite(absolute ? manualMinimum : manualMinimum * factor) ||
             (absolute ? manualMinimum : manualMinimum * factor) > target))
            throw std::runtime_error("SMESH 局部面最小尺寸不得超过该面目标最大尺寸。");
        const auto ids = parseIdSet(idsText);
        for (int id : ids)
        {
            SmeshRuntime::LocalSizeControl c;
            c.dimension = dim;
            c.shapeIndex = useTopology(dim, id, c.center, c.measure);
            c.targetSize = target;
            req.localSizes.push_back(c);
        }
    };

    for (const auto& r : m_p.faceRules) {
        appendSizeControls(2, r.faceIds, r.localSizeFactor,r.minimumSizeMode,r.manualMinimumSize);
        for (int id : parseIdSet(r.faceIds))
            if (r.minimumSizeMode >= 0) req.faceMinimums.append({mappedIndex(2,id),r.minimumSizeMode,
                MeshFaceSizePolicy::absolute(r.localSizeFactor) ? r.manualMinimumSize : r.manualMinimumSize * factor});
        if (r.curvatureRefine) {
            if (r.curvatureElementsPer2Pi < 3 || r.curvatureElementsPer2Pi > 1000)
                throw std::runtime_error("SMESH 局部曲率圆周分段数必须为 3～1000。");
            for (int id : parseIdSet(r.faceIds))
                req.faceCurvatures.append({mappedIndex(2, id), r.curvatureElementsPer2Pi});
        }
    }
    for (const auto& r : m_p.volumeRules)
        for (int id : parseIdSet(r.volumeIds))
            if (!m_p.smeshTetSizeByUiId.contains(id))
                appendSizeControls(3, QString::number(id), r.localSizeFactor);
    // Absolute Tet-operation sizes may coarsen or refine their solids independently.
    for (auto it = m_p.smeshTetSizeByUiId.cbegin(); it != m_p.smeshTetSizeByUiId.cend(); ++it)
    {
        SmeshRuntime::LocalSizeControl c;
        c.dimension = 3;
        c.shapeIndex = useTopology(3, it.key(), c.center, c.measure);
        c.targetSize = it.value();
        if (!std::isfinite(c.targetSize) || c.targetSize <= 0.0)
            throw std::runtime_error("Invalid Tet operation size");
        req.localSizes.push_back(c);
    }
    QVector<int> optionOrder=m_p.smeshTetPriorityUiIds;
    for(auto it=m_p.smeshTetOptionsByUiId.cbegin();it!=m_p.smeshTetOptionsByUiId.cend();++it)
        if(!optionOrder.contains(it.key()))optionOrder.append(it.key());
    QMap<int, int> uiIdByNativeSolid;
    for (int uiId : optionOrder)
    {
        if (!m_p.smeshTetOptionsByUiId.contains(uiId))
            throw std::runtime_error(QStringLiteral("SMESH 分域优先级中存在无参数的实体 UI ID=%1；请从父 Mesh 重新生成。")
                .arg(uiId).toStdString());
        const auto settings=m_p.smeshTetOptionsByUiId.value(uiId);
        SmeshRuntime::ScopedNetgenControl control;
        control.solidShapeIndex = mappedIndex(3, uiId);
        if (uiIdByNativeSolid.contains(control.solidShapeIndex))
            throw std::runtime_error(QStringLiteral("SMESH 分域映射重复：UI 实体 %1 和 %2 都指向 BREP Solid #%3。请重新导出或刷新几何映射。")
                .arg(uiIdByNativeSolid.value(control.solidShapeIndex)).arg(uiId)
                .arg(control.solidShapeIndex).toStdString());
        uiIdByNativeSolid.insert(control.solidShapeIndex, uiId);
        control.fineness = settings.fineness;
        control.surfaceCurvature = settings.surfaceCurvature;
        // A volume-only operation cannot replace the parent surface policy.
        control.chordalErrorEnabled = settings.sizingScope == 1 ? settings.chordalErrorEnabled : -1;
        control.chordalError = settings.chordalError;
        if (control.chordalErrorEnabled < -1 || control.chordalErrorEnabled > 1 ||
            (control.chordalErrorEnabled == 1 && (!std::isfinite(control.chordalError) || control.chordalError <= 0.0)))
            throw std::runtime_error("Invalid Solid chordal error setting");
        control.optimize = settings.optimize;
        control.automaticMinSize = settings.automaticMinSize;
        // The manual field is inactive for either native auto-minimum or
        // inherited parent minimum. Do not reject historical -1 sentinels.
        control.manualMinSize = settings.automaticMinSize != 0 && settings.manualMinSize < 0.0
            ? 0.0 : settings.manualMinSize;
        // NETGEN presets 0..4 do not consume user-defined growth/edge/radius
        // parameters. Historical values must not invalidate a preset request.
        const bool explicitPreset = control.fineness >= 0 && control.fineness < 5;
        control.growthRate = explicitPreset ? -1.0 : settings.growthRate;
        control.nbSegPerEdge = explicitPreset ? -1.0 : settings.nbSegPerEdge;
        control.nbSegPerRadius = explicitPreset ? -1.0 : settings.nbSegPerRadius;
        const QString source = QStringLiteral("实体 UI #%1 / BREP Solid #%2")
            .arg(uiId).arg(control.solidShapeIndex);
        auto checkToggle = [&](int value, const char* field) {
            if (value < -1 || value > 1)
                throw std::runtime_error(QStringLiteral("SMESH %1：%2=%3 超出继承/开/关范围。")
                    .arg(source, QString::fromLatin1(field)).arg(value).toStdString());
        };
        if (control.fineness < -1 || control.fineness > 5)
            throw std::runtime_error(QStringLiteral("SMESH %1：精细度=%2 无效。")
                .arg(source).arg(control.fineness).toStdString());
        checkToggle(control.surfaceCurvature, "surfaceCurvature");
        checkToggle(control.optimize, "optimize");
        checkToggle(control.automaticMinSize, "automaticMinSize");
        auto checkNumber = [&](double value, double lo, double hi, const char* field) {
            if (!std::isfinite(value) || (value > 0.0 && (value < lo || value > hi)))
                throw std::runtime_error(QStringLiteral("SMESH %1：%2=%3 超出原生 NETGEN 取值范围。")
                    .arg(source, QString::fromLatin1(field))
                    .arg(value, 0, 'g', 12).toStdString());
        };
        if (!std::isfinite(control.manualMinSize) || control.manualMinSize < 0.0)
            throw std::runtime_error(QStringLiteral("SMESH %1：手动最小尺寸=%2 无效。")
                .arg(source).arg(control.manualMinSize, 0, 'g', 12).toStdString());
        checkNumber(control.growthRate, 0.01, 1.0, "growthRate");
        checkNumber(control.nbSegPerEdge, 0.05, 20.0, "nbSegPerEdge");
        checkNumber(control.nbSegPerRadius, 0.1, 50.0, "nbSegPerRadius");
        req.scopedNetgenControls.push_back(control);
        if (settings.sizingScope == 1) req.surfaceSolidIndices.push_back(control.solidShapeIndex);
    }
    // trelau/SMESH uses the native SMESH_Gen/Mesh/SubMesh APIs. A full-domain
    // UI task may contain N identical Solid rules even when Face/Edge controls
    // are present. Reduce ONLY truly homogeneous volume settings to a parent
    // 3D hypothesis, leaving explicit 1D/2D controls untouched. Heterogeneous
    // or partial-domain computations still use native Solid SubMeshes.
    const int parentCount = m_p.smeshParentSolidCount;
    bool homogeneousFullMesh = !withBoundaryLayer && parentCount > 0 &&
        req.selectedSolidIndices.size() == parentCount &&
        req.scopedNetgenControls.size() == parentCount;
    if (homogeneousFullMesh)
    {
        QSet<int> selected, surface, scoped, sized;
        for (int index : req.selectedSolidIndices) selected.insert(index);
        for (int index : req.surfaceSolidIndices) surface.insert(index);
        const auto& first = req.scopedNetgenControls.front();
        double targetMax = 0.0;
        bool firstVolume = true;
        int volumeCount = 0;
        for (const auto& control : req.scopedNetgenControls) {
            scoped.insert(control.solidShapeIndex);
            homogeneousFullMesh = homogeneousFullMesh &&
                control.fineness == first.fineness &&
                control.surfaceCurvature == first.surfaceCurvature &&
                control.chordalErrorEnabled == first.chordalErrorEnabled &&
                (control.chordalErrorEnabled != 1 || control.chordalError == first.chordalError) &&
                control.optimize == first.optimize &&
                control.automaticMinSize == first.automaticMinSize &&
                control.manualMinSize == first.manualMinSize &&
                control.growthRate == first.growthRate &&
                control.nbSegPerEdge == first.nbSegPerEdge &&
                control.nbSegPerRadius == first.nbSegPerRadius;
        }
        for (const auto& local : req.localSizes) {
            if (local.dimension != 3) continue; // Face rules remain independent.
            ++volumeCount;
            if (firstVolume) { targetMax = local.targetSize; firstVolume = false; }
            else if (local.targetSize != targetMax) homogeneousFullMesh = false;
            sized.insert(local.shapeIndex);
        }
        // Promote homogeneous Solid settings into a parent Mesh policy ONLY
        // when the user explicitly selected whole-domain (2D + 3D) sizing on
        // every Solid. A volume-only SubMesh must never overwrite the root
        // 1D-2D Max/Min/curvature policy, even if all Solids use identical
        // volume settings. Leave those as native 3D-only Solid overrides.
        homogeneousFullMesh = homogeneousFullMesh &&
            selected.size() == parentCount && scoped == selected &&
            sized == selected && volumeCount == parentCount &&
            surface == selected &&
            std::isfinite(targetMax) && targetMax > 0.0;
        if (homogeneousFullMesh && !req.mainSolidIndices.isEmpty()) {
            QSet<int> mainIndices;
            for (int index : req.mainSolidIndices) mainIndices.insert(index);
            homogeneousFullMesh = mainIndices == selected;
        }
        if (homogeneousFullMesh) {
            req.maxSize = targetMax;
            if (first.fineness >= 0) req.fineness = first.fineness;
            if (first.surfaceCurvature >= 0) req.surfaceCurvature = first.surfaceCurvature != 0;
            if (first.chordalErrorEnabled >= 0) {
                req.chordalErrorEnabled = first.chordalErrorEnabled != 0;
                req.chordalError = first.chordalError;
            }
            if (first.optimize >= 0) req.optimize = first.optimize != 0;
            if (first.automaticMinSize >= 0) {
                req.automaticMinSize = first.automaticMinSize != 0;
                req.minSize = req.automaticMinSize ? 0.0 : first.manualMinSize;
            }
            if (req.fineness == 5) {
                if (first.growthRate > 0.0) req.growthRate = first.growthRate;
                if (first.nbSegPerEdge > 0.0) req.nbSegPerEdge = first.nbSegPerEdge;
                if (first.nbSegPerRadius > 0.0) req.nbSegPerRadius = first.nbSegPerRadius;
            }
            if (!req.automaticMinSize &&
                (!std::isfinite(req.minSize) || req.minSize < 0.0 || req.minSize > req.maxSize))
                throw std::runtime_error("SMESH 统一父级参数中，最小尺寸不能大于最大尺寸。");
            req.scopedNetgenControls.clear();
            // Keep the explicit Face targets; erase ONLY the N redundant
            // volume targets. This previously erased all local Face rules.
            decltype(req.localSizes) explicitFaces;
            for (const auto& local : req.localSizes)
                if (local.dimension == 2) explicitFaces.push_back(local);
            req.localSizes = std::move(explicitFaces);
            emit log(QStringLiteral("[SMESH父级标准化] %1 个实体体参数完全一致，归并为父级 3D 假设；保留 %2 条局部面规则及全部边规则。Max=%3 Min=%4")
                .arg(parentCount).arg(req.localSizes.size())
                .arg(req.maxSize, 0, 'g', 8)
                .arg(req.automaticMinSize ? QStringLiteral("自动") : QString::number(req.minSize, 'g', 8)));
        }
    }
    if (!req.selectedSolidIndices.isEmpty())
        emit log(QStringLiteral("[SMESH分域] 只计算 %1 个指定实体，其他体不进行 Tet 计算。")
            .arg(req.selectedSolidIndices.size()));

    if (!m_p.faceRules.isEmpty())
    {
        int absoluteCount = 0;
        for (const auto& rule : m_p.faceRules)
            if (MeshFaceSizePolicy::absolute(rule.localSizeFactor)) ++absoluteCount;
        emit log(QStringLiteral(
            "[SMESH局部控制] 面规则 %1 条（其中绝对 CAD 尺寸 %2 条）；应用于原生 Face SubMesh。仅继承规则随父 Mesh 尺寸改变。")
            .arg(m_p.faceRules.size()).arg(absoluteCount));
    }

    if (withBoundaryLayer)
    {
        req.firstHeight = m_p.blSize;
        req.totalThickness = boundaryLayerTotalThickness();
        req.layers = m_p.blLayers;
        req.stretchFactor = m_p.blRatio;
        req.extrusionMethod = m_p.blExtrusionMethod; // -1=自动，0/1/2=SMESH 官方方法
        req.automaticWall = m_p.blAutomaticWall;
        req.selectedWallsToIgnore = m_p.blAutomaticWall;
        for (int uiId : m_p.blTargetVolumeUiIds)
            req.boundarySolidIndices.append(mappedIndex(3, uiId));
        // In automatic mode the same list means faces to exclude (typically
        // inlet/outlet); in manual mode it means faces to include as Wall.
        for (int uiId : m_p.blBoundaryUiIds)
        {
            SmeshRuntime::ViscousWall wall;
            wall.shapeIndex = useTopology(2, uiId, wall.center, wall.measure);
            emit log(QStringLiteral("[SMESH Wall输入] UI面ID=%1，导出BREP面索引=%2，模式=%3")
                .arg(uiId).arg(wall.shapeIndex)
                .arg(req.automaticWall ? QStringLiteral("排除面") : QStringLiteral("手动Wall")));
            req.walls.push_back(wall);
        }
    }

    auto finenessName = [](int f)
    {
        switch (f)
        {
        case 0: return QStringLiteral("VeryCoarse");
        case 1: return QStringLiteral("Coarse");
        case 3: return QStringLiteral("Fine");
        case 4: return QStringLiteral("VeryFine");
        case 5: return QStringLiteral("UserDefined");
        default: return QStringLiteral("Moderate");
        }
    };
    emit log(QStringLiteral(
        "[SMESH父Mesh表面基线（非分域最终值）] Max=%1 Min=%2；Fineness=%3；曲率自适应=%4；Optimize=%5；局部 Edge=%6 Face/Solid=%7；%8")
        .arg(req.maxSize, 0, 'g', 10).arg(req.minSize, 0, 'g', 10)
        .arg(finenessName(req.fineness))
        .arg(req.surfaceCurvature ? QStringLiteral("ON") : QStringLiteral("OFF"))
        .arg(req.optimize ? QStringLiteral("ON") : QStringLiteral("OFF"))
        .arg(req.edgeSegments.size()).arg(req.localSizes.size())
        .arg(withBoundaryLayer ? QStringLiteral("ViscousLayers=ON") : QStringLiteral("ViscousLayers=OFF")));
    if (!req.scopedNetgenControls.isEmpty())
        emit log(QStringLiteral("[SMESH参数来源] 已收到 %1 个分域原生参数；节点的 Max/Min/Fineness/曲率可覆盖父 Mesh，按实体输出实际值。")
            .arg(req.scopedNetgenControls.size()));
    if (req.fineness == 5)
    {
        emit log(QStringLiteral(
            "[SMESH NETGEN] 自定义：尺寸过渡率=%1，每边分段密度=%2，每曲率半径分段=%3。")
            .arg(req.growthRate, 0, 'g', 6)
            .arg(req.nbSegPerEdge, 0, 'g', 6)
            .arg(req.nbSegPerRadius, 0, 'g', 6));
    }

    auto extrusionMethodName = [](int method)
    {
        switch (method)
        {
        case 0: return QStringLiteral("Surface Offset + Smooth");
        case 1: return QStringLiteral("Face Offset");
        case 2: return QStringLiteral("Node Offset");
        default: return QStringLiteral("自动（官方方法回退）");
        }
    };

    if (withBoundaryLayer)
    {
        emit log(QString(
            "[SMESH边界层] %1，第一层=%2，层数=%3，增长率=%4，总厚度=%5，挤出=%6。")
            .arg(req.automaticWall
                ? (req.walls.isEmpty()
                    ? QStringLiteral("全部拓扑外表面")
                    : QStringLiteral("全部拓扑外表面，排除 %1 个面").arg(req.walls.size()))
                : QStringLiteral("手动 Wall %1 个").arg(req.walls.size()))
            .arg(req.firstHeight, 0, 'g', 10).arg(req.layers)
            .arg(req.stretchFactor, 0, 'g', 8).arg(req.totalThickness, 0, 'g', 10)
            .arg(extrusionMethodName(req.extrusionMethod)));
        if(!req.boundarySolidIndices.isEmpty())
            emit log(QStringLiteral("[SMESH边界层作用域] 仅向 %1 个指定域内加层；域间接口排除，其他域保留体网格。").arg(req.boundarySolidIndices.size()));
    }

    // Existing authoritative result must survive a failed or cancelled run.
    // Remove obsolete sidecars only after successful publication below.

    SmeshRuntime::Result result;
    int usedExtrusionMethod = req.extrusionMethod;
    const auto isViscousConstructionFailure = SmeshFailureExplanation::isViscousConstructionFailure;

    if (withBoundaryLayer && req.extrusionMethod < 0)
    {
        const int methods[] = {0, 1, 2};
        QStringList diagnostics;
        for (int method : methods)
        {
            req.extrusionMethod = method;
            emit log(QStringLiteral("[SMESH边界层] 尝试官方挤出方法：%1").arg(extrusionMethodName(method)));
            result = SmeshRuntime::runNetgen(req, m_tempDirPath, [this](const QString& message) { emit log(message); });
            if (result.ok)
            {
                usedExtrusionMethod = method;
                break;
            }

            diagnostics << QStringLiteral("%1: %2").arg(extrusionMethodName(method), result.message);
            emit log(QStringLiteral("[SMESH边界层][诊断] %1").arg(result.message));
            const QString selectionError = SmeshFailureExplanation::wallSelectionFailure(result.message);
            if (!selectionError.isEmpty())
                throw std::runtime_error((QStringLiteral("USER:") + selectionError).toUtf8().toStdString());
            if (!isViscousConstructionFailure(result.message))
                break; // Geometry mapping / DLL / generic NETGEN failures are not extrusion-method dependent.
        }

        if (!result.ok)
        {
            emit log(QStringLiteral("[SMESH边界层][内部诊断] %1").arg(diagnostics.join(QStringLiteral(" | "))));
            if (!isViscousConstructionFailure(result.message))
                throw std::runtime_error(result.message.toStdString());
            throw std::runtime_error((QStringLiteral("USER:") +
                SmeshFailureExplanation::boundaryLayerFailure(
                    diagnostics.join(QStringLiteral(" | ")), req.totalThickness, true)).toStdString());
        }
        emit log(QStringLiteral("[SMESH边界层] 自动模式成功，实际采用：%1。").arg(extrusionMethodName(usedExtrusionMethod)));
    }
    else
    {
        result = SmeshRuntime::runNetgen(req, m_tempDirPath, [this](const QString& message) { emit log(message); });
        if (!result.ok)
        {
            const QString selectionError = SmeshFailureExplanation::wallSelectionFailure(result.message);
            if (!selectionError.isEmpty()) {
                emit log(QStringLiteral("[SMESH Wall校验] %1").arg(result.message));
                throw std::runtime_error((QStringLiteral("USER:") + selectionError).toUtf8().toStdString());
            }
            if (withBoundaryLayer && isViscousConstructionFailure(result.message))
            {
                emit log(QStringLiteral("[SMESH边界层][内部诊断] %1").arg(result.message));
                throw std::runtime_error((QStringLiteral("USER:") +
                    SmeshFailureExplanation::boundaryLayerFailure(
                        result.message, req.totalThickness, false)).toStdString());
            }
            throw std::runtime_error(result.message.toStdString());
        }
    }

    emit log(QStringLiteral("[SMESH NETGEN] %1").arg(result.message));
    emit meshSizeMeasured(result.volumes, result.triangles + result.quadrangles);
    if (!withBoundaryLayer && m_p.smeshParentSolidCount > 0)
        emit nativeTetCoverageMeasured(result.solids, m_p.smeshParentSolidCount);
    // The native bridge measures meshing and VTK export independently.
    // The profile is diagnostic only; a missing sidecar never invalidates a mesh.
    QFile profileFile(result.vtkPath + QStringLiteral(".profile.txt"));
    if (profileFile.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        const auto profileRows = QString::fromUtf8(profileFile.readAll())
            .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString& profileRow : profileRows)
        {
            const QStringList values = profileRow.simplified().split(QLatin1Char(' '));
            if (values.size() != 2) continue;
            if (values[0] == QStringLiteral("THREAD_API"))
            {
                emit log(values[1] == QStringLiteral("AVAILABLE")
                    ? QStringLiteral("[SMESH线程] 当前 NETGENPlugin 支持原生线程数设置（是否真正并行仍需监控 CPU 验证）。")
                    : QStringLiteral("[SMESH线程] 当前 NETGENPlugin 无线程数设置接口；引擎内部线程由 SDK 管理。"));
                continue;
            }
            if (values[0] == QStringLiteral("THREAD_REQUESTED") ||
                values[0] == QStringLiteral("THREAD_CONFIGURED"))
            {
                if (values[0] == QStringLiteral("THREAD_CONFIGURED") && values[1] == QStringLiteral("0")) {
                    emit log(QStringLiteral("[SMESH线程] 使用 SDK 默认线程配置，当前接口无法读取实际数量。"));
                    continue;
                }
                emit log(QStringLiteral("[SMESH线程] %1：%2")
                    .arg(values[0] == QStringLiteral("THREAD_REQUESTED")
                         ? QStringLiteral("请求线程数") : QStringLiteral("NETGEN配置线程数"), values[1]));
                continue;
            }
            if (values[0] == QStringLiteral("THREAD_POLICY")) {
                if (values[1] == QStringLiteral("SDK_SERIAL_FLAG"))
                    emit log(QStringLiteral("[SMESH线程] 已使用 SDK 原生单线程开关。"));
                continue;
            }
            const QString label = values[0] == QStringLiteral("PREP") ? QStringLiteral("BREP读取及算法配置")
                                : values[0] == QStringLiteral("NETGEN") ? QStringLiteral("NETGEN实际剖分")
                                : values[0] == QStringLiteral("VTK") ? QStringLiteral("二进制VTK导出")
                                : values[0] == QStringLiteral("TOTAL") ? QStringLiteral("桥接总耗时")
                                : values[0].startsWith(QStringLiteral("SOLID_"))
                                    ? QStringLiteral("耗时体 %1").arg(values[0].mid(6))
                                : QString();
            if (!label.isEmpty())
                emit log(QStringLiteral("[SMESH耗时] %1：%2 秒").arg(label, values[1]));
        }
    }
    // Publish only on successful completion. QSaveFile writes a sibling temp
    // file and replaces the authoritative mesh only after its final commit.
    // A cancellation during a large file copy leaves the old mesh.vtk intact.
    if (QThread::currentThread()->isInterruptionRequested())
        throw std::runtime_error("SMESH_CANCELLED: before publishing result");
    if (result.vtkPath != m_tempVtkPath)
    {
        QFile source(result.vtkPath);
        if (!source.open(QIODevice::ReadOnly))
            throw std::runtime_error("SMESH NETGEN 成功但无法读取生成的 VTK 文件");
        QSaveFile target(m_tempVtkPath);
        if (!target.open(QIODevice::WriteOnly))
            throw std::runtime_error("SMESH NETGEN 无法创建网格结果临时文件");
        while (!source.atEnd())
        {
            if (QThread::currentThread()->isInterruptionRequested())
                throw std::runtime_error("SMESH_CANCELLED: during VTK publication");
            const QByteArray chunk = source.read(4 * 1024 * 1024);
            if (chunk.isEmpty() && source.error() != QFileDevice::NoError)
                throw std::runtime_error("SMESH NETGEN VTK 读取中断");
            if (target.write(chunk) != chunk.size())
                throw std::runtime_error("SMESH NETGEN VTK 写入失败");
        }
        if (QThread::currentThread()->isInterruptionRequested())
            throw std::runtime_error("SMESH_CANCELLED: before VTK commit");
        if (!target.commit())
            throw std::runtime_error("SMESH NETGEN VTK 原子提交失败");
    }
    // SMESH publishes VTK only; stale MSH/NAS files may not be exported as
    // if they were generated by this new NETGEN task.
    QFile::remove(m_tempMshPath);
    QFile::remove(m_tempNasPath);

    emit log(withBoundaryLayer
        ? QStringLiteral("[SMESH NETGEN] 同一次 Compute 完成局部 SubMesh + Prism 边界层 + Tet Core；未使用 Gmsh Post-Inflation。")
        : QStringLiteral("[SMESH NETGEN] Edge/Face/Solid 局部控制与 Tet 在同一个父 Mesh 中计算。"));
    emit finishedOK(QString(), m_tempVtkPath, QString());
}

void MeshGlobalWorker::setupGlobalMeshOptions()
{
    try { gmsh::model::mesh::removeSizeCallback(); } catch (...) {}

    std::string buildInfo;
    gmsh::option::getString("General.BuildOptions", buildInfo);
    const QString buildOptions = QString::fromStdString(buildInfo);
    const bool parallelBuild = buildOptions.contains(QStringLiteral("OpenMP"), Qt::CaseInsensitive);
    const int threads = parallelBuild ? std::clamp(QThread::idealThreadCount(), 1, 16) : 1;
    gmsh::option::setNumber("General.NumThreads", threads);
    gmsh::option::setNumber("Mesh.MaxNumThreads1D", threads);
    gmsh::option::setNumber("Mesh.MaxNumThreads2D", threads);
    gmsh::option::setNumber("Mesh.MaxNumThreads3D", threads);
    emit log(parallelBuild
        ? QStringLiteral("[网格性能] Gmsh 并行构建，使用 %1 个线程；HXT 支持体网格并行。").arg(threads)
        : QStringLiteral("[网格性能] 当前 Gmsh 库未编译 OpenMP，划分使用单线程。"));

    // Gmsh 官方尺寸语义：点尺寸/局部尺寸/模型尺度共同形成目标尺寸场，
    // MeshSizeMin/Max 只做上下限，MeshSizeFactor 最后统一缩放。
    gmsh::option::setNumber("Mesh.MeshSizeFromPoints", 1.0);
    gmsh::option::setNumber("Mesh.MeshSizeFromCurvature", m_p.gmshCurvatureElements);
    gmsh::option::setNumber("Mesh.MeshSizeExtendFromBoundary", m_p.gmshExtendFromBoundary==3?-2:m_p.gmshExtendFromBoundary);
    gmsh::option::setNumber("Mesh.MeshSizeMin", m_p.lenMin);
    gmsh::option::setNumber("Mesh.MeshSizeMax", m_p.lenMax);
    gmsh::option::setNumber("Mesh.MeshSizeFactor", m_p.sizeFactor);
    gmsh::option::setNumber("Mesh.ElementOrder", m_p.elementOrder);
    gmsh::option::setNumber("Mesh.Smoothing", m_p.smoothing);
    emit log(QStringLiteral("[Gmsh尺寸] 最小尺寸：%1；曲率圆周分段数=%2")
        .arg(m_p.gmshAutomaticMinSize ? QStringLiteral("自动（不设手动下限）") : QString::number(m_p.lenMin, 'g', 8))
        .arg(m_p.gmshCurvatureElements));
    emit log(QStringLiteral("[Gmsh尺寸] 边界细尺寸传播：%1").arg(m_p.gmshExtendFromBoundary==3?QStringLiteral("渐变传播"):m_p.gmshExtendFromBoundary==1?QStringLiteral("表面及体内部"):m_p.gmshExtendFromBoundary==-2?QStringLiteral("仅表面"):QStringLiteral("关闭")));

    // 不再把 lenMax 强制写到全部几何点。复杂曲面在统一粗尺寸下可能生成
    // 自相交边界三角形；这里恢复已验证稳定的 Gmsh 自适应尺寸方式。
    emit log(QString("自适应网格尺寸：下限=%1，上限=%2，尺寸倍率=%3")
        .arg(m_p.lenMin, 0, 'g', 12)
        .arg(m_p.lenMax, 0, 'g', 12)
        .arg(m_p.sizeFactor, 0, 'g', 12));
}

void MeshGlobalWorker::applyGlobalLocalControls()
{
    // 统一复用公共局部尺寸控制：边控制按曲线长度/目标分段数换算尺寸，
    // 面/体控制按局部尺寸比例生效；不再创建结构化曲线约束。
    applyLocalControls();
}

void MeshGlobalWorker::generateMesh()
{
	// 每次生成网格前强制把重组相关参数恢复默认值
	gmsh::option::setNumber("Mesh.RecombineAll", 0);
	gmsh::option::setNumber("Mesh.Recombine3DAll", 0);
	gmsh::option::setNumber("Mesh.SubdivisionAlgorithm", 0);

	if (m_p.dimension == 2)
	{
		if (m_p.elemType == 2) // Quad
		{
			gmsh::option::setNumber("Mesh.RecombineAll", 1);
			gmsh::option::setNumber("Mesh.SubdivisionAlgorithm", 1);
		}
		else
		{
			gmsh::option::setNumber("Mesh.RecombineAll", 0);
		}
		gmsh::option::setNumber("Mesh.Algorithm", m_p.algorithm);
		emit log("开始生成 2D 网格...");
		gmsh::model::mesh::generate(2);
	}
	else
	{
		if (m_p.elemType == 4) // Hex（重组）
		{
			gmsh::option::setNumber("Mesh.Recombine3DAll", 1);
			gmsh::option::setNumber("Mesh.SubdivisionAlgorithm", 2);
		}
		else
		{
			gmsh::option::setNumber("Mesh.Recombine3DAll", 0);
		}
        // Keep the explicit boundary algorithm independent of the volume algorithm.
        gmsh::option::setNumber("Mesh.Algorithm", m_p.gmshSurfaceAlgorithm);
		gmsh::option::setNumber("Mesh.Algorithm3D", m_p.algorithm);
        emit log(QString("开始生成 3D 网格：表面算法=%1，体算法=%2").arg(m_p.gmshSurfaceAlgorithm).arg(m_p.algorithm));
        if(m_p.gmshExtendFromBoundary==3) {
            // Extend reads the actual boundary mesh. Build it first, then let
            // the native field create a bounded size transition in volumes.
            gmsh::model::mesh::generate(2);
            std::vector<std::pair<int,int>> surfaces;gmsh::model::getEntities(surfaces,2);
            std::vector<double> tags;for(const auto& surface:surfaces)tags.push_back(surface.second);
            const int field=gmsh::model::mesh::field::add("Extend");
            gmsh::model::mesh::field::setNumbers(field,"SurfacesList",tags);
            gmsh::model::mesh::field::setNumber(field,"DistMax",m_p.lenMax*m_p.gmshTransitionDistanceFactor);
            gmsh::model::mesh::field::setNumber(field,"SizeMax",m_p.lenMax);
            gmsh::model::mesh::field::setNumber(field,"Power",1);
            gmsh::model::mesh::field::setAsBackgroundMesh(field);
            emit log(QStringLiteral("[Gmsh尺寸] 原生 Extend：过渡距离=%1，内部尺寸上限=%2").arg(m_p.lenMax*m_p.gmshTransitionDistanceFactor).arg(m_p.lenMax));
        }
		gmsh::model::mesh::generate(3);
	}
	doMeshElementCheck();
	emit log("网格生成完成");
}
