#include "core/MeshCadBoundary.h"
#include "core/MeshBoundaryGroupPolicy.h"
#include "MeshGridIO.h"
#include <core/ProjectLoadTiming.h>
#include "core/MeshLengthUnit.h"
#include <FlowPatchNames.h>
#include <FlowRegionNames.h>
#include <QJsonArray>
#include <QJsonDocument>
#include "MeshSubEntityKey.h"
#include "MeshElementTypes.h"
#include "core/GmshRuntime.h"
#include "core/MeshBoundaryIndex.h"
#include "core/MeshWorkerBase.h"

#include <gmsh.h>
#include <vtkCell.h>
#include <vtkCellData.h>
#include <vtkCellTypes.h>
#include <vtkDataArray.h>
#include <vtkFieldData.h>
#include <vtkHexahedron.h>
#include <vtkIdTypeArray.h>
#include <vtkIdList.h>
#include <vtkIntArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPyramid.h>
#include <vtkSmartPointer.h>
#include <vtkStringArray.h>
#include <vtkTetra.h>
#include <vtkUnstructuredGrid.h>
#include <vtkUnstructuredGridReader.h>
#include <vtkXMLUnstructuredGridReader.h>
#include <vtkUnsignedCharArray.h>
#include <vtkGenericEnSightReader.h>
#include <vtkMultiBlockDataSet.h>
#include <vtkCompositeDataSet.h>
#include <vtkInformation.h>
#include <vtkAppendFilter.h>
#include <vtkFLUENTReader.h>
#include <vtkWedge.h>

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextStream>
#include <QVector3D>
#include <QDir>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <vector>
#include <PublicVariables.h>
#include <PublicConstants.h>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
static constexpr auto kSkipEmptyParts = Qt::SkipEmptyParts;
#else
static constexpr auto kSkipEmptyParts = Qt::SkipEmptyParts;
#endif

namespace
{

	static const QRegularExpression kWhitespaceRe(QStringLiteral("\\s+"));

	static inline bool parseInt(const QString& s, int& v)
	{
		bool ok = false;
		v = s.toInt(&ok);
		return ok;
	}

	static inline bool parseDouble(const QString& s, double& v)
	{
		bool ok = false;
		v = s.toDouble(&ok);
		return ok;
	}

	static inline MeshTagKey domainPhysicalKey(int physId)
	{
		return MeshTagKey{ QStringLiteral("Physical"), 3, physId };
	}

	// physIdToName/physIdToDim are legacy compatibility maps keyed only by the
	// integer Physical tag. Gmsh permits the same integer tag in different
	// dimensions, so tagSets (category, dim, id) is authoritative. Never let a
	// cross-dimensional collision silently overwrite a valid name/dimension.
	static inline QString legacyPhysicalName(const MshPickMap& pick, int dim, int physId)
	{
		if (physId <= 0)
			return QString();
		if (pick.physIdToDim.contains(physId))
		{
			const int storedDim = pick.physIdToDim.value(physId);
			if (storedDim != dim)
				return QString();
		}
		return pick.physIdToName.value(physId);
	}

	static inline void updateLegacyPhysicalCompat(MshPickMap& pick, int dim, int physId, const QString& name)
	{
		if (physId <= 0 || dim < 0 || dim > 3)
			return;
		if (!pick.physIdToDim.contains(physId))
		{
			pick.physIdToDim.insert(physId, dim);
			pick.physIdToName.insert(physId, name);
			return;
		}
		const int storedDim = pick.physIdToDim.value(physId);
		if (storedDim == dim)
		{
			pick.physIdToName.insert(physId, name);
			return;
		}
		// -1 means the legacy integer-only key is ambiguous. Consumers must use
		// tagSets / MeshTagKey instead of guessing a dimension.
		pick.physIdToDim.insert(physId, -1);
		pick.physIdToName.remove(physId);
	}

	static inline MeshTagSet& ensureDomainPhysicalTagSet(MshPickMap& pickMap, int physId)
	{
		const MeshTagKey key = domainPhysicalKey(physId);
		if (!pickMap.tagSets.contains(key))
		{
			MeshTagSet set;
			set.key = key;
			set.source = QStringLiteral("MeshGridIO");
			pickMap.tagSets.insert(key, set);
		}
		MeshTagSet& set = pickMap.tagSets[key];
		if (set.name.trimmed().isEmpty())
		{
			set.name = legacyPhysicalName(pickMap, 3, physId);
			if (set.name.trimmed().isEmpty())
				set.name = QStringLiteral("phys_%1").arg(physId);
		}
		return set;
	}

	static inline void appendDomainPhysicalCell(MshPickMap& pickMap, int physId, MeshIdType cellId)
	{
		if (physId <= 0 || cellId < 0)
			return;

		MeshTagSet& set = ensureDomainPhysicalTagSet(pickMap, physId);
		set.cellIds.push_back(cellId);
		pickMap.cellIdToDomainTags[cellId].push_back(set.key);
	}

	// 所有 VTK -> KETYPE 映射统一走 MeshElementTypes，避免导入路径与
	// 导出/编辑路径各自维护一套编号。
	static bool mapVtkCellToKetypeExt(int vtkCellType, int nodeCount, int& ketype, int& expectedNodes)
	{
		expectedNodes = nodeCount;
		return MeshElementTypes::fromVtk(vtkCellType, nodeCount, ketype);
	}

	static vtkIntArray* getOrCreateCellIntArray(vtkUnstructuredGrid* g, const char* name)
	{
		auto* cd = g->GetCellData();
		auto* a = vtkIntArray::SafeDownCast(cd->GetArray(name));
		if (a)
			return a;
		auto arr = vtkSmartPointer<vtkIntArray>::New();
		arr->SetName(name);
		arr->SetNumberOfComponents(1);
		cd->AddArray(arr);
		return arr.GetPointer();
	}

	static vtkIntArray* getOrCreatePointIntArray(vtkUnstructuredGrid* g, const char* name)
	{
		auto* pd = g->GetPointData();
		auto* a = vtkIntArray::SafeDownCast(pd->GetArray(name));
		if (a)
			return a;
		auto arr = vtkSmartPointer<vtkIntArray>::New();
		arr->SetName(name);
		arr->SetNumberOfComponents(1);
		pd->AddArray(arr);
		return arr.GetPointer();
	}


	static QString meshDisplayNameByDim(int dim, int id)
	{
		QString prefix;
		switch (dim)
		{
		case 0: prefix = QStringLiteral("点边界"); break;
		case 1: prefix = QStringLiteral("线边界"); break;
		case 2: prefix = QStringLiteral("面边界"); break;
		case 3: prefix = QStringLiteral("体域"); break;
		default: prefix = QStringLiteral("分组"); break;
		}
		return QStringLiteral("%1%2").arg(prefix).arg(id);
	}

	static QString sanitizePhysicalDisplayName(int dim, int id, const QString& rawName)
	{
		const QString name = rawName.trimmed();
		if (name.isEmpty())
			return meshDisplayNameByDim(dim, id);

		static const QRegularExpression generatedNameRe(
			QStringLiteral("^(dim\\d+(_|-)?.*|phys_\\d+|point_\\d+|edge_\\d+|face_\\d+|volume_\\d+|MeshPoint_\\d+|MeshEdge_\\d+|MeshFace_\\d+|MeshVolume_\\d+)$"),
			QRegularExpression::CaseInsensitiveOption);
		if (generatedNameRe.match(name).hasMatch())
			return meshDisplayNameByDim(dim, id);

		return name;
	}

	static void dedupMeshIdVector(QVector<MeshIdType>& values)
	{
		if (values.size() <= 1) return;
		bool strictlySorted = true;
		for (int i = 1; i < values.size(); ++i)
		{
			if (values[i] <= values[i - 1])
			{
				strictlySorted = false;
				break;
			}
		}
		if (strictlySorted) return;
		std::sort(values.begin(), values.end());
		values.erase(std::unique(values.begin(), values.end()), values.end());
	}

	static void dedupIntVector(QVector<int>& values)
	{
		std::sort(values.begin(), values.end());
		values.erase(std::unique(values.begin(), values.end()), values.end());
	}

	static void dedupInt64Vector(QVector<qint64>& values)
	{
		std::sort(values.begin(), values.end());
		values.erase(std::unique(values.begin(), values.end()), values.end());
	}

	static QVector<MeshIdType> toMeshIds(const QVector<int>& values)
	{
		QVector<MeshIdType> out;
		out.reserve(values.size());
		for (int v : values)
			out.push_back(static_cast<MeshIdType>(v));
		dedupMeshIdVector(out);
		return out;
	}

	static QVector<MeshIdType> toMeshIds(const QVector<qint64>& values)
	{
		QVector<MeshIdType> out;
		out.reserve(values.size());
		for (qint64 v : values)
			out.push_back(static_cast<MeshIdType>(v));
		dedupMeshIdVector(out);
		return out;
	}

	static MeshTagSet& ensurePhysicalTagSet(MshPickMap& pick,
		int physId,
		int dim,
		const QString& source)
	{
		static MeshTagSet invalid;
		if (physId <= 0 || dim < 0 || dim > 3)
			return invalid;

		MeshTagKey key;
		key.category = QStringLiteral("Physical");
		key.dim = dim;
		key.id = physId;

		if (!pick.tagSets.contains(key))
		{
			MeshTagSet set;
			set.key = key;
			set.source = source;
			set.name = sanitizePhysicalDisplayName(dim, physId, legacyPhysicalName(pick, dim, physId));
			pick.tagSets.insert(key, set);
		}

		MeshTagSet& set = pick.tagSets[key];
		if (set.name.trimmed().isEmpty())
			set.name = sanitizePhysicalDisplayName(dim, physId, legacyPhysicalName(pick, dim, physId));
		if (set.source.trimmed().isEmpty())
			set.source = source;

		// 兼容旧整数键查询；跨维度同 ID 时明确标记为歧义，业务结构以 tagSets 为准。
		updateLegacyPhysicalCompat(pick, dim, physId, set.name);

		return set;
	}

	static inline void appendPhysicalCell(MshPickMap& pick, int physId, int dim, MeshIdType cellId, const QString& source)
	{
		if (physId <= 0 || dim < 0 || dim > 3 || cellId < 0)
			return;
		MeshTagSet& set = ensurePhysicalTagSet(pick, physId, dim, source);
		if (!set.key.isValid())
			return;
		set.cellIds.push_back(cellId);
		pick.cellIdToDomainTags[cellId].push_back(set.key);
	}

	static void appendPhysicalBoundaryPoint(MshPickMap& pick,
		int physId,
		int dim,
		int pointId,
		const QString& source)
	{
		if (pointId < 0 || dim < 0 || dim > 2)
			return;
		MeshTagSet& set = ensurePhysicalTagSet(pick, physId, dim, source);
		if (!set.key.isValid())
			return;
		set.pointIds.push_back(static_cast<MeshIdType>(pointId));
	}

	static void setPhysicalBoundaryPoints(MshPickMap& pick,
		int physId,
		int dim,
		const QVector<int>& pointIds,
		const QString& source)
	{
		if (dim < 0 || dim > 2)
			return;
		MeshTagSet& set = ensurePhysicalTagSet(pick, physId, dim, source);
		if (!set.key.isValid())
			return;
		set.pointIds.clear();
		set.pointIds.reserve(pointIds.size());
		for (int pid : pointIds)
		{
			if (pid >= 0)
				set.pointIds.push_back(static_cast<MeshIdType>(pid));
		}
	}

	static void appendPhysicalBoundaryEdgeKey(MshPickMap& pick,
		int physId,
		qint64 edgeKey,
		const QString& source)
	{
		MeshTagSet& set = ensurePhysicalTagSet(pick, physId, 1, source);
		if (!set.key.isValid())
			return;
		set.edgeKeys.push_back(static_cast<MeshIdType>(edgeKey));
	}

	static void appendPhysicalBoundaryFaceKey(MshPickMap& pick,
		int physId,
		qint64 faceKey,
		const QString& source)
	{
		MeshTagSet& set = ensurePhysicalTagSet(pick, physId, 2, source);
		if (!set.key.isValid())
			return;
		set.faceKeys.push_back(static_cast<MeshIdType>(faceKey));
	}

	static bool isDomainCategory(const QString& category);
	static bool isBoundarySelectionCategory(const QString& category);

	static void normalizePhysicalTagSets(MshPickMap& pick, const QString& source)
	{
        ProjectLoadTiming timing("mesh.normalizeGroups");
		pick.pointIdToBoundaryTags.clear();
		pick.cellIdToDomainTags.clear();

		for (auto it = pick.tagSets.begin(); it != pick.tagSets.end(); ++it)
		{
			MeshTagSet& set = it.value();
			if (set.key.category.compare(QStringLiteral("Physical"), Qt::CaseInsensitive) == 0)
			{
				set.name = sanitizePhysicalDisplayName(set.key.dim, set.key.id, set.name);
				updateLegacyPhysicalCompat(pick, set.key.dim, set.key.id, set.name);
			}
			if (set.source.trimmed().isEmpty()) set.source = source;

			dedupMeshIdVector(set.pointIds);
			dedupMeshIdVector(set.cellIds);
			dedupMeshIdVector(set.edgeKeys);
			dedupMeshIdVector(set.faceKeys);


			if (isBoundarySelectionCategory(set.key.category) && set.key.dim >= 0 && set.key.dim < pick.meshDim)
			{
				for (MeshIdType pid : set.pointIds)
					pick.pointIdToBoundaryTags[pid].push_back(set.key);
			}
		}

		timing.mark("baseGroupsAndReverseIndex");
		// OpenFOAM-facing aliases: Gmsh Physical Volume -> CellZone and
		// Physical Surface -> BoundaryPatch. Keep Physical sets for file/ABI
		// compatibility, but make OpenFOAM concepts first-class in the UI/data model.
		QVector<MeshTagSet> aliases;
		for (auto it = pick.tagSets.constBegin(); it != pick.tagSets.constEnd(); ++it)
		{
			const MeshTagSet& src = it.value();
			if (src.key.category.compare(QStringLiteral("Physical"), Qt::CaseInsensitive) != 0) continue;

			if (src.key.dim == pick.meshDim && !src.cellIds.isEmpty())
			{
				const MeshTagKey aliasKey{QStringLiteral("CellZone"), src.key.dim, src.key.id};
				if (!pick.tagSets.contains(aliasKey))
				{
					MeshTagSet a = src;
					a.key = aliasKey;
					a.source = QStringLiteral("Gmsh:PhysicalVolume");
					aliases.push_back(a);
				}
			}

			if (pick.meshDim > 0 && src.key.dim == pick.meshDim - 1 && !src.faceKeys.isEmpty())
			{
				const MeshTagKey aliasKey{QStringLiteral("BoundaryPatch"), src.key.dim, src.key.id};
				if (!pick.tagSets.contains(aliasKey))
				{
					MeshTagSet a = src;
					a.key = aliasKey;
					a.source = QStringLiteral("Gmsh:PhysicalSurface");
					aliases.push_back(a);
				}
			}
		}
		for (const MeshTagSet& a : aliases)
		{
			if (pick.tagSets.contains(a.key)) continue;
			pick.tagSets.insert(a.key, a);
			if (a.key.category == QStringLiteral("BoundaryPatch"))
			{
				for (MeshIdType pid : a.pointIds) pick.pointIdToBoundaryTags[pid].push_back(a.key);
			}
		}

		auto dedupKeys = [](QVector<MeshTagKey>& keys)
		{
			std::sort(keys.begin(), keys.end(), [](const MeshTagKey& a, const MeshTagKey& b)
			{
				if (a.category != b.category) return a.category < b.category;
				if (a.dim != b.dim) return a.dim < b.dim;
				return a.id < b.id;
			});
			keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
		};

		for (auto it = pick.pointIdToBoundaryTags.begin(); it != pick.pointIdToBoundaryTags.end(); ++it) dedupKeys(it.value());
        // Domain membership is stored once in tagSets; picking uses RegionId.
        // Do not materialize an unused hash entry for every volume cell.
	}


    static MeshTagSet& ensureNamedTagSet(MshPickMap& pick,
        const QString& category,
        int dim,
        int id,
        const QString& name,
        const QString& source)
    {
        static MeshTagSet invalid;
        if (category.trimmed().isEmpty() || id <= 0 || dim < 0 || dim > 3)
            return invalid;

        const MeshTagKey key{category, dim, id};
        if (!pick.tagSets.contains(key))
        {
            MeshTagSet set;
            set.key = key;
            set.name = name.trimmed().isEmpty() ? QStringLiteral("%1_%2").arg(category).arg(id) : name.trimmed();
            set.source = source;
            pick.tagSets.insert(key, set);
        }
        MeshTagSet& set = pick.tagSets[key];
        if (set.name.trimmed().isEmpty()) set.name = name;
        if (set.source.trimmed().isEmpty()) set.source = source;
        return set;
    }

