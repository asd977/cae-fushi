#include "CorrosionMaterialStore.h"
#include "PolarizationAnalyzer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <cmath>

namespace Corrosion
{
namespace
{
QJsonObject metalToJson(const MetalMaterialData& m)
{
    QJsonObject obj;
    obj[QStringLiteral("id")] = m.id;
    obj[QStringLiteral("name")] = m.name;
    obj[QStringLiteral("category")] = m.category;
    obj[QStringLiteral("custom")] = m.custom;
    obj[QStringLiteral("source")] = m.source;
    obj[QStringLiteral("conductivitySm")] = m.conductivitySm;
    obj[QStringLiteral("densityGCm3")] = m.densityGCm3;
    obj[QStringLiteral("molarMassGMol")] = m.molarMassGMol;
    obj[QStringLiteral("electrons")] = m.electrons;
    obj[QStringLiteral("kineticMode")] = static_cast<int>(m.kineticMode);
    obj[QStringLiteral("eeqV")] = m.eeqV;
    obj[QStringLiteral("i0ACm2")] = m.i0ACm2;
    obj[QStringLiteral("betaAVDec")] = m.betaAVDec;
    obj[QStringLiteral("betaCVDec")] = m.betaCVDec;
    obj[QStringLiteral("alphaA")] = m.alphaA;
    obj[QStringLiteral("alphaC")] = m.alphaC;
    obj[QStringLiteral("curveFile")] = m.curveFile;

    QJsonObject ap;
    ap[QStringLiteral("cathodicStartOffsetV")] = m.analysisParams.cathodicStartOffsetV;
    ap[QStringLiteral("cathodicRangeV")] = m.analysisParams.cathodicRangeV;
    ap[QStringLiteral("anodicStartOffsetV")] = m.analysisParams.anodicStartOffsetV;
    ap[QStringLiteral("anodicRangeV")] = m.analysisParams.anodicRangeV;
    ap[QStringLiteral("maxPoints")] = m.analysisParams.maxPoints;
    ap[QStringLiteral("electrodeAreaCm2")] = m.analysisParams.electrodeAreaCm2;
    ap[QStringLiteral("defaultOrder")] = m.analysisParams.defaultOrder;
    obj[QStringLiteral("analysisParams")] = ap;

    QJsonArray pts;
    for (const auto& p : m.rawPoints)
        pts.append(QJsonArray{p.potentialV, p.currentDensityACm2});
    obj[QStringLiteral("rawPoints")] = pts;

    if (m.analysisResult.valid)
    {
        QJsonObject ar;
        ar[QStringLiteral("ecorrV")] = m.analysisResult.ecorrV;
        ar[QStringLiteral("icorrACm2")] = m.analysisResult.icorrACm2;
        ar[QStringLiteral("betaAMvDec")] = m.analysisResult.betaAMvDec;
        ar[QStringLiteral("betaCMvDec")] = m.analysisResult.betaCMvDec;
        ar[QStringLiteral("rpOhmCm2")] = m.analysisResult.rpOhmCm2;
        ar[QStringLiteral("anodicR2")] = m.analysisResult.anodicR2;
        ar[QStringLiteral("cathodicR2")] = m.analysisResult.cathodicR2;
        ar[QStringLiteral("corrosionRateMmYear")] = m.analysisResult.corrosionRateMmYear;
        obj[QStringLiteral("analysisSummary")] = ar;
    }

    QJsonArray domArr;
    for (int d : m.assignedDomainIds)
        domArr.append(d);
    obj[QStringLiteral("assignedDomainIds")] = domArr;
    return obj;
}

MetalMaterialData metalFromJson(const QJsonObject& obj)
{
    MetalMaterialData m;
    m.id = obj[QStringLiteral("id")].toString();
    m.name = obj[QStringLiteral("name")].toString();
    m.category = obj[QStringLiteral("category")].toString(QStringLiteral("自定义材料"));
    m.custom = obj[QStringLiteral("custom")].toBool(true);
    m.source = obj[QStringLiteral("source")].toString();
    m.conductivitySm = obj[QStringLiteral("conductivitySm")].toDouble(1.0e7);
    m.densityGCm3 = obj[QStringLiteral("densityGCm3")].toDouble(7.85);
    m.molarMassGMol = obj[QStringLiteral("molarMassGMol")].toDouble(55.9);
    m.electrons = obj[QStringLiteral("electrons")].toDouble(2.0);
    m.kineticMode = static_cast<ElectrodeKineticModel>(obj[QStringLiteral("kineticMode")].toInt(1));
    m.eeqV = obj[QStringLiteral("eeqV")].toDouble(-0.6);
    m.i0ACm2 = obj[QStringLiteral("i0ACm2")].toDouble(1e-5);
    m.betaAVDec = obj[QStringLiteral("betaAVDec")].toDouble(0.06);
    m.betaCVDec = obj[QStringLiteral("betaCVDec")].toDouble(0.12);
    m.alphaA = obj[QStringLiteral("alphaA")].toDouble(0.5);
    m.alphaC = obj[QStringLiteral("alphaC")].toDouble(0.5);
    m.curveFile = obj[QStringLiteral("curveFile")].toString();

    const QJsonObject ap = obj[QStringLiteral("analysisParams")].toObject();
    if (!ap.isEmpty())
    {
        m.analysisParams.cathodicStartOffsetV = ap[QStringLiteral("cathodicStartOffsetV")].toDouble(0.03);
        m.analysisParams.cathodicRangeV = ap[QStringLiteral("cathodicRangeV")].toDouble(0.05);
        m.analysisParams.anodicStartOffsetV = ap[QStringLiteral("anodicStartOffsetV")].toDouble(0.03);
        m.analysisParams.anodicRangeV = ap[QStringLiteral("anodicRangeV")].toDouble(0.05);
        m.analysisParams.maxPoints = ap[QStringLiteral("maxPoints")].toInt(450);
        m.analysisParams.electrodeAreaCm2 = ap[QStringLiteral("electrodeAreaCm2")].toDouble(1.0);
        m.analysisParams.defaultOrder = ap[QStringLiteral("defaultOrder")].toString(QStringLiteral("potential-current"));
    }

    const QJsonArray pts = obj[QStringLiteral("rawPoints")].toArray();
    m.rawPoints.reserve(pts.size());
    for (const auto& v : pts)
    {
        const QJsonArray row = v.toArray();
        if (row.size() >= 2)
            m.rawPoints.push_back({row[0].toDouble(), row[1].toDouble()});
    }
    if (m.rawPoints.size() >= 12)
    {
        m.analysisResult = PolarizationAnalyzer::analyzeLinear(
            m.rawPoints, m.analysisParams, m.molarMassGMol, m.densityGCm3, m.electrons);
    }
    for (const auto& dv : obj[QStringLiteral("assignedDomainIds")].toArray())
        m.assignedDomainIds.push_back(dv.toInt());
    return m;
}

QJsonObject electrolyteToJson(const ElectrolyteMaterialData& e)
{
    QJsonObject obj;
    obj[QStringLiteral("id")] = e.id;
    obj[QStringLiteral("name")] = e.name;
    obj[QStringLiteral("custom")] = e.custom;
    obj[QStringLiteral("densityKgM3")] = e.densityKgM3;
    obj[QStringLiteral("conductivitySm")] = e.conductivitySm;
    obj[QStringLiteral("salinityPpt")] = e.salinityPpt;
    obj[QStringLiteral("ph")] = e.ph;
    obj[QStringLiteral("dissolvedOxygenMgL")] = e.dissolvedOxygenMgL;
    obj[QStringLiteral("temperatureC")] = e.temperatureC;
    QJsonArray domArr;
    for (int d : e.assignedDomainIds)
        domArr.append(d);
    obj[QStringLiteral("assignedDomainIds")] = domArr;
    return obj;
}

ElectrolyteMaterialData electrolyteFromJson(const QJsonObject& obj)
{
    ElectrolyteMaterialData e;
    e.id = obj[QStringLiteral("id")].toString();
    e.name = obj[QStringLiteral("name")].toString();
    e.custom = obj[QStringLiteral("custom")].toBool(true);
    e.densityKgM3 = obj[QStringLiteral("densityKgM3")].toDouble(1025.0);
    e.conductivitySm = obj[QStringLiteral("conductivitySm")].toDouble(5.0);
    e.salinityPpt = obj[QStringLiteral("salinityPpt")].toDouble(35.0);
    e.ph = obj[QStringLiteral("ph")].toDouble(7.2);
    e.dissolvedOxygenMgL = obj[QStringLiteral("dissolvedOxygenMgL")].toDouble(6.0);
    e.temperatureC = obj[QStringLiteral("temperatureC")].toDouble(25.0);
    for (const auto& dv : obj[QStringLiteral("assignedDomainIds")].toArray())
        e.assignedDomainIds.push_back(dv.toInt());
    return e;
}

QJsonObject thinFilmToJson(const ThinFilmMaterialData& f)
{
    QJsonObject obj;
    obj[QStringLiteral("id")] = f.id;
    obj[QStringLiteral("name")] = f.name;
    obj[QStringLiteral("regionName")] = f.regionName;
    obj[QStringLiteral("naclMolL")] = f.naclMolL;
    obj[QStringLiteral("dryHours")] = f.dryHours;
    obj[QStringLiteral("dampHours")] = f.dampHours;
    obj[QStringLiteral("wetHours")] = f.wetHours;
    obj[QStringLiteral("meanConductivitySm")] = f.meanConductivitySm;
    obj[QStringLiteral("meanFilmThicknessM")] = f.meanFilmThicknessM;
    QJsonArray pts;
    for (const auto& p : f.points)
    {
        pts.append(QJsonArray{
            p.timeHours, p.temperatureC, p.relativeHumidity, p.ph, p.pressureKpa, p.saltDeposition,
            p.filmThicknessM, p.conductivitySm, p.o2DiffusivityM2S, p.hLimitingCurrentAM2, p.o2LimitingCurrentAM2,
            static_cast<int>(p.regime)
        });
    }
    obj[QStringLiteral("points")] = pts;
    QJsonArray domArr;
    for (int d : f.assignedDomainIds)
        domArr.append(d);
    obj[QStringLiteral("assignedDomainIds")] = domArr;
    return obj;
}

ThinFilmMaterialData thinFilmFromJson(const QJsonObject& obj)
{
    ThinFilmMaterialData f;
    f.id = obj[QStringLiteral("id")].toString();
    f.name = obj[QStringLiteral("name")].toString();
    f.regionName = obj[QStringLiteral("regionName")].toString();
    f.naclMolL = obj[QStringLiteral("naclMolL")].toDouble(0.1);
    f.dryHours = obj[QStringLiteral("dryHours")].toInt();
    f.dampHours = obj[QStringLiteral("dampHours")].toInt();
    f.wetHours = obj[QStringLiteral("wetHours")].toInt();
    f.meanConductivitySm = obj[QStringLiteral("meanConductivitySm")].toDouble();
    f.meanFilmThicknessM = obj[QStringLiteral("meanFilmThicknessM")].toDouble();
    const QJsonArray pts = obj[QStringLiteral("points")].toArray();
    f.points.reserve(pts.size());
    for (const auto& v : pts)
    {
        const QJsonArray row = v.toArray();
        if (row.size() < 12)
            continue;
        ThinFilmPoint p;
        p.timeHours = row[0].toDouble();
        p.temperatureC = row[1].toDouble();
        p.relativeHumidity = row[2].toDouble();
        p.ph = row[3].toDouble();
        p.pressureKpa = row[4].toDouble();
        p.saltDeposition = row[5].toDouble();
        p.filmThicknessM = row[6].toDouble();
        p.conductivitySm = row[7].toDouble();
        p.o2DiffusivityM2S = row[8].toDouble();
        p.hLimitingCurrentAM2 = row[9].toDouble();
        p.o2LimitingCurrentAM2 = row[10].toDouble();
        p.regime = static_cast<AtmosphericRegime>(row[11].toInt());
        f.points.push_back(p);
    }
    for (const auto& dv : obj[QStringLiteral("assignedDomainIds")].toArray())
        f.assignedDomainIds.push_back(dv.toInt());
    return f;
}
} // namespace

QString CorrosionMaterialStore::resourceBaseDir()
{
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(exeDir).filePath(QStringLiteral("corrosion-resources")),
        QDir(exeDir).filePath(QStringLiteral("../corrosion-resources")),
        QDir(exeDir).filePath(QStringLiteral("../../resources/corrosion")),
        QDir(exeDir).filePath(QStringLiteral("../../../resources/corrosion")),
    };
    for (const QString& c : candidates)
    {
        if (QFileInfo::exists(QDir(c).filePath(QStringLiteral("materials.json"))))
            return QDir::cleanPath(c);
    }
    return QDir::cleanPath(candidates.first());
}

