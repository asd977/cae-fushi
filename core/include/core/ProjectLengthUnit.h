#pragma once

#include <PublicVariables.h>
#include <QString>

// Project-wide interpretation of the existing OCC/VTK coordinate numbers.
// Changing the declaration never modifies BREP/VTK coordinates or mesh sizes.
// The project manifest is the source of truth; old mesh.json is read only for migration.
namespace ProjectLengthUnit {
inline QString key() { return QStringLiteral("project.cad.lengthUnit"); } // legacy persistence key
inline QString systemVersionKey() { return QStringLiteral("project.lengthSystemVersion"); }
inline bool usesMetreNativeGeometry() {
    return PublicVariables::instance().get(systemVersionKey()).toInt() >= 1;
}
inline QString normalize(QString unit) {
    unit = unit.trimmed().toLower();
    if (unit == QStringLiteral("mm") || unit == QStringLiteral("cm") ||
        unit == QStringLiteral("m") || unit == QStringLiteral("um")) return unit;
    return QStringLiteral("unknown");
}
inline bool isSupported(const QString& value) {
    return normalize(value) == value && !value.isEmpty();
}
inline QString current() {
    return normalize(PublicVariables::instance().get(key()).toString());
}
inline bool confirmed() { return current() != QStringLiteral("unknown"); }
inline QString symbol() {
    const auto unit = current();
    return unit == QStringLiteral("um") ? QStringLiteral("µm")
         : unit == QStringLiteral("unknown") ? QStringLiteral("未指定") : unit;
}
inline QString squaredSymbol() { return symbol() + QStringLiteral("²"); }
inline QString interpretation() {
    return confirmed()
        ? QStringLiteral("长度单位：%1").arg(symbol())
        : QStringLiteral("旧工程长度单位未指定");
}
inline double metresPerCoordinate() {
    const auto unit = current();
    if (unit == QStringLiteral("mm")) return 0.001;
    if (unit == QStringLiteral("cm")) return 0.01;
    if (unit == QStringLiteral("um")) return 0.000001;
    if (unit == QStringLiteral("m")) return 1.0;
    return 0.0;
}
inline QString format(double value, int precision = 8) {
    return QStringLiteral("%1 %2").arg(value, 0, 'g', precision).arg(symbol());
}
inline QString help() {
    return QStringLiteral("新工程统一使用米（m）：几何、网格尺寸、边界层厚度和求解坐标一致。"
       "STEP/IGES 导入时转换为米；DXF 按文件单位声明转换，未声明的 DXF 与 BREP 按米解释。"
       "旧工程仍沿用其保存时的单位，以免已有几何和网格尺寸发生静默变化。");
}
inline bool setCurrent(const QString& unit) {
    if (!isSupported(unit)) return false;
    return PublicVariables::instance().set(key(), unit, QStringLiteral("project"));
}
} // namespace ProjectLengthUnit
