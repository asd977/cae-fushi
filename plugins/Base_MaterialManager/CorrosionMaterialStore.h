#pragma once

#include <corrosion/CorrosionTypes.h>
#include <QJsonObject>
#include <QMap>
#include <QPair>
#include <QString>
#include <QVector>

namespace Corrosion
{

class CorrosionMaterialStore
{
public:
    static QString resourceBaseDir();

    CorrosionMaterialStore();

    void loadCatalog();
    void resetProjectToDefaults();

    const QVector<MetalMaterialData>& catalogMetals() const { return m_catalogMetals; }
    bool ensureCatalogMetalLoaded(const QString& id, MetalMaterialData& out);

    const QVector<ElectrolyteMaterialData>& catalogElectrolytes() const { return m_catalogElectrolytes; }

    QVector<MetalMaterialData>& projectMetals() { return m_projectMetals; }
    const QVector<MetalMaterialData>& projectMetals() const { return m_projectMetals; }

    QVector<ElectrolyteMaterialData>& projectElectrolytes() { return m_projectElectrolytes; }
    const QVector<ElectrolyteMaterialData>& projectElectrolytes() const { return m_projectElectrolytes; }

    QVector<ThinFilmMaterialData>& projectThinFilms() { return m_projectThinFilms; }
    const QVector<ThinFilmMaterialData>& projectThinFilms() const { return m_projectThinFilms; }

    bool findMetal(const QString& id, MetalMaterialData& out) const;
    bool findElectrolyte(const QString& id, ElectrolyteMaterialData& out) const;
    bool findThinFilm(const QString& id, ThinFilmMaterialData& out) const;

    void upsertProjectMetal(const MetalMaterialData& metal);
    void upsertProjectElectrolyte(const ElectrolyteMaterialData& elec);
    void upsertProjectThinFilm(const ThinFilmMaterialData& film);

    bool removeProjectMaterial(const QString& id);

    void assignDomainsToMaterial(const QString& materialId, const QVector<int>& domainIds);
    QMap<int, QPair<QString, QString>> domainMaterialOwnership() const;
    bool findAssignedMetalForDomain(int domainPhysId, MetalMaterialData& out) const;
    bool findAssignedElectrolyteForDomain(int domainPhysId, ElectrolyteMaterialData& out) const;

    QJsonObject toJson() const;
    bool fromJson(const QJsonObject& root);

    bool saveToProjectDir(const QString& projectDir, QString* errMsg = nullptr) const;
    bool loadFromProjectDir(const QString& projectDir, QString* errMsg = nullptr);

private:
    QVector<MetalMaterialData> m_catalogMetals;
    QVector<ElectrolyteMaterialData> m_catalogElectrolytes;
    QVector<MetalMaterialData> m_projectMetals;
    QVector<ElectrolyteMaterialData> m_projectElectrolytes;
    QVector<ThinFilmMaterialData> m_projectThinFilms;
};

} // namespace Corrosion