CorrosionMaterialStore::CorrosionMaterialStore()
{
    loadCatalog();
}

void CorrosionMaterialStore::loadCatalog()
{
    m_catalogMetals.clear();
    m_catalogElectrolytes.clear();

    const QString base = resourceBaseDir();
    QFile file(QDir(base).filePath(QStringLiteral("materials.json")));
    if (file.open(QIODevice::ReadOnly))
    {
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isArray())
        {
            for (const QJsonValue& val : doc.array())
            {
                const QJsonObject obj = val.toObject();
                MetalMaterialData m;
                m.id = obj[QStringLiteral("id")].toString();
                m.name = obj[QStringLiteral("name")].toString();
                m.category = obj[QStringLiteral("category")].toString();
                m.custom = false;
                m.source = obj[QStringLiteral("source")].toString();
                m.densityGCm3 = obj[QStringLiteral("density")].toDouble(7.85);
                m.molarMassGMol = obj[QStringLiteral("molar")].toDouble(55.9);
                m.electrons = obj[QStringLiteral("electrons")].toDouble(2.0);
                m.curveFile = obj[QStringLiteral("file")].toString();
                m.kineticMode = ElectrodeKineticModel::PolarizationCurve;
                m.analysisParams.defaultOrder = QStringLiteral("current-potential");
                m_catalogMetals.push_back(std::move(m));
            }
        }
    }

    m_catalogElectrolytes = {
        {QStringLiteral("elec-seawater"), QStringLiteral("3.5% NaCl 标准海水"), false, 1025.0, 5.0, 35.0, 8.1, 6.5, 25.0},
        {QStringLiteral("elec-brackish"), QStringLiteral("河口半咸水"), false, 1012.0, 2.0, 15.0, 7.5, 7.0, 25.0},
        {QStringLiteral("elec-freshwater"), QStringLiteral("工业淡水/冷却水"), false, 998.0, 0.05, 0.5, 7.0, 8.0, 25.0},
        {QStringLiteral("elec-saltfog"), QStringLiteral("高盐雾大气液膜"), false, 1040.0, 10.0, 50.0, 6.8, 7.5, 25.0},
    };
}

