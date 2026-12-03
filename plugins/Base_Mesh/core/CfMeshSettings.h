#pragma once

#include <QJsonObject>
#include <QString>

#include <algorithm>
#include <cmath>

struct CfMeshSettings
{
    bool enforceGeometry = true;
    bool refineCorners = true;
    double cornerSizeRatio = 0.125;
    double cornerRadiusFactor = 1.0;
    double featureAngle = 30.0;

    static QString variablesKey() { return QStringLiteral("mesh.cfmesh.settings"); }

    QJsonObject toJson() const
    {
        return {{QStringLiteral("enforce_geometry"), enforceGeometry},
                {QStringLiteral("refine_corners"), refineCorners},
                {QStringLiteral("corner_size_ratio"), cornerSizeRatio},
                {QStringLiteral("corner_radius_factor"), cornerRadiusFactor},
                {QStringLiteral("feature_angle"), featureAngle}};
    }

    static CfMeshSettings fromJson(const QJsonObject& json)
    {
        CfMeshSettings result;
        result.enforceGeometry = json.value(QStringLiteral("enforce_geometry")).toBool(true);
        result.refineCorners = json.value(QStringLiteral("refine_corners")).toBool(true);
        const auto readNumber = [&json](const QString& key, double fallback, double low, double high)
        {
            const double value = json.value(key).toDouble(fallback);
            return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
        };
        result.cornerSizeRatio = readNumber(QStringLiteral("corner_size_ratio"), 0.125, 0.01, 1.0);
        result.cornerRadiusFactor = readNumber(QStringLiteral("corner_radius_factor"), 1.0, 0.25, 10.0);
        result.featureAngle = readNumber(QStringLiteral("feature_angle"), 30.0, 1.0, 179.0);
        return result;
    }

    bool isValid() const
    {
        return std::isfinite(cornerSizeRatio) && cornerSizeRatio >= 0.01 && cornerSizeRatio <= 1.0 &&
               std::isfinite(cornerRadiusFactor) && cornerRadiusFactor >= 0.25 && cornerRadiusFactor <= 10.0 &&
               std::isfinite(featureAngle) && featureAngle >= 1.0 && featureAngle <= 179.0;
    }
};