    static QString sanitizeFoamWord(QString name, const QString& fallback)
    {
        name = name.trimmed();
        name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_]+")), QStringLiteral("_"));
        name.replace(QRegularExpression(QStringLiteral("_+")), QStringLiteral("_"));
        while (name.startsWith(QLatin1Char('_'))) name.remove(0, 1);
        while (name.endsWith(QLatin1Char('_'))) name.chop(1);
        if (name.isEmpty()) name = fallback;
        if (!name.at(0).isLetter() && name.at(0) != QLatin1Char('_'))
            name.prepend(QStringLiteral("patch_"));
        return name;
    }

    static bool isDomainCategory(const QString& category)
    {
        return category.compare(QStringLiteral("Physical"), Qt::CaseInsensitive) == 0 ||
               category.compare(QStringLiteral("Region"), Qt::CaseInsensitive) == 0 ||
               category.compare(QStringLiteral("CellZone"), Qt::CaseInsensitive) == 0;
    }

    static bool isBoundarySelectionCategory(const QString& category)
    {
        return category.compare(QStringLiteral("Physical"), Qt::CaseInsensitive) == 0 ||
               category.compare(QStringLiteral("BoundaryPatch"), Qt::CaseInsensitive) == 0 ||
               category == QStringLiteral("SolverPatch") ||
               category.compare(QStringLiteral("FaceZone"), Qt::CaseInsensitive) == 0 ||
               category.compare(QStringLiteral("PointZone"), Qt::CaseInsensitive) == 0;
    }

    struct FoamHeaderInfo
    {
        bool binary = false;
        bool littleEndian = true;
        int labelBytes = 4;
        int scalarBytes = 8;
        QString className;
        QString objectName;
        qint64 bodyPos = 0;
    };

    static bool hostIsLittleEndian()
    {
        const quint16 v = 1;
        return *reinterpret_cast<const quint8*>(&v) == 1;
    }

    static void skipFoamSpaceAndComments(const QByteArray& raw, qint64& pos)
    {
        const qint64 n = raw.size();
        while (pos < n)
        {
            const char c = raw.at(pos);
            if (std::isspace(static_cast<unsigned char>(c)))
            {
                ++pos;
                continue;
            }
            if (c == '/' && pos + 1 < n && raw.at(pos + 1) == '/')
            {
                pos += 2;
                while (pos < n && raw.at(pos) != '\n') ++pos;
                continue;
            }
            if (c == '/' && pos + 1 < n && raw.at(pos + 1) == '*')
            {
                pos += 2;
                while (pos + 1 < n && !(raw.at(pos) == '*' && raw.at(pos + 1) == '/')) ++pos;
                if (pos + 1 < n) pos += 2;
                continue;
            }
            break;
        }
    }

    static bool parseFoamHeader(const QByteArray& raw, FoamHeaderInfo& info, QString* error)
    {
        info = FoamHeaderInfo{};
        const int foamPos = raw.indexOf("FoamFile");
        if (foamPos < 0)
        {
            if (error) *error = QStringLiteral("缺少 FoamFile 头");
            return false;
        }
        const int open = raw.indexOf('{', foamPos);
        if (open < 0)
        {
            if (error) *error = QStringLiteral("FoamFile 字典缺少左花括号");
            return false;
        }
        int depth = 0;
        int close = -1;
        for (int i = open; i < raw.size(); ++i)
        {
            if (raw.at(i) == '{') ++depth;
            else if (raw.at(i) == '}')
            {
                --depth;
                if (depth == 0) { close = i; break; }
            }
        }
        if (close < 0)
        {
            if (error) *error = QStringLiteral("FoamFile 字典未闭合");
            return false;
        }

        const QString headerText = QString::fromLatin1(raw.mid(open + 1, close - open - 1));
        auto captureHeaderWord = [&](const QString& key) -> QString
        {
            const QRegularExpression re(
                QStringLiteral("\\b%1\\s+([^;\\s]+)\\s*;").arg(QRegularExpression::escape(key)),
                QRegularExpression::CaseInsensitiveOption);
            const auto m = re.match(headerText);
            QString value = m.hasMatch() ? m.captured(1).trimmed() : QString();
            if (value.size() >= 2 && value.startsWith(QLatin1Char('\"')) && value.endsWith(QLatin1Char('\"')))
                value = value.mid(1, value.size() - 2);
            return value;
        };
        info.className = captureHeaderWord(QStringLiteral("class"));
        info.objectName = captureHeaderWord(QStringLiteral("object"));

        const QRegularExpression formatRe(QStringLiteral("\\bformat\\s+(ascii|binary)\\s*;"), QRegularExpression::CaseInsensitiveOption);
        const auto fm = formatRe.match(headerText);
        info.binary = fm.hasMatch() && fm.captured(1).compare(QStringLiteral("binary"), Qt::CaseInsensitive) == 0;

        const QRegularExpression archRe(QStringLiteral("\\barch\\s+\"([^\"]+)\"\\s*;"), QRegularExpression::CaseInsensitiveOption);
        const auto am = archRe.match(headerText);
        if (am.hasMatch())
        {
            const QString arch = am.captured(1);
            info.littleEndian = !arch.contains(QStringLiteral("MSB"), Qt::CaseInsensitive);
            const QRegularExpression labelRe(QStringLiteral("label\\s*=\\s*(32|64)"), QRegularExpression::CaseInsensitiveOption);
            const QRegularExpression scalarRe(QStringLiteral("scalar\\s*=\\s*(32|64)"), QRegularExpression::CaseInsensitiveOption);
            const auto lm = labelRe.match(arch);
            const auto sm = scalarRe.match(arch);
            if (lm.hasMatch()) info.labelBytes = lm.captured(1).toInt() / 8;
            if (sm.hasMatch()) info.scalarBytes = sm.captured(1).toInt() / 8;
        }

        info.bodyPos = close + 1;
        skipFoamSpaceAndComments(raw, info.bodyPos);
        return true;
    }

    static bool readFoamCountAndOpenParen(const QByteArray& raw, qint64 startPos, qint64& count, qint64& dataPos, QString* error)
    {
        qint64 pos = startPos;
        skipFoamSpaceAndComments(raw, pos);
        const qint64 begin = pos;
        if (pos < raw.size() && (raw.at(pos) == '+' || raw.at(pos) == '-')) ++pos;
        while (pos < raw.size() && std::isdigit(static_cast<unsigned char>(raw.at(pos)))) ++pos;
        bool ok = false;
        count = QString::fromLatin1(raw.constData() + begin, int(pos - begin)).toLongLong(&ok);
        if (!ok || count < 0)
        {
            if (error) *error = QStringLiteral("OpenFOAM 列表数量无法解析");
            return false;
        }
        skipFoamSpaceAndComments(raw, pos);
        if (pos >= raw.size() || raw.at(pos) != '(')
        {
            if (error) *error = QStringLiteral("OpenFOAM 列表缺少左圆括号");
            return false;
        }
        ++pos;
        // OpenFOAM writes a line break before binary payloads. Do not skip generic
        // whitespace here: the first raw byte of a label/scalar can itself equal
        // an ASCII whitespace value (e.g. label 10 -> 0x0A on little endian).
        if (pos < raw.size() && raw.at(pos) == '\r') ++pos;
        if (pos < raw.size() && raw.at(pos) == '\n') ++pos;
        dataPos = pos;
        return true;
    }

    static quint64 byteSwapValue(quint64 value, int bytes)
    {
        quint64 out = 0;
        for (int i = 0; i < bytes; ++i)
            out = (out << 8) | ((value >> (8 * i)) & 0xffULL);
        return out;
    }

    static bool readFoamLabelBinary(const QByteArray& raw, qint64& pos, const FoamHeaderInfo& info, qint64& value)
    {
        if ((info.labelBytes != 4 && info.labelBytes != 8) || pos + info.labelBytes > raw.size())
            return false;
        quint64 bits = 0;
        std::memcpy(&bits, raw.constData() + pos, size_t(info.labelBytes));
        pos += info.labelBytes;
        if (info.littleEndian != hostIsLittleEndian()) bits = byteSwapValue(bits, info.labelBytes);
        if (info.labelBytes == 4)
            value = static_cast<qint32>(static_cast<quint32>(bits));
        else
            value = static_cast<qint64>(bits);
        return true;
    }

    static bool readFoamIntegerAscii(const QByteArray& raw, qint64& pos, qint64& value)
    {
        skipFoamSpaceAndComments(raw, pos);
        if (pos >= raw.size()) return false;
        const qint64 begin = pos;
        if (raw.at(pos) == '+' || raw.at(pos) == '-') ++pos;
        const qint64 digits = pos;
        while (pos < raw.size() && std::isdigit(static_cast<unsigned char>(raw.at(pos)))) ++pos;
        if (pos == digits) return false;
        bool ok = false;
        value = QString::fromLatin1(raw.constData() + begin, int(pos - begin)).toLongLong(&ok);
        return ok;
    }

    static bool finishFoamList(const QByteArray& raw, qint64& pos, QString* error)
    {
        // Safe after the exact payload length has been consumed.
        skipFoamSpaceAndComments(raw, pos);
        if (pos >= raw.size() || raw.at(pos) != ')')
        {
            if (error) *error = QStringLiteral("OpenFOAM 列表缺少右圆括号");
            return false;
        }
        ++pos;
        skipFoamSpaceAndComments(raw, pos);
        if (pos < raw.size() && raw.at(pos) == ';') ++pos;
        return true;
    }

    static bool readFoamLabelListAt(const QByteArray& raw,
                                    qint64 startPos,
                                    const FoamHeaderInfo& info,
                                    QVector<qint64>& values,
                                    qint64& nextPos,
                                    QString* error)
    {
        values.clear();
        qint64 count = 0, pos = 0;
        if (!readFoamCountAndOpenParen(raw, startPos, count, pos, error)) return false;
        if (count > std::numeric_limits<int>::max())
        {
            if (error) *error = QStringLiteral("OpenFOAM 列表过大，超出当前内存索引范围");
            return false;
        }
        values.reserve(static_cast<int>(count));
        if (info.binary)
        {
            for (qint64 i = 0; i < count; ++i)
            {
                qint64 v = 0;
                if (!readFoamLabelBinary(raw, pos, info, v))
                {
                    if (error) *error = QStringLiteral("binary label 数据长度不足（第%1项）").arg(i);
                    return false;
                }
                values.push_back(v);
            }
        }
        else
        {
            for (qint64 i = 0; i < count; ++i)
            {
                qint64 v = 0;
                if (!readFoamIntegerAscii(raw, pos, v))
                {
                    if (error) *error = QStringLiteral("ASCII label 数量不足（第%1项）").arg(i);
                    return false;
                }
                values.push_back(v);
            }
        }
        if (!finishFoamList(raw, pos, error)) return false;
        nextPos = pos;
        return true;
    }

    static bool readFoamBoolListAt(const QByteArray& raw,
                                   qint64 startPos,
                                   const FoamHeaderInfo& info,
                                   QVector<bool>& values,
                                   qint64& nextPos,
                                   QString* error)
    {
        values.clear();
        qint64 count = 0, pos = 0;
        if (!readFoamCountAndOpenParen(raw, startPos, count, pos, error)) return false;
        if (count > std::numeric_limits<int>::max()) return false;
        values.reserve(static_cast<int>(count));
        if (info.binary)
        {
            if (pos + count > raw.size())
            {
                if (error) *error = QStringLiteral("binary bool 数据长度不足");
                return false;
            }
            for (qint64 i = 0; i < count; ++i)
                values.push_back(raw.at(pos++) != 0);
        }
        else
        {
            for (qint64 i = 0; i < count; ++i)
            {
                skipFoamSpaceAndComments(raw, pos);
                const qint64 begin = pos;
                while (pos < raw.size())
                {
                    const char c = raw.at(pos);
                    if (std::isspace(static_cast<unsigned char>(c)) || c == ')' || c == ';') break;
                    ++pos;
                }
                const QByteArray tok = raw.mid(begin, pos - begin).trimmed().toLower();
                if (tok == "true" || tok == "1") values.push_back(true);
                else if (tok == "false" || tok == "0") values.push_back(false);
                else
                {
                    if (error) *error = QStringLiteral("ASCII bool 值无法解析：%1").arg(QString::fromLatin1(tok));
                    return false;
                }
            }
        }
        if (!finishFoamList(raw, pos, error)) return false;
        nextPos = pos;
        return true;
    }

    static qint64 skipFoamListTypeToken(const QByteArray& raw, qint64 pos, const QByteArray& typeToken)
    {
        skipFoamSpaceAndComments(raw, pos);
        if (!typeToken.isEmpty() && raw.mid(pos, typeToken.size()) == typeToken)
        {
            pos += typeToken.size();
            skipFoamSpaceAndComments(raw, pos);
        }
        return pos;
    }

    static QString encodeFlipKeys(const QVector<qint64>& keys)
    {
        if (keys.isEmpty()) return QString();
        QByteArray bytes;
        bytes.reserve(keys.size() * 8);
        for (qint64 key : keys)
        {
            quint64 u = static_cast<quint64>(key);
            for (int i = 0; i < 8; ++i) bytes.append(char((u >> (i * 8)) & 0xff));
        }
        return QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }

    static QSet<qint64> decodeFlipKeys(const QString& source)
    {
        QSet<qint64> out;
        const QString marker = QStringLiteral(";flipKeys64=");
        const int p = source.indexOf(marker);
        if (p < 0) return out;
        QString b64 = source.mid(p + marker.size());
        const int semi = b64.indexOf(QLatin1Char(';'));
        if (semi >= 0) b64.truncate(semi);
        QByteArray encoded = b64.toLatin1();
        while ((encoded.size() % 4) != 0) encoded.append('=');
        const QByteArray bytes = QByteArray::fromBase64(encoded, QByteArray::Base64UrlEncoding);
        for (int off = 0; off + 8 <= bytes.size(); off += 8)
        {
            quint64 u = 0;
            for (int i = 0; i < 8; ++i) u |= quint64(quint8(bytes.at(off + i))) << (i * 8);
            out.insert(static_cast<qint64>(u));
        }
        return out;
    }

    static QString encodeBoundaryExtra(const QString& block)
    {
        QString extra = block;
        extra.remove(QRegularExpression(QStringLiteral("\\b(?:type|nFaces|startFace)\\s+[^;]*;"),
                                        QRegularExpression::CaseInsensitiveOption));
        extra = extra.trimmed();
        if (extra.isEmpty()) return QString();
        return QString::fromLatin1(extra.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    }

    static QString decodeBoundaryExtra(const QString& source)
    {
        const QString marker = QStringLiteral(";dict64=");
        const int p = source.indexOf(marker);
        if (p < 0) return QString();
        QString b64 = source.mid(p + marker.size());
        const int semi = b64.indexOf(QLatin1Char(';'));
        if (semi >= 0) b64.truncate(semi);
        QByteArray encoded = b64.toLatin1();
        while ((encoded.size() % 4) != 0) encoded.append('=');
        return QString::fromUtf8(QByteArray::fromBase64(encoded, QByteArray::Base64UrlEncoding)).trimmed();
    }

    static QString uniqueFoamWord(const QString& requested, const QString& fallback, QSet<QString>& used)
    {
        const QString base = sanitizeFoamWord(requested, fallback);
        QString candidate = base;
        int suffix = 2;
        while (used.contains(candidate)) candidate = QStringLiteral("%1_%2").arg(base).arg(suffix++);
        used.insert(candidate);
        return candidate;
    }

    static bool readFoamScalarBinary(const QByteArray& raw, qint64& pos, const FoamHeaderInfo& info, double& value)
    {
        if ((info.scalarBytes != 4 && info.scalarBytes != 8) || pos + info.scalarBytes > raw.size())
            return false;
        if (info.scalarBytes == 4)
        {
            quint32 bits = 0;
            std::memcpy(&bits, raw.constData() + pos, 4);
            pos += 4;
            if (info.littleEndian != hostIsLittleEndian()) bits = static_cast<quint32>(byteSwapValue(bits, 4));
            float f = 0.0f;
            std::memcpy(&f, &bits, 4);
            value = static_cast<double>(f);
        }
        else
        {
            quint64 bits = 0;
            std::memcpy(&bits, raw.constData() + pos, 8);
            pos += 8;
            if (info.littleEndian != hostIsLittleEndian()) bits = byteSwapValue(bits, 8);
            std::memcpy(&value, &bits, 8);
        }
        return std::isfinite(value);
    }

    static QString stripFoamComments(QString text)
    {
        text.remove(QRegularExpression(QStringLiteral("/\\*.*?\\*/"), QRegularExpression::DotMatchesEverythingOption));
        text.remove(QRegularExpression(QStringLiteral("//[^\n\r]*")));
        return text;
    }

    struct FoamPatchInfo
    {
        QString name;
        QString type;
        QString extraBlock; // preserves cyclic/inGroups/physicalType/etc.
        qint64 startFace = -1;
        qint64 nFaces = 0;
    };

    static bool readFoamBoundaryFile(const QString& path, QVector<FoamPatchInfo>& patches, QString* error)
    {
        patches.clear();
        QFile file(path);
        if (!file.exists()) return true; // boundary is optional for non-standard meshes
        if (!file.open(QIODevice::ReadOnly))
        {
            if (error) *error = QStringLiteral("无法读取 boundary：%1").arg(file.errorString());
            return false;
        }
        const QByteArray raw = file.readAll();
        FoamHeaderInfo header;
        QString localErr;
        if (!parseFoamHeader(raw, header, &localErr))
        {
            if (error) *error = QStringLiteral("boundary: %1").arg(localErr);
            return false;
        }
        // Boundary entries are dictionaries and remain textual even for binary mesh payloads.
        QString text = stripFoamComments(QString::fromLatin1(raw.mid(header.bodyPos)));
        int pos = 0;
        while (pos < text.size() && text.at(pos).isSpace()) ++pos;
        while (pos < text.size() && (text.at(pos).isDigit() || text.at(pos) == '+' || text.at(pos) == '-')) ++pos;
        while (pos < text.size() && text.at(pos).isSpace()) ++pos;
        if (pos >= text.size() || text.at(pos) != '(')
        {
            if (error) *error = QStringLiteral("boundary 列表格式错误");
            return false;
        }
        ++pos;
        while (pos < text.size())
        {
            while (pos < text.size() && text.at(pos).isSpace()) ++pos;
            if (pos >= text.size() || text.at(pos) == ')') break;

            QString name;
            if (text.at(pos) == '"')
            {
                const int end = text.indexOf('"', pos + 1);
                if (end < 0) break;
                name = text.mid(pos + 1, end - pos - 1);
                pos = end + 1;
            }
            else
            {
                const int begin = pos;
                while (pos < text.size() && !text.at(pos).isSpace() && text.at(pos) != '{') ++pos;
                name = text.mid(begin, pos - begin).trimmed();
            }
            while (pos < text.size() && text.at(pos).isSpace()) ++pos;
            if (name.isEmpty() || pos >= text.size() || text.at(pos) != '{') break;
            const int open = pos++;
            int depth = 1;
            while (pos < text.size() && depth > 0)
            {
                if (text.at(pos) == '{') ++depth;
                else if (text.at(pos) == '}') --depth;
                ++pos;
            }
            if (depth != 0) break;
            const QString block = text.mid(open + 1, pos - open - 2);
            FoamPatchInfo p;
            p.name = name;
            auto capture = [&](const QString& key) -> QString {
                const QRegularExpression re(QStringLiteral("\\b%1\\s+([^;]+);").arg(QRegularExpression::escape(key)), QRegularExpression::CaseInsensitiveOption);
                const auto m = re.match(block);
                return m.hasMatch() ? m.captured(1).trimmed() : QString();
            };
            p.type = capture(QStringLiteral("type"));
            if (p.type.isEmpty()) p.type = QStringLiteral("patch");
            p.extraBlock = block;
            p.extraBlock.remove(QRegularExpression(
                QStringLiteral("\\b(?:type|nFaces|startFace)\\s+[^;]*;"),
                QRegularExpression::CaseInsensitiveOption));
            p.extraBlock = p.extraBlock.trimmed();
            bool okStart = false, okCount = false;
            p.startFace = capture(QStringLiteral("startFace")).toLongLong(&okStart);
            p.nFaces = capture(QStringLiteral("nFaces")).toLongLong(&okCount);
            if (okStart && okCount && p.startFace >= 0 && p.nFaces >= 0)
                patches.push_back(p);
        }
        return true;
    }

    static bool extractAsciiFoamLabelList(const QString& block, const QStringList& keys, QVector<MeshIdType>& ids)
    {
        ids.clear();
        for (const QString& key : keys)
        {
            const QRegularExpression re(
                QStringLiteral("\\b%1\\b(?:\\s+List\\s*<[^>]+>)?\\s*(\\d+)\\s*\\(([^)]*)\\)").arg(QRegularExpression::escape(key)),
                QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
            const auto m = re.match(block);
            if (!m.hasMatch()) continue;
            bool nOk = false;
            const int expected = m.captured(1).toInt(&nOk);
            if (!nOk || expected < 0) return false;
            const QStringList toks = m.captured(2).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            ids.reserve(expected);
            for (int i = 0; i < expected && i < toks.size(); ++i)
            {
                bool ok = false;
                const qint64 v = toks.at(i).toLongLong(&ok);
                if (ok && v >= 0) ids.push_back(static_cast<MeshIdType>(v));
            }
            return ids.size() == expected;
        }
        return false;
    }

    struct FoamZoneInfo
    {
        QString name;
        QVector<MeshIdType> ids;
        QVector<bool> flipMap; // faceZone only; empty means all false
    };

    static bool findFoamZoneEntries(const QByteArray& raw,
                                    const QString& zoneType,
                                    QVector<QPair<QString, qint64>>& entries)
    {
        entries.clear();
        const QString text = QString::fromLatin1(raw);
        const QRegularExpression re(
            QStringLiteral("([A-Za-z_][A-Za-z0-9_.-]*)\\s*\\{\\s*type\\s+%1\\s*;")
                .arg(QRegularExpression::escape(zoneType)),
            QRegularExpression::CaseInsensitiveOption);
        auto it = re.globalMatch(text);
        while (it.hasNext())
        {
            const auto m = it.next();
            entries.push_back(qMakePair(m.captured(1), static_cast<qint64>(m.capturedEnd(0))));
        }
        return !entries.isEmpty();
    }

    static qint64 findFoamListAfterKey(const QByteArray& raw,
                                       qint64 begin,
                                       qint64 end,
                                       const QStringList& keys,
                                       const QByteArray& typeToken)
    {
        qint64 best = -1;
        int matchedLen = 0;
        for (const QString& key : keys)
        {
            const QByteArray kb = key.toLatin1();
            qint64 p = raw.indexOf(kb, begin);
            if (p >= 0 && p < end && (best < 0 || p < best))
            {
                best = p;
                matchedLen = kb.size();
            }
        }
        if (best < 0) return -1;
        qint64 pos = best + matchedLen;
        return skipFoamListTypeToken(raw, pos, typeToken);
    }

    static bool readFoamZoneFile(const QString& path,
                                 const QString& zoneType,
                                 const QStringList& listKeys,
                                 QVector<FoamZoneInfo>& zones,
                                 QString* warning)
    {
        zones.clear();
        QFile file(path);
        if (!file.exists()) return true;
        if (!file.open(QIODevice::ReadOnly))
        {
            if (warning) *warning = QStringLiteral("无法读取 %1：%2").arg(QFileInfo(path).fileName(), file.errorString());
            return false;
        }
        const QByteArray raw = file.readAll();
        FoamHeaderInfo header;
        QString err;
        if (!parseFoamHeader(raw, header, &err))
        {
            if (warning) *warning = QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), err);
            return false;
        }

        QVector<QPair<QString, qint64>> entries;
        if (!findFoamZoneEntries(raw, zoneType, entries)) return true;

        for (int zi = 0; zi < entries.size(); ++zi)
        {
            const qint64 begin = entries[zi].second;
            const qint64 end = (zi + 1 < entries.size()) ? entries[zi + 1].second : raw.size();
            const qint64 listPos = findFoamListAfterKey(raw, begin, end, listKeys, QByteArrayLiteral("List<label>"));
            if (listPos < 0)
            {
                if (warning && warning->isEmpty())
                    *warning = QStringLiteral("%1 中 zone %2 缺少 addressing 列表，已跳过。")
                                   .arg(QFileInfo(path).fileName(), entries[zi].first);
                continue;
            }

            QVector<qint64> rawIds;
            qint64 nextPos = 0;
            QString listErr;
            if (!readFoamLabelListAt(raw, listPos, header, rawIds, nextPos, &listErr))
            {
                if (warning && warning->isEmpty())
                    *warning = QStringLiteral("%1 中 zone %2 读取失败：%3")
                                   .arg(QFileInfo(path).fileName(), entries[zi].first, listErr);
                continue;
            }

            FoamZoneInfo zone;
            zone.name = entries[zi].first;
            zone.ids.reserve(rawIds.size());
            for (qint64 id : rawIds)
                if (id >= 0) zone.ids.push_back(static_cast<MeshIdType>(id));

            if (zoneType.compare(QStringLiteral("faceZone"), Qt::CaseInsensitive) == 0)
            {
                const qint64 flipPos = findFoamListAfterKey(raw, begin, end,
                    {QStringLiteral("flipMap")}, QByteArrayLiteral("List<bool>"));
                if (flipPos >= 0)
                {
                    QVector<bool> flips;
                    qint64 flipNext = 0;
                    QString flipErr;
                    if (readFoamBoolListAt(raw, flipPos, header, flips, flipNext, &flipErr) && flips.size() == zone.ids.size())
                        zone.flipMap = flips;
                    else if (warning && warning->isEmpty())
                        *warning = QStringLiteral("%1 中 faceZone %2 的 flipMap 无法完整读取，导出时将按 false 处理。")
                                       .arg(QFileInfo(path).fileName(), zone.name);
                }
            }
            zones.push_back(zone);
        }
        return true;
    }

	static int unifiedKetypeFromCell(vtkCell* cell, int fallback)
	{
		if (!cell) return fallback;
		int ketype = 0;
		if (MeshElementTypes::fromVtk(cell->GetCellType(),
			static_cast<int>(cell->GetNumberOfPoints()), ketype))
			return ketype;
		return fallback;
	}

	static vtkIdType solverUnsupportedCellCount(vtkUnstructuredGrid* grid)
	{
		if (!grid) return 0;
		auto* ketype = vtkIntArray::SafeDownCast(grid->GetCellData()->GetArray("KETYPE"));
		if (!ketype) return grid->GetNumberOfCells();
		vtkIdType count = 0;
		const vtkIdType n = std::min<vtkIdType>(grid->GetNumberOfCells(), ketype->GetNumberOfTuples());
		for (vtkIdType i = 0; i < n; ++i)
			if (ketype->GetValue(i) <= 0) ++count;
		return count;
	}

	static int gridHighestCellDimension(vtkUnstructuredGrid* grid)
	{
		if (!grid || grid->GetNumberOfCells() <= 0) return -1;
		int maxDim = -1;
		auto* types = grid->GetDistinctCellTypesArray();
		if (types)
		{
			for (vtkIdType i = 0; i < types->GetNumberOfTuples(); ++i)
				maxDim = std::max(maxDim, vtkCellTypes::GetDimension(types->GetValue(i)));
		}
		if (maxDim >= 0) return maxDim;
		for (vtkIdType i = 0; i < grid->GetNumberOfCells(); ++i)
		{
			vtkCell* cell = grid->GetCell(i);
			if (cell) maxDim = std::max(maxDim, cell->GetCellDimension());
		}
		return maxDim;
	}

	static void setSolverCompatibilityWarning(vtkUnstructuredGrid* grid, QString* errMsg, const QString& source)
	{
		Q_UNUSED(grid);
		Q_UNUSED(errMsg);
		Q_UNUSED(source);
		// OpenFOAM project: legacy solver KETYPE compatibility is not a user-facing concern.
	}

} // namespace

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::importFlac3D(const QString& fileName, QString* errMsg)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	clearPickMap();

	auto grid = loadFlac3dGrid(fileName);
	if (!grid || grid->GetNumberOfCells() == 0)
	{
		if (errMsg)
			*errMsg = QObject::tr("无法解析 Flac3D 网格: %1").arg(fileName);
		return nullptr;
	}

	ensureDefaultArrays(grid);

	auto* cd = grid->GetCellData();
	auto* fd = grid->GetFieldData();

	// GroupName 是 vtkStringArray（vtkAbstractArray），不能用 GetArray 取
	auto* groupArr = cd ? vtkStringArray::SafeDownCast(cd->GetAbstractArray("GroupName")) : nullptr;
	auto* ketypeArr = cd ? vtkIntArray::SafeDownCast(cd->GetArray("KETYPE")) : nullptr;
	auto* nodeIdArr = grid->GetPointData()
		? vtkIntArray::SafeDownCast(grid->GetPointData()->GetArray("node_id"))
		: nullptr;

	QHash<QString, int> groupToPhysId;
	int nextPhysId = 1;

	if (!groupArr)
	{
		qWarning() << "[Flac3D] GroupName array missing or type mismatch";
	}

	const vtkIdType nCells = grid->GetNumberOfCells();
	for (vtkIdType cid = 0; cid < nCells; ++cid)
	{
		const QString groupName = (groupArr && cid < groupArr->GetNumberOfValues())
			? QString::fromStdString(groupArr->GetValue(cid)).trimmed()
			: QString();

		if (groupName.isEmpty())
			continue;

		// 使用完整分组串（例如 slotA;slotB），避免只取第一个组导致材料分区塌缩
		const QString groupKey = groupName;
		if (groupKey.isEmpty())
			continue;

		int physId = groupToPhysId.value(groupKey, 0);
		if (physId == 0)
		{
			physId = nextPhysId++;
			groupToPhysId.insert(groupKey, physId);
			m_mshPickMap.physIdToName.insert(physId, groupKey);
			m_mshPickMap.physIdToDim.insert(physId, 3);
		}

		appendDomainPhysicalCell(m_mshPickMap, physId, static_cast<MeshIdType>(cid));
		if (ketypeArr)
		{
			vtkCell* cell = grid->GetCell(cid);
			ketypeArr->SetValue(cid, unifiedKetypeFromCell(cell, ketypeArr->GetValue(cid)));
		}
	}

	if (nodeIdArr)
	{
		const vtkIdType nPts = nodeIdArr->GetNumberOfTuples();
		for (vtkIdType pid = 0; pid < nPts; ++pid)
		{
			const int vtkPid = static_cast<int>(pid);
			const int nodeId = nodeIdArr->GetValue(pid);
			m_mshPickMap.pointIdToNodeId.insert(vtkPid, nodeId);
			m_mshPickMap.nodeIdToPointId.insert(nodeId, vtkPid);
		}
	}

	// 同步一份 RegionId/RegionName，方便后续统一按区域批量赋材
	auto regionIdArr = vtkSmartPointer<vtkIntArray>::New();
	regionIdArr->SetName("RegionId");
	regionIdArr->SetNumberOfTuples(nCells);

	auto regionNameArr = vtkSmartPointer<vtkStringArray>::New();
	regionNameArr->SetName("RegionName");
	regionNameArr->SetNumberOfValues(nCells);

	for (vtkIdType cid = 0; cid < nCells; ++cid)
	{
		int regionId = 0;
		QString regionName;
		const QString groupName = (groupArr && cid < groupArr->GetNumberOfValues())
			? QString::fromStdString(groupArr->GetValue(cid)).trimmed() : QString();
		regionId = groupToPhysId.value(groupName, 0);
		regionName = m_mshPickMap.physIdToName.value(regionId);
		regionIdArr->SetValue(cid, regionId);
		regionNameArr->SetValue(cid, regionName.toStdString());
	}

	if (cd)
	{
		cd->AddArray(regionIdArr);
		cd->AddArray(regionNameArr);
	}

	if (fd)
	{
		auto* zNames = vtkStringArray::SafeDownCast(fd->GetAbstractArray("ZGroupNames"));
		if (zNames)
		{
			auto bndNames = vtkSmartPointer<vtkStringArray>::New();
			auto bndDims = vtkSmartPointer<vtkIntArray>::New();
			bndNames->SetName("BndGroupNames");
			bndDims->SetName("BndGroupDims");
			for (vtkIdType i = 0; i < zNames->GetNumberOfValues(); ++i)
			{
				bndNames->InsertNextValue(zNames->GetValue(i));
				bndDims->InsertNextValue(3);
			}
			fd->AddArray(bndNames);
			fd->AddArray(bndDims);
		}
	}

	qInfo() << "[Flac3D] unique Physical domain count=" << groupToPhysId.size();

	m_mshPickMap.meshDim = std::max(0, gridHighestCellDimension(grid));
	normalizePhysicalTagSets(m_mshPickMap, QStringLiteral("Flac3D"));
	if (errMsg) errMsg->clear();
	setSolverCompatibilityWarning(grid, errMsg, QStringLiteral("Flac3D 网格"));
	return grid;
}

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::importInp(const QString& fileName, QString* errMsg)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	clearPickMap();

	auto grid = loadAbaqusInpGrid(fileName);
	if (!grid || grid->GetNumberOfCells() == 0)
	{
		if (errMsg)
			*errMsg = QObject::tr("无法解析 Abaqus 网格: %1").arg(fileName);
		return nullptr;
	}
	ensureDefaultArrays(grid);

	m_mshPickMap.meshDim = std::max(0, gridHighestCellDimension(grid));
	normalizePhysicalTagSets(m_mshPickMap, QStringLiteral("AbaqusInp"));
	if (errMsg) errMsg->clear();
	setSolverCompatibilityWarning(grid, errMsg, QStringLiteral("Abaqus INP"));
	return grid;
}

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::loadCurrentGmshMesh(QString* errMsg)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	auto fail = [&](const QString& s) -> vtkSmartPointer<vtkUnstructuredGrid> {
		if (errMsg)
			*errMsg = s;
		qWarning() << "[loadCurrentGmshMesh]" << s;
		return nullptr;
		};

	if (errMsg) errMsg->clear();

	GmshRuntime::Exclusive runtime(false);
	if (!runtime.acquired())
		return fail(QStringLiteral("Gmsh 正在执行其他网格任务，当前内存模型暂不可读取"));
	if (!gmsh::isInitialized())
		return fail(QStringLiteral("Gmsh 尚未初始化"));

	clearPickMap();

	auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
	auto pts = vtkSmartPointer<vtkPoints>::New();
	pts->SetDataTypeToDouble();

	std::vector<std::size_t> nodeTags;
	std::vector<double> nodeCoords;
	std::vector<double> nodeParams;
	gmsh::model::mesh::getNodes(nodeTags, nodeCoords, nodeParams);
	if (nodeTags.empty())
	{
		return fail(QString("Gmsh 当前模型没有节点"));
	}

	QHash<std::size_t, vtkIdType> nodeIdToPointId;
	nodeIdToPointId.reserve(static_cast<int>(nodeTags.size()));

	auto nodeIdArr = vtkSmartPointer<vtkIntArray>::New();
	nodeIdArr->SetName("node_id");
	nodeIdArr->SetNumberOfComponents(1);

	for (std::size_t i = 0; i < nodeTags.size(); ++i)
	{
		const std::size_t nid = nodeTags[i];
		const double x = nodeCoords[3 * i + 0];
		const double y = nodeCoords[3 * i + 1];
		const double z = nodeCoords[3 * i + 2];
		const vtkIdType pid = pts->InsertNextPoint(x, y, z);
		nodeIdToPointId.insert(nid, pid);

		const int nodeId = static_cast<int>(nid);
		nodeIdArr->InsertNextValue(nodeId);
		m_mshPickMap.pointIdToNodeId.insert(static_cast<int>(pid), nodeId);
		m_mshPickMap.nodeIdToPointId.insert(nodeId, static_cast<int>(pid));
	}

	grid->SetPoints(pts);
	grid->GetPointData()->AddArray(nodeIdArr);

	auto ketypeArr = vtkSmartPointer<vtkIntArray>::New();
	ketypeArr->SetName("KETYPE");
	auto elemIdArr = vtkSmartPointer<vtkIntArray>::New();
	elemIdArr->SetName("elem_id");
	auto regionIdArr = vtkSmartPointer<vtkIntArray>::New();
	regionIdArr->SetName("RegionId");

	QHash<int, QVector<QVector<int>>> tmpEdgeElems;
	QHash<int, QVector<QVector<int>>> tmpFaceElems;

	auto gmshInfo = [](int gmshType, MeshElementTypes::Info& info) -> bool
		{
			return MeshElementTypes::fromGmsh(gmshType, info);
		};

	auto dimHasImportableElements = [&](int dim) -> bool
		{
			std::vector<std::pair<int, int>> entities;
			gmsh::model::getEntities(entities, dim);
			for (const auto& ent : entities)
			{
				std::vector<int> elementTypes;
				std::vector<std::vector<std::size_t>> elementTags;
				std::vector<std::vector<std::size_t>> elementNodes;
				gmsh::model::mesh::getElements(elementTypes, elementTags, elementNodes, dim,
					ent.second);
				for (std::size_t i = 0; i < elementTypes.size(); ++i)
				{
					MeshElementTypes::Info info;
					if (!gmshInfo(elementTypes[i], info) || info.dim != dim)
						continue;
					if (i < elementTags.size() && !elementTags[i].empty())
						return true;
				}
			}
			return false;
		};

	int targetCellDim = -1;
	for (int dim = 3; dim >= 0; --dim)
	{
		if (dimHasImportableElements(dim))
		{
			targetCellDim = dim;
			break;
		}
	}
	if (targetCellDim < 0)
	{
		return fail(QString("Gmsh 当前模型没有可导入单元"));
	}
	m_mshPickMap.meshDim = targetCellDim;

	for (int dim = 0; dim <= 3; ++dim)
	{
		std::vector<std::pair<int, int>> entities;
		gmsh::model::getEntities(entities, dim);
		for (const auto& ent : entities)
		{
			const int entityTag = ent.second;

			std::vector<int> physTags;
			gmsh::model::getPhysicalGroupsForEntity(dim, entityTag, physTags);
			const int primaryPhysId = physTags.empty() ? 0 : physTags.front();
			for (int groupPhysId : physTags)
			{
				if (groupPhysId <= 0) continue;
				QString physName;
				try
				{
					std::string n;
					gmsh::model::getPhysicalName(dim, groupPhysId, n);
					physName = QString::fromStdString(n).trimmed();
				}
				catch (...)
				{
				}
				physName = sanitizePhysicalDisplayName(dim, groupPhysId, physName);
				MeshTagSet& physicalSet = ensurePhysicalTagSet(m_mshPickMap, groupPhysId, dim, QStringLiteral("Gmsh"));
				if (physicalSet.key.isValid())
				{
					physicalSet.name = physName;
					updateLegacyPhysicalCompat(m_mshPickMap, dim, groupPhysId, physName);
				}
			}

			std::vector<int> elementTypes;
			std::vector<std::vector<std::size_t>> elementTags;
			std::vector<std::vector<std::size_t>> elementNodes;
			gmsh::model::mesh::getElements(elementTypes, elementTags, elementNodes, dim, entityTag);

			for (std::size_t i = 0; i < elementTypes.size(); ++i)
			{
				const int gmshType = elementTypes[i];
				MeshElementTypes::Info typeInfo;
				if (!gmshInfo(gmshType, typeInfo))
					continue;
				const int vtkType = typeInfo.vtkType;

				std::string name;
				int eDim = 0, order = 0, numNodes = 0;
				std::vector<double> localNodeCoords;
				int numPrimaryNodes = 0;
				gmsh::model::mesh::getElementProperties(gmshType, name, eDim, order, numNodes,
					localNodeCoords, numPrimaryNodes);
				if (numNodes <= 0 || typeInfo.vtkNodeCount <= 0 || typeInfo.vtkNodeCount > numNodes)
					continue;

				const auto& tags = elementTags[i];
				const auto& nodes = elementNodes[i];
				if (nodes.size() != tags.size() * static_cast<std::size_t>(numNodes))
					continue;

				for (std::size_t e = 0; e < tags.size(); ++e)
				{
					std::vector<vtkIdType> ids(static_cast<std::size_t>(typeInfo.vtkNodeCount));
					bool ok = true;
					for (int k = 0; k < typeInfo.vtkNodeCount; ++k)
					{
						const int gmshLocal = MeshElementTypes::gmshNodeIndexForVtk(gmshType, k);
						if (gmshLocal < 0 || gmshLocal >= numNodes)
						{
							ok = false;
							break;
						}
						const std::size_t nodeId = nodes[e * static_cast<std::size_t>(numNodes) +
							static_cast<std::size_t>(gmshLocal)];
						auto it = nodeIdToPointId.constFind(nodeId);
						if (it == nodeIdToPointId.constEnd())
						{
							ok = false;
							break;
						}
						ids[static_cast<std::size_t>(k)] = it.value();
					}
					if (!ok)
						continue;

					// 只把当前模型的最高维单元放入真实计算/显示网格。
					// 低维 Physical 边界只进入 MshPickMap，不能混入 m_importedGrid，
					// 否则 3D 模型打开工程后会显示“体网格 + 边界面单元”的重复壳。
					const bool shouldInsertCell = (dim == targetCellDim);

					vtkIdType cid = -1;
					if (shouldInsertCell)
					{
						cid = grid->InsertNextCell(vtkType, typeInfo.vtkNodeCount, ids.data());
						elemIdArr->InsertNextValue(static_cast<int>(tags[e]));
						// The display filter reads cell RegionId, while material and
						// boundary bindings use Physical tag sets. Keep both in sync.
						regionIdArr->InsertNextValue(primaryPhysId);
																		ketypeArr->InsertNextValue(typeInfo.ketype);
					}

					for (int groupPhysId : physTags)
					{
						if (groupPhysId <= 0) continue;

						if (dim == targetCellDim)
						{
							appendPhysicalCell(m_mshPickMap, groupPhysId, targetCellDim,
								static_cast<MeshIdType>(cid), QStringLiteral("Gmsh"));

							// 2D 模型时，域单元本身就是“可选面”；1D
							// 模型时，域单元本身就是“可选线”。
							if (targetCellDim == 2)
							{
								const int cornerN =
									(numPrimaryNodes >= 3 ? std::min(numPrimaryNodes, typeInfo.vtkNodeCount) : typeInfo.vtkNodeCount);
								const int n = std::min(cornerN, 4);
								QVector<int> facePts;
								facePts.reserve(n);
								for (int k = 0; k < n; ++k)
								{
									if (ids[k] <= std::numeric_limits<int>::max())
									{
										const int pk = static_cast<int>(ids[k]);
										appendPhysicalBoundaryPoint(m_mshPickMap, groupPhysId, 2, pk, QStringLiteral("Gmsh"));
										facePts.push_back(pk);
									}
								}
								if (facePts.size() >= 3)
								{
									tmpFaceElems[groupPhysId].push_back(facePts);
								}
							}
							else if (targetCellDim == 1)
							{
								if (numNodes >= 2 && ids[0] <= std::numeric_limits<int>::max() &&
									ids[1] <= std::numeric_limits<int>::max())
								{
									const int p0 = static_cast<int>(ids[0]);
									const int p1 = static_cast<int>(ids[1]);
									appendPhysicalBoundaryPoint(m_mshPickMap, groupPhysId, 1, p0, QStringLiteral("Gmsh"));
									appendPhysicalBoundaryPoint(m_mshPickMap, groupPhysId, 1, p1, QStringLiteral("Gmsh"));
									tmpEdgeElems[groupPhysId].push_back(QVector<int>{p0, p1});
								}
							}
						}
						else if (dim < targetCellDim)
						{
							if (dim == 0)
							{
								if (numNodes >= 1 && ids[0] <= std::numeric_limits<int>::max())
								{
									appendPhysicalBoundaryPoint(m_mshPickMap, groupPhysId, 0, static_cast<int>(ids[0]), QStringLiteral("Gmsh"));
								}
							}
							else if (dim == 1)
							{
								if (numNodes >= 2 && ids[0] <= std::numeric_limits<int>::max() &&
									ids[1] <= std::numeric_limits<int>::max())
								{
									const int p0 = static_cast<int>(ids[0]);
									const int p1 = static_cast<int>(ids[1]);
									appendPhysicalBoundaryPoint(m_mshPickMap, groupPhysId, 1, p0, QStringLiteral("Gmsh"));
									appendPhysicalBoundaryPoint(m_mshPickMap, groupPhysId, 1, p1, QStringLiteral("Gmsh"));
									tmpEdgeElems[groupPhysId].push_back(QVector<int>{p0, p1});
								}
							}
							else if (dim == 2)
							{
								const int cornerN =
									(numPrimaryNodes >= 3 ? numPrimaryNodes : numNodes);
								const int n = std::min(cornerN, 4);
								QVector<int> facePts;
								facePts.reserve(n);
								for (int k = 0; k < n; ++k)
								{
									if (ids[k] <= std::numeric_limits<int>::max())
									{
										const int pk = static_cast<int>(ids[k]);
										appendPhysicalBoundaryPoint(m_mshPickMap, groupPhysId, 2, pk, QStringLiteral("Gmsh"));
										facePts.push_back(pk);
									}
								}
								if (facePts.size() >= 3)
								{
									tmpFaceElems[groupPhysId].push_back(facePts);
								}
							}
						}
					
					}
				}
			}
		}
	}

	if (grid->GetNumberOfCells() == 0)
	{
		return fail(QString("Gmsh 当前模型没有可导入的目标维度单元"));
	}

	auto pack2 = [](int a, int b) -> quint64
		{
			const quint32 x = static_cast<quint32>(qMin(a, b));
			const quint32 y = static_cast<quint32>(qMax(a, b));
			return (quint64(x) << 32) | quint64(y);
		};

	auto packN_sorted = [](QVector<int> v) -> QByteArray
		{
			std::sort(v.begin(), v.end());
			QByteArray ba;
			ba.reserve(v.size() * int(sizeof(qint32)));
			for (int x : v)
			{
				const qint32 t = qint32(x);
				ba.append(reinterpret_cast<const char*>(&t), int(sizeof(qint32)));
			}
			return ba;
		};

	QHash<quint64, qint64> edgeIndex;
	QHash<QByteArray, qint64> faceIndex;
	// The boundary index retains exact owner/local ids without indexing interiors.
	if (!MeshBoundaryIndex::build(grid, tmpEdgeElems, tmpFaceElems, edgeIndex, faceIndex))
		return fail(QStringLiteral("无法构建网格边界索引：点编号或四面体拓扑无效"));

	for (auto it = tmpEdgeElems.begin(); it != tmpEdgeElems.end(); ++it)
	{
		const int physId = it.key();
		auto& out = ensurePhysicalTagSet(m_mshPickMap, physId, 1, QStringLiteral("Gmsh")).edgeKeys;
		for (const auto& e2 : it.value())
		{
			if (e2.size() != 2)
				continue;
			const quint64 k = pack2(e2[0], e2[1]);
			auto hit = edgeIndex.find(k);
			if (hit != edgeIndex.end() && hit.value() != -1)
				out.push_back(hit.value());
		}
	}

	for (auto it = tmpFaceElems.begin(); it != tmpFaceElems.end(); ++it)
	{
		const int physId = it.key();
		auto& out = ensurePhysicalTagSet(m_mshPickMap, physId, 2, QStringLiteral("Gmsh")).faceKeys;
		for (const auto& fn : it.value())
		{
			if (fn.size() < 3)
				continue;
			const QByteArray k = packN_sorted(fn);
			auto hit = faceIndex.find(k);
			if (hit != faceIndex.end() && hit.value() != -1)
				out.push_back(hit.value());
		}
	}

	auto dedupI64Vec = [](QVector<qint64>& v)
		{
			std::sort(v.begin(), v.end());
			v.erase(std::unique(v.begin(), v.end()), v.end());
		};

	auto dedupIntVec = [](QVector<int>& v)
		{
			std::sort(v.begin(), v.end());
			v.erase(std::unique(v.begin(), v.end()), v.end());
		};
	grid->GetCellData()->AddArray(ketypeArr);
	grid->GetCellData()->AddArray(elemIdArr);
	grid->GetCellData()->AddArray(regionIdArr);

	ensureDefaultArrays(grid);
	normalizePhysicalTagSets(m_mshPickMap, QStringLiteral("Gmsh"));

	const vtkIdType unsupportedSolver = solverUnsupportedCellCount(grid);
	Q_UNUSED(unsupportedSolver);
	return grid;
}

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::loadPolyMeshFile(const QString& polyMeshDir, QString* errMsg)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
    if (errMsg) errMsg->clear();
    QStringList warnings;
    auto fail = [&](const QString& msg) -> vtkSmartPointer<vtkUnstructuredGrid>
    {
        if (errMsg) *errMsg = msg;
        return nullptr;
    };

    QDir meshDir(polyMeshDir);
    if (!meshDir.exists())
        return fail(QStringLiteral("polyMesh目录不存在：%1").arg(polyMeshDir));

    for (const QString& name : {QStringLiteral("points"), QStringLiteral("faces"), QStringLiteral("owner"), QStringLiteral("neighbour")})
    {
        if (!QFileInfo::exists(meshDir.filePath(name)))
            return fail(QStringLiteral("缺失polyMesh核心文件：%1").arg(meshDir.filePath(name)));
    }

    auto readRaw = [&](const QString& path, QByteArray& raw, FoamHeaderInfo& header, QString& error) -> bool
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
        {
            error = QStringLiteral("打开失败 %1：%2").arg(path, f.errorString());
            return false;
        }
        raw = f.readAll();
        if (!parseFoamHeader(raw, header, &error))
        {
            error = QStringLiteral("%1：%2").arg(QFileInfo(path).fileName(), error);
            return false;
        }
        return true;
    };

    auto readLabelList = [&](const QString& path, std::vector<qint64>& values, QString& error) -> bool
    {
        values.clear();
        QByteArray raw;
        FoamHeaderInfo header;
        if (!readRaw(path, raw, header, error)) return false;
        QVector<qint64> parsed;
        qint64 nextPos = 0;
        if (!readFoamLabelListAt(raw, header.bodyPos, header, parsed, nextPos, &error))
        {
            error = QStringLiteral("%1：%2").arg(QFileInfo(path).fileName(), error);
            return false;
        }
        values.assign(parsed.begin(), parsed.end());
        return true;
    };

    auto points = vtkSmartPointer<vtkPoints>::New();
    points->SetDataType(VTK_DOUBLE);
    {
        QByteArray raw;
        FoamHeaderInfo header;
        QString error;
        const QString path = meshDir.filePath(QStringLiteral("points"));
        if (!readRaw(path, raw, header, error)) return fail(error);
        qint64 count = 0, pos = 0;
        if (!readFoamCountAndOpenParen(raw, header.bodyPos, count, pos, &error))
            return fail(QStringLiteral("points：%1").arg(error));
        if (count <= 0) return fail(QStringLiteral("points 数量为0"));
        points->SetNumberOfPoints(static_cast<vtkIdType>(count));
        if (header.binary)
        {
            for (qint64 i = 0; i < count; ++i)
            {
                double xyz[3] = {0.0, 0.0, 0.0};
                for (int c = 0; c < 3; ++c)
                {
                    if (!readFoamScalarBinary(raw, pos, header, xyz[c]))
                        return fail(QStringLiteral("points binary 坐标读取失败（point=%1, component=%2）").arg(i).arg(c));
                }
                points->SetPoint(static_cast<vtkIdType>(i), xyz);
            }
        }
        else
        {
            const QString text = QString::fromLatin1(raw.mid(pos));
            const QRegularExpression numberRe(QStringLiteral("[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?"));
            auto it = numberRe.globalMatch(text);
            for (qint64 i = 0; i < count; ++i)
            {
                double xyz[3];
                for (int c = 0; c < 3; ++c)
                {
                    if (!it.hasNext()) return fail(QStringLiteral("points ASCII 坐标数量不足"));
                    bool ok = false;
                    xyz[c] = it.next().captured().toDouble(&ok);
                    if (!ok) return fail(QStringLiteral("points ASCII 坐标解析失败"));
                }
                points->SetPoint(static_cast<vtkIdType>(i), xyz);
            }
        }
    }

    std::vector<qint64> ownerArr, neighbourArr;
    {
        QString error;
        if (!readLabelList(meshDir.filePath(QStringLiteral("owner")), ownerArr, error)) return fail(error);
        if (!readLabelList(meshDir.filePath(QStringLiteral("neighbour")), neighbourArr, error)) return fail(error);
    }

    std::vector<std::vector<vtkIdType>> faceStorage;
    {
        QByteArray raw;
        FoamHeaderInfo header;
        QString error;
        const QString path = meshDir.filePath(QStringLiteral("faces"));
        if (!readRaw(path, raw, header, error)) return fail(error);

        const bool compact = header.className.compare(QStringLiteral("faceCompactList"), Qt::CaseInsensitive) == 0;
        if (compact)
        {
            // Binary OpenFOAM normally writes faces as CompactListList<label>:
            // first an offsets labelList (nFaces + 1), then one packed values labelList.
            QVector<qint64> offsets, packed;
            qint64 posAfterOffsets = 0, posAfterPacked = 0;
            if (!readFoamLabelListAt(raw, header.bodyPos, header, offsets, posAfterOffsets, &error))
                return fail(QStringLiteral("faces compact offsets：%1").arg(error));
            if (!readFoamLabelListAt(raw, posAfterOffsets, header, packed, posAfterPacked, &error))
                return fail(QStringLiteral("faces compact values：%1").arg(error));
            if (offsets.isEmpty()) return fail(QStringLiteral("faceCompactList offsets 为空"));
            if (offsets.front() != 0)
                return fail(QStringLiteral("faceCompactList offsets[0] 必须为0"));
            if (offsets.back() != packed.size())
                return fail(QStringLiteral("faceCompactList offsets 尾值与 packed values 数量不一致"));
            faceStorage.reserve(static_cast<size_t>(offsets.size() - 1));
            for (int f = 0; f + 1 < offsets.size(); ++f)
            {
                const qint64 a = offsets[f], b = offsets[f + 1];
                if (a < 0 || b < a || b > packed.size() || b - a < 3)
                    return fail(QStringLiteral("faceCompactList 面%1 offsets 非法").arg(f));
                std::vector<vtkIdType> face;
                face.reserve(static_cast<size_t>(b - a));
                for (qint64 j = a; j < b; ++j)
                {
                    const qint64 id = packed[static_cast<int>(j)];
                    if (id < 0 || id >= points->GetNumberOfPoints())
                        return fail(QStringLiteral("faceCompactList 面%1点ID非法").arg(f));
                    face.push_back(static_cast<vtkIdType>(id));
                }
                faceStorage.push_back(std::move(face));
            }
        }
        else
        {
            qint64 nFaces = 0, pos = 0;
            if (!readFoamCountAndOpenParen(raw, header.bodyPos, nFaces, pos, &error))
                return fail(QStringLiteral("faces：%1").arg(error));
            if (nFaces <= 0) return fail(QStringLiteral("faces 数量为0"));
            faceStorage.reserve(static_cast<size_t>(nFaces));

            if (header.binary)
            {
                // Non-standard exporters sometimes emit binary faceList instead
                // of faceCompactList. Support it as a compatibility path.
                for (qint64 f = 0; f < nFaces; ++f)
                {
                    qint64 nVtx = 0;
                    if (!readFoamLabelBinary(raw, pos, header, nVtx) || nVtx < 3 || nVtx > 1000000)
                        return fail(QStringLiteral("faces binary 面%1顶点数非法").arg(f));
                    std::vector<vtkIdType> face;
                    face.reserve(static_cast<size_t>(nVtx));
                    for (qint64 i = 0; i < nVtx; ++i)
                    {
                        qint64 id = -1;
                        if (!readFoamLabelBinary(raw, pos, header, id) || id < 0 || id >= points->GetNumberOfPoints())
                            return fail(QStringLiteral("faces binary 面%1点ID非法").arg(f));
                        face.push_back(static_cast<vtkIdType>(id));
                    }
                    faceStorage.push_back(std::move(face));
                }
            }
            else
            {
                for (qint64 f = 0; f < nFaces; ++f)
                {
                    qint64 nVtx = 0;
                    if (!readFoamIntegerAscii(raw, pos, nVtx) || nVtx < 3 || nVtx > 1000000)
                        return fail(QStringLiteral("faces ASCII 面%1顶点数非法").arg(f));
                    skipFoamSpaceAndComments(raw, pos);
                    if (pos >= raw.size() || raw.at(pos) != '(')
                        return fail(QStringLiteral("faces ASCII 面%1缺少左圆括号").arg(f));
                    ++pos;
                    std::vector<vtkIdType> face;
                    face.reserve(static_cast<size_t>(nVtx));
                    for (qint64 i = 0; i < nVtx; ++i)
                    {
                        qint64 id = -1;
                        if (!readFoamIntegerAscii(raw, pos, id) || id < 0 || id >= points->GetNumberOfPoints())
                            return fail(QStringLiteral("faces ASCII 面%1点ID非法").arg(f));
                        face.push_back(static_cast<vtkIdType>(id));
                    }
                    skipFoamSpaceAndComments(raw, pos);
                    if (pos >= raw.size() || raw.at(pos) != ')')
                        return fail(QStringLiteral("faces ASCII 面%1缺少右圆括号").arg(f));
                    ++pos;
                    faceStorage.push_back(std::move(face));
                }
            }
        }
    }

    if (ownerArr.empty() || ownerArr.size() != faceStorage.size())
        return fail(QStringLiteral("owner 与 faces 数量不一致：owner=%1 faces=%2").arg(ownerArr.size()).arg(faceStorage.size()));
    if (neighbourArr.size() > ownerArr.size())
        return fail(QStringLiteral("neighbour 数量大于 faces 数量"));

    // Canonical OpenFOAM stores neighbour entries for internal faces only.
    // Some OpenFOAM polyMesh producers instead emit one entry per face and fill the trailing
    // boundary-face entries with -1. Normalize that representation here so all
    // code below can keep using neighbourArr.size() as firstBoundaryFace.
    auto firstNegativeNeighbour = std::find_if(
        neighbourArr.begin(), neighbourArr.end(), [](qint64 value) { return value < 0; });
    if (firstNegativeNeighbour != neighbourArr.end())
    {
        if (std::any_of(firstNegativeNeighbour, neighbourArr.end(),
                        [](qint64 value) { return value >= 0; }))
        {
            return fail(QStringLiteral("neighbour 中边界占位符之后仍存在内部面编号"));
        }
        const size_t firstBoundaryFace = static_cast<size_t>(
            std::distance(neighbourArr.begin(), firstNegativeNeighbour));
        warnings << QStringLiteral(
            "检测到 OpenFOAM 完整 neighbour 列表：已忽略 %1 个边界面 -1 占位符。")
            .arg(neighbourArr.size() - firstBoundaryFace);
        neighbourArr.resize(firstBoundaryFace);
    }

    qint64 maxCell = -1;
    for (qint64 v : ownerArr) maxCell = std::max(maxCell, v);
    for (qint64 v : neighbourArr) maxCell = std::max(maxCell, v);
    if (maxCell < 0) return fail(QStringLiteral("polyMesh 中没有有效 cell"));
    const qint64 nCells = maxCell + 1;

    std::vector<std::vector<size_t>> cellToFaces(static_cast<size_t>(nCells));
    for (size_t f = 0; f < faceStorage.size(); ++f)
    {
        const qint64 owner = ownerArr[f];
        if (owner < 0 || owner >= nCells) return fail(QStringLiteral("owner[%1]=%2 越界").arg(f).arg(owner));
        cellToFaces[static_cast<size_t>(owner)].push_back(f);
        if (f < neighbourArr.size())
        {
            const qint64 nei = neighbourArr[f];
            if (nei < 0 || nei >= nCells) return fail(QStringLiteral("neighbour[%1]=%2 越界").arg(f).arg(nei));
            cellToFaces[static_cast<size_t>(nei)].push_back(f);
        }
    }

    auto outGrid = vtkSmartPointer<vtkUnstructuredGrid>::New();
    outGrid->SetPoints(points);
    outGrid->Allocate(static_cast<vtkIdType>(nCells));

    // OpenFOAM cells are stored as arbitrary polyhedra, but a large fraction of
    // CFD meshes still have canonical topologies. Preserve that information as
    // cell-data even when VTK_POLYHEDRON is used for robust rendering/import.
    // 1=Tet, 2=Pyramid, 3=Prism/Wedge, 4=Hex, 5=General Polyhedron.
    auto foamCellFamily = vtkSmartPointer<vtkIntArray>::New();
    foamCellFamily->SetName("OpenFOAMCellFamily");
    foamCellFamily->SetNumberOfTuples(static_cast<vtkIdType>(nCells));
    auto foamCellTypeName = vtkSmartPointer<vtkStringArray>::New();
    foamCellTypeName->SetName("OpenFOAMCellType");
    foamCellTypeName->SetNumberOfValues(static_cast<vtkIdType>(nCells));
    auto foamFaceCount = vtkSmartPointer<vtkIntArray>::New();
    foamFaceCount->SetName("OpenFOAMFaceCount");
    foamFaceCount->SetNumberOfTuples(static_cast<vtkIdType>(nCells));

    // Global face index -> local face id in its owner VTK_POLYHEDRON cell.
    std::vector<int> ownerLocalFaceId(faceStorage.size(), -1);

    for (qint64 cellId = 0; cellId < nCells; ++cellId)
    {
        const auto& relatedFaces = cellToFaces[static_cast<size_t>(cellId)];
        if (relatedFaces.empty()) return fail(QStringLiteral("cell %1 没有关联面").arg(cellId));

        std::vector<vtkIdType> uniquePoints;
        QSet<vtkIdType> seen;
        for (size_t f : relatedFaces)
        {
            for (vtkIdType pid : faceStorage[f])
            {
                if (!seen.contains(pid)) { seen.insert(pid); uniquePoints.push_back(pid); }
            }
        }

        std::vector<vtkIdType> faceStream;
        for (int localFace = 0; localFace < static_cast<int>(relatedFaces.size()); ++localFace)
        {
            const size_t f = relatedFaces[static_cast<size_t>(localFace)];
            const auto& face = faceStorage[f];
            faceStream.push_back(static_cast<vtkIdType>(face.size()));
            if (ownerArr[f] == cellId)
            {
                if (ownerLocalFaceId[f] < 0) ownerLocalFaceId[f] = localFace;
                for (vtkIdType pid : face) faceStream.push_back(pid);
            }
            else
            {
                for (auto it = face.rbegin(); it != face.rend(); ++it) faceStream.push_back(*it);
            }
        }

        int triangles = 0, quads = 0, otherFaces = 0;
        for (size_t f : relatedFaces)
        {
            const int n = static_cast<int>(faceStorage[f].size());
            if (n == 3) ++triangles;
            else if (n == 4) ++quads;
            else ++otherFaces;
        }
        int family = 5;
        QString typeName = QStringLiteral("Polyhedron");
        if (relatedFaces.size() == 4 && triangles == 4 && uniquePoints.size() == 4)
        {
            family = 1; typeName = QStringLiteral("Tetra");
        }
        else if (relatedFaces.size() == 5 && triangles == 4 && quads == 1 && otherFaces == 0 && uniquePoints.size() == 5)
        {
            family = 2; typeName = QStringLiteral("Pyramid");
        }
        else if (relatedFaces.size() == 5 && triangles == 2 && quads == 3 && otherFaces == 0 && uniquePoints.size() == 6)
        {
            family = 3; typeName = QStringLiteral("Prism");
        }
        else if (relatedFaces.size() == 6 && quads == 6 && otherFaces == 0 && uniquePoints.size() == 8)
        {
            family = 4; typeName = QStringLiteral("Hex");
        }
        foamCellFamily->SetValue(static_cast<vtkIdType>(cellId), family);
        foamCellTypeName->SetValue(static_cast<vtkIdType>(cellId), typeName.toStdString());
        foamFaceCount->SetValue(static_cast<vtkIdType>(cellId), static_cast<int>(relatedFaces.size()));

        outGrid->InsertNextCell(VTK_POLYHEDRON,
            static_cast<vtkIdType>(uniquePoints.size()), uniquePoints.data(),
            static_cast<vtkIdType>(relatedFaces.size()), faceStream.data());
    }

    if (outGrid->GetNumberOfCells() != nCells)
        return fail(QStringLiteral("polyMesh 构建后的 cell 数量不一致"));

    ensureDefaultArrays(outGrid);
    outGrid->GetCellData()->AddArray(foamCellFamily);
    outGrid->GetCellData()->AddArray(foamCellTypeName);
    outGrid->GetCellData()->AddArray(foamFaceCount);

    // OpenFOAM region metadata: a region is the complete mesh; cellZones are
    // subsets and are intentionally kept separate instead of masquerading as materials.
    auto regionId = vtkSmartPointer<vtkIntArray>::New();
    regionId->SetName("RegionId");
    regionId->SetNumberOfTuples(outGrid->GetNumberOfCells());
    auto regionName = vtkSmartPointer<vtkStringArray>::New();
    regionName->SetName("RegionName");
    regionName->SetNumberOfValues(outGrid->GetNumberOfCells());
    for (vtkIdType cid = 0; cid < outGrid->GetNumberOfCells(); ++cid)
    {
        regionId->SetValue(cid, 1);
        regionName->SetValue(cid, "region0");
    }
    outGrid->GetCellData()->AddArray(regionId);
    outGrid->GetCellData()->AddArray(regionName);

    MshPickMap pick;
    pick.meshDim = 3;
    for (vtkIdType pid = 0; pid < outGrid->GetNumberOfPoints(); ++pid)
    {
        pick.pointIdToNodeId.insert(static_cast<int>(pid), static_cast<int>(pid));
        pick.nodeIdToPointId.insert(static_cast<int>(pid), static_cast<int>(pid));
    }
    MeshTagSet& region = ensureNamedTagSet(pick, QStringLiteral("Region"), 3, 1,
                                            QStringLiteral("region0"), QStringLiteral("OpenFOAM"));
    region.cellIds.reserve(static_cast<int>(nCells));
    for (qint64 cid = 0; cid < nCells; ++cid) region.cellIds.push_back(static_cast<MeshIdType>(cid));

    // Read canonical OpenFOAM boundary patches. If boundary is absent, preserve
    // all boundary faces in one default patch instead of guessing by feature angle.
    QVector<FoamPatchInfo> patches;
    QString boundaryErr;
    if (!readFoamBoundaryFile(meshDir.filePath(QStringLiteral("boundary")), patches, &boundaryErr))
        warnings << boundaryErr;

    if (patches.isEmpty())
    {
        FoamPatchInfo p;
        p.name = QStringLiteral("defaultFaces");
        p.type = QStringLiteral("patch");
        p.startFace = static_cast<qint64>(neighbourArr.size());
        p.nFaces = static_cast<qint64>(faceStorage.size() - neighbourArr.size());
        patches.push_back(p);
        warnings << QStringLiteral("未读取到 boundary patch，所有外边界已归入 defaultFaces。");
    }

    auto patchNames = vtkSmartPointer<vtkStringArray>::New();
    patchNames->SetName("OpenFOAMBoundaryPatchNames");
    auto patchTypes = vtkSmartPointer<vtkStringArray>::New();
    patchTypes->SetName("OpenFOAMBoundaryPatchTypes");

    QSet<qint64> assignedBoundaryFaces;
    int patchId = 1;
    for (const FoamPatchInfo& p : patches)
    {
        if (p.startFace < 0 || p.nFaces < 0 || p.startFace + p.nFaces > static_cast<qint64>(faceStorage.size()))
        {
            warnings << QStringLiteral("boundary patch %1 的 startFace/nFaces 越界，已跳过。").arg(p.name);
            ++patchId;
            continue;
        }
        QString patchSource = QStringLiteral("OpenFOAM:BoundaryPatch:%1").arg(p.type);
        const QString dict64 = encodeBoundaryExtra(p.extraBlock);
        if (!dict64.isEmpty()) patchSource += QStringLiteral(";dict64=") + dict64;
        MeshTagSet& set = ensureNamedTagSet(pick, QStringLiteral("BoundaryPatch"), 2, patchId,
            p.name, patchSource);
        QSet<MeshIdType> ptsInPatch;
        for (qint64 f = p.startFace; f < p.startFace + p.nFaces; ++f)
        {
            if (f < static_cast<qint64>(neighbourArr.size()))
            {
                warnings << QStringLiteral("patch %1 包含内部面 %2，已忽略该面。").arg(p.name).arg(f);
                continue;
            }
            if (assignedBoundaryFaces.contains(f))
            {
                warnings << QStringLiteral("boundary face %1 被多个 patch 重复引用，后续引用已忽略。").arg(f);
                continue;
            }
            assignedBoundaryFaces.insert(f);
            const qint64 owner = ownerArr[static_cast<size_t>(f)];
            const int localFace = ownerLocalFaceId[static_cast<size_t>(f)];
            if (localFace >= 0)
                set.faceKeys.push_back(static_cast<MeshIdType>(MeshSubEntityKey::encode(static_cast<vtkIdType>(owner), localFace)));
            for (vtkIdType pid : faceStorage[static_cast<size_t>(f)]) ptsInPatch.insert(static_cast<MeshIdType>(pid));
        }
        set.pointIds = ptsInPatch.values().toVector();
        patchNames->InsertNextValue(p.name.toStdString());
        patchTypes->InsertNextValue(p.type.toStdString());
        ++patchId;
    }
    // A valid boundary file should cover every face after neighbour.size().
    // Preserve malformed/gapped inputs without losing faces by adding a fallback patch.
    QVector<qint64> uncovered;
    for (qint64 f = static_cast<qint64>(neighbourArr.size()); f < static_cast<qint64>(faceStorage.size()); ++f)
        if (!assignedBoundaryFaces.contains(f)) uncovered.push_back(f);
    if (!uncovered.isEmpty())
    {
        MeshTagSet& set = ensureNamedTagSet(pick, QStringLiteral("BoundaryPatch"), 2, patchId,
            QStringLiteral("defaultFaces"), QStringLiteral("OpenFOAM:BoundaryPatch:patch"));
        QSet<MeshIdType> pts;
        for (qint64 f : uncovered)
        {
            const qint64 owner = ownerArr[static_cast<size_t>(f)];
            const int localFace = ownerLocalFaceId[static_cast<size_t>(f)];
            if (localFace >= 0) set.faceKeys.push_back(static_cast<MeshIdType>(MeshSubEntityKey::encode(static_cast<vtkIdType>(owner), localFace)));
            for (vtkIdType pid : faceStorage[static_cast<size_t>(f)]) pts.insert(static_cast<MeshIdType>(pid));
        }
        set.pointIds = pts.values().toVector();
        patchNames->InsertNextValue("defaultFaces");
        patchTypes->InsertNextValue("patch");
        warnings << QStringLiteral("boundary 未覆盖全部外边界，%1 个面已归入 defaultFaces。").arg(uncovered.size());
    }

    MeshCadBoundary::preserve(outGrid, pick);
    outGrid->GetFieldData()->AddArray(patchNames);
    outGrid->GetFieldData()->AddArray(patchTypes);

    // If this polyMesh was produced/confirmed by the Base_Mesh 3D layer workflow,
    // tag the topological neighbourhood of the selected Wall patches. This is a
    // visualization aid (not a claim that every cell in the neighbourhood is a
    // successfully extruded prism): snappyHexMesh can locally suppress layers
    // for quality reasons. The tag lets the UI expose internal layer-region edges.
    const QString layerMarkerPath = meshDir.filePath(QStringLiteral(".base_mesh_boundary_layer"));
    QFile layerMarker(layerMarkerPath);
    int markerLayers = 0;
    QSet<QString> markerPatches;
    if (layerMarker.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        const QString markerText = QString::fromUtf8(layerMarker.readAll());
        const QRegularExpression layerRe(QStringLiteral("(?:^|\\n)layers\\s*=\\s*(\\d+)"));
        const auto lm = layerRe.match(markerText);
        if (lm.hasMatch()) markerLayers = lm.captured(1).toInt();
        const QRegularExpression patchRe(QStringLiteral("(?:^|\\n)patches\\s*=\\s*([^\\r\\n]+)"));
        const auto pm = patchRe.match(markerText);
        if (pm.hasMatch())
        {
            const QStringList names = pm.captured(1).split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (const QString& name : names)
            {
                const QString trimmed = name.trimmed();
                if (!trimmed.isEmpty()) markerPatches.insert(trimmed);
            }
        }
    }
    markerLayers = std::clamp(markerLayers, 0, 200);
    if (markerLayers > 0 && !markerPatches.isEmpty())
    {
        std::vector<std::vector<qint64>> cellNeighbours(static_cast<size_t>(nCells));
        for (size_t f = 0; f < neighbourArr.size(); ++f)
        {
            const qint64 a = ownerArr[f], b = neighbourArr[f];
            if (a >= 0 && a < nCells && b >= 0 && b < nCells)
            {
                cellNeighbours[static_cast<size_t>(a)].push_back(b);
                cellNeighbours[static_cast<size_t>(b)].push_back(a);
            }
        }

        std::vector<int> level(static_cast<size_t>(nCells), 0);
        QVector<qint64> frontier;
        for (const FoamPatchInfo& p : patches)
        {
            if (!markerPatches.contains(p.name)) continue;
            const qint64 begin = std::max<qint64>(0, p.startFace);
            const qint64 end = std::min<qint64>(static_cast<qint64>(ownerArr.size()), p.startFace + p.nFaces);
            for (qint64 f = begin; f < end; ++f)
            {
                const qint64 owner = ownerArr[static_cast<size_t>(f)];
                if (owner >= 0 && owner < nCells && level[static_cast<size_t>(owner)] == 0)
                {
                    level[static_cast<size_t>(owner)] = 1;
                    frontier.push_back(owner);
                }
            }
        }

        for (int depth = 2; depth <= markerLayers && !frontier.isEmpty(); ++depth)
        {
            QVector<qint64> next;
            for (qint64 cid : frontier)
            {
                for (qint64 nei : cellNeighbours[static_cast<size_t>(cid)])
                {
                    if (level[static_cast<size_t>(nei)] != 0) continue;
                    level[static_cast<size_t>(nei)] = depth;
                    next.push_back(nei);
                }
            }
            frontier = std::move(next);
        }

        auto layerLevel = vtkSmartPointer<vtkIntArray>::New();
        layerLevel->SetName("BoundaryLayerNeighbourLevel");
        layerLevel->SetNumberOfTuples(static_cast<vtkIdType>(nCells));
        qint64 tagged = 0;
        for (qint64 cid = 0; cid < nCells; ++cid)
        {
            const int v = level[static_cast<size_t>(cid)];
            layerLevel->SetValue(static_cast<vtkIdType>(cid), v);
            if (v > 0) ++tagged;
        }
        if (tagged > 0)
        {
            outGrid->GetCellData()->AddArray(layerLevel);
            auto requestedLayers = vtkSmartPointer<vtkIntArray>::New();
            requestedLayers->SetName("BoundaryLayerRequestedLayers");
            requestedLayers->InsertNextValue(markerLayers);
            outGrid->GetFieldData()->AddArray(requestedLayers);
        }
    }

    // snappyHexMesh writeFlags(layerSets) can emit an exact cellSet named addedCells.
    // Prefer this exact result over the Wall-neighbour heuristic when available: it
    // represents cells actually inserted by the layer-addition stage. Different
    // OpenFOAM versions may omit the set, so failure here is non-fatal.
    const QString addedCellsPath = meshDir.filePath(QStringLiteral("sets/addedCells"));
    if (QFileInfo::exists(addedCellsPath))
    {
        std::vector<qint64> addedIds;
        QString addedErr;
        if (readLabelList(addedCellsPath, addedIds, addedErr))
        {
            auto addedMask = vtkSmartPointer<vtkIntArray>::New();
            addedMask->SetName("BoundaryLayerAddedCell");
            addedMask->SetNumberOfTuples(static_cast<vtkIdType>(nCells));
            addedMask->FillValue(0);
            qint64 validAdded = 0;
            for (qint64 cid : addedIds)
            {
                if (cid < 0 || cid >= nCells) continue;
                if (addedMask->GetValue(static_cast<vtkIdType>(cid)) == 0) ++validAdded;
                addedMask->SetValue(static_cast<vtkIdType>(cid), 1);
            }
            if (validAdded > 0)
            {
                outGrid->GetCellData()->AddArray(addedMask);
                auto addedCount = vtkSmartPointer<vtkIntArray>::New();
                addedCount->SetName("BoundaryLayerAddedCellCount");
                addedCount->InsertNextValue(static_cast<int>(std::min<qint64>(validAdded, std::numeric_limits<int>::max())));
                outGrid->GetFieldData()->AddArray(addedCount);
            }
        }
        else if (!addedErr.isEmpty())
        {
            warnings << QStringLiteral("读取 snappyHexMesh addedCells 失败，改用 Wall 邻域显示：%1").arg(addedErr);
        }
    }

    // Zones are first-class OpenFOAM mesh selections, not materials/layers.
    auto importZones = [&](const QString& fileName, const QString& category, int dim,
                           const QString& zoneType, const QStringList& listKeys)
    {
        QVector<FoamZoneInfo> zones;
        QString warning;
        if (!readFoamZoneFile(meshDir.filePath(fileName), zoneType, listKeys, zones, &warning))
        {
            if (!warning.isEmpty()) warnings << warning;
            return;
        }
        if (!warning.isEmpty()) warnings << warning;
        int id = 1;
        for (const FoamZoneInfo& zone : zones)
        {
            MeshTagSet& set = ensureNamedTagSet(pick, category, dim, id, zone.name,
                                                QStringLiteral("OpenFOAM:%1").arg(category));
            if (category == QStringLiteral("CellZone"))
            {
                for (MeshIdType cid : zone.ids)
                    if (cid >= 0 && cid < nCells) set.cellIds.push_back(cid);
            }
            else if (category == QStringLiteral("PointZone"))
            {
                for (MeshIdType pid : zone.ids)
                    if (pid >= 0 && pid < outGrid->GetNumberOfPoints()) set.pointIds.push_back(pid);
            }
            else if (category == QStringLiteral("FaceZone"))
            {
                QSet<MeshIdType> pointsInZone;
                QVector<qint64> flippedKeys;
                for (int zoneIndex = 0; zoneIndex < zone.ids.size(); ++zoneIndex)
                {
                    const MeshIdType faceId = zone.ids[zoneIndex];
                    if (faceId < 0 || faceId >= static_cast<MeshIdType>(faceStorage.size())) continue;
                    const qint64 owner = ownerArr[static_cast<size_t>(faceId)];
                    const int localFace = ownerLocalFaceId[static_cast<size_t>(faceId)];
                    if (localFace >= 0)
                    {
                        const qint64 subKey = MeshSubEntityKey::encode(static_cast<vtkIdType>(owner), localFace);
                        set.faceKeys.push_back(static_cast<MeshIdType>(subKey));
                        if (zoneIndex < zone.flipMap.size() && zone.flipMap[zoneIndex]) flippedKeys.push_back(subKey);
                    }
                    for (vtkIdType pid : faceStorage[static_cast<size_t>(faceId)]) pointsInZone.insert(static_cast<MeshIdType>(pid));
                }
                set.pointIds = pointsInZone.values().toVector();
                const QString encodedFlips = encodeFlipKeys(flippedKeys);
                if (!encodedFlips.isEmpty()) set.source += QStringLiteral(";flipKeys64=") + encodedFlips;
            }
            ++id;
        }
    };

    importZones(QStringLiteral("cellZones"), QStringLiteral("CellZone"), 3, QStringLiteral("cellZone"),
                {QStringLiteral("cellLabels"), QStringLiteral("addressing")});
    importZones(QStringLiteral("faceZones"), QStringLiteral("FaceZone"), 2, QStringLiteral("faceZone"),
                {QStringLiteral("faceLabels"), QStringLiteral("addressing")});
    importZones(QStringLiteral("pointZones"), QStringLiteral("PointZone"), 0, QStringLiteral("pointZone"),
                {QStringLiteral("pointLabels"), QStringLiteral("addressing")});

    m_mshPickMap = pick;
    normalizePhysicalTagSets(m_mshPickMap, QStringLiteral("OpenFOAM"));
    outGrid->Squeeze();

    if (errMsg && !warnings.isEmpty()) *errMsg = warnings.join(QStringLiteral("\n"));
    return outGrid;
}