bool CorrosionMaterialStore::ensureCatalogMetalLoaded(const QString& id, MetalMaterialData& out)
{
    for (auto& m : m_catalogMetals)
    {
        if (m.id != id)
            continue;
        if (m.rawPoints.isEmpty() && !m.curveFile.isEmpty())
        {
            const QString curvePath = QDir(resourceBaseDir())
                .filePath(QStringLiteral("polarization_curves/") + m.curveFile);
            QString err;
            const auto curves = PolarizationAnalyzer::loadCurvesFromFile(
                curvePath, QStringLiteral("current-potential"), 1.0, &err);
            if (!curves.isEmpty())
            {
                m.rawPoints = curves.first().points;
                m.analysisResult = PolarizationAnalyzer::analyzeLinear(
                    m.rawPoints, m.analysisParams, m.molarMassGMol, m.densityGCm3, m.electrons);
                if (m.analysisResult.valid)
                {
                    m.eeqV = m.analysisResult.ecorrV;
                    m.i0ACm2 = m.analysisResult.icorrACm2;
                    m.betaAVDec = std::max(1e-3, std::abs(m.analysisResult.betaAMvDec) * 1e-3);
                    m.betaCVDec = std::max(1e-3, std::abs(m.analysisResult.betaCMvDec) * 1e-3);
                }
            }
        }
        out = m;
        return true;
    }
    return false;
}

