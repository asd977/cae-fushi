#include "MeshWorkerBase.h"
#include "MeshFaceSizePolicy.h"
#include "GmshNativeCad.h"
#include <mesh/MeshWorkingPaths.h>
#include <gmsh.h>
#include <QFileInfo>
#include <QFile>
#include <TopoDS_Shape.hxx>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <QStringList>
#include <stdexcept>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <string>



MeshWorkerBase::MeshWorkerBase(Params p, QObject* parent)
	: QObject(parent), m_p(std::move(p))
{
}

QString MeshWorkerBase::tempDirPath()
{
	// Mesh artifacts belong to the active project, not the installation's
	// shared tempGrid. Other callers use these same resolved paths.
	return MeshWorkingPaths::tempGridDir();
}

QString MeshWorkerBase::tempStepPath()
{
	return QDir(tempDirPath()).filePath(QStringLiteral("geom.step"));
}

QString MeshWorkerBase::tempMshPath()
{
	return QDir(tempDirPath()).filePath(QStringLiteral("mesh.msh"));
}

QString MeshWorkerBase::tempVtkPath()
{
	return QDir(tempDirPath()).filePath(QStringLiteral("mesh.vtk"));
}

QString MeshWorkerBase::tempNasPath()
{
	return QDir(tempDirPath()).filePath(QStringLiteral("mesh.nas"));
}

bool MeshWorkerBase::parseEntityIds(const QString& text, QSet<int>& ids, QString& err)
{
	ids.clear();
	const QStringList parts = text.split(',', Qt::SkipEmptyParts);
	for (QString part : parts)
	{
		part = part.trimmed();
		if (part.isEmpty())
			continue;
		if (part.contains('-'))
		{
			const QStringList bounds = part.split('-');
			if (bounds.size() != 2)
			{
				err = QObject::tr("ID 段 \"%1\" 格式错误，应为 a-b。").arg(part);
				return false;
			}
			bool okStart = false, okEnd = false;
			const int start = bounds[0].trimmed().toInt(&okStart);
			const int end = bounds[1].trimmed().toInt(&okEnd);
			if (!okStart || !okEnd || start <= 0 || end <= 0 || start > end)
			{
				err = QObject::tr("ID 段 \"%1\" 非法，请使用正整数且起止满足 a<=b。").arg(part);
				return false;
			}
			for (int id = start; id <= end; ++id)
				ids.insert(id);
		}
		else
		{
			bool ok = false;
			const int id = part.toInt(&ok);
			if (!ok || id <= 0)
			{
				err = QObject::tr("ID \"%1\" 非法，请输入正整数。").arg(part);
				return false;
			}
			ids.insert(id);
		}
	}
	return true;
}

std::set<int> MeshWorkerBase::parseIdSet(const QString& text)
{
	std::set<int> ids;
	const auto parts = text.split(',', Qt::SkipEmptyParts);
	for (QString p : parts)
	{
		p = p.trimmed();
		if (p.contains('-'))
		{
			const auto lr = p.split('-', Qt::SkipEmptyParts);
			if (lr.size() == 2)
			{
				bool ok1 = false, ok2 = false;
				int a = lr[0].toInt(&ok1), b = lr[1].toInt(&ok2);
				if (ok1 && ok2)
				{
					if (a > b) std::swap(a, b);
					for (int i = a; i <= b; ++i)
						ids.insert(i);
				}
			}
		}
		else
		{
			bool ok = false;
			int v = p.toInt(&ok);
			if (ok) ids.insert(v);
		}
	}
	return ids;
}

void MeshWorkerBase::addEntityTargetSize(int dim, int tag, double size, bool includeBoundary)
{
	if (dim < 0 || dim > 3 || tag <= 0 || !(size > 0.0) || !std::isfinite(size))
		return;

	auto insertMin = [this](int d, int t, double h)
	{
		const auto key = std::make_pair(d, t);
		auto it = m_entityTargetSizes.find(key);
		if (it == m_entityTargetSizes.end())
			m_entityTargetSizes.emplace(key, h);
		else
			it->second = std::min(it->second, h);
	};

	insertMin(dim, tag, size);
	if (!includeBoundary || dim == 0)
		return;

	std::vector<std::pair<int, int>> frontier{{dim, tag}};
	for (int d = dim; d > 0 && !frontier.empty(); --d)
	{
		std::vector<std::pair<int, int>> next;
		for (const auto& dt : frontier)
		{
			std::vector<std::pair<int, int>> boundary;
			try
			{
				gmsh::model::getBoundary({dt}, boundary, false, false, false);
			}
			catch (...)
			{
				continue;
			}
			for (const auto& b : boundary)
			{
				insertMin(b.first, std::abs(b.second), size);
				if (b.first > 0)
					next.push_back({b.first, std::abs(b.second)});
			}
		}
		frontier.swap(next);
	}
}