bool MeshGridIO::exportOpenFoamPolyMesh(const QString& polyMeshDir,
                                        vtkUnstructuredGrid* grid,
                                        const MshPickMap& pickMap,
                                        QString* errMsg, double coordinateScale)
{
    if (errMsg) errMsg->clear();
    auto fail = [&](const QString& msg) -> bool
    {
        if (errMsg) *errMsg = msg;
        return false;
    };
    if (!grid || !grid->GetPoints() || grid->GetNumberOfCells() <= 0)
        return fail(QStringLiteral("当前没有可导出的网格"));

    // New projects and imported geometry have native metre coordinates; their
    // output factor is 1. Legacy projects keep their saved scale to avoid
    // breaking historical results. Never guess for an unlabelled legacy file.
    const double coordinateToMetres = coordinateScale == 0.0
        ? MeshLengthUnit::metresPerCoordinate() : coordinateScale;
    if (!std::isfinite(coordinateToMetres) || coordinateToMetres <= 0.0)
        return fail(QStringLiteral("旧工程没有长度单位记录。请先确认其原始几何尺寸，"
                                   "然后在工程根节点选择正确的旧工程单位。新建工程统一使用 m。"));

    QDir dir;
    if (!dir.mkpath(polyMeshDir))
        return fail(QStringLiteral("无法创建 polyMesh 目录：%1").arg(polyMeshDir));

    QVector<vtkIdType> newToOldCell;
    QHash<vtkIdType, int> oldToNewCell;
    for (vtkIdType cid = 0; cid < grid->GetNumberOfCells(); ++cid)
    {
        vtkCell* cell = grid->GetCell(cid);
        if (!cell || cell->GetCellDimension() != 3) continue;
        oldToNewCell.insert(cid, newToOldCell.size());
        newToOldCell.push_back(cid);
    }
    if (newToOldCell.isEmpty())
        return fail(QStringLiteral("OpenFOAM polyMesh 需要三维体网格"));

    auto* sourceCellIds = grid->GetCellData()
        ? grid->GetCellData()->GetArray("vtkOriginalCellIds") : nullptr;
    auto sourceCellId = [&](vtkIdType currentId)
    {
        if (!sourceCellIds || currentId < 0 || currentId >= sourceCellIds->GetNumberOfTuples())
            return currentId;
        if (auto* exactIds = vtkIdTypeArray::SafeDownCast(sourceCellIds))
            return exactIds->GetValue(currentId);
        return static_cast<vtkIdType>(sourceCellIds->GetTuple1(currentId));
    };

    auto canonicalFaceKey = [](const QVector<vtkIdType>& ids) -> QByteArray
    {
        QVector<vtkIdType> sorted = ids;
        std::sort(sorted.begin(), sorted.end());
        QByteArray key;
        key.reserve(sorted.size() * int(sizeof(vtkIdType)));
        for (vtkIdType id : sorted)
            key.append(reinterpret_cast<const char*>(&id), int(sizeof(vtkIdType)));
        return key;
    };

    auto orientedOutward = [&](vtkCell* cell, vtkCell* face) -> QVector<vtkIdType>
    {
        QVector<vtkIdType> ids;
        if (!cell || !face || !face->GetPointIds()) return ids;
        vtkIdList* fids = face->GetPointIds();
        ids.reserve(int(fids->GetNumberOfIds()));
        for (vtkIdType i = 0; i < fids->GetNumberOfIds(); ++i) ids.push_back(fids->GetId(i));
        if (ids.size() < 3) return ids;

        double cellCenter[3] = {0,0,0};
        vtkIdList* cids = cell->GetPointIds();
        for (vtkIdType i = 0; cids && i < cids->GetNumberOfIds(); ++i)
        {
            double p[3]; grid->GetPoint(cids->GetId(i), p);
            for (int c = 0; c < 3; ++c) cellCenter[c] += p[c];
        }
        const double invCell = cids && cids->GetNumberOfIds() > 0 ? 1.0 / double(cids->GetNumberOfIds()) : 0.0;
        for (double& v : cellCenter) v *= invCell;

        double faceCenter[3] = {0,0,0};
        double normal[3] = {0,0,0};
        for (int i = 0; i < ids.size(); ++i)
        {
            double a[3], b[3];
            grid->GetPoint(ids[i], a);
            grid->GetPoint(ids[(i + 1) % ids.size()], b);
            for (int c = 0; c < 3; ++c) faceCenter[c] += a[c];
            normal[0] += (a[1] - b[1]) * (a[2] + b[2]);
            normal[1] += (a[2] - b[2]) * (a[0] + b[0]);
            normal[2] += (a[0] - b[0]) * (a[1] + b[1]);
        }
        for (double& v : faceCenter) v /= double(ids.size());
        const double toCell[3] = {cellCenter[0]-faceCenter[0], cellCenter[1]-faceCenter[1], cellCenter[2]-faceCenter[2]};
        const double dot = normal[0]*toCell[0] + normal[1]*toCell[1] + normal[2]*toCell[2];
        if (dot > 0.0) std::reverse(ids.begin(), ids.end());
        return ids;
    };

    struct FaceRecord
    {
        QVector<vtkIdType> points;
        vtkIdType ownerOld = -1;
        int owner = -1;
        int ownerLocal = -1;
        vtkIdType neighbourOld = -1;
        int neighbour = -1;
        int neighbourLocal = -1;
    };

    QVector<FaceRecord> faces;
    QHash<QByteArray, int> faceIndexByKey;
    for (vtkIdType oldCid : newToOldCell)
    {
        vtkCell* cell = grid->GetCell(oldCid);
        const int nFaces = cell ? cell->GetNumberOfFaces() : 0;
        if (nFaces <= 0)
            return fail(QStringLiteral("cell %1 无法提取面拓扑").arg(oldCid));
        for (int fi = 0; fi < nFaces; ++fi)
        {
            vtkCell* face = cell->GetFace(fi);
            QVector<vtkIdType> ids = orientedOutward(cell, face);
            if (ids.size() < 3) return fail(QStringLiteral("cell %1 face %2 无效").arg(oldCid).arg(fi));
            const QByteArray key = canonicalFaceKey(ids);
            auto it = faceIndexByKey.find(key);
            if (it == faceIndexByKey.end())
            {
                FaceRecord rec;
                rec.points = ids;
                rec.ownerOld = sourceCellId(oldCid);
                rec.owner = oldToNewCell.value(oldCid);
                rec.ownerLocal = fi;
                const int idx = faces.size();
                faces.push_back(rec);
                faceIndexByKey.insert(key, idx);
            }
            else
            {
                FaceRecord& rec = faces[it.value()];
                if (rec.neighbour >= 0)
                    return fail(QStringLiteral("检测到非流形面：一个面被3个以上体单元共享"));
                rec.neighbourOld = sourceCellId(oldCid);
                rec.neighbour = oldToNewCell.value(oldCid);
                rec.neighbourLocal = fi;
            }
        }
    }

    faceIndexByKey.clear();
    // OpenFOAM's internal owner/neighbour addressing must be upper triangular:
    // owner is always the lower cell label. The mesh's source-cell iteration
    // order is not guaranteed to match its output labels, so normalize shared
    // faces after both incident cells are known. Reversing the point order keeps
    // the face normal outward from the new owner cell.
    for (FaceRecord& f : faces)
    {
        if (f.neighbour >= 0 && f.owner > f.neighbour)
        {
            std::swap(f.owner, f.neighbour);
            std::swap(f.ownerOld, f.neighbourOld);
            std::swap(f.ownerLocal, f.neighbourLocal);
            std::reverse(f.points.begin(), f.points.end());
        }
    }

    struct PatchOut
    {
        QString name;
        QString type;
        QString extraBlock;
        MeshTagKey key;
        QVector<int> faceRecordIds;
    };
    QVector<PatchOut> patches;
    QHash<qint64, int> subKeyToPatch;

    // Imported OpenFOAM BoundaryPatch is authoritative. For Gmsh meshes, Physical
    // surfaces become patches. Never mix both sources and duplicate faces.
    const auto namedPatches=MeshBoundaryGroupPolicy::solverPatches(pickMap);
    const bool hasSolverPatch=!namedPatches.isEmpty() && namedPatches.first().key.category==QLatin1String("SolverPatch");
    QSet<QString> usedPatchNames;
    const auto patchNames = FlowPatchNames::names(namedPatches);
    for (const auto& set:namedPatches)
    {
        PatchOut p;
        p.name = patchNames.value(set.key.id);
        usedPatchNames.insert(p.name);
        p.key = set.key;
        p.type = QStringLiteral("patch");
        if (set.key.category == QStringLiteral("SolverPatch"))
            p.type = set.source.section(QLatin1Char('|'), 0, 0);
        const QString prefix = QStringLiteral("OpenFOAM:BoundaryPatch:");
        if (set.source.startsWith(prefix))
        {
            QString encodedType = set.source.mid(prefix.size());
            const int semi = encodedType.indexOf(QLatin1Char(';'));
            if (semi >= 0) encodedType.truncate(semi);
            p.type = encodedType.trimmed();
            p.extraBlock = decodeBoundaryExtra(set.source);
        }
        if (p.type.isEmpty()) p.type = QStringLiteral("patch");
        p.type = sanitizeFoamWord(p.type, QStringLiteral("patch"));
        if (set.key.category == QStringLiteral("Physical") ||
            set.source.compare(QStringLiteral("Gmsh:PhysicalSurface"), Qt::CaseInsensitive) == 0)
        {
            const QString lower = p.name.toLower();
            if (lower.contains(QStringLiteral("wall"))) p.type = QStringLiteral("wall");
            else if (lower.contains(QStringLiteral("symmetry"))) p.type = QStringLiteral("symmetryPlane");
            else if (lower.contains(QStringLiteral("empty"))) p.type = QStringLiteral("empty");
        }
        const int patchIndex = patches.size();
        patches.push_back(p);
        for (MeshIdType rawKey : set.faceKeys)
        {
            const qint64 key = static_cast<qint64>(rawKey);
            const auto existing = subKeyToPatch.constFind(key);
            if (existing != subKeyToPatch.constEnd() && existing.value() != patchIndex)
                return fail(QStringLiteral("边界面同时属于多个 Boundary Patch：%1 / %2")
                            .arg(patches[existing.value()].name, p.name));
            subKeyToPatch.insert(key, patchIndex);
        }
    }

    QVector<int> internalFaces;
    QVector<int> unassignedBoundary;
    for (int i = 0; i < faces.size(); ++i)
    {
        FaceRecord& f = faces[i];
        if (f.neighbour >= 0)
        {
            internalFaces.push_back(i);
            continue;
        }
        const qint64 ownerKey = MeshSubEntityKey::encode(f.ownerOld, f.ownerLocal);
        const auto pit = subKeyToPatch.constFind(ownerKey);
        if (pit != subKeyToPatch.constEnd()) patches[pit.value()].faceRecordIds.push_back(i);
        else unassignedBoundary.push_back(i);
    }
    if (!unassignedBoundary.isEmpty())
    {
        if (hasSolverPatch)
            return fail(QStringLiteral("工程保存的旧版边界分组未覆盖 %1 个外边界面，请重新生成网格后重新关联分析。").arg(unassignedBoundary.size()));
        PatchOut p;
        p.name = uniqueFoamWord(QStringLiteral("defaultFaces"), QStringLiteral("defaultFaces"), usedPatchNames);
        p.type = QStringLiteral("patch");
        p.faceRecordIds = unassignedBoundary;
        patches.push_back(p);
    }

    // OpenFOAM requires lexicographic (owner, neighbour) addressing, in addition
    // to owner < neighbour. Tetrahedron local-face order does not guarantee it.
    std::sort(internalFaces.begin(), internalFaces.end(), [&](int a, int b) {
        if (faces[a].owner != faces[b].owner) return faces[a].owner < faces[b].owner;
        return faces[a].neighbour < faces[b].neighbour;
    });
    QVector<int> orderedFaces = internalFaces;
    for (const PatchOut& p : patches) orderedFaces += p.faceRecordIds;
    QHash<qint64, int> subEntityToOutputFace;
    const bool hasFaceZones = std::any_of(pickMap.tagSets.cbegin(), pickMap.tagSets.cend(),
        [](const MeshTagSet& set) { return set.key.category == QStringLiteral("FaceZone") && set.key.dim == 2; });
    for (int outIdx = 0; hasFaceZones && outIdx < orderedFaces.size(); ++outIdx)
    {
        FaceRecord& f = faces[orderedFaces[outIdx]];
        subEntityToOutputFace.insert(MeshSubEntityKey::encode(f.ownerOld, f.ownerLocal), outIdx);
        if (f.neighbourOld >= 0)
            subEntityToOutputFace.insert(MeshSubEntityKey::encode(f.neighbourOld, f.neighbourLocal), outIdx);
    }

    // owner.note is standard polyMesh metadata: ThorMeshInfo and external
    // mesh tools use it to recover 3D cell count and internal-face count.
    // Keep the addressing itself unchanged (OpenFOAM/ThorSwan compatible).
    auto foamHeader = [](const QString& cls, const QString& object,
                         const QString& extra = QString()) -> QString
    {
        return QStringLiteral(
            "FoamFile\n{\n    version     2.0;\n    format      ascii;\n    class       %1;\n    location    \"constant/polyMesh\";\n    object      %2;\n%3}\n\n")
            .arg(cls, object, extra);
    };
    auto writeText = [&](const QString& fileName, const QString& text) -> bool
    {
        QFile f(QDir(polyMeshDir).filePath(fileName));
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        const QByteArray utf8 = text.toUtf8();
        return f.write(utf8) == utf8.size();
    };

    QString text = foamHeader(QStringLiteral("vectorField"), QStringLiteral("points"));
    text += QString::number(grid->GetNumberOfPoints()) + QStringLiteral("\n(\n");
    for (vtkIdType pid = 0; pid < grid->GetNumberOfPoints(); ++pid)
    {
        double p[3]; grid->GetPoint(pid, p);
        for (double& v : p)
        {
            v *= coordinateToMetres;
            if (!std::isfinite(v))
                return fail(QStringLiteral("导出 OpenFOAM 坐标失败：节点 %1 换算为米后不是有限数值。")
                    .arg(pid));
        }
        text += QStringLiteral("(%1 %2 %3)\n").arg(p[0], 0, 'g', 17).arg(p[1], 0, 'g', 17).arg(p[2], 0, 'g', 17);
    }
    text += QStringLiteral(")\n");
    if (!writeText(QStringLiteral("points"), text)) return fail(QStringLiteral("写入 points 失败"));

    text = foamHeader(QStringLiteral("faceList"), QStringLiteral("faces"));
    text += QString::number(orderedFaces.size()) + QStringLiteral("\n(\n");
    for (int rid : orderedFaces)
    {
        const FaceRecord& f = faces[rid];
        text += QString::number(f.points.size()) + QLatin1Char('(');
        for (int i = 0; i < f.points.size(); ++i)
        {
            if (i) text += QLatin1Char(' ');
            text += QString::number(f.points[i]);
        }
        text += QStringLiteral(")\n");
    }
    text += QStringLiteral(")\n");
    if (!writeText(QStringLiteral("faces"), text)) return fail(QStringLiteral("写入 faces 失败"));

    const QString ownerNote =
        QStringLiteral("    note        \"nPoints:%1 nCells:%2 nFaces:%3 nInternalFaces:%4\";\n")
            .arg(grid->GetNumberOfPoints())
            .arg(newToOldCell.size())
            .arg(orderedFaces.size())
            .arg(internalFaces.size());
    text = foamHeader(QStringLiteral("labelList"), QStringLiteral("owner"), ownerNote);
    text += QString::number(orderedFaces.size()) + QStringLiteral("\n(\n");
    for (int rid : orderedFaces) text += QString::number(faces[rid].owner) + QLatin1Char('\n');
    text += QStringLiteral(")\n");
    if (!writeText(QStringLiteral("owner"), text)) return fail(QStringLiteral("写入 owner 失败"));

    text = foamHeader(QStringLiteral("labelList"), QStringLiteral("neighbour"));
    text += QString::number(internalFaces.size()) + QStringLiteral("\n(\n");
    for (int rid : internalFaces) text += QString::number(faces[rid].neighbour) + QLatin1Char('\n');
    text += QStringLiteral(")\n");
    if (!writeText(QStringLiteral("neighbour"), text)) return fail(QStringLiteral("写入 neighbour 失败"));

    text = foamHeader(QStringLiteral("polyBoundaryMesh"), QStringLiteral("boundary"));
    text += QString::number(patches.size()) + QStringLiteral("\n(\n");
    int startFace = internalFaces.size();
    for (const PatchOut& p : patches)
    {
        text += p.name + QStringLiteral("\n{\n    type ") + p.type + QStringLiteral(";\n");
        if (!p.extraBlock.trimmed().isEmpty())
        {
            const QStringList lines = p.extraBlock.split(QLatin1Char('\n'));
            for (const QString& line : lines)
            {
                const QString trimmed = line.trimmed();
                if (!trimmed.isEmpty()) text += QStringLiteral("    ") + trimmed + QLatin1Char('\n');
            }
        }
        text += QStringLiteral("    nFaces %1;\n    startFace %2;\n}\n").arg(p.faceRecordIds.size()).arg(startFace);
        startFace += p.faceRecordIds.size();
    }
    text += QStringLiteral(")\n");
    if (!writeText(QStringLiteral("boundary"), text)) return fail(QStringLiteral("写入 boundary 失败"));

    auto writeZoneFile = [&](const QString& fileName, const QString& zoneType,
                             const QString& labelsName, const QVector<MeshTagSet>& sets,
                             std::function<QVector<int>(const MeshTagSet&)> mapper) -> bool
    {
        QString z = foamHeader(QStringLiteral("regIOobject"), fileName);
        z += QString::number(sets.size()) + QStringLiteral("\n(\n");
        QSet<QString> usedNames;
        const auto zoneNames = fileName == QStringLiteral("cellZones") ? FlowRegionNames::names(sets) : QMap<int,QString>();
        for (const MeshTagSet& set : sets)
        {
            const QVector<int> labels = mapper(set);
            const QString name = fileName == QStringLiteral("cellZones")
                ? zoneNames.value(set.key.id)
                : uniqueFoamWord(set.name, QStringLiteral("%1_%2").arg(fileName).arg(set.key.id), usedNames);
            z += name + QStringLiteral("\n{\n    type ") + zoneType + QStringLiteral(";\n    ") + labelsName + QStringLiteral(" List<label>\n    ");
            z += QString::number(labels.size()) + QStringLiteral("\n    (\n");
            for (int v : labels) z += QStringLiteral("        %1\n").arg(v);
            z += QStringLiteral("    );\n}\n");
        }
        z += QStringLiteral(")\n");
        return writeText(fileName, z);
    };

    QVector<MeshTagSet> cellZoneSets = FlowRegionNames::zones(pickMap), faceZoneSets, pointZoneSets;
    for (auto it = pickMap.tagSets.constBegin(); it != pickMap.tagSets.constEnd(); ++it)
    {
        const MeshTagSet& set = it.value();
        if (set.key.category == QStringLiteral("FaceZone") && set.key.dim == 2) faceZoneSets.push_back(set);
        else if (set.key.category == QStringLiteral("PointZone") && set.key.dim == 0) pointZoneSets.push_back(set);
    }

    if (!cellZoneSets.isEmpty() && !writeZoneFile(QStringLiteral("cellZones"), QStringLiteral("cellZone"), QStringLiteral("cellLabels"), cellZoneSets,
        [&](const MeshTagSet& set)
        {
            QVector<int> labels;
            for (MeshIdType oldId : set.cellIds)
                if (oldToNewCell.contains(static_cast<vtkIdType>(oldId)))
                    labels.push_back(oldToNewCell.value(static_cast<vtkIdType>(oldId)));
            std::sort(labels.begin(), labels.end());
            labels.erase(std::unique(labels.begin(), labels.end()), labels.end());
            return labels;
        })) return fail(QStringLiteral("写入 cellZones 失败"));
    QJsonArray regionMap;
    const auto regionNames = FlowRegionNames::names(cellZoneSets);
    for (const auto& set : cellZoneSets)
        regionMap.append(QJsonObject{{"region", regionNames.value(set.key.id)}, {"name", set.name},
            {"category", set.key.category}, {"id", set.key.id}});
    if (!writeText(QStringLiteral("region-map.json"), QString::fromUtf8(
            QJsonDocument(QJsonObject{{"schema", 1}, {"regions", regionMap}}).toJson())))
        return fail(QStringLiteral("写入区域标识映射失败"));

    if (!faceZoneSets.isEmpty())
    {
        QString z = foamHeader(QStringLiteral("regIOobject"), QStringLiteral("faceZones"));
        z += QString::number(faceZoneSets.size()) + QStringLiteral("\n(\n");
        QSet<QString> usedNames;
        for (const MeshTagSet& set : faceZoneSets)
        {
            const QSet<qint64> flipped = decodeFlipKeys(set.source);
            QVector<QPair<int, bool>> entries;
            QSet<int> seenOutputFaces;
            for (MeshIdType raw : set.faceKeys)
            {
                const qint64 rawKey = static_cast<qint64>(raw);
                const vtkIdType oldCell = MeshSubEntityKey::cellId(rawKey);
                const int localFace = MeshSubEntityKey::localId(rawKey);
                const qint64 key = MeshSubEntityKey::encode(oldCell, localFace);
                const auto oit = subEntityToOutputFace.constFind(key);
                if (oit == subEntityToOutputFace.constEnd()) continue;
                const int outFace = oit.value();
                if (seenOutputFaces.contains(outFace)) continue;
                seenOutputFaces.insert(outFace);
                entries.push_back(qMakePair(outFace, flipped.contains(rawKey) || flipped.contains(key)));
            }
            std::sort(entries.begin(), entries.end(), [](const QPair<int,bool>& a, const QPair<int,bool>& b)
            {
                return a.first < b.first;
            });

            const QString name = uniqueFoamWord(set.name,
                QStringLiteral("faceZone_%1").arg(set.key.id), usedNames);
            z += name + QStringLiteral("\n{\n    type faceZone;\n    faceLabels List<label>\n    ");
            z += QString::number(entries.size()) + QStringLiteral("\n    (\n");
            for (const auto& e : entries) z += QStringLiteral("        %1\n").arg(e.first);
            z += QStringLiteral("    );\n    flipMap List<bool>\n    %1\n    (\n").arg(entries.size());
            for (const auto& e : entries)
                z += e.second ? QStringLiteral("        true\n") : QStringLiteral("        false\n");
            z += QStringLiteral("    );\n}\n");
        }
        z += QStringLiteral(")\n");
        if (!writeText(QStringLiteral("faceZones"), z)) return fail(QStringLiteral("写入 faceZones 失败"));
    }

    if (!pointZoneSets.isEmpty() && !writeZoneFile(QStringLiteral("pointZones"), QStringLiteral("pointZone"), QStringLiteral("pointLabels"), pointZoneSets,
        [&](const MeshTagSet& set)
        {
            QVector<int> labels;
            for (MeshIdType pid : set.pointIds)
                if (pid >= 0 && pid < grid->GetNumberOfPoints()) labels.push_back(static_cast<int>(pid));
            std::sort(labels.begin(), labels.end());
            labels.erase(std::unique(labels.begin(), labels.end()), labels.end());
            return labels;
        })) return fail(QStringLiteral("写入 pointZones 失败"));

    // Avoid stale zone definitions when exporting over an existing case.
    if (cellZoneSets.isEmpty()) QFile::remove(QDir(polyMeshDir).filePath(QStringLiteral("cellZones")));
    if (faceZoneSets.isEmpty()) QFile::remove(QDir(polyMeshDir).filePath(QStringLiteral("faceZones")));
    if (pointZoneSets.isEmpty()) QFile::remove(QDir(polyMeshDir).filePath(QStringLiteral("pointZones")));

    return true;
}