void CorrosionMaterialStore::resetProjectToDefaults()
{
    m_projectMetals.clear();
    m_projectElectrolytes.clear();
    m_projectThinFilms.clear();

    if (!m_catalogElectrolytes.isEmpty())
        m_projectElectrolytes.push_back(m_catalogElectrolytes.first());
}

bool CorrosionMaterialStore::findMetal(const QString& id, MetalMaterialData& out) const
{
    for (const auto& m : m_projectMetals)
    {
        if (m.id == id)
        {
            out = m;
            return true;
        }
    }
    return false;
}

bool CorrosionMaterialStore::findElectrolyte(const QString& id, ElectrolyteMaterialData& out) const
{
    for (const auto& e : m_projectElectrolytes)
    {
        if (e.id == id)
        {
            out = e;
            return true;
        }
    }
    for (const auto& e : m_catalogElectrolytes)
    {
        if (e.id == id)
        {
            out = e;
            return true;
        }
    }
    return false;
}

bool CorrosionMaterialStore::findThinFilm(const QString& id, ThinFilmMaterialData& out) const
{
    for (const auto& f : m_projectThinFilms)
    {
        if (f.id == id)
        {
            out = f;
            return true;
        }
    }
    return false;
}

void CorrosionMaterialStore::upsertProjectMetal(const MetalMaterialData& metal)
{
    for (auto& existing : m_projectMetals)
    {
        if (existing.id == metal.id)
        {
            existing = metal;
            return;
        }
    }
    m_projectMetals.push_back(metal);
}