double MeshWorkerBase::estimateFaceCurvatureSize(int faceTag, int elementsPer2Pi) const
{
	if (faceTag <= 0 || elementsPer2Pi < 3)
		return std::numeric_limits<double>::infinity();

	try
	{
		std::vector<double> uvMin, uvMax;
		gmsh::model::getParametrizationBounds(2, faceTag, uvMin, uvMax);
		if (uvMin.size() < 2 || uvMax.size() < 2)
			return std::numeric_limits<double>::infinity();

		std::vector<double> uv;
		constexpr int samples = 5;
		uv.reserve(samples * samples * 2);
		for (int i = 0; i < samples; ++i)
		{
			const double u = uvMin[0] + (uvMax[0] - uvMin[0]) * i / double(samples - 1);
			for (int j = 0; j < samples; ++j)
			{
				const double v = uvMin[1] + (uvMax[1] - uvMin[1]) * j / double(samples - 1);
				uv.push_back(u);
				uv.push_back(v);
			}
		}

		std::vector<double> curvatures;
		gmsh::model::getCurvature(2, faceTag, uv, curvatures);
		double kMax = 0.0;
		for (double k : curvatures)
			if (std::isfinite(k)) kMax = std::max(kMax, std::abs(k));
		if (kMax <= 1e-14)
			return std::numeric_limits<double>::infinity();

		const double pi = 3.14159265358979323846;
		return 2.0 * std::sin(pi / double(elementsPer2Pi)) / kMax;
	}
	catch (...)
	{
		return std::numeric_limits<double>::infinity();
	}
}

void MeshWorkerBase::applyLocalControls()
{
	m_entityTargetSizes.clear();
	try { gmsh::model::mesh::removeSizeCallback(); } catch (...) {}

	// 禁止把“某个面启用曲率细化”错误地扩散成全模型曲率细化。
	// 选中面的曲率在下面按 CAD 精确曲率采样后转换为该面的局部目标尺寸。
	// Preserve the explicit global curvature option. Local face controls below
	// still refine only selected faces and never enable global curvature themselves.

	const double effectiveMin = std::max(1e-12, m_p.lenMin);
	const double effectiveMax = std::max(effectiveMin, m_p.lenMax);

	// 边控制采用“目标分段数 -> 局部目标尺寸”：
	// h_edge = 曲线长度 / 目标分段数，再由统一 size callback 传给 Gmsh。
	// 这样保留边局部细化，同时不创建结构化曲线约束。
	for (const auto& r : m_p.edgeRules)
	{
		const auto ids = parseIdSet(r.edgeIds);
		for (int id : ids)
		{
			const auto tags = resolveEntityTagsByPhysicalUiId(1, id);
			if (tags.empty())
				throw std::runtime_error(QStringLiteral("局部边尺寸控制引用的 CAD ID %1 未能映射到有效网格实体，已停止。")
					.arg(id).toStdString());
			for (int tag : tags)
			{
				const double length = gmshMeasure(1, tag);
				if (!(length > 0.0) || !std::isfinite(length))
				{
					emit log(QString("[WARN]边控制无法取得曲线长度：Curve Tag=%1").arg(tag));
					continue;
				}
				const int divisions = std::max(1, r.divisions);
				const double target = std::clamp(length / double(divisions), effectiveMin, effectiveMax);
				addEntityTargetSize(1, tag, target, true);
			}
		}
	}

	for (const auto& r : m_p.faceRules)
	{
		const auto ids = parseIdSet(r.faceIds);
		for (int id : ids)
		{
			const auto tags = resolveEntityTagsByPhysicalUiId(2, id);
			if (tags.empty())
				throw std::runtime_error(QStringLiteral("局部面尺寸控制引用的 CAD ID %1 未能映射到有效网格实体，已停止。")
					.arg(id).toStdString());
			for (int tag : tags)
			{
				double target = std::clamp(MeshFaceSizePolicy::target(r.localSizeFactor, m_p.lenMax),
					effectiveMin, effectiveMax);
				if (r.curvatureRefine)
				{
					const double curvatureTarget = estimateFaceCurvatureSize(tag,
						std::max(3, r.curvatureElementsPer2Pi));
					if (std::isfinite(curvatureTarget))
						target = std::max(effectiveMin, std::min(target, curvatureTarget));
				}
				addEntityTargetSize(2, tag, target, true);
			}
		}
	}

	for (const auto& r : m_p.volumeRules)
	{
		const auto ids = parseIdSet(r.volumeIds);
		const double target = std::clamp(m_p.lenMax * r.localSizeFactor,
			effectiveMin, effectiveMax);
		for (int id : ids)
		{
			const auto tags = resolveEntityTagsByPhysicalUiId(3, id);
			if (tags.empty())
				throw std::runtime_error(QStringLiteral("局部体尺寸控制引用的 CAD ID %1 未能映射到有效网格实体，已停止。")
					.arg(id).toStdString());
			for (int tag : tags)
				addEntityTargetSize(3, tag, target, true);
		}
	}

	if (!m_entityTargetSizes.empty())
	{
		// Gmsh 会保存回调到后续 mesh 操作。按值捕获尺寸表，避免 Worker 销毁后
		// 回调仍持有悬空 this 指针。下一次任务开始时会 removeSizeCallback()。
		const auto targetSizes = m_entityTargetSizes;
		gmsh::model::mesh::setSizeCallback([targetSizes](int dim, int tag,
			double, double, double, double lc) -> double
		{
			const auto it = targetSizes.find({dim, tag});
			if (it == targetSizes.end())
				return lc;
			return std::min(lc, it->second);
		});
		emit log(QString("局部尺寸控制已按实体生效：%1 个 Gmsh 实体/边界实体").arg(m_entityTargetSizes.size()));
	}
}

