#pragma once
#include <QJsonObject>
#include <QString>
#include <cmath>

namespace GmshSizing {
inline constexpr int balancedCurvatureElements = 12;
inline constexpr int fineCurvatureElements = 24;
inline bool validSurfaceAlgorithm(int algorithm) {
    return algorithm == 1 || algorithm == 2 || algorithm == 5 || algorithm == 6;
}
inline int extensionFromProject(const QJsonObject& settings) {
    const auto value=settings.value("extend_from_boundary");
    return value.isBool() ? (value.toBool()?1:0) : value.toInt(1);
}
inline bool automaticFromProject(const QJsonObject& settings, const QJsonObject& global) {
    return settings.contains("automatic_min_size")
        ? settings.value("automatic_min_size").toBool()
        : global.value("min_size").toDouble(0.5) == 0;
}
inline bool resolveMinimum(bool automatic, double manual, double maximum, double factor,
                           int curvature, double& minimum, QString& error) {
    if (!std::isfinite(maximum) || maximum <= 0 || !std::isfinite(factor) || factor <= 0
        || !std::isfinite(maximum * factor)) {
        error = QStringLiteral("目标网格尺寸和尺寸倍率必须是有限的正数。"); return false;
    }
    if (!automatic && (!std::isfinite(manual) || manual < 0 || manual > maximum)) {
        error = QStringLiteral("手动最小尺寸必须在 0 与尺寸上限之间。"); return false;
    }
    if (curvature < 0 || (curvature > 0 && curvature < 3) || curvature > 1000) {
        error = QStringLiteral("曲率圆周分段数必须为 3～1000；关闭曲率自适应时使用 0。"); return false;
    }
    minimum = automatic ? 0 : manual;
    error.clear(); return true;
}
}