void CorrosionMaterialStore::upsertProjectElectrolyte(const ElectrolyteMaterialData& elec)
{
    for (auto& existing : m_projectElectrolytes)
    {
        if (existing.id == elec.id)
        {
            existing = elec;
            return;
        }
    }
    m_projectElectrolytes.push_back(elec);
}

void CorrosionMaterialStore::upsertProjectThinFilm(const ThinFilmMaterialData& film)
{
    for (auto& existing : m_projectThinFilms)
    {
        if (existing.id == film.id)
        {
            existing = film;
            return;
        }
    }
    m_projectThinFilms.push_back(film);
}

bool CorrosionMaterialStore::removeProjectMaterial(const QString& id)
{
    for (int i = 0; i < m_projectMetals.size(); ++i)
    {
        if (m_projectMetals[i].id == id)
        {
            m_projectMetals.removeAt(i);
            return true;
        }
    }
    for (int i = 0; i < m_projectElectrolytes.size(); ++i)
    {
        if (m_projectElectrolytes[i].id == id)
        {
            m_projectElectrolytes.removeAt(i);
            return true;
        }
    }
    for (int i = 0; i < m_projectThinFilms.size(); ++i)
    {
        if (m_projectThinFilms[i].id == id)
        {
            m_projectThinFilms.removeAt(i);
            return true;
        }
    }
    return false;
}

void CorrosionMaterialStore::assignDomainsToMaterial(const QString& materialId, const QVector<int>& domainIds)
{
    QSet<int> claimed;
    for (int d : domainIds)
    {
        if (d > 0)
            claimed.insert(d);
    }

    auto stripOthers = [&](auto& vec) {
        for (auto& item : vec)
        {
            if (item.id == materialId)
            {
                item.assignedDomainIds = domainIds;
                continue;
            }
            if (claimed.isEmpty())
                continue;
            QVector<int> kept;
            for (int d : item.assignedDomainIds)
            {
                if (!claimed.contains(d))
                    kept.push_back(d);
            }
            item.assignedDomainIds = kept;
        }
    };

    stripOthers(m_projectMetals);
    stripOthers(m_projectElectrolytes);
    stripOthers(m_projectThinFilms);
}