void MeshWorkerBase::exportResults()
{
	QJsonObject facePatches;
	for (auto it = m_faceUiToTags.cbegin(); it != m_faceUiToTags.cend(); ++it)
	{
		QSet<int> physicalIds;
		for (int tag : it.value())
		{
			std::vector<int> groups;
			gmsh::model::getPhysicalGroupsForEntity(2, tag, groups);
			for (int group : groups) physicalIds.insert(group);
		}
		if (m_p.meshMode == MeshMode::GlobalMesh && m_p.dimension == 3 && physicalIds.isEmpty())
			throw std::runtime_error(QStringLiteral("CAD 面 %1 没有可用 Physical Surface，已终止结果导出。")
				.arg(it.key()).toStdString());
		QJsonArray ids;
		for (int id : physicalIds) ids.append(id);
		facePatches[QString::number(it.key())] = ids;
	}
	QSaveFile bindings(QDir(m_tempDirPath).filePath(QStringLiteral("mesh_geometry_binding.json")));
	if (!bindings.open(QIODevice::WriteOnly)) throw std::runtime_error("Cannot save CAD boundary mappings");
	const auto bindingBytes = QJsonDocument(facePatches).toJson(QJsonDocument::Compact);
	if (bindings.write(bindingBytes) != bindingBytes.size() || !bindings.commit())
		throw std::runtime_error("Cannot commit CAD boundary mappings");

	// Sidecar audit keeps the OCC descendants separate from the transient
	// Physical Surface tags. The legacy face_patches JSON remains unchanged
	// for solver and project compatibility.
	QJsonObject audit;
	audit[QStringLiteral("schema_version")] = 2;
	audit[QStringLiteral("source")] = QStringLiteral("native OCC snapshot");
	QJsonObject faceTags, volumeTags;
	for (auto it = m_faceUiToTags.cbegin(); it != m_faceUiToTags.cend(); ++it)
	{
		QJsonArray tags;
		for (int tag : it.value()) tags.append(tag);
		faceTags[QString::number(it.key())] = tags;
	}
	for (auto it = m_volumeUiToTags.cbegin(); it != m_volumeUiToTags.cend(); ++it)
	{
		QJsonArray tags;
		for (int tag : it.value()) tags.append(tag);
		volumeTags[QString::number(it.key())] = tags;
	}
	audit[QStringLiteral("cad_face_to_gmsh_surface")] = faceTags;
	audit[QStringLiteral("cad_solid_to_gmsh_volume")] = volumeTags;
	QSaveFile report(QDir(m_tempDirPath).filePath(QStringLiteral("mesh_topology_mapping.json")));
	if (!report.open(QIODevice::WriteOnly))
		throw std::runtime_error("Cannot save CAD topology audit");
	const QByteArray reportBytes = QJsonDocument(audit).toJson(QJsonDocument::Compact);
	if (report.write(reportBytes) != reportBytes.size() || !report.commit())
		throw std::runtime_error("Cannot commit CAD topology audit");
	QElapsedTimer exportTimer;
	exportTimer.start();
	auto recordExport = [&](const QString& format) {
		emit log(QStringLiteral("[网格耗时] 导出 %1：%2 秒")
			.arg(format).arg(exportTimer.restart() / 1000.0, 0, 'f', 2));
	};
	gmsh::option::setNumber("Mesh.SaveAll", 0);

	// Gmsh R-tree 3D recombination 可能生成 type 140 Trihedron。它是零体积
	// 内部连接单元，不是 Nastran/当前 SOLVER 可表示的标准体单元。MSH 由
	// Gmsh 原生保存；NAS 在存在 Trihedron 时必须跳过，避免输出一个静默缺单元
	// 的错误有限元模型。
	long long trihedronCount = 0;
	try
	{
		std::vector<std::size_t> tags, nodes;
		gmsh::model::mesh::getElementsByType(140, tags, nodes, -1);
		trihedronCount = static_cast<long long>(tags.size());
	}
	catch (...)
	{
	}

	if (m_p.exportNas && trihedronCount > 0)
	{
		emit log(QString("[WARN][Gmsh 3D Recombine] 检测到 %1 个 Trihedron(type 140) 内部过渡连接；NAS 不支持该拓扑，本次跳过 NAS 导出。")
			.arg(trihedronCount));
	}
	else if (m_p.exportNas)
	{
		gmsh::write(m_tempNasPath.toStdString());
		emit log(QString("已输出 NAS：%1").arg(m_tempNasPath));
		recordExport(QStringLiteral("NAS"));
	}
	if (m_p.exportVtk)
	{
		// Binary VTK avoids formatting millions of coordinates/connectivity ids.
		// Restore the option so solver-facing MSH keeps its existing format.
		double previousBinary = 0;
		gmsh::option::getNumber("Mesh.Binary", previousBinary);
		gmsh::option::setNumber("Mesh.Binary", 1);
		try { gmsh::write(m_tempVtkPath.toStdString()); }
		catch (...) { gmsh::option::setNumber("Mesh.Binary", previousBinary); throw; }
		gmsh::option::setNumber("Mesh.Binary", previousBinary);
		emit log(QString("已输出 VTK：%1").arg(m_tempVtkPath));
		recordExport(QStringLiteral("二进制 VTK"));
	}
	if (m_p.exportMsh)
	{
		gmsh::option::setNumber("Mesh.MshFileVersion", 2.2);
		gmsh::write(m_tempMshPath.toStdString());
		emit log(QString("已输出 MSH：%1").arg(m_tempMshPath));
		recordExport(QStringLiteral("MSH"));
	}
}