bool MeshGridIO::exportThorSwanMesh(const QString& thorMeshDir,
                                    vtkUnstructuredGrid* grid,
                                    const MshPickMap& pickMap,
                                    QString* errMsg, double coordinateScale)
{
    // ThorSwan uses the same owner/neighbour polyhedral topology as OpenFOAM,
    // but stores it under setup/ThorMesh with ThorFile headers. Generate the
    // topology once from the current SMESH grid, then translate only the file
    // dialect; no intermediate VTK/Gmsh converter is involved.
    if (!exportOpenFoamPolyMesh(thorMeshDir, grid, pickMap, errMsg, coordinateScale))
        return false;

    const QStringList meshFiles = {
        QStringLiteral("points"), QStringLiteral("faces"),
        QStringLiteral("owner"), QStringLiteral("neighbour"),
        QStringLiteral("boundary"), QStringLiteral("cellZones"),
        QStringLiteral("faceZones"), QStringLiteral("pointZones")
    };
    for (const QString& name : meshFiles)
    {
        const QString path = QDir(thorMeshDir).filePath(name);
        if (!QFileInfo::exists(path))
            continue;

        QFile source(path);
        if (!source.open(QIODevice::ReadOnly))
        {
            if (errMsg) *errMsg = QStringLiteral("无法读取 ThorSwan 网格文件：%1").arg(path);
            return false;
        }
        QByteArray data = source.readAll();
        source.close();
        data.replace("FoamFile", "ThorFile");
        data.replace("constant/polyMesh", "setup/ThorMesh");
        // ThorSwan keeps the OpenFOAM topology payload, but renamed the
        // runtime type names used by mesh registry objects. Leaving the
        // OpenFOAM class names in a ThorFile header makes thorCheck reject an
        // otherwise valid SMESH topology before it can inspect the mesh.
        data.replace("class       polyBoundaryMesh;",
                     "class       ThorBoundaryMesh;");
        data.replace("class       regIOobject;",
                     "class       regThorIOObj;");

        QSaveFile target(path);
        if (!target.open(QIODevice::WriteOnly) || target.write(data) != data.size() || !target.commit())
        {
            if (errMsg) *errMsg = QStringLiteral("无法写入 ThorSwan 网格文件：%1").arg(path);
            return false;
        }
    }
    return true;
}


vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::loadMshFile(const QString& fileName, QString* errMsg)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	auto fail = [&](const QString& s) -> vtkSmartPointer<vtkUnstructuredGrid> {
		if (errMsg)
			*errMsg = s;
		qWarning() << "[loadMshFile]" << s;
		return nullptr;
		};

	if (errMsg) errMsg->clear();

	// Keep the hand-written MSH 2.2 ASCII parser for its detailed Physical
	// boundary reconstruction. Modern Gmsh defaults (MSH 4.x and/or binary)
	// are delegated to Gmsh itself instead of being rejected by this parser.
	{
		QFile probe(fileName);
		if (!probe.open(QIODevice::ReadOnly))
			return fail(QString("cannot open msh file: %1").arg(fileName));

		QByteArray line;
		bool foundFormat = false;
		for (int i = 0; i < 32 && !probe.atEnd(); ++i)
		{
			line = probe.readLine().trimmed();
			if (line == "$MeshFormat")
			{
				foundFormat = true;
				break;
			}
		}

		if (foundFormat && !probe.atEnd())
		{
			const QList<QByteArray> fmt = probe.readLine().simplified().split(' ');
			bool verOk = false, typeOk = false;
			const double version = (fmt.size() >= 1 ? fmt[0].toDouble(&verOk) : 0.0);
			const int fileType = (fmt.size() >= 2 ? fmt[1].toInt(&typeOk) : -1);
			if (verOk && typeOk && (version < 2.19 || version > 2.21 || fileType != 0))
			{
				probe.close();
				GmshRuntime::Exclusive runtime(false);
				if (!runtime.acquired())
					return fail(QStringLiteral("Gmsh 正在执行其他网格任务，暂不能导入 MSH"));
				try
				{
					gmsh::clear();
					gmsh::open(fileName.toStdString());
					QString gmshErr;
					auto imported = loadCurrentGmshMesh(&gmshErr);
					if (!imported)
						return fail(QStringLiteral("Gmsh MSH 导入失败: %1").arg(gmshErr));
					return imported;
				}
				catch (const std::exception& e)
				{
					return fail(QStringLiteral("Gmsh MSH 导入异常: %1").arg(QString::fromLocal8Bit(e.what())));
				}
				catch (...)
				{
					return fail(QStringLiteral("Gmsh MSH 导入发生未知异常"));
				}
			}
		}
	}

	QFile f(fileName);
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
		return fail(QString("cannot open msh file: %1").arg(fileName));

	QTextStream in(&f);
	in.setLocale(QLocale::c());

	auto stripInlineComment = [](QString s) -> QString
		{
			const int p = s.indexOf('*');
			if (p >= 0)
				s = s.left(p);
			return s.trimmed();
		};

	auto unquote = [](QString s) -> QString
		{
			s = s.trimmed();
			if (s.size() >= 2)
			{
				const QChar a = s.front(), b = s.back();
				if ((a == '"' && b == '"') || (a == '\'' && b == '\''))
					s = s.mid(1, s.size() - 2);
			}
			return s;
		};

	auto skipSpace = [](const char*& p)
		{
			while (*p && std::isspace(static_cast<unsigned char>(*p)))
				++p;
		};

	auto readInt = [&](const char*& p, int& out) -> bool
		{
			skipSpace(p);
			if (!*p)
				return false;
			char* end = nullptr;
			const long v = std::strtol(p, &end, 10);
			if (end == p)
				return false;
			out = static_cast<int>(v);
			p = end;
			return true;
		};

	auto readDouble = [&](const char*& p, double& out) -> bool
		{
			skipSpace(p);
			if (!*p)
				return false;
			char* end = nullptr;
			const double v = std::strtod(p, &end);
			if (end == p)
				return false;
			out = v;
			p = end;
			return true;
		};

	auto elementInfoOf = [](int elemType, MeshElementTypes::Info& info) -> bool
		{
			return MeshElementTypes::fromGmsh(elemType, info);
		};

	clearPickMap();

	auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
	MshPickMap pick;

	auto pts = vtkSmartPointer<vtkPoints>::New();
	pts->SetDataTypeToDouble();

	QHash<int, vtkIdType> nodeIdToVtkId;
	nodeIdToVtkId.reserve(4096);

	bool haveNodes = false;
	bool haveElements = false;

	QHash<int, QVector<QVector<int>>> tmpEdgeElems;
	QHash<int, QVector<QVector<int>>> tmpFaceElems;

	// Highest-dimensional supported element in this MSH file.  This must
	// remain in loadMshFile scope because Physical/tag metadata is finalized
	// after the $Elements section has been parsed.
	int targetCellDim = -1;

	auto physNameOf = [&](int dim, int physId) -> QString
		{
			const MeshTagKey key{ QStringLiteral("Physical"), dim, physId };
			QString name;
			if (pick.tagSets.contains(key))
				name = pick.tagSets.value(key).name;
			if (name.isEmpty())
				name = legacyPhysicalName(pick, dim, physId);
			if (name.isEmpty() && physId != 0)
				name = QString("phys_%1").arg(physId);
			return sanitizePhysicalDisplayName(dim, physId, name);
		};

	auto dedupIntVec = [](QVector<int>& v)
		{
			std::sort(v.begin(), v.end());
			v.erase(std::unique(v.begin(), v.end()), v.end());
		};
	auto dedupI64Vec = [](QVector<qint64>& v)
		{
			std::sort(v.begin(), v.end());
			v.erase(std::unique(v.begin(), v.end()), v.end());
		};

	struct ElementRec
	{
		int elemId = 0;
		int elemType = 0;
		int elemDim = -1;
		int vtkType = -1;
		int needN = 0;
		int physicalId = 0;
		QVector<vtkIdType> ptIds;
	};

	while (!in.atEnd())
	{
		QString line = stripInlineComment(in.readLine());
		if (line.isEmpty())
			continue;

		if (line == "$MeshFormat")
		{
			if (in.atEnd())
				return fail("unexpected EOF after $MeshFormat");
			const QString fmt = stripInlineComment(in.readLine());
			const QByteArray ba = fmt.toLatin1();
			const char* p = ba.constData();
			double version = 0.0;
			int fileType = 0;
			int dataSize = 0;
			if (!readDouble(p, version) || !readInt(p, fileType) || !readInt(p, dataSize))
				return fail("invalid MeshFormat line");

			while (!in.atEnd())
			{
				const QString t = stripInlineComment(in.readLine());
				if (t == "$EndMeshFormat")
					break;
			}
			if (fileType != 0)
				return fail(QString("only ASCII msh is supported (fileType=%1)").arg(fileType));
			continue;
		}

		if (line == "$PhysicalNames")
		{
			if (in.atEnd())
				return fail("unexpected EOF after $PhysicalNames");
			const int n = stripInlineComment(in.readLine()).toInt();
			if (n < 0)
				return fail("invalid $PhysicalNames count");

			QRegularExpression re("^\\s*(\\d+)\\s+(\\d+)\\s+\\\"(.*)\\\"\\s*$");
			for (int i = 0; i < n; ++i)
			{
				if (in.atEnd())
					return fail("unexpected EOF in $PhysicalNames");
				const QString s = stripInlineComment(in.readLine());
				auto m = re.match(s);
				if (m.hasMatch())
				{
					const int dim = m.captured(1).toInt();
					const int tag = m.captured(2).toInt();
					const QString name = sanitizePhysicalDisplayName(dim, tag, m.captured(3));
					MeshTagSet& set = ensurePhysicalTagSet(pick, tag, dim, QStringLiteral("MshFile"));
					if (set.key.isValid()) set.name = name;
					updateLegacyPhysicalCompat(pick, dim, tag, name);
				}
				else
				{
					const auto tok = s.split(QRegularExpression("\\s+"), kSkipEmptyParts);
					if (tok.size() >= 3)
					{
						const int dim = tok[0].toInt();
						const int tag = tok[1].toInt();
						QString name = tok.mid(2).join(' ');
						name = sanitizePhysicalDisplayName(dim, tag, unquote(name));
						MeshTagSet& set = ensurePhysicalTagSet(pick, tag, dim, QStringLiteral("MshFile"));
						if (set.key.isValid()) set.name = name;
						updateLegacyPhysicalCompat(pick, dim, tag, name);
					}
				}
			}

			while (!in.atEnd())
			{
				const QString t = stripInlineComment(in.readLine());
				if (t == "$EndPhysicalNames")
					break;
			}
			continue;
		}

		if (line == "$Nodes")
		{
			if (in.atEnd())
				return fail("unexpected EOF after $Nodes");
			const int nNodes = stripInlineComment(in.readLine()).toInt();
			if (nNodes <= 0)
				return fail("invalid $Nodes count");

			pts->Allocate(nNodes);
			nodeIdToVtkId.reserve(nNodes);

			for (int i = 0; i < nNodes; ++i)
			{
				if (in.atEnd())
					return fail("unexpected EOF in $Nodes");
				const QString s = stripInlineComment(in.readLine());
				const QByteArray ba = s.toLatin1();
				const char* p = ba.constData();

				int nid = 0;
				double x = 0.0, y = 0.0, z = 0.0;
				if (!readInt(p, nid) || !readDouble(p, x) || !readDouble(p, y) || !readDouble(p, z))
					return fail("failed to parse node");

				const vtkIdType vid = pts->InsertNextPoint(x, y, z);
				nodeIdToVtkId.insert(nid, vid);

				if (vid > std::numeric_limits<int>::max())
					return fail("vtk pointId exceeds int range (too many points)");
				pick.nodeIdToPointId.insert(nid, int(vid));
				pick.pointIdToNodeId.insert(int(vid), nid);
			}

			while (!in.atEnd())
			{
				const QString t = stripInlineComment(in.readLine());
				if (t == "$EndNodes")
					break;
			}

			grid->SetPoints(pts);
			haveNodes = true;
			continue;
		}

		if (line == "$Elements")
		{
			if (!haveNodes)
				return fail("$Elements appears before $Nodes (unsupported order)");
			if (in.atEnd())
				return fail("unexpected EOF after $Elements");

			const int nElem = stripInlineComment(in.readLine()).toInt();
			if (nElem <= 0)
				return fail("invalid $Elements count");

			QVector<ElementRec> elements;
			elements.reserve(nElem);

			for (int i = 0; i < nElem; ++i)
			{
				if (in.atEnd())
					return fail("unexpected EOF in $Elements");

				const QString s = stripInlineComment(in.readLine());
				if (s.isEmpty())
					continue;

				const QByteArray ba = s.toLatin1();
				const char* p = ba.constData();

				ElementRec e;
				int numTags = 0;
				if (!readInt(p, e.elemId) || !readInt(p, e.elemType) || !readInt(p, numTags))
					return fail("failed to parse element header");
				if (numTags < 0)
					return fail("invalid numTags");

				QVector<int> tags;
				tags.reserve(numTags);
				for (int k = 0; k < numTags; ++k)
				{
					int tag = 0;
					if (!readInt(p, tag))
						return fail("failed to parse element tag");
					tags.push_back(tag);
				}
				e.physicalId = (numTags >= 1 ? tags[0] : 0);
				MeshElementTypes::Info typeInfo;
				if (!elementInfoOf(e.elemType, typeInfo))
					continue;
				e.elemDim = typeInfo.dim;
				e.vtkType = typeInfo.vtkType;
				e.needN = typeInfo.vtkNodeCount;

				QVector<int> gmshNodeIds;
				gmshNodeIds.reserve(typeInfo.gmshNodeCount);
				for (int k = 0; k < typeInfo.gmshNodeCount; ++k)
				{
					int nid = 0;
					if (!readInt(p, nid))
					{
						return fail(QString("element %1 type %2 has too few nodes")
							.arg(e.elemId)
							.arg(e.elemType));
					}
					gmshNodeIds.push_back(nid);
				}

				e.ptIds.reserve(e.needN);
				for (int k = 0; k < e.needN; ++k)
				{
					const int gmshLocal = MeshElementTypes::gmshNodeIndexForVtk(e.elemType, k);
					if (gmshLocal < 0 || gmshLocal >= gmshNodeIds.size())
						return fail(QString("element %1 type %2 has invalid node ordering")
							.arg(e.elemId).arg(e.elemType));
					const int nid = gmshNodeIds[gmshLocal];
					auto it = nodeIdToVtkId.find(nid);
					if (it == nodeIdToVtkId.end())
					{
						return fail(QString("element %1 references unknown node id %2")
							.arg(e.elemId)
							.arg(nid));
					}
					e.ptIds.push_back(it.value());
				}

				if (e.physicalId > 0)
				{
					MeshTagSet& set = ensurePhysicalTagSet(pick, e.physicalId, e.elemDim, QStringLiteral("MshFile"));
					Q_UNUSED(set);
				}

				targetCellDim = qMax(targetCellDim, e.elemDim);
				elements.push_back(e);
			}

			while (!in.atEnd())
			{
				const QString t = stripInlineComment(in.readLine());
				if (t == "$EndElements")
					break;
			}

			if (targetCellDim < 0)
				return fail("no supported elements found in $Elements");
			pick.meshDim = targetCellDim;

			grid->Allocate(elements.size());

			for (const ElementRec& e : elements)
			{
				if (e.elemDim == targetCellDim)
				{
					const vtkIdType cellId = grid->InsertNextCell(e.vtkType, e.needN, e.ptIds.constData());
					appendPhysicalCell(pick, e.physicalId, targetCellDim, MeshIdType(cellId), QStringLiteral("MshFile"));

					if (targetCellDim == 2 && e.needN >= 3)
					{
						QVector<int> facePts;
						facePts.reserve(e.needN);
						for (vtkIdType pid64 : e.ptIds)
						{
							if (pid64 <= std::numeric_limits<int>::max())
							{
								const int pid = int(pid64);
								appendPhysicalBoundaryPoint(pick, e.physicalId, 2, pid, QStringLiteral("MshFile"));
								facePts.push_back(pid);
							}
						}
						if (facePts.size() >= 3)
							tmpFaceElems[e.physicalId].push_back(facePts);
					}
					else if (targetCellDim == 1 && e.needN >= 2)
					{
						if (e.ptIds[0] <= std::numeric_limits<int>::max() &&
							e.ptIds[1] <= std::numeric_limits<int>::max())
						{
							const int p0 = int(e.ptIds[0]);
							const int p1 = int(e.ptIds[1]);
							appendPhysicalBoundaryPoint(pick, e.physicalId, 1, p0, QStringLiteral("MshFile"));
							appendPhysicalBoundaryPoint(pick, e.physicalId, 1, p1, QStringLiteral("MshFile"));
							tmpEdgeElems[e.physicalId].push_back(QVector<int>{p0, p1});
						}
					}
					continue;
				}

				if (e.elemDim == 0)
				{
					if (!e.ptIds.isEmpty() && e.ptIds[0] <= std::numeric_limits<int>::max())
						appendPhysicalBoundaryPoint(pick, e.physicalId, 0, int(e.ptIds[0]), QStringLiteral("MshFile"));
				}
				else if (e.elemDim == 1)
				{
					if (e.ptIds.size() >= 2 && e.ptIds[0] <= std::numeric_limits<int>::max() &&
						e.ptIds[1] <= std::numeric_limits<int>::max())
					{
						const int p0 = int(e.ptIds[0]);
						const int p1 = int(e.ptIds[1]);
						appendPhysicalBoundaryPoint(pick, e.physicalId, 1, p0, QStringLiteral("MshFile"));
						appendPhysicalBoundaryPoint(pick, e.physicalId, 1, p1, QStringLiteral("MshFile"));
						tmpEdgeElems[e.physicalId].push_back(QVector<int>{p0, p1});
					}
				}
				else if (e.elemDim == 2)
				{
					QVector<int> facePts;
					facePts.reserve(e.needN);
					for (vtkIdType pid64 : e.ptIds)
					{
						if (pid64 <= std::numeric_limits<int>::max())
						{
							const int pid = int(pid64);
							appendPhysicalBoundaryPoint(pick, e.physicalId, 2, pid, QStringLiteral("MshFile"));
							facePts.push_back(pid);
						}
					}
					if (facePts.size() >= 3)
						tmpFaceElems[e.physicalId].push_back(facePts);
				}
			}

			haveElements = true;
			continue;
		}

		// 其它段落：$NodeData/$ElementData/... 忽略
	}

	f.close();

	if (!haveNodes)
		return fail("no $Nodes section found (only msh2.2 supported in this loader)");
	if (!haveElements || grid->GetNumberOfCells() == 0)
		return fail("no supported target-dimensional cells imported from $Elements");

	for (auto it = pick.tagSets.begin(); it != pick.tagSets.end(); ++it)
	{
		MeshTagSet& set = it.value();
		dedupI64Vec(set.cellIds);
	}

	auto pack2 = [](int a, int b) -> quint64
		{
			if (a > b)
				std::swap(a, b);
			return (quint64(quint32(a)) << 32) | quint64(quint32(b));
		};

	auto packN_sorted = [](const QVector<int>& pids) -> QByteArray
		{
			QVector<int> v = pids;
			std::sort(v.begin(), v.end());
			QByteArray key;
			key.resize(v.size() * int(sizeof(int)));
			memcpy(key.data(), v.constData(), size_t(key.size()));
			return key;
		};

	QHash<quint64, qint64> edgeIndex;
	QHash<QByteArray, qint64> faceIndex;
	if (!MeshBoundaryIndex::build(grid, tmpEdgeElems, tmpFaceElems, edgeIndex, faceIndex))
		return fail(QStringLiteral("无法构建网格边界索引：点编号或四面体拓扑无效"));

	const bool needEdgeIndex = !tmpEdgeElems.isEmpty();
	const bool needFaceIndex = !tmpFaceElems.isEmpty();
	const vtkIdType nCells = grid->GetNumberOfCells();

	if (needEdgeIndex)
	{
		for (auto it = tmpEdgeElems.begin(); it != tmpEdgeElems.end(); ++it)
		{
			const int physId = it.key();
			const auto& elems = it.value();

			auto& out = ensurePhysicalTagSet(pick, physId, 1, QStringLiteral("MshFile")).edgeKeys;
			out.reserve(elems.size());

			for (const auto& e2 : elems)
			{
				if (e2.size() != 2)
					continue;
				const quint64 k = pack2(e2[0], e2[1]);
				auto hit = edgeIndex.find(k);
				if (hit != edgeIndex.end() && hit.value() != -1)
					out.push_back(hit.value());
			}
			dedupI64Vec(out);
		}
	}

	if (needFaceIndex)
	{
		for (auto it = tmpFaceElems.begin(); it != tmpFaceElems.end(); ++it)
		{
			const int physId = it.key();
			const auto& elems = it.value();

			auto& out = ensurePhysicalTagSet(pick, physId, 2, QStringLiteral("MshFile")).faceKeys;
			out.reserve(elems.size());

			for (const auto& fN : elems)
			{
				if (fN.size() < 3)
					continue;
				const QByteArray k = packN_sorted(fN);
				auto hit = faceIndex.find(k);
				if (hit != faceIndex.end() && hit.value() != -1)
					out.push_back(hit.value());
			}
			dedupI64Vec(out);
		}
	}

	for (auto it = pick.tagSets.constBegin(); it != pick.tagSets.constEnd(); ++it)
	{
		const MeshTagKey& key = it.key();
		if (key.category != QStringLiteral("Physical") || key.dim != targetCellDim || key.id <= 0)
			continue;
		const int physId = key.id;
		updateLegacyPhysicalCompat(pick, targetCellDim, physId, physNameOf(targetCellDim, physId));
	}
	for (auto it = pick.tagSets.begin(); it != pick.tagSets.end(); ++it)
	{
		MeshTagSet& set = it.value();
		if (set.key.category == QStringLiteral("Physical") && set.key.dim == targetCellDim &&
			set.name.trimmed().isEmpty())
		{
			set.name = physNameOf(set.key.dim, set.key.id);
		}
	}

	m_mshPickMap = pick;

	auto* cd = grid->GetCellData();
	auto ensureCellIntArray = [cd, nCells](const char* name, int defaultValue)
		{
			auto* arr = vtkIntArray::SafeDownCast(cd->GetArray(name));
			if (!arr)
			{
				auto holder = vtkSmartPointer<vtkIntArray>::New();
				holder->SetName(name);
				holder->SetNumberOfComponents(1);
				holder->SetNumberOfTuples(nCells);
				holder->FillComponent(0, static_cast<double>(defaultValue));
				cd->AddArray(holder);
				arr = vtkIntArray::SafeDownCast(cd->GetArray(name));
			}
			else if (arr->GetNumberOfTuples() != nCells)
			{
				arr->SetNumberOfTuples(nCells);
				arr->FillComponent(0, static_cast<double>(defaultValue));
			}
			return arr;
		};

	auto* ketype = ensureCellIntArray("KETYPE", 0);

	auto regionId = vtkSmartPointer<vtkIntArray>::New();
	regionId->SetName("RegionId");
	regionId->SetNumberOfTuples(nCells);

	auto regionName = vtkSmartPointer<vtkStringArray>::New();
	regionName->SetName("RegionName");
	regionName->SetNumberOfValues(nCells);

	QHash<vtkIdType, int> cellToPhys;
	cellToPhys.reserve(nCells);
	for (auto it = pick.tagSets.constBegin(); it != pick.tagSets.constEnd(); ++it)
	{
		const MeshTagKey& key = it.key();
		if (key.category != QStringLiteral("Physical") || key.dim != targetCellDim || key.id <= 0)
			continue;
		const int physId = key.id;
		for (MeshIdType c : it.value().cellIds)
		{
			if (c >= 0)
				cellToPhys.insert(static_cast<vtkIdType>(c), physId);
		}
	}

	for (vtkIdType cid = 0; cid < nCells; ++cid)
	{
		const int physId = cellToPhys.value(cid, 0);
		if (ketype)
		{
			vtkCell* cell = grid->GetCell(cid);
			ketype->SetValue(cid, unifiedKetypeFromCell(cell, ketype->GetValue(cid)));
		}
		regionId->SetValue(cid, physId);
		const QByteArray regionNameUtf8 = physNameOf(targetCellDim, physId).toUtf8();
		regionName->SetValue(cid, regionNameUtf8.constData());
	}

	cd->AddArray(regionId);
	cd->AddArray(regionName);

	grid->Squeeze();
	normalizePhysicalTagSets(m_mshPickMap, QStringLiteral("MshFile"));
	const vtkIdType unsupportedSolver = solverUnsupportedCellCount(grid);
	Q_UNUSED(unsupportedSolver);
	return grid;
}

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::loadFluentMshFile(const QString& fileName, QString* errMsg)
{
	// 1. 基础路径与文件安全校验
	if (fileName.isEmpty())
	{
		if (errMsg) *errMsg = "文件路径为空。";
		return nullptr;
	}

	QFileInfo mshFileInfo(fileName);
	if (!mshFileInfo.exists() || !mshFileInfo.isFile())
	{
		if (errMsg) *errMsg = QString("Fluent Msh 文件不存在: %1").arg(fileName);
		return nullptr;
	}

	// 2. Fluent 特征嗅探（防止误读大文件导致卡死/暴涨）
	QFile file(fileName);
	if (file.open(QIODevice::ReadOnly | QIODevice::Text))
	{
		QTextStream in(&file);
		QString firstLine = in.readLine().trimmed();
		file.close();
		if (!firstLine.contains("(") && !firstLine.startsWith("(0"))
		{
			if (errMsg) *errMsg = "此文件似乎不是标准的 Fluent Mesh 格式。";
			return nullptr;
		}
	}

	// 3. 实例化 Reader 并开启「数据释放」标记
	auto reader = vtkSmartPointer<vtkFLUENTReader>::New();

	// 【优化 ①】开启 Reader 自动释放标志。一旦下游 Filter 执行完毕，Reader 占用的临时数据将立即从内存中卸载
	reader->ReleaseDataFlagOn();

	std::string stdPath = fileName.toUtf8().constData();
	reader->SetFileName(stdPath.c_str());

	// 4. 执行管线更新（静默执行，防止弹窗）
	int originalWarningValue = vtkObject::GetGlobalWarningDisplay();
	vtkObject::GlobalWarningDisplayOff();

	try
	{
		reader->Update();
	}
	catch (...)
	{
		vtkObject::SetGlobalWarningDisplay(originalWarningValue);
		if (errMsg) *errMsg = "VTK 读取 Fluent 文件时发生异常崩溃。";
		return nullptr;
	}

	vtkObject::SetGlobalWarningDisplay(originalWarningValue);

	auto outputObj = reader->GetOutput();
	if (!outputObj)
	{
		if (errMsg) *errMsg = "VTK 无法解析该文件（返回 nullptr）。";
		return nullptr;
	}

	auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();

	// 5. vtkFLUENTReader returns volume cell zones AND boundary-face zones.
	// Appending every block used to duplicate all exterior faces as mesh cells,
	// so an exported 2-cell Fluent grid could import back as 14 cells.
	// Only the highest-dimensional blocks represent the actual solution mesh.
	if (auto multiblock = vtkMultiBlockDataSet::SafeDownCast(outputObj))
	{
		struct Candidate { vtkUnstructuredGrid* mesh; int dim; bool isCellZone; };
		QVector<Candidate> candidates;
		bool foundCellZone = false;
		for (unsigned int i = 0; i < multiblock->GetNumberOfBlocks(); ++i)
		{
			auto* part = vtkUnstructuredGrid::SafeDownCast(multiblock->GetBlock(i));
			if (!part || part->GetNumberOfCells() <= 0) continue;
			int partDim = -1;
			if (auto* types = part->GetDistinctCellTypesArray())
			{
				for (vtkIdType n = 0; n < types->GetNumberOfTuples(); ++n)
					partDim = std::max(partDim, vtkCellTypes::GetDimension(types->GetValue(n)));
			}
			if (partDim < 0)
				partDim = part->GetCell(0)->GetCellDimension();
			// vtkFLUENTReader's "wall"/"interior" blocks may actually contain
			// *copies of adjacent volume cells*, not 2D face cells. Dimension
			// filtering alone is therefore insufficient: use its Zone metadata.
			QString zoneType;
			if (auto* meta = multiblock->GetMetaData(i))
				if (meta->Has(vtkCompositeDataSet::NAME()))
					zoneType = QString::fromUtf8(meta->Get(vtkCompositeDataSet::NAME()))
						.section(QLatin1Char(':'), -1).trimmed().toLower();
			const bool cellZone = zoneType == QStringLiteral("fluid") ||
				zoneType == QStringLiteral("solid") ||
				zoneType == QStringLiteral("porous") ||
				zoneType == QStringLiteral("dead");
			foundCellZone = foundCellZone || cellZone;
			candidates.push_back(Candidate{part, partDim, cellZone});
		}
		int maxDim = -1;
		QVector<vtkUnstructuredGrid*> selected;
		for (const Candidate& part : candidates)
		{
			if (foundCellZone && !part.isCellZone) continue;
			if (part.dim > maxDim)
			{
				maxDim = part.dim;
				selected.clear();
			}
			if (part.dim == maxDim) selected.push_back(part.mesh);
		}
		if (selected.isEmpty())
		{
			if (errMsg) *errMsg = QStringLiteral("Fluent 文件没有有效的体/面网格单元。");
			return nullptr;
		}
		if (selected.size() == 1)
			grid->ShallowCopy(selected.first());
		else
		{
			auto append = vtkSmartPointer<vtkAppendFilter>::New();
			append->MergePointsOn(); // distinct Fluent volume zones share interface nodes
			for (auto* part : selected) append->AddInputData(part);
			append->Update();
			grid->ShallowCopy(append->GetOutput());
		}
	}
	else if (auto rawGrid = vtkUnstructuredGrid::SafeDownCast(outputObj))
	{
		grid->ShallowCopy(rawGrid);
	}
	else
	{
		if (errMsg) *errMsg = QStringLiteral("Fluent Reader 返回了不支持的数据集类型。");
		return nullptr;
	}

	// 【优化 ④】手动清空 Reader 与下游的管线连接，并强制执行内存垃圾回收
	reader->SetFileName(nullptr);

	// 6. 最终几何校验
	if (grid->GetNumberOfPoints() == 0 || grid->GetNumberOfCells() == 0)
	{
		if (errMsg) *errMsg = "转换后的非结构化网格不包含任何节点或单元。";
		return nullptr;
	}
	setupUniformCellMetaData(grid, QStringLiteral("FluentMsh"), std::string("Fluent_Domain"), 1);

	if (errMsg) errMsg->clear();
	setSolverCompatibilityWarning(grid, errMsg, QStringLiteral("Fluent MSH"));
	return grid;
}

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::loadVTKMshFile(const QString& fileName, QString* errMsg)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	// 1. 基础路径与文件状态校验
	if (fileName.isEmpty())
	{
		if (errMsg) *errMsg = "文件路径为空。";
		return nullptr;
	}

	QFileInfo fileInfo(fileName);
	if (!fileInfo.exists() || !fileInfo.isFile())
	{
		if (errMsg) *errMsg = QString("文件不存在或路径无效: %1").arg(fileName);
		return nullptr;
	}

	if (fileInfo.suffix().toLower() != "vtk" && fileInfo.suffix().toLower() != "vtu")
	{
		if (errMsg) *errMsg = QString("不支持的文件后缀（支持 *.vtk / *.vtu）: %1").arg(fileInfo.suffix());
		return nullptr;
	}

    // Legacy VTK and XML VTU share the same validation and group recovery.
    // Do not parse XML files through vtkUnstructuredGridReader.
    ProjectLoadTiming timing("mesh.readSnapshot");
    vtkSmartPointer<vtkUnstructuredGrid> grid;
    const std::string stdPath = fileName.toUtf8().constData();
    const int warnings = vtkObject::GetGlobalWarningDisplay();
    vtkObject::GlobalWarningDisplayOff();
    if (fileInfo.suffix().compare(QStringLiteral("vtu"), Qt::CaseInsensitive) == 0)
    {
        auto reader = vtkSmartPointer<vtkXMLUnstructuredGridReader>::New();
        if (!reader->CanReadFile(stdPath.c_str()))
        {
            vtkObject::SetGlobalWarningDisplay(warnings);
            if (errMsg) *errMsg = QStringLiteral("VTU 文件格式不正确或无法读取。");
            return nullptr;
        }
        reader->SetFileName(stdPath.c_str());
        reader->Update();
        grid = reader->GetOutput();
    }
    else
    {
        auto reader = vtkSmartPointer<vtkUnstructuredGridReader>::New();
        reader->SetFileName(stdPath.c_str());
        if (!reader->IsFileUnstructuredGrid())
        {
            vtkObject::SetGlobalWarningDisplay(warnings);
            if (errMsg) *errMsg = QStringLiteral("请使用 VTK UNSTRUCTURED_GRID 格式文件。");
            return nullptr;
        }
        reader->ReadAllFieldsOn();
        reader->ReadAllScalarsOn();
        reader->Update();
        grid = reader->GetOutput();
    }
    vtkObject::SetGlobalWarningDisplay(warnings);
    timing.mark("vtkReader");

	// 4. 校验已经由 VTK/VTU reader 赋值的 grid
	if (!grid)
	{
		if (errMsg) *errMsg = "VTK 解析器返回了空对象（nullptr）。";
		return nullptr;
	}

	vtkIdType numPoints = grid->GetNumberOfPoints();
	vtkIdType numCells = grid->GetNumberOfCells();

	if (numPoints == 0 || numCells == 0)
	{
		if (errMsg)
		{
			*errMsg = QString("文件解析完成，但未加载到有效几何数据。顶点数: %1, 单元数: %2。").arg(numPoints).arg(numCells);
		}
		return nullptr;
	}

	// SMESH carries CAD solid ids in `matype`; CAE/Gmsh snapshots use
	// `RegionId`. Preserve either instead of flattening saved volume domains.
	vtkSmartPointer<vtkDataArray> embeddedDomainArray = grid->GetCellData()
		? vtkDataArray::SafeDownCast(grid->GetCellData()->GetArray("matype"))
		: nullptr;
	const bool smeshDomains = embeddedDomainArray &&
		embeddedDomainArray->GetNumberOfTuples() == numCells;
	if (!smeshDomains)
		embeddedDomainArray = grid->GetCellData()
			? vtkDataArray::SafeDownCast(grid->GetCellData()->GetArray("RegionId"))
			: nullptr;
	const bool hasEmbeddedDomains = embeddedDomainArray &&
		embeddedDomainArray->GetNumberOfComponents() > 0 &&
		embeddedDomainArray->GetNumberOfTuples() == numCells;

	if (!hasEmbeddedDomains)
	{
		setupUniformCellMetaData(grid, QStringLiteral("VTKFile"), std::string("VTK_UnstructuredGrid"), 1);
	}
	else
	{
		ensureDefaultArrays(grid);
		grid->Squeeze();

		MshPickMap pick;
		pick.meshDim = std::max(0, gridHighestCellDimension(grid));

		auto* regionId = getOrCreateCellIntArray(grid, "RegionId");
		regionId->SetNumberOfTuples(numCells);

		auto* regionName = vtkStringArray::SafeDownCast(grid->GetCellData()->GetAbstractArray("RegionName"));
		// Names belong to domain groups. Preserve an existing name array, but
		// do not allocate/convert the same name once for every volume cell.
		const QString domainSource = smeshDomains ? QStringLiteral("VTK:matype") : QStringLiteral("VTK:RegionId");
		QHash<int, QString> namesByDomain;

		auto* cellDim = vtkIntArray::SafeDownCast(grid->GetCellData()->GetArray("CELL_DIM"));
		auto* embeddedInt = vtkIntArray::SafeDownCast(embeddedDomainArray.GetPointer());
		QHash<int, QVector<MeshIdType>> cellsByDomain;
		cellsByDomain.reserve(256);
		int lastDomainId = std::numeric_limits<int>::min();
		QVector<MeshIdType>* lastDomainCells = nullptr;
		for (vtkIdType cid = 0; cid < numCells; ++cid)
		{
			int domainId = 0;
			if (embeddedInt)
			{
				const int v = embeddedInt->GetValue(cid);
				domainId = v > 0 ? v : (smeshDomains ? 1 : 0);
			}
			else
			{
				const double rawId = embeddedDomainArray->GetComponent(cid, 0);
				domainId = std::isfinite(rawId) && rawId > 0.0 && rawId <= std::numeric_limits<int>::max()
					? static_cast<int>(std::llround(rawId))
					: (smeshDomains ? 1 : 0);
			}
			regionId->SetValue(cid, domainId);
			if (domainId != lastDomainId)
			{
				lastDomainId = domainId;
				if (!namesByDomain.contains(domainId)) {
					QString name = regionName && cid < regionName->GetNumberOfValues()
						? QString::fromStdString(regionName->GetValue(cid)).trimmed() : QString();
					if (name.isEmpty()) name = QStringLiteral("体域%1").arg(domainId);
					namesByDomain.insert(domainId, name);
				}
				lastDomainCells = &cellsByDomain[domainId];
			}

			const int dim = cellDim && cid < cellDim->GetNumberOfTuples()
				? cellDim->GetValue(cid)
				: pick.meshDim;
			if (dim == pick.meshDim && lastDomainCells)
				lastDomainCells->push_back(static_cast<MeshIdType>(cid));
		}

		for (auto it = cellsByDomain.begin(); it != cellsByDomain.end(); ++it)
		{
			MeshTagSet& set = ensurePhysicalTagSet(
				pick, it.key(), pick.meshDim, domainSource);
			set.name = namesByDomain.value(it.key());
			set.cellIds = std::move(it.value());
		}

        timing.mark("embeddedDomainArrays");
		m_mshPickMap = pick;
		normalizePhysicalTagSets(m_mshPickMap, domainSource);
		grid->GetCellData()->Modified();
		grid->Modified();
	}

	// 5. 成功读取；求解器不支持的单元保留显示/检查能力，并明确给出非致命警告。
	if (errMsg) errMsg->clear();
	setSolverCompatibilityWarning(grid, errMsg, QStringLiteral("VTK 网格"));
	return grid;
}

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::loadEnsightMshFile(const QString& fileName, QString* errMsg)
{
	// 1. 基础文件与联动检测（防止无效读取占用内存）
	if (fileName.isEmpty())
	{
		if (errMsg) *errMsg = "文件路径为空。";
		return nullptr;
	}

	QFileInfo caseFileInfo(fileName);
	if (!caseFileInfo.exists() || !caseFileInfo.isFile())
	{
		if (errMsg) *errMsg = QString("EnSight Case 文件不存在: %1").arg(fileName);
		return nullptr;
	}

	if (caseFileInfo.suffix().toLower() != "case")
	{
		if (errMsg) *errMsg = QString("不支持的文件后缀（仅支持 *.case）: %1").arg(caseFileInfo.suffix());
		return nullptr;
	}

	// 2. 前置文件关联深度扫描（检查大文件相关的 .geo 是否真实存在，避免空耗内存）
	QFile file(fileName);
	if (file.open(QIODevice::ReadOnly | QIODevice::Text))
	{
		QTextStream in(&file);
		bool hasGeometry = false;
		QString geoFileName;
		QRegularExpression whitespaceRegex("\\s+");

		while (!in.atEnd())
		{
			QString line = in.readLine().trimmed();
			if (line.startsWith("model:", Qt::CaseInsensitive) || line.startsWith("geometry:", Qt::CaseInsensitive))
			{
				QStringList parts = line.split(whitespaceRegex, Qt::SkipEmptyParts);
				if (parts.size() > 1)
				{
					geoFileName = parts.last();
					hasGeometry = true;
					break;
				}
			}
		}
		file.close();

		if (hasGeometry && !geoFileName.isEmpty())
		{
			QDir caseDir = caseFileInfo.dir();
			QString absoluteGeoPath = caseDir.absoluteFilePath(geoFileName);
			QFileInfo geoInfo(absoluteGeoPath);
			if (!geoInfo.exists())
			{
				if (errMsg) *errMsg = QString("EnSight 关联的几何文件丢失: %1").arg(geoFileName);
				return nullptr;
			}
		}
	}

	// 3. 实例化 Reader 并设置内存优化参数
	auto reader = vtkSmartPointer<vtkGenericEnSightReader>::New();

	// 【优化 ①】开启管线内存自动释放。一旦下游 Filter 执行完毕，Reader 内部庞大的网格缓存会被立刻物理释放
	reader->ReleaseDataFlagOn();

	std::string stdPath = fileName.toUtf8().constData();
	reader->SetCaseFileName(stdPath.c_str());

	if (!reader->CanReadFile(stdPath.c_str()))
	{
		if (errMsg) *errMsg = "VTK 无法识别该 EnSight Case 文件。";
		return nullptr;
	}

	// 4. 执行管线读取
	int originalWarningValue = vtkObject::GetGlobalWarningDisplay();
	vtkObject::GlobalWarningDisplayOff();

	try
	{
		reader->Update();
	}
	catch (...)
	{
		vtkObject::SetGlobalWarningDisplay(originalWarningValue);
		if (errMsg) *errMsg = "VTK 读取 EnSight 文件时崩溃。";
		return nullptr;
	}

	vtkObject::SetGlobalWarningDisplay(originalWarningValue);

	auto outputData = reader->GetOutput();
	if (!outputData)
	{
		if (errMsg) *errMsg = "VTK 解析器返回了空对象（nullptr）。";
		return nullptr;
	}

	auto multiblock = vtkMultiBlockDataSet::SafeDownCast(outputData);
	if (!multiblock)
	{
		if (errMsg) *errMsg = "无法转换为多块数据集。";
		return nullptr;
	}

	auto grid = vtkSmartPointer<vtkUnstructuredGrid>::New();

	// 5. 内存友好的数据拼装与合并（单方法内联实现）
	unsigned int numBlocks = multiblock->GetNumberOfBlocks();

	// 【优化 ②】内联检索最高维度的数据集（防止二维面网格与三维体网格重复合并造成的内存浪费）
	int maxDimension = -1;
	QList<vtkDataSet*> targetDatasets;

	for (unsigned int i = 0; i < numBlocks; ++i)
	{
		vtkDataObject* blockObj = multiblock->GetBlock(i);
		if (blockObj)
		{
			// 注意：EnSight 输出的 Block 本质上就是 vtkUnstructuredGrid
			auto ugrid = vtkUnstructuredGrid::SafeDownCast(blockObj);
			if (ugrid && ugrid->GetNumberOfPoints() > 0 && ugrid->GetNumberOfCells() > 0)
			{
				int blockDim = 0;

				// 【修复】直接获取不重复单元类型的无符号字符数组（VTK 9.2+ 现代无警告接口）
				vtkUnsignedCharArray* cellTypesArray = ugrid->GetDistinctCellTypesArray();
				if (cellTypesArray)
				{
					vtkIdType numTypes = cellTypesArray->GetNumberOfTuples();
					for (vtkIdType t = 0; t < numTypes; ++t)
					{
						unsigned char cellType = cellTypesArray->GetValue(t);
						int dim = vtkCellTypes::GetDimension(cellType);
						if (dim > blockDim)
						{
							blockDim = dim;
						}
					}
				}

				if (blockDim > maxDimension)
				{
					maxDimension = blockDim;
					targetDatasets.clear(); // 发现了更高维度的网格（例如 3D 体网格），清空之前收集的低维网格
				}
				if (blockDim == maxDimension)
				{
					targetDatasets.append(ugrid);
				}
			}
		}
	}

	if (targetDatasets.isEmpty())
	{
		if (errMsg) *errMsg = "EnSight 文件中未找到任何有效网格数据。";
		return nullptr;
	}

	// 【优化 ③】如果最大维度的有效网格块只有一个，直接通过「浅拷贝」绕过 Append 物理深拷贝（内存分配瞬间归零）
	if (targetDatasets.size() == 1)
	{
		grid->ShallowCopy(targetDatasets.first());
	}
	else
	{
		// 存在多个相同维度的网格块，执行极简合并
		auto appendFilter = vtkSmartPointer<vtkAppendFilter>::New();

		// 【优化 ④】开启合并过滤器的内存释放标志
		appendFilter->ReleaseDataFlagOn();

		appendFilter->MergePointsOn(); // restore conformity across adjacent EnSight Parts
		for (vtkDataSet* dataset : targetDatasets)
		{
			appendFilter->AddInputData(dataset);
		}

		appendFilter->Update();
		grid->ShallowCopy(appendFilter->GetOutput());
	}

	// 【优化 ⑤】切断 Reader 的底层数据句柄，强制驱动 C++ 内存垃圾回收
	reader->SetCaseFileName(nullptr);

	// 6. 最终几何有效性校验
	if (grid->GetNumberOfPoints() == 0 || grid->GetNumberOfCells() == 0)
	{
		if (errMsg) *errMsg = "转换后的网格未包含任何有效的几何数据。";
		return nullptr;
	}
	setupUniformCellMetaData(grid, QStringLiteral("EnSightCase"), std::string("EnSight_Domain"), 1);

	if (errMsg) errMsg->clear();
	setSolverCompatibilityWarning(grid, errMsg, QStringLiteral("EnSight 网格"));
	return grid;
}