QMap<int, QPair<QString, QString>> CorrosionMaterialStore::domainMaterialOwnership() const
{
    QMap<int, QPair<QString, QString>> map;
    for (const auto& m : m_projectMetals)
        for (int d : m.assignedDomainIds)
            map[d] = {m.id, m.name};
    for (const auto& e : m_projectElectrolytes)
        for (int d : e.assignedDomainIds)
            map[d] = {e.id, e.name};
    for (const auto& f : m_projectThinFilms)
        for (int d : f.assignedDomainIds)
            map[d] = {f.id, f.name};
    return map;
}

bool CorrosionMaterialStore::findAssignedMetalForDomain(int domainPhysId, MetalMaterialData& out) const
{
    for (const auto& m : m_projectMetals)
    {
        if (m.assignedDomainIds.contains(domainPhysId))
        {
            out = m;
            return true;
        }
    }
    return false;
}

bool CorrosionMaterialStore::findAssignedElectrolyteForDomain(int domainPhysId, ElectrolyteMaterialData& out) const
{
    for (const auto& e : m_projectElectrolytes)
    {
        if (e.assignedDomainIds.contains(domainPhysId))
        {
            out = e;
            return true;
        }
    }
    return false;
}

QJsonObject CorrosionMaterialStore::toJson() const
{
    QJsonObject root;
    root[QStringLiteral("schema")] = 1;
    QJsonArray metals, elecs, films;
    for (const auto& m : m_projectMetals)
        metals.append(metalToJson(m));
    for (const auto& e : m_projectElectrolytes)
        elecs.append(electrolyteToJson(e));
    for (const auto& f : m_projectThinFilms)
        films.append(thinFilmToJson(f));
    root[QStringLiteral("metals")] = metals;
    root[QStringLiteral("electrolytes")] = elecs;
    root[QStringLiteral("thinFilms")] = films;
    return root;
}

bool CorrosionMaterialStore::fromJson(const QJsonObject& root)
{
    m_projectMetals.clear();
    m_projectElectrolytes.clear();
    m_projectThinFilms.clear();
    for (const auto& v : root[QStringLiteral("metals")].toArray())
        m_projectMetals.push_back(metalFromJson(v.toObject()));
    for (const auto& v : root[QStringLiteral("electrolytes")].toArray())
        m_projectElectrolytes.push_back(electrolyteFromJson(v.toObject()));
    for (const auto& v : root[QStringLiteral("thinFilms")].toArray())
        m_projectThinFilms.push_back(thinFilmFromJson(v.toObject()));
    return true;
}

bool CorrosionMaterialStore::saveToProjectDir(const QString& projectDir, QString* errMsg) const
{
    if (projectDir.isEmpty())
    {
        if (errMsg) *errMsg = QStringLiteral("工程目录为空");
        return false;
    }
    const QString path = QDir(projectDir).filePath(QStringLiteral("material.json"));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
    {
        if (errMsg) *errMsg = QStringLiteral("无法写入材料文件：%1").arg(path);
        return false;
    }
    const QByteArray bytes = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    if (file.write(bytes) != bytes.size())
    {
        file.cancelWriting();
        if (errMsg) *errMsg = QStringLiteral("写入材料文件失败");
        return false;
    }
    return file.commit();
}

bool CorrosionMaterialStore::loadFromProjectDir(const QString& projectDir, QString* errMsg)
{
    const QString path = QDir(projectDir).filePath(QStringLiteral("material.json"));
    QFile file(path);
    if (!file.exists())
    {
        resetProjectToDefaults();
        return true;
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        if (errMsg) *errMsg = QStringLiteral("无法读取材料文件：%1").arg(path);
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
    {
        if (errMsg) *errMsg = QStringLiteral("材料 JSON 格式无效");
        return false;
    }
    return fromJson(doc.object());
}

} // namespace Corrosion