std::vector<int> MeshWorkerBase::resolveEntityTagsByPhysicalUiId(int dim, int uiId) const
{
	std::vector<int> tags;
	if (uiId <= 0) return tags;

	QVector<int> mapped;
	if (dim == 1) mapped = m_edgeUiToTags.value(uiId);
	else if (dim == 2) mapped = m_faceUiToTags.value(uiId);
	else if (dim == 3) mapped = m_volumeUiToTags.value(uiId);
	if (mapped.isEmpty()) return tags;

	std::vector<std::pair<int, int>> ents;
	gmsh::model::getEntities(ents, dim);
	QSet<int> existing;
	for (const auto& e : ents) existing.insert(e.second);
	for (int tag : mapped)
	{
		if (tag > 0 && existing.contains(tag))
			tags.push_back(tag);
	}
	return tags;
}

void MeshWorkerBase::importNativeGeometry(bool conformal, const std::set<int>& selectedSolids)
{
    if (!m_p.nativeCad || m_p.nativeCad->shape.IsNull())
        throw std::runtime_error("Missing native CAD snapshot; regenerate geometry before meshing");
    const auto imported = GmshNativeCad::import(*m_p.nativeCad, conformal, m_p.tolerance, selectedSolids);
    emit log(QStringLiteral("[原生几何耗时] 共形处理：%1 秒；导入：%2 秒；拓扑映射与同步：%3 秒")
        .arg(imported.conformalSeconds, 0, 'f', 3)
        .arg(imported.importSeconds, 0, 'f', 3)
        .arg(imported.mappingSeconds, 0, 'f', 3));
    m_importedNativeShape = imported.shape;
    auto copyTags = [](const GmshNativeCad::UiTags& source, QMap<int, QVector<int>>& target) {
        target.clear();
        for (const auto& [id, tags] : source) target.insert(id, QVector<int>(tags.begin(), tags.end()));
    };
    copyTags(imported.tags[1], m_edgeUiToTags);
    copyTags(imported.tags[2], m_faceUiToTags);
    copyTags(imported.tags[3], m_volumeUiToTags);
    emit log(QStringLiteral("[原生几何] OCC 拓扑已直接导入 Gmsh：体%1、面%2、边%3；通过布尔历史追踪拆分实体。")
        .arg(m_volumeUiToTags.size()).arg(m_faceUiToTags.size()).arg(m_edgeUiToTags.size()));
}

void MeshWorkerBase::buildUiMappings()
{
    if (!m_p.nativeCad) throw std::runtime_error("Missing native CAD provenance");
    if (m_p.meshMode == MeshMode::GlobalMesh &&
        m_faceUiToTags.size() != m_p.nativeCad->entities[2].Extent())
        throw std::runtime_error("Incomplete native CAD face provenance; boundary export stopped");
    QSet<int> finalFaces;
    int split = 0;
    for (const auto& tags : m_faceUiToTags) {
        if (tags.size() > 1) ++split;
        for (int tag : tags) finalFaces.insert(tag);
    }
    emit log(QStringLiteral("原生拓扑映射校验通过：CAD 面%1，Gmsh 面%2，拆分面%3。")
        .arg(m_faceUiToTags.size()).arg(finalFaces.size()).arg(split));
}

