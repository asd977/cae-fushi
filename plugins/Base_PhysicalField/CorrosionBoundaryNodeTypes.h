#pragma once

#include <corrosion/CorrosionTypes.h>
#include <QColor>
#include <QString>
#include <QVector>
#include <algorithm>
#include <cmath>

namespace Corrosion
{

struct BoundaryNodeData
{
    QString id;
    QString name;
    BoundaryType type = BoundaryType::Insulation;
    QVector<int> physIds;
    BoundaryCondition params;
};

inline QString boundaryTypeLabel(BoundaryType type)
{
    switch (type)
    {
    case BoundaryType::ElectrodeSurface: return QStringLiteral("电极表面");
    case BoundaryType::FixedPotential:   return QStringLiteral("电极电位");
    case BoundaryType::Ground:           return QStringLiteral("接地");
    case BoundaryType::ImpressedCurrent: return QStringLiteral("阴保电流");
    case BoundaryType::Insulation:       return QStringLiteral("绝缘");
    }
    return QStringLiteral("绝缘");
}

inline QString boundaryKindKey(BoundaryType type)
{
    switch (type)
    {
    case BoundaryType::ElectrodeSurface: return QStringLiteral("CorrosionBcElectrode");
    case BoundaryType::Ground:           return QStringLiteral("CorrosionBcGround");
    case BoundaryType::FixedPotential:   return QStringLiteral("CorrosionBcPotential");
    case BoundaryType::ImpressedCurrent: return QStringLiteral("CorrosionBcImpressedCurrent");
    case BoundaryType::Insulation:       return QStringLiteral("CorrosionBcInsulation");
    }
    return QStringLiteral("CorrosionBcInsulation");
}

inline QColor boundaryTypeBadgeColor(BoundaryType type)
{
    switch (type)
    {
    case BoundaryType::ElectrodeSurface: return QColor(QStringLiteral("#215b95"));
    case BoundaryType::Ground:           return QColor(QStringLiteral("#0d7a73"));
    case BoundaryType::FixedPotential:   return QColor(QStringLiteral("#6a42a8"));
    case BoundaryType::ImpressedCurrent: return QColor(QStringLiteral("#b86b00"));
    case BoundaryType::Insulation:       return QColor(QStringLiteral("#526675"));
    }
    return QColor(QStringLiteral("#526675"));
}

inline QString boundaryParamSummary(const BoundaryNodeData& node)
{
    switch (node.type)
    {
    case BoundaryType::ElectrodeSurface:
    {
        QString modelStr;
        if (node.params.kineticModel == ElectrodeKineticModel::Tafel)
            modelStr = QStringLiteral("Tafel (Eeq=%1V)").arg(node.params.eeqV, 0, 'f', 3);
        else if (node.params.kineticModel == ElectrodeKineticModel::ButlerVolmer)
            modelStr = QStringLiteral("Butler-Volmer (Eeq=%1V)").arg(node.params.eeqV, 0, 'f', 3);
        else if (node.params.kineticModel == ElectrodeKineticModel::PolarizationCurve)
            modelStr = QStringLiteral("极化曲线 (%1点)").arg(node.params.curvePointsV_AM2.size());
        else
            modelStr = QStringLiteral("一次固定电位 (%1V)").arg(node.params.phiMetalV, 0, 'f', 3);
        return modelStr;
    }
    case BoundaryType::Ground:
        return QStringLiteral("固定电位 φ = 0 V");
    case BoundaryType::FixedPotential:
        return QStringLiteral("φ = %1 V (%2)").arg(node.params.fixedPotentialV, 0, 'f', 3).arg(node.params.potentialReference);
    case BoundaryType::ImpressedCurrent:
        return node.params.impressedCurrentIsTotal
            ? QStringLiteral("I_total = %1 A").arg(node.params.impressedTotalCurrentA, 0, 'g', 4)
            : QStringLiteral("j = %1 A/m²").arg(node.params.impressedCurrentDensityAM2, 0, 'g', 4);
    case BoundaryType::Insulation:
        return QStringLiteral("零通量自然绝缘 (J·n = 0)");
    }
    return {};
}

inline void hydrateBoundaryFromMetal(BoundaryCondition& bc, const MetalMaterialData& metal)
{
    bc.materialId = metal.id;

    const bool hasFit = metal.analysisResult.valid;
    const double eeq = hasFit ? metal.analysisResult.ecorrV : metal.eeqV;
    const double i0ACm2 = hasFit ? metal.analysisResult.icorrACm2 : metal.i0ACm2;
    const double betaA = hasFit ? std::max(1e-3, std::abs(metal.analysisResult.betaAMvDec) * 1e-3) : metal.betaAVDec;
    const double betaC = hasFit ? std::max(1e-3, std::abs(metal.analysisResult.betaCMvDec) * 1e-3) : metal.betaCVDec;

    bc.eeqV = eeq;
    bc.useAnodicTafel = true;
    bc.i0AAM2 = i0ACm2 * 10000.0;
    bc.betaAVDec = betaA;
    bc.useCathodicTafel = true;
    bc.i0CAM2 = i0ACm2 * 10000.0;
    bc.betaCVDec = betaC;

    bc.i0BvAM2 = i0ACm2 * 10000.0;
    bc.alphaA = metal.alphaA;
    bc.alphaC = metal.alphaC;

    bc.molarMassGMol = metal.molarMassGMol;
    bc.densityGCm3 = metal.densityGCm3;
    bc.electrons = metal.electrons;

    bc.curvePointsV_AM2.clear();
    const auto& src = metal.analysisResult.processedCurve.isEmpty()
        ? metal.rawPoints
        : metal.analysisResult.processedCurve;
    bc.curvePointsV_AM2.reserve(src.size());
    for (const auto& pt : src)
        bc.curvePointsV_AM2.push_back({pt.potentialV, pt.currentDensityACm2 * 10000.0});
    std::sort(bc.curvePointsV_AM2.begin(), bc.curvePointsV_AM2.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    bc.kineticModel = metal.kineticMode;
    if (bc.kineticModel == ElectrodeKineticModel::PolarizationCurve && bc.curvePointsV_AM2.size() < 2)
        bc.kineticModel = ElectrodeKineticModel::Tafel;
}

} // namespace Corrosion