MeshGridIO& MeshGridIO::instance()
{
	static MeshGridIO s;
	return s;
}

MshPickMap MeshGridIO::getMeshMap()
{
	return m_mshPickMap;
}

const MshPickMap& MeshGridIO::getMeshMapRef() const
{
	return m_mshPickMap;
}

void MeshGridIO::setMeshMap(const MshPickMap& pickMap)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	m_mshPickMap = pickMap;
	normalizePhysicalTagSets(m_mshPickMap, QStringLiteral("SetMeshMap"));
}

void MeshGridIO::clearPickMap()
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	m_mshPickMap = MshPickMap{};
}

void MeshGridIO::setupUniformCellMetaData(vtkSmartPointer<vtkUnstructuredGrid> grid, const QString& sourceTag, const std::string& domainName, int defaultPhysId)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	if (!grid) return;

	// 1. 统一创建通用网格元数据（旧 MATYPE/LAYER 已移除）
	ensureDefaultArrays(grid);

	// 2. 释放网格冗余内存
	grid->Squeeze();

	MshPickMap pick;
	clearPickMap();

	auto cd = grid->GetCellData();
	const vtkIdType nCells = grid->GetNumberOfCells();

	// ========== 仅补充 ensureDefaultArrays 未提供的 RegionId / RegionName ==========
	auto regionId = vtkSmartPointer<vtkIntArray>::New();
	regionId->SetName("RegionId");
	regionId->SetNumberOfTuples(nCells);

	auto regionName = vtkSmartPointer<vtkStringArray>::New();
	regionName->SetName("RegionName");
	regionName->SetNumberOfValues(nCells);

	// 全部单元归属单一默认物理域
	QHash<vtkIdType, int> cellToPhys;
	cellToPhys.reserve(nCells);
	for (vtkIdType cid = 0; cid < nCells; ++cid)
	{
		cellToPhys.insert(cid, defaultPhysId);
	}

	// 填充区域数组
	for (vtkIdType cid = 0; cid < nCells; ++cid)
	{
		const int physId = cellToPhys.value(cid, 0);
		regionId->SetValue(cid, physId);
		regionName->SetValue(cid, domainName);
	}

	cd->AddArray(regionId);
	cd->AddArray(regionName);

	// 3. 构造全局单一域 PickMap。维度必须来自实际最高维单元，
	// 不能把二维 VTK/Fluent/EnSight 网格硬登记成 3D Volume 域。
	const int domainDim = std::max(0, gridHighestCellDimension(grid));
	pick.meshDim = domainDim;
	auto& domainSet = ensurePhysicalTagSet(pick, defaultPhysId, domainDim, sourceTag);
	for (vtkIdType cid = 0; cid < nCells; ++cid)
	{
		domainSet.cellIds.push_back(MeshIdType(cid));
	}
	auto& vec = domainSet.cellIds;
	std::sort(vec.begin(), vec.end());
	vec.erase(std::unique(vec.begin(), vec.end()), vec.end());
	pick.physIdToDim[defaultPhysId] = domainDim;
	pick.physIdToName[defaultPhysId] = QString::fromStdString(domainName);

	m_mshPickMap = pick;
	normalizePhysicalTagSets(m_mshPickMap, sourceTag);
}

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::loadFlac3dGrid(const QString& fileName) const
{
	struct NodeData
	{
		double x, y, z;
	};

	QMap<int, NodeData> nodes;

	struct Zone
	{
		QString type;
		int id;
		QVector<int> verts;
	};
	QVector<Zone> zones;

	// 一个 zone 可能属于多个 group（同一 slot），所以用 QStringList
	QMap<int, QStringList> zoneGroups;

	// ========= 打开文件 =========
	QFile f(fileName);
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
	{
		qWarning() << "cannot open flac3d file:" << fileName;
		return nullptr;
	}

	// ========= 一些解析工具 =========
	auto stripInlineComment = [](QString s) -> QString
		{
			// 处理： "305238 * FACES" 这种行内注释
			const int p = s.indexOf('*');
			if (p >= 0)
				s = s.left(p);
			return s.trimmed();
		};

	auto unquote = [](QString s) -> QString
		{
			s = s.trimmed();
			if (s.size() >= 2)
			{
				const QChar a = s.front();
				const QChar b = s.back();
				if ((a == '"' && b == '"') || (a == '\'' && b == '\''))
					s = s.mid(1, s.size() - 2);
			}
			return s;
		};

	auto addGroup = [&](int zid, const QString& gname)
		{
			auto& lst = zoneGroups[zid];
			if (!lst.contains(gname))
				lst.push_back(gname);
		};

	// 收集所有 slot 的 ZGROUP，避免文件把分区写在非 "1" 槽位时被忽略
	const QString kWantedSlot;

	QString curGroupName;
	QString curSlot = kWantedSlot;
	bool inZGroupIds = false;
	QSet<QString> seenSlots;

	auto parseZoneIdToken = [&](const QString& t)
		{
			// 支持： 12  或  12-20
			if (t.isEmpty())
				return;

			if (t.contains('-'))
			{
				const auto parts = t.split('-', kSkipEmptyParts);
				if (parts.size() != 2)
					return;

				bool ok1 = false, ok2 = false;
				int a = parts[0].toInt(&ok1);
				int b = parts[1].toInt(&ok2);
				if (!ok1 || !ok2)
					return;
				if (a > b)
					std::swap(a, b);

				for (int zid = a; zid <= b; ++zid)
				{
					if (!kWantedSlot.isEmpty() && curSlot != kWantedSlot)
						continue;
					addGroup(zid, curGroupName);
				}
			}
			else
			{
				bool ok = false;
				int zid = t.toInt(&ok);
				if (!ok)
					return;
				if (!kWantedSlot.isEmpty() && curSlot != kWantedSlot)
					return;
				addGroup(zid, curGroupName);
			}
		};

	// ========= 第一遍：读 G/Z/ZGROUP =========
	QTextStream in(&f);
	while (!in.atEnd())
	{
		QString line = stripInlineComment(in.readLine());
		if (line.isEmpty())
			continue;

		// 若正在读取 ZGROUP 的 zone-id 列表（多行）
		if (inZGroupIds)
		{
			// 纯数字/范围行通常以数字开头
			if (!line.isEmpty() && line.front().isDigit())
			{
				line.replace(',', ' ');
				const QStringList tok = line.split(QRegularExpression("\\s+"), kSkipEmptyParts);
				for (const QString& t : tok)
					parseZoneIdToken(t);
				continue;
			}
			else
			{
				// 遇到下一段命令（如 ZGROUP / G / Z / FACE...），退出列表模式
				inZGroupIds = false;
				// 不 continue，让这行走正常解析
			}
		}

		line.replace(',', ' ');
		const QStringList tok = line.split(QRegularExpression("\\s+"), kSkipEmptyParts);
		if (tok.isEmpty())
			continue;

		const QString keyword = tok[0].toUpper();

		if (keyword == "G")
		{
			if (tok.size() < 5)
				continue;
			const int id = tok[1].toInt();
			NodeData n;
			n.x = tok[2].toDouble();
			n.y = tok[3].toDouble();
			n.z = tok[4].toDouble();
			nodes[id] = n;
		}
		else if (keyword == "Z")
		{
			if (tok.size() < 4)
				continue;

			Zone z;
			z.type = tok[1];
			z.id = tok[2].toInt();

			if (z.type == "B8")
			{
				if (tok.size() < 11)
					continue;
				for (int i = 3; i < 11; ++i)
					z.verts.push_back(tok[i].toInt());
			}
			else if (z.type == "W6")
			{
				if (tok.size() < 9)
					continue;
				for (int i = 3; i < 9; ++i)
					z.verts.push_back(tok[i].toInt());
			}
			else if (z.type == "T4")
			{
				if (tok.size() < 7)
					continue;
				for (int i = 3; i < 7; ++i)
					z.verts.push_back(tok[i].toInt());
			}
			else if (z.type == "P5")
			{
				if (tok.size() < 8)
					continue;
				for (int i = 3; i < 8; ++i)
					z.verts.push_back(tok[i].toInt());
			}
			else
			{
				continue;
			}

			zones.push_back(z);
		}
		else if (keyword == "ZGROUP")
		{
			// 典型： ZGROUP "BIANPO" SLOT "1"
			if (tok.size() < 2)
				continue;

			curGroupName = unquote(tok[1]);
			curSlot.clear(); // 默认：未指定 slot

			// 找 SLOT
			for (int i = 2; i + 1 < tok.size(); ++i)
			{
				if (tok[i].compare("SLOT", Qt::CaseInsensitive) == 0)
				{
					curSlot = unquote(tok[i + 1]);
					break;
				}
			}

			seenSlots.insert(curSlot.isEmpty() ? QString("<none>") : curSlot);

			qInfo() << "[Flac3D] parse ZGROUP name=" << curGroupName
				<< " slot=" << (curSlot.isEmpty() ? QString("<none>") : curSlot);

			// 同行如果也带了 zone ids，也顺手解析（容错）
			for (int i = 2; i < tok.size(); ++i)
			{
				if (tok[i].compare("SLOT", Qt::CaseInsensitive) == 0)
				{
					++i;
					continue;
				}
				if (!tok[i].isEmpty() && tok[i].front().isDigit())
					parseZoneIdToken(tok[i]);
			}

			// 进入“多行 zone id 列表”模式
			inZGroupIds = true;
		}
		// 其它段落（FACE GROUPS 等）这里暂不处理
	}
	f.close();

	if (nodes.isEmpty() || zones.isEmpty())
	{
		qWarning() << "no nodes or zones parsed from flac3d file";
		return nullptr;
	}

	// ========= 建 vtkPoints =========
	vtkSmartPointer<vtkPoints> pts = vtkSmartPointer<vtkPoints>::New();
	QMap<int, vtkIdType> idMap;
	vtkIdType nextId = 0;

	for (auto it = nodes.begin(); it != nodes.end(); ++it)
	{
		const NodeData& p = it.value();
		pts->InsertNextPoint(p.x, p.y, p.z);
		idMap[it.key()] = nextId++;
	}

	vtkSmartPointer<vtkUnstructuredGrid> grid = vtkSmartPointer<vtkUnstructuredGrid>::New();
	grid->SetPoints(pts);
	grid->Allocate(zones.size());

	auto chooseMainAxis = [](const std::vector<double>& xs, const std::vector<double>& ys,
		const std::vector<double>& zs) -> int
		{
			double dx =
				*std::max_element(xs.begin(), xs.end()) - *std::min_element(xs.begin(), xs.end());
			double dy =
				*std::max_element(ys.begin(), ys.end()) - *std::min_element(ys.begin(), ys.end());
			double dz =
				*std::max_element(zs.begin(), zs.end()) - *std::min_element(zs.begin(), zs.end());
			if (dx >= dy && dx >= dz)
				return 0;
			if (dy >= dx && dy >= dz)
				return 1;
			return 2;
		};

	auto sortByAngleInPlane = [](QVector<int>& idx, int axis, const std::vector<double>& xs,
		const std::vector<double>& ys, const std::vector<double>& zs)
		{
			double cx = 0, cy = 0, cz = 0;
			for (int i : idx)
			{
				cx += xs[i];
				cy += ys[i];
				cz += zs[i];
			}
			cx /= idx.size();
			cy /= idx.size();
			cz /= idx.size();

			struct Ang
			{
				int id;
				double ang;
			};
			QVector<Ang> arr;
			arr.reserve(idx.size());

			for (int i : idx)
			{
				double u, v;
				if (axis == 0)
				{
					u = ys[i] - cy;
					v = zs[i] - cz;
				}
				else if (axis == 1)
				{
					u = xs[i] - cx;
					v = zs[i] - cz;
				}
				else
				{
					u = xs[i] - cx;
					v = ys[i] - cy;
				}
				arr.push_back({ i, std::atan2(v, u) });
			}

			std::sort(arr.begin(), arr.end(),
				[](const Ang& a, const Ang& b)
				{
					return a.ang < b.ang;
				});

			for (int k = 0; k < idx.size(); ++k)
				idx[k] = arr[k].id;
		};

	auto addHex = [&](const QVector<int>& ids) -> bool
		{
			if (ids.size() != 8)
				return false;

			struct P
			{
				vtkIdType nid;
				double x, y, z;
			};
			P p[8];

			std::vector<double> xs(8), ys(8), zs(8);
			for (int i = 0; i < 8; ++i)
			{
				const NodeData& n = nodes[ids[i]];
				p[i].nid = idMap[ids[i]];
				p[i].x = n.x;
				p[i].y = n.y;
				p[i].z = n.z;
				xs[i] = n.x;
				ys[i] = n.y;
				zs[i] = n.z;
			}

			int axis = chooseMainAxis(xs, ys, zs);

			double minv = 1e300, maxv = -1e300;
			for (int i = 0; i < 8; ++i)
			{
				double v = (axis == 0 ? xs[i] : (axis == 1 ? ys[i] : zs[i]));
				minv = std::min(minv, v);
				maxv = std::max(maxv, v);
			}
			double mid = 0.5 * (minv + maxv);

			QVector<int> bottom, top;
			bottom.reserve(4);
			top.reserve(4);
			for (int i = 0; i < 8; ++i)
			{
				double v = (axis == 0 ? xs[i] : (axis == 1 ? ys[i] : zs[i]));
				if (v <= mid)
					bottom.push_back(i);
				else
					top.push_back(i);
			}

			if (bottom.size() != 4 || top.size() != 4)
			{
				QVector<QPair<double, int>> tmp;
				tmp.reserve(8);
				for (int i = 0; i < 8; ++i)
				{
					double v = (axis == 0 ? xs[i] : (axis == 1 ? ys[i] : zs[i]));
					tmp.push_back(qMakePair(v, i));
				}
				std::sort(tmp.begin(), tmp.end(),
					[](auto& a, auto& b)
					{
						return a.first < b.first;
					});
				bottom.clear();
				top.clear();
				for (int i = 0; i < 4; ++i)
					bottom.push_back(tmp[i].second);
				for (int i = 4; i < 8; ++i)
					top.push_back(tmp[i].second);
			}

			sortByAngleInPlane(bottom, axis, xs, ys, zs);
			sortByAngleInPlane(top, axis, xs, ys, zs);

			auto hex = vtkSmartPointer<vtkHexahedron>::New();
			for (int k = 0; k < 4; ++k)
			{
				hex->GetPointIds()->SetId(k, p[bottom[k]].nid);
				hex->GetPointIds()->SetId(4 + k, p[top[k]].nid);
			}

			grid->InsertNextCell(hex->GetCellType(), hex->GetPointIds());
			return true;
		};

	auto addW6 = [&](const QVector<int>& ids) -> bool
		{
			if (ids.size() != 6)
				return false;

			struct P
			{
				vtkIdType nid;
				double x, y, z;
			};
			P p[6];

			std::vector<double> xs(6), ys(6), zs(6);
			for (int i = 0; i < 6; ++i)
			{
				const NodeData& n = nodes[ids[i]];
				p[i].nid = idMap[ids[i]];
				p[i].x = n.x;
				p[i].y = n.y;
				p[i].z = n.z;
				xs[i] = n.x;
				ys[i] = n.y;
				zs[i] = n.z;
			}

			int axis = chooseMainAxis(xs, ys, zs);

			double minv = 1e300, maxv = -1e300;
			for (int i = 0; i < 6; ++i)
			{
				double v = (axis == 0 ? xs[i] : (axis == 1 ? ys[i] : zs[i]));
				minv = std::min(minv, v);
				maxv = std::max(maxv, v);
			}
			double mid = 0.5 * (minv + maxv);

			QVector<int> bottom, top;
			bottom.reserve(3);
			top.reserve(3);
			for (int i = 0; i < 6; ++i)
			{
				double v = (axis == 0 ? xs[i] : (axis == 1 ? ys[i] : zs[i]));
				if (v <= mid)
					bottom.push_back(i);
				else
					top.push_back(i);
			}

			if (bottom.size() != 3 || top.size() != 3)
			{
				QVector<QPair<double, int>> tmp;
				tmp.reserve(6);
				for (int i = 0; i < 6; ++i)
				{
					double v = (axis == 0 ? xs[i] : (axis == 1 ? ys[i] : zs[i]));
					tmp.push_back(qMakePair(v, i));
				}
				std::sort(tmp.begin(), tmp.end(),
					[](auto& a, auto& b)
					{
						return a.first < b.first;
					});
				bottom.clear();
				top.clear();
				for (int i = 0; i < 3; ++i)
					bottom.push_back(tmp[i].second);
				for (int i = 3; i < 6; ++i)
					top.push_back(tmp[i].second);
			}

			sortByAngleInPlane(bottom, axis, xs, ys, zs);
			sortByAngleInPlane(top, axis, xs, ys, zs);

			auto wedge = vtkSmartPointer<vtkWedge>::New();
			for (int k = 0; k < 3; ++k)
			{
				wedge->GetPointIds()->SetId(k, p[bottom[k]].nid);
				wedge->GetPointIds()->SetId(3 + k, p[top[k]].nid);
			}

			grid->InsertNextCell(wedge->GetCellType(), wedge->GetPointIds());
			return true;
		};

	auto addT4 = [&](const QVector<int>& ids) -> bool
		{
			if (ids.size() != 4)
				return false;

			auto tet = vtkSmartPointer<vtkTetra>::New();
			for (int i = 0; i < 4; ++i)
				tet->GetPointIds()->SetId(i, idMap[ids[i]]);

			grid->InsertNextCell(tet->GetCellType(), tet->GetPointIds());
			return true;
		};

	auto addP5 = [&](const QVector<int>& ids) -> bool
		{
			if (ids.size() != 5)
				return false;

			struct P
			{
				vtkIdType nid;
				double x, y, z;
			};
			P p[5];

			std::vector<double> xs(5), ys(5), zs(5);
			for (int i = 0; i < 5; ++i)
			{
				const NodeData& n = nodes[ids[i]];
				p[i].nid = idMap[ids[i]];
				p[i].x = n.x;
				p[i].y = n.y;
				p[i].z = n.z;
				xs[i] = n.x;
				ys[i] = n.y;
				zs[i] = n.z;
			}

			int axis = chooseMainAxis(xs, ys, zs);

			int apex = 0;
			double best = -1e300;
			for (int i = 0; i < 5; ++i)
			{
				double v = (axis == 0 ? xs[i] : (axis == 1 ? ys[i] : zs[i]));
				if (v > best)
				{
					best = v;
					apex = i;
				}
			}

			QVector<int> baseIdx;
			baseIdx.reserve(4);
			for (int i = 0; i < 5; ++i)
				if (i != apex)
					baseIdx.push_back(i);

			sortByAngleInPlane(baseIdx, axis, xs, ys, zs);

			auto pyr = vtkSmartPointer<vtkPyramid>::New();
			for (int k = 0; k < 4; ++k)
				pyr->GetPointIds()->SetId(k, p[baseIdx[k]].nid);
			pyr->GetPointIds()->SetId(4, p[apex].nid);

			grid->InsertNextCell(pyr->GetCellType(), pyr->GetPointIds());
			return true;
		};

	qInfo() << "[Flac3D] all seen slots=" << QStringList(seenSlots.values()).join(',');

	// ========= 生成 cell 数据 + 组->cell 列表 =========
	QVector<int> cellZoneIds;
	QVector<QString> cellGroupNames;
	cellZoneIds.reserve(zones.size());
	cellGroupNames.reserve(zones.size());

	// groupName -> cellId list
	QMap<QString, QVector<vtkIdType>> groupToCells;

	for (const Zone& z : zones)
	{
		bool ok = false;
		if (z.type == "B8")
			ok = addHex(z.verts);
		else if (z.type == "W6")
			ok = addW6(z.verts);
		else if (z.type == "T4")
			ok = addT4(z.verts);
		else if (z.type == "P5")
			ok = addP5(z.verts);

		if (ok)
		{
			const vtkIdType cellId = grid->GetNumberOfCells() - 1;

			cellZoneIds.push_back(z.id);

			const QStringList groups = zoneGroups.value(z.id);
			const QString joined = groups.join(';'); // 多组时用 ; 拼起来
			cellGroupNames.push_back(joined);

			for (const QString& g : groups)
			{
				if (!g.isEmpty())
					groupToCells[g].push_back(cellId);
			}
		}
	}

	// ========= 填 ZoneId / GroupName 到 CellData =========
	auto zoneIdArr = vtkSmartPointer<vtkIntArray>::New();
	zoneIdArr->SetName("ZoneId");
	zoneIdArr->SetNumberOfComponents(1);
	zoneIdArr->SetNumberOfTuples(cellZoneIds.size());

	auto groupArr = vtkSmartPointer<vtkStringArray>::New();
	groupArr->SetName("GroupName");
	groupArr->SetNumberOfValues(cellGroupNames.size());

	for (int i = 0; i < cellZoneIds.size(); ++i)
	{
		zoneIdArr->SetValue(i, cellZoneIds[i]);
		groupArr->SetValue(i,
			cellGroupNames[i].toStdString()); // ✅ 你原来漏了这句
	}

	grid->GetCellData()->AddArray(zoneIdArr);
	grid->GetCellData()->AddArray(groupArr);

	// ========= 把“每个组有哪些 cellId”塞进 FieldData（可选但你要的就是这个）
	// ========= 采用打包结构：
	//   ZGroupNames[i]    = 第 i 个组名
	//   ZGroupOffsets[i]  = 该组的 cellId 起始下标
	//   ZGroupOffsets[i+1]= 结束下标（不含）
	//   ZGroupCellIds[off..end-1] = 该组的所有 cellId
	auto zGroupNames = vtkSmartPointer<vtkStringArray>::New();
	auto zGroupOffsets = vtkSmartPointer<vtkIdTypeArray>::New();
	auto zGroupCellIds = vtkSmartPointer<vtkIdTypeArray>::New();

	zGroupNames->SetName("ZGroupNames");
	zGroupOffsets->SetName("ZGroupOffsets");
	zGroupCellIds->SetName("ZGroupCellIds");

	vtkIdType off = 0;
	zGroupOffsets->InsertNextValue(off);

	for (auto it = groupToCells.begin(); it != groupToCells.end(); ++it)
	{
		const QString& gname = it.key();
		const QVector<vtkIdType>& cells = it.value();

		zGroupNames->InsertNextValue(gname.toStdString());
		for (vtkIdType cid : cells)
			zGroupCellIds->InsertNextValue(cid);

		off += static_cast<vtkIdType>(cells.size());
		zGroupOffsets->InsertNextValue(off);
	}

	grid->GetFieldData()->AddArray(zGroupNames);
	grid->GetFieldData()->AddArray(zGroupOffsets);
	grid->GetFieldData()->AddArray(zGroupCellIds);

	return grid;
}