void MeshWorkerBase::doMeshElementCheck()
{
	const QString splitLine = QStringLiteral("==============================================================================================");
	QStringList logLines;
	logLines << splitLine;

	// 定义 Gmsh 单元 ID 到 描述信息 的映射表
	struct ElementMeta {
		int dim;            // 维度 0, 1, 2, 3
		int order;          // 阶数 1 或 2
		QString name;       // 名称与节点信息
		QString category;   // 拓扑大类 (如 "四面体", "三角形")
	};

	static const QMap<int, ElementMeta> elemTypeDict = {
		// 0D 单元
		{15, {0, 1, "点 Point (1节点)", "点"}},

		// 1D 单元
		{1,  {1, 1, "线段 Line2 (2节点)", "线"}},
		{8,  {1, 2, "二阶线段 Line3 (3节点)", "线"}},

		// 2D 单元 (一阶)
		{2,  {2, 1, "三角形 Tri3 (3节点)", "三角形"}},
		{3,  {2, 1, "四边形 Quad4 (4节点)", "四边形"}},
		// 2D 单元 (二阶)
		{9,  {2, 2, "三角形 Tri6 (6节点)", "三角形"}},
		{10, {2, 2, "四边形 Quad9 (9节点)", "四边形"}},
		{16, {2, 2, "四边形 Quad8 (8节点)", "四边形"}},

		// 3D 单元 (一阶)
		{4,  {3, 1, "四面体 Tet4 (4节点)", "四面体"}},
		{5,  {3, 1, "六面体 Hex8 (8节点)", "六面体"}},
		{6,  {3, 1, "三棱柱 Prism6 (6节点)", "三棱柱"}},
		{7,  {3, 1, "四棱锥 Pyramid5 (5节点)", "四棱锥"}},
		// 3D 单元 (二阶)
		{11, {3, 2, "四面体 Tet10 (10节点)", "四面体"}},
		{12, {3, 2, "六面体 Hex27 (27节点)", "六面体"}},
		{13, {3, 2, "三棱柱 Prism18 (18节点)", "三棱柱"}},
		{14, {3, 2, "四棱锥 Pyramid14 (14节点)", "四棱锥"}},
		{17, {3, 2, "六面体 Hex20 (20节点)", "六面体"}},
		{18, {3, 2, "三棱柱 Prism15 (15节点)", "三棱柱"}},
		{19, {3, 2, "四棱锥 Pyramid13 (13节点)", "四棱锥"}}
	};

	// 统计数据结构
	struct DimStat {
		long long totalCount = 0;
		QMap<int, long long> countByType;       // elemTypeId -> count
		QMap<QString, long long> countByGroup;  // category -> count
	};

	QMap<int, DimStat> dimStats; // dim (0,1,2,3) -> DimStat
	long long grandTotalElem = 0;
	long long gmshTrihedronCount = 0; // type 140：零体积内部过渡连接，不计作真实3D体单元

	// 1. 遍历维度 dim = 0, 1, 2, 3 进行统计
	for (int dim = 0; dim <= 3; ++dim)
	{
		std::vector<int> elemTypeList;
		gmsh::model::mesh::getElementTypes(elemTypeList, dim);

		for (int typeId : elemTypeList)
		{
			std::vector<std::size_t> elemTags;
			std::vector<std::size_t> nodeTags;

			// tag=-1 获取当前维度所有实体上的该类型单元
			gmsh::model::mesh::getElementsByType(typeId, elemTags, nodeTags, -1);

			long long num = static_cast<long long>(elemTags.size());
			if (num == 0) continue;

			// Gmsh type 140 (Trihedron4) 在源码中定义为一个由 1 个 Quad + 2 个 Tri
			// 组成的零体积接口连接件，用于 Hex/Tet 非共形过渡。它的 getVolume()
			// 恒为 0，因此不能混进“3D 实体单元数/质量”里，否则统计会误导。
			if (dim == 3 && typeId == 140)
			{
				gmshTrihedronCount += num;
				continue;
			}

			dimStats[dim].totalCount += num;
			dimStats[dim].countByType[typeId] = num;
			grandTotalElem += num;

			if (elemTypeDict.contains(typeId))
			{
				QString category = elemTypeDict[typeId].category;
				dimStats[dim].countByGroup[category] += num;
			}
			else
			{
				logLines << QString("警告：检测到未知单元类型 ID: %1 (Dim: %2)，未详细分类").arg(typeId).arg(dim);
				dimStats[dim].countByGroup["其它"] += num;
			}
		}
	}

	// 2. 空网格校验
    emit meshSizeMeasured(dimStats.value(3).totalCount, dimStats.value(2).totalCount);
	if (grandTotalElem <= 0)
	{
		logLines << "错误：未检测到任何网格单元！";
		logLines << splitLine;
		for (const auto& item : logLines) emit log(item);
		return;
	}

	logLines << QString("全维度网格单元统计汇总 | 单元总数：%1").arg(grandTotalElem);
	logLines << "";

	// 3. 按维度分块格式化输出 (0D ~ 3D)
	static const QMap<int, QString> dimNames = {
		{0, "【0D 节点/点单元】"},
		{1, "【1D 线框/边界单元】"},
		{2, "【2D 表面/壳单元】"},
		{3, "【3D 实体单元】"}
	};

	for (int dim = 0; dim <= 3; ++dim)
	{
		if (!dimStats.contains(dim) || dimStats[dim].totalCount == 0) continue;

		const auto& stat = dimStats[dim];
		logLines << QString("%1 总数：%2").arg(dimNames[dim]).arg(stat.totalCount);

		// 输出一阶与二阶的具体明细
		for (auto it = stat.countByType.constBegin(); it != stat.countByType.constEnd(); ++it)
		{
			int typeId = it.key();
			long long count = it.value();
			if (elemTypeDict.contains(typeId))
			{
				logLines << QString("   %1：%2").arg(elemTypeDict[typeId].name).arg(count);
			}
			else
			{
				logLines << QString("   未知单元类型 ID %1：%2").arg(typeId).arg(count);
			}
		}

		// 如果该维度包含多种大类，输出分类占比
		if (stat.countByGroup.size() > 1)
		{
			logLines << "   ----------------";
			for (auto it = stat.countByGroup.constBegin(); it != stat.countByGroup.constEnd(); ++it)
			{
				double ratio = 100.0 * it.value() / stat.totalCount;
				logLines << QString("   %1占比：%2% (%3)").arg(it.key()).arg(ratio, 0, 'f', 2).arg(it.value());
			}
		}
		logLines << "";
	}

	// 4. 网格整体主特征判断 (以最高维度单元为主)
	QString meshType = "空网格";
	if (dimStats.contains(3) && dimStats[3].totalCount > 0)
	{
		const auto& group = dimStats[3].countByGroup;
		bool hasHex = group.value("六面体", 0) > 0;
		bool hasTet = group.value("四面体", 0) > 0;
		bool hasPrism = group.value("三棱柱", 0) > 0;
		bool hasPyramid = group.value("四棱锥", 0) > 0;

		int typeCount = (hasHex ? 1 : 0) + (hasTet ? 1 : 0) + (hasPrism ? 1 : 0) + (hasPyramid ? 1 : 0);
		if (typeCount >= 2)
		{
			meshType = "3D 多类型混合实体网格";
		}
		else if (hasHex)
		{
			meshType = "3D 纯六面体结构化/半结构化网格";
		}
		else if (hasTet)
		{
			meshType = "3D 纯四面体非结构化网格";
		}
		else
		{
			meshType = "3D 棱柱/金字塔过渡网格为主";
		}
	}
	else if (dimStats.contains(2) && dimStats[2].totalCount > 0)
	{
		const auto& group = dimStats[2].countByGroup;
		bool hasTri = group.value("三角形", 0) > 0;
		bool hasQuad = group.value("四边形", 0) > 0;
		if (hasTri && hasQuad)
		{
			meshType = "2D 三角形/四边形混合表面网格";
		}
		else if (hasQuad)
		{
			meshType = "2D 纯四边形表面网格";
		}
		else
		{
			meshType = "2D 纯三角形表面网格";
		}
	}
	else if (dimStats.contains(1) && dimStats[1].totalCount > 0)
	{
		meshType = "1D 线框网格";
	}

	logLines << QString("网格整体主类型：%1").arg(meshType);
	if (gmshTrihedronCount > 0)
	{
		logLines << QString("Gmsh 内部过渡连接 Trihedron4(type 140)：%1（零体积，不计入3D实体单元）")
			.arg(gmshTrihedronCount);
		logLines << QStringLiteral("说明：Trihedron 是 Gmsh R-tree 3D Recombine 的内部 Hex/Tet 接口连接，不是当前 SOLVER 支持的标准 FEM 体单元。");
	}

	// 5. 统一质量门禁。
	//
	// 纯 Hex 网格继续使用历史 minSJ 指标；线性 Tet 的 minSJ 恒为 1，
	// 无法检出扁薄单元，使用带符号的 minSICN。若 3D 网格包含
	// Prism/Pyramid 或多个体单元类型，就改用 Gmsh 的 minSICN。
	// 原因是“顶点 scaled Jacobian”并不是 Pyramid 的统一有效性判据，
	// 把 Pyramid 与 Hex/Tet 混在一起直接用 minSJ 会把合法过渡单元误报为 0。
	// minSICN 是带符号的通用 2D/3D 指标，负/零值才作为混合体网格的
	// 翻转/退化门禁；这样仍然保留严格有效性检查，而不会误杀正常 Pyramid。
	QString fatalQualityError;
	const int qualityDim = (dimStats.contains(3) && dimStats[3].totalCount > 0) ? 3
		: ((dimStats.contains(2) && dimStats[2].totalCount > 0) ? 2 : -1);
	if (qualityDim >= 2)
	{
		try
		{
			std::vector<int> qualityTypes;
			gmsh::model::mesh::getElementTypes(qualityTypes, qualityDim);
			// type 140 是零体积 Trihedron 接口，不参与真实体单元质量评价。
			qualityTypes.erase(std::remove(qualityTypes.begin(), qualityTypes.end(), 140), qualityTypes.end());

			const bool hasWedgeOrPyramid = std::find(qualityTypes.begin(), qualityTypes.end(), 6) != qualityTypes.end()
				|| std::find(qualityTypes.begin(), qualityTypes.end(), 7) != qualityTypes.end();
			const bool mixed3D = qualityDim == 3 && (qualityTypes.size() > 1 || hasWedgeOrPyramid);
			const bool linearTet = qualityDim == 3 && qualityTypes.size() == 1 && qualityTypes.front() == 4;
			const char* qualityMetric = mixed3D || linearTet ? "minSICN" : "minSJ";
			const QString qualityMetricName = QString::fromLatin1(qualityMetric);

			std::vector<std::size_t> qualityTags;
			for (int typeId : qualityTypes)
			{
				std::vector<std::size_t> elemTags, nodeTags;
				gmsh::model::mesh::getElementsByType(typeId, elemTags, nodeTags, -1);
				qualityTags.insert(qualityTags.end(), elemTags.begin(), elemTags.end());
			}

			if (!qualityTags.empty())
			{
				std::vector<double> qualities;
				gmsh::model::mesh::getElementQualities(qualityTags, qualities, qualityMetric);
				double qmin = std::numeric_limits<double>::max();
				double qsum = 0.0;
				long long qcount = 0;
				long long lowCount = 0;
				long long invalidCount = 0;
				for (double q : qualities)
				{
					if (!std::isfinite(q)) continue;
					qmin = std::min(qmin, q);
					qsum += q;
					++qcount;
					if (q < 0.05) ++lowCount;
					if (q <= 0.0) ++invalidCount;
				}

				if (qcount > 0)
				{
					// 混合网格一旦出现非正质量，按 Gmsh 元素类型再拆一次统计。
					// 之前只给一个全局 invalid 数字，无法判断具体是哪个 Hex-dominant 单元
					// 折叠还是 Tet/Pyramid 过渡失败，导致修复方向容易跑偏。
					if (invalidCount > 0 && qualityDim == 3)
					{
						auto typeLabel = [](int typeId) -> QString
						{
							switch (typeId)
							{
							case 4: return QStringLiteral("Tet4");
							case 5: return QStringLiteral("Hex8");
							case 6: return QStringLiteral("Prism6");
							case 7: return QStringLiteral("Pyramid5");
							case 11: return QStringLiteral("Tet10");
							case 12: return QStringLiteral("Hex27");
							case 13: return QStringLiteral("Prism18");
							case 14: return QStringLiteral("Pyramid14");
							case 17: return QStringLiteral("Hex20");
							default: return QStringLiteral("Type%1").arg(typeId);
							}
						};

						for (int typeId : qualityTypes)
						{
							std::vector<std::size_t> typeTags, typeNodes;
							gmsh::model::mesh::getElementsByType(typeId, typeTags, typeNodes, -1);
							if (typeTags.empty()) continue;
							std::vector<double> typeQualities;
							gmsh::model::mesh::getElementQualities(typeTags, typeQualities, qualityMetric);
							long long typeInvalid = 0;
							double typeMin = std::numeric_limits<double>::max();
							for (double q : typeQualities)
							{
								if (!std::isfinite(q)) continue;
								typeMin = std::min(typeMin, q);
								if (q <= 0.0) ++typeInvalid;
							}
							if (typeInvalid > 0)
								logLines << QString("质量定位：%1 非正=%2/%3，min=%4")
									.arg(typeLabel(typeId)).arg(typeInvalid).arg(typeTags.size())
									.arg(typeMin, 0, 'g', 6);
						}
					}

					const double qavg = qsum / double(qcount);
					logLines << QString("网格质量(%1)：最小=%2，平均=%3，低于0.05=%4/%5")
						.arg(qualityMetricName)
						.arg(qmin, 0, 'g', 6).arg(qavg, 0, 'g', 6)
						.arg(lowCount).arg(qcount);
					if (mixed3D)
						logLines << QStringLiteral("混合体网格有效性使用带符号 minSICN；避免 Pyramid/Prism 被 Hex 型 minSJ 判据误报。");

					if (invalidCount > 0 && qualityDim == 3)
					{
						fatalQualityError = QString(
							"检测到 %1 个 %2<=0 的 3D 单元，网格存在翻转/退化，已阻止导出。")
							.arg(invalidCount).arg(qualityMetricName);
						logLines << QString("错误：%1").arg(fatalQualityError);
					}
					else if (lowCount > 0)
					{
						logLines << QString("警告：存在 %1 个低质量单元(%2<0.05)，建议局部细化或减小边界层厚度。")
							.arg(lowCount).arg(qualityMetricName);
					}
				}
			}
		}
		catch (const std::exception& e)
		{
			// 质量统计是附加门禁；若当前 Gmsh build 不支持该 evaluator，
			// 不把已经通过拓扑检查的网格误判为失败。
			logLines << QString("警告：无法读取 Gmsh 混合单元质量统计：%1").arg(e.what());
		}
		catch (...)
		{
			logLines << QStringLiteral("警告：无法读取 Gmsh 混合单元质量统计。");
		}
	}

	logLines << splitLine;
	for (const auto& item : logLines) emit log(item);
	if (!fatalQualityError.isEmpty())
		throw std::runtime_error(fatalQualityError.toStdString());
}

void MeshWorkerBase::validateHexDominantMesh(const QString& modeName)
{
    std::vector<int> types;
    gmsh::model::mesh::getElementTypes(types, 3);

    long long tetCount = 0;
    long long hexCount = 0;
    long long prismCount = 0;
    long long pyramidCount = 0;
    long long trihedronCount = 0;
    long long otherCount = 0;

    for (const int type : types)
    {
        std::vector<std::size_t> elemTags, nodeTags;
        gmsh::model::mesh::getElementsByType(type, elemTags, nodeTags, -1);
        const long long n = static_cast<long long>(elemTags.size());
        if (type == 4 || type == 11)
            tetCount += n;
        else if (type == 5 || type == 12 || type == 17)
            hexCount += n;
        else if (type == 6 || type == 13 || type == 18)
            prismCount += n;
        else if (type == 7 || type == 14 || type == 19)
            pyramidCount += n;
        else if (type == 140)
            trihedronCount += n;
        else
            otherCount += n;
    }

    if (hexCount <= 0)
        throw std::runtime_error(QString(
            "%1 未生成任何六面体单元。Gmsh 3D Recombine 只有在 R-tree(9) 路径上才会真正执行；"
            "当前几何/尺寸下仍未得到 Hex，请改用 Tet 或调整 Hex-dominant 参数。")
            .arg(modeName).toStdString());

    // Trihedron(type 140) 是 Gmsh 自己的零体积内部接口连接，不是体积分母。
    const long long volumeCells = tetCount + hexCount + prismCount + pyramidCount + otherCount;
    const double ratio = volumeCells > 0 ? 100.0 * double(hexCount) / double(volumeCells) : 0.0;

    emit log(QString("%1：Hex=%2，Tet=%3，Prism=%4，Pyramid=%5，其他体=%6，Hex占比=%7%")
        .arg(modeName).arg(hexCount).arg(tetCount).arg(prismCount).arg(pyramidCount)
        .arg(otherCount).arg(ratio, 0, 'f', 2));

    if (trihedronCount > 0)
    {
        emit log(QString(
            "[WARN][Gmsh 3D Recombine] 另有 Trihedron(type 140)=%1。它是零体积内部 Hex/Tet 过渡连接；"
            "Gmsh MSH 能保留，但当前 Base_Mesh VTK 标准单元链和现有 SOLVER 不把它作为可求解体单元。"
            "因此此模式当前先用于网格形态/Hex占比验证。")
            .arg(trihedronCount));
    }
    else
    {
        emit log(QStringLiteral("[Gmsh 3D Recombine] 未检测到 Trihedron(type 140)，当前结果全部由标准体单元组成。"));
    }
}