vtkSmartPointer<vtkUnstructuredGrid> MeshGridIO::loadAbaqusInpGrid(const QString& fileName)
{
	++m_meshMapRevision; // Invalidates the in-session persisted map cache.
	QFile file(fileName);
	if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
	{
		qWarning() << "Cannot open inp file:" << fileName;
		return nullptr;
	}

	QTextStream in(&file);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	in.setCodec("UTF-8");
#else
	in.setEncoding(QStringConverter::Utf8);
#endif

	QMap<int, QVector3D> nodeMap;

	struct ElemBlock
	{
		int id = 0;
		QString type;
		QString elset;
		QVector<int> conn;
	};
	QVector<ElemBlock> elems;
	QHash<QString, QSet<int>> elsetToElemIds;
	QHash<QString, QSet<int>> nsetToNodeIds;

	auto nodesPerType = [](const QString& tUpper) -> int
		{
			if (tUpper.startsWith("C3D8"))
				return 8;
			if (tUpper.startsWith("C3D4"))
				return 4;
			if (tUpper.startsWith("C3D6"))
				return 6;
			if (tUpper.startsWith("C3D5"))
				return 5;
			if (tUpper.startsWith("T3D2") || tUpper.startsWith("B31"))
				return 2;
			if (tUpper.startsWith("T3D3"))
				return 3;
			return -1;
		};

	auto splitCsv = [](const QString& s)
		{
			return s.split(',', Qt::SkipEmptyParts);
		};

	bool inNode = false;
	bool inElem = false;
	bool inElset = false;
	bool inNset = false;
	QString curElemTypeUpper;
	QString curElemElset;
	QString curSetName;
	int expectedConn = -1;

	bool elemContinuing = false;
	int curElemId = 0;
	QVector<int> curConn;

	while (!in.atEnd())
	{
		const QString rawLine = in.readLine();
		QString line = rawLine.trimmed();
		if (line.isEmpty())
			continue;

		if (line.startsWith("**"))
			continue;

		if (line.startsWith('*'))
		{
			inNode = false;
			inElem = false;
			inElset = false;
			inNset = false;
			elemContinuing = false;
			curElemId = 0;
			curConn.clear();
			expectedConn = -1;
			curElemTypeUpper.clear();
			curElemElset.clear();
			curSetName.clear();

			QString upper = line.toUpper();
			auto parseHeaderValue = [&](const QString& keyUpper) -> QString
				{
					QRegularExpression re(QString(",\\s*%1\\s*=\\s*([^,\\r\\n]+)")
						.arg(QRegularExpression::escape(keyUpper)),
						QRegularExpression::CaseInsensitiveOption);
					auto m = re.match(rawLine);
					if (!m.hasMatch())
						return QString();
					return m.captured(1).trimmed();
				};

			if (upper.startsWith("*NODE"))
			{
				inNode = true;
			}
			else if (upper.startsWith("*ELEMENT"))
			{
				inElem = true;
				curElemElset = parseHeaderValue("ELSET");

				int pos = upper.indexOf("TYPE=");
				if (pos != -1)
				{
					curElemTypeUpper = upper.mid(pos + 5).trimmed();
					int comma = curElemTypeUpper.indexOf(',');
					if (comma != -1)
						curElemTypeUpper = curElemTypeUpper.left(comma).trimmed();
					expectedConn = nodesPerType(curElemTypeUpper);
					if (expectedConn < 0)
					{
						qWarning() << "Unsupported element type:" << curElemTypeUpper;
					}
				}
			}
			else if (upper.startsWith("*ELSET"))
			{
				inElset = true;
				curSetName = parseHeaderValue("ELSET");
			}
			else if (upper.startsWith("*NSET"))
			{
				inNset = true;
				curSetName = parseHeaderValue("NSET");
			}
			continue;
		}

		if (inNode)
		{
			QStringList tok = splitCsv(line);
			if (tok.size() >= 4)
			{
				int id = tok[0].toInt();
				double x = tok[1].toDouble();
				double y = tok[2].toDouble();
				double z = tok[3].toDouble();
				nodeMap[id] = QVector3D(x, y, z);
			}
			continue;
		}

		if (inElem && expectedConn > 0)
		{
			QStringList tok = splitCsv(line);
			if (tok.isEmpty())
				continue;

			int start = 0;
			if (!elemContinuing)
			{
				if (tok.size() < 2)
					continue;
				curElemId = tok[0].toInt();
				start = 1;
			}

			for (int i = start; i < tok.size(); ++i)
			{
				curConn.push_back(tok[i].toInt());
			}

			if (curConn.size() < expectedConn)
			{
				elemContinuing = true;
				continue;
			}

			if (curConn.size() > expectedConn)
			{
				qWarning() << "Element has extra nodes, type=" << curElemTypeUpper
					<< " got=" << curConn.size() << " expect=" << expectedConn
					<< " truncating.";
				curConn.resize(expectedConn);
			}

			ElemBlock e;
			e.id = curElemId;
			e.type = curElemTypeUpper;
			e.elset = curElemElset.trimmed();
			e.conn = curConn;
			elems.push_back(e);
			if (!e.elset.isEmpty())
				elsetToElemIds[e.elset].insert(e.id);

			elemContinuing = false;
			curElemId = 0;
			curConn.clear();
			continue;
		}

		if (inElset && !curSetName.isEmpty())
		{
			QStringList tok = splitCsv(line);
			for (const QString& t : tok)
			{
				bool ok = false;
				const int id = t.trimmed().toInt(&ok);
				if (ok)
					elsetToElemIds[curSetName].insert(id);
			}
			continue;
		}

		if (inNset && !curSetName.isEmpty())
		{
			QStringList tok = splitCsv(line);
			for (const QString& t : tok)
			{
				bool ok = false;
				const int id = t.trimmed().toInt(&ok);
				if (ok)
					nsetToNodeIds[curSetName].insert(id);
			}
			continue;
		}
	}

	file.close();

	if (nodeMap.isEmpty() || elems.isEmpty())
	{
		qWarning() << "inp file has no nodes or elements:" << fileName;
		return nullptr;
	}

	vtkNew<vtkPoints> pts;
	pts->SetDataTypeToDouble();

	QMap<int, vtkIdType> idMap;
	vtkIdType idx = 0;
	for (auto it = nodeMap.begin(); it != nodeMap.end(); ++it)
	{
		const QVector3D& p = it.value();
		pts->InsertNextPoint(p.x(), p.y(), p.z());
		idMap[it.key()] = idx++;
		m_mshPickMap.nodeIdToPointId[it.key()] = static_cast<int>(idx - 1);
		m_mshPickMap.pointIdToNodeId[static_cast<int>(idx - 1)] = it.key();
	}

	vtkNew<vtkUnstructuredGrid> grid;
	grid->SetPoints(pts);

	QHash<int, QVector<vtkIdType>> elemIdToCellIds;
	auto allIdsValid = [&](const QVector<int>& conn) -> bool
		{
			for (int nid : conn)
				if (!idMap.contains(nid))
					return false;
			return true;
		};

	for (const ElemBlock& e : elems)
	{
		if (!allIdsValid(e.conn))
		{
			qWarning() << "Skip element: has undefined node id, type=" << e.type;
			continue;
		}

		if (e.type.startsWith("C3D8") && e.conn.size() == 8)
		{
			vtkIdType ids[8];
			for (int i = 0; i < 8; ++i)
				ids[i] = idMap.value(e.conn[i]);
			const vtkIdType cid = grid->InsertNextCell(VTK_HEXAHEDRON, 8, ids);
			elemIdToCellIds[e.id].push_back(cid);
		}
		else if (e.type.startsWith("C3D4") && e.conn.size() == 4)
		{
			vtkIdType ids[4];
			for (int i = 0; i < 4; ++i)
				ids[i] = idMap.value(e.conn[i]);
			const vtkIdType cid = grid->InsertNextCell(VTK_TETRA, 4, ids);
			elemIdToCellIds[e.id].push_back(cid);
		}
		else if (e.type.startsWith("C3D6") && e.conn.size() == 6)
		{
			vtkIdType ids[6];
			for (int i = 0; i < 6; ++i)
				ids[i] = idMap.value(e.conn[i]);
			const vtkIdType cid = grid->InsertNextCell(VTK_WEDGE, 6, ids);
			elemIdToCellIds[e.id].push_back(cid);
		}
		else if (e.type.startsWith("C3D5") && e.conn.size() == 5)
		{
			vtkIdType ids[5];
			for (int i = 0; i < 5; ++i)
				ids[i] = idMap.value(e.conn[i]);
			const vtkIdType cid = grid->InsertNextCell(VTK_PYRAMID, 5, ids);
			elemIdToCellIds[e.id].push_back(cid);
		}
		else if ((e.type.startsWith("T3D2") || e.type.startsWith("B31")) && e.conn.size() == 2)
		{
			vtkIdType ids[2];
			for (int i = 0; i < 2; ++i)
				ids[i] = idMap.value(e.conn[i]);
			const vtkIdType cid = grid->InsertNextCell(VTK_LINE, 2, ids);
			elemIdToCellIds[e.id].push_back(cid);
		}
		else if (e.type.startsWith("T3D3") && e.conn.size() == 3)
		{
			vtkIdType ids[3];
			for (int i = 0; i < 3; ++i)
				ids[i] = idMap.value(e.conn[i]);
			const vtkIdType cid = grid->InsertNextCell(VTK_QUADRATIC_EDGE, 3, ids);
			elemIdToCellIds[e.id].push_back(cid);
		}
	}

	int nextPhysId = 1;
	QHash<QString, int> groupToPhysId;
	auto ensurePhysId = [&](const QString& groupName, int dim) -> int
		{
			const QString g = groupName.trimmed();
			if (g.isEmpty())
				return 0;
			if (groupToPhysId.contains(g))
				return groupToPhysId.value(g);
			while (m_mshPickMap.physIdToName.contains(nextPhysId))
				++nextPhysId;
			const int physId = nextPhysId++;
			groupToPhysId.insert(g, physId);
			m_mshPickMap.physIdToName.insert(physId, g);
			m_mshPickMap.physIdToDim.insert(physId, dim);
			return physId;
		};

	for (auto it = elsetToElemIds.constBegin(); it != elsetToElemIds.constEnd(); ++it)
	{
		const QString& setName = it.key();
		QSet<int> allPointIds;
		QSet<qint64> allCellIds;
		int dim = 3;

		for (int elemId : it.value())
		{
			const auto cids = elemIdToCellIds.value(elemId);
			for (vtkIdType cid : cids)
			{
				if (cid < 0 || cid >= grid->GetNumberOfCells())
					continue;
				allCellIds.insert(static_cast<qint64>(cid));
				if (auto* c = grid->GetCell(cid))
					dim = c->GetCellDimension();
				vtkCell* c = grid->GetCell(cid);
				if (!c)
					continue;
				for (vtkIdType k = 0; k < c->GetNumberOfPoints(); ++k)
				{
					allPointIds.insert(static_cast<int>(c->GetPointId(k)));
				}
			}
		}
		if (allCellIds.isEmpty() && allPointIds.isEmpty())
			continue;

		const int physId = ensurePhysId(setName, dim);
		if (physId <= 0)
			continue;

		if (dim >= 3)
		{
			MeshTagSet& set = ensureDomainPhysicalTagSet(m_mshPickMap, physId);
			set.name = setName;
			set.cellIds = allCellIds.values().toVector();
			for (MeshIdType cid : set.cellIds)
				m_mshPickMap.cellIdToDomainTags[cid].push_back(set.key);
		}
		else if (dim == 2)
			setPhysicalBoundaryPoints(m_mshPickMap, physId, 2, allPointIds.values().toVector(), QStringLiteral("AbaqusInpGrid"));
		else
			setPhysicalBoundaryPoints(m_mshPickMap, physId, 1, allPointIds.values().toVector(), QStringLiteral("AbaqusInpGrid"));
	}

	for (auto it = nsetToNodeIds.constBegin(); it != nsetToNodeIds.constEnd(); ++it)
	{
		QVector<int> pids;
		pids.reserve(it.value().size());
		for (int nodeId : it.value())
		{
			auto pidIt = idMap.constFind(nodeId);
			if (pidIt == idMap.constEnd())
				continue;
			pids.push_back(static_cast<int>(pidIt.value()));
		}
		if (pids.isEmpty())
			continue;
		const int physId = ensurePhysId(it.key(), 0);
		if (physId <= 0)
			continue;
		setPhysicalBoundaryPoints(m_mshPickMap, physId, 0, pids, QStringLiteral("AbaqusInpGrid"));
	}

	m_mshPickMap.meshDim = std::max(0, gridHighestCellDimension(grid));
	normalizePhysicalTagSets(m_mshPickMap, QStringLiteral("AbaqusInpGrid"));
	return grid;
}

void MeshGridIO::ensureDefaultArrays(vtkUnstructuredGrid* grid) const
{
    if (!grid) return;

    const vtkIdType nPts = grid->GetNumberOfPoints();
    const vtkIdType nCells = grid->GetNumberOfCells();

    // 新项目不再使用旧岩土工程的 MATYPE / LAYER 分组字段。
    if (auto* cd = grid->GetCellData())
    {
        cd->RemoveArray("MATYPE");
        cd->RemoveArray("LAYER");
    }

    auto nodeId = getOrCreatePointIntArray(grid, "node_id");
    nodeId->SetNumberOfTuples(nPts);
    for (vtkIdType i = 0; i < nPts; ++i)
        nodeId->SetValue(i, static_cast<int>(i) + 1);

    auto ketype = getOrCreateCellIntArray(grid, "KETYPE");
    auto elemId = getOrCreateCellIntArray(grid, "elem_id");
    auto part = getOrCreateCellIntArray(grid, "src_part");
    auto cellDim = getOrCreateCellIntArray(grid, "CELL_DIM");
    if (auto* cd = grid->GetCellData())
    {
        cd->RemoveArray("TAIL1");
        cd->RemoveArray("TAIL2");
    }

    auto resizeAndInitIfNeeded = [nCells](vtkIntArray* arr)
    {
        if (!arr) return;
        const bool exact = (arr->GetNumberOfTuples() == nCells);
        arr->SetNumberOfTuples(nCells);
        if (!exact) arr->FillComponent(0, 0.0);
    };

    resizeAndInitIfNeeded(ketype);
    resizeAndInitIfNeeded(elemId);
    resizeAndInitIfNeeded(part);
    resizeAndInitIfNeeded(cellDim);

    for (vtkIdType cid = 0; cid < nCells; ++cid)
    {
        if (elemId->GetValue(cid) == 0)
            elemId->SetValue(cid, static_cast<int>(cid) + 1);

        int k = 0, expN = 0;
        vtkCell* c = grid->GetCell(cid);
        if (c && mapVtkCellToKetypeExt(c->GetCellType(), static_cast<int>(c->GetNumberOfPoints()), k, expN))
            ketype->SetValue(cid, k);
        else
            ketype->SetValue(cid, 0);
        cellDim->SetValue(cid, c ? c->GetCellDimension() : 0);
    }

    grid->GetPointData()->Modified();
    grid->GetCellData()->Modified();
    grid->Modified();
}