void MeshWorkerBase::setupMeshOptions()
{
    const double factor = std::max(1e-12, m_p.sizeFactor);
    const double hMin = std::max(1e-12, m_p.lenMin);
    const double hMax = std::max(hMin, m_p.lenMax);

    // 使用 Gmsh 原生尺寸规则。
    gmsh::option::setNumber("Mesh.MeshSizeMin", hMin);
    gmsh::option::setNumber("Mesh.MeshSizeMax", hMax);
    gmsh::option::setNumber("Mesh.MeshSizeFactor", factor);
    gmsh::option::setNumber("Mesh.MeshSizeFromPoints", 1.0);
    gmsh::option::setNumber("Mesh.MeshSizeFromCurvature", 0.0);
    gmsh::option::setNumber("Mesh.MeshSizeExtendFromBoundary", 1.0);

    // 不给全部几何点强制写入统一尺寸。
    // 让 Gmsh 保留模型尺度、CAD 点尺寸和边界传播形成的自适应尺寸场；
    // MeshSizeMin/Max 仅作为尺寸上下限。

    // OpenFOAM polyMesh 和当前求解链使用一阶拓扑。
    gmsh::option::setNumber("Mesh.ElementOrder", 1.0);
    gmsh::option::setNumber("Mesh.SecondOrderIncomplete", 0.0);
    gmsh::option::setNumber("Mesh.Smoothing", std::max(0, m_p.smoothing));
}

void MeshWorkerBase::createPhysicalGroupsAllDims()
{
	std::vector<std::pair<int, int>> oldPhys;
	gmsh::model::getPhysicalGroups(oldPhys);
	if (!oldPhys.empty())
	{
		gmsh::model::removePhysicalGroups(oldPhys);
	}

	// Gmsh allows Physical tags to repeat across dimensions. Most of the modern
	// module uses MeshTagKey(dim,id), but some external/legacy services still
	// expose integer-only maps. Assign globally unique tags for meshes generated
	// by Base_Mesh so those compatibility paths cannot become ambiguous.
	int nextPhysicalTag = 1;
	for (int dim = 0; dim <= 3; ++dim)
	{
		std::vector<std::pair<int, int>> ents;
		gmsh::model::getEntities(ents, dim);
		for (const auto& e : ents)
		{
			const int tag = e.second;
			std::string rawName;
			try { gmsh::model::getEntityName(dim, tag, rawName); } catch (...) {}
			if (QString::fromStdString(rawName).startsWith(QStringLiteral("__mesh_internal_")))
				continue;
			const QString name = physicalTagName(dim, tag);
			const int phys = gmsh::model::addPhysicalGroup(dim, std::vector<int>{tag}, nextPhysicalTag++);
			gmsh::model::setPhysicalName(dim, phys, name.toStdString());
		}
	}
}

void MeshWorkerBase::ensureGmshInitialized()
{
	// Lifecycle is owned by GmshRuntime. Workers never finalize/reinitialize
	// Gmsh independently; doing so from different QThreads corrupts the global
	// model state. This method is kept for source compatibility.
	if (!gmsh::isInitialized())
		throw std::runtime_error("GmshRuntime guard is not active");
}

double MeshWorkerBase::gmshMeasure(int dim, int tag)
{
	double m = 0.0;
	gmsh::model::occ::getMass(dim, tag, m);
	return m;
}

QString MeshWorkerBase::physicalTagName(int dim, int tag)
{
	std::string entityName;
	try { gmsh::model::getEntityName(dim, tag, entityName); } catch (...) {}
	const QString named = QString::fromStdString(entityName).trimmed();
	if (!named.isEmpty()) return named;
	return QString("dim%1_tag%2").arg(dim).arg(tag);
}

double MeshWorkerBase::boundaryLayerTotalThickness() const
{
	const double h0 = std::max(0.0, m_p.blSize);
	const double r = std::max(1e-12, m_p.blRatio);
	const int n = std::max(1, m_p.blLayers);
	if (std::abs(r - 1.0) < 1e-10)
		return h0 * n;
	return h0 * (std::pow(r, n) - 1.0) / (r - 1.0);
}

