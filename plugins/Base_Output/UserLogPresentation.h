#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringList>

// Final guard at the shared user-facing OutputService boundary. It is NOT a
// substitute for the detailed per-module diagnostic/report files.
namespace UserLogPresentation {

inline QString message(QString raw)
{
    raw = raw.trimmed();
    if (raw.isEmpty()) return {};
    QString content = raw;
    bool serious = false;
    for (const auto& marker : {QStringLiteral("[ERROR]"), QStringLiteral("[错误]"),
                               QStringLiteral("[WARN]"), QStringLiteral("[WARNING]"),
                               QStringLiteral("[警告]")}) {
        if (content.startsWith(marker, Qt::CaseInsensitive)) {
            serious = true;
            content = content.mid(marker.size()).trimmed();
            break;
        }
    }
    if (content.startsWith(QStringLiteral("[DEBUG]"), Qt::CaseInsensitive) ||
        content.startsWith(QStringLiteral("[调试]"))) return {};
    if (content.startsWith(QStringLiteral("[INFO]"), Qt::CaseInsensitive) ||
        content.startsWith(QStringLiteral("[信息]")))
        content = content.mid(content.indexOf(QLatin1Char(']')) + 1).trimmed();

    // Native geometry/meshing progress and per-face traces are diagnostics,
    // not user actions. Preserve explicit warnings even when tagged internally.
    static const QStringList hiddenPrefixes = {
        QStringLiteral("[OccPartition]"), QStringLiteral("OccPartition "),
        QStringLiteral("SALOME "), QStringLiteral("[SALOME"),
        QStringLiteral("SMESH "), QStringLiteral("[SMESH"),
        QStringLiteral("NETGEN "), QStringLiteral("[NETGEN"),
        QStringLiteral("[Gmsh"), QStringLiteral("Gmsh "),
        QStringLiteral("[OpenCASCADE"), QStringLiteral("Native parent "),
        QStringLiteral("Native CAD "), QStringLiteral("Original CAD faces "),
        QStringLiteral("One parent SMESH_Mesh"),
        QStringLiteral("Cell type check passed:"), QStringLiteral("Interface check:"),
        QStringLiteral("Prism_3D "), QStringLiteral("Sweep UI V"),
        QStringLiteral("[MESH_PROGRESS]")
    };
    if (!serious) {
        static const QRegularExpression regionTrace(
            QStringLiteral("^Region\\s+\\d+:\\s*volume="),
            QRegularExpression::CaseInsensitiveOption);
        if (regionTrace.match(content).hasMatch()) return {};
        for (const auto& prefix : hiddenPrefixes) {
            if (!content.startsWith(prefix, Qt::CaseInsensitive)) continue;
            if (content.contains(QStringLiteral("失败")) ||
                content.contains(QStringLiteral("错误")) ||
                content.contains(QStringLiteral("无法")) ||
                content.contains(QStringLiteral("不匹配"))) {
                raw = QStringLiteral("[WARN][网格] ") + content;
                break;
            }
            return {};
        }
        if (content.startsWith(QStringLiteral("[边界选面] 三维已命中")) ||
            content.startsWith(QStringLiteral("[边界选面] 已命中")) ||
            content.startsWith(QStringLiteral("[网格诊断]"))) return {};
    }

    // Older analysis controllers also emit implementation-heavy success
    // summaries. Keep the outcome, not the entire zone/patch/solver listing.
    if (!serious && content.startsWith(QStringLiteral("[ThorSwan]"))) {
        const QString detail = content.mid(QStringLiteral("[ThorSwan]").size()).trimmed();
        if (detail.startsWith(QStringLiteral("已按物理类型与实际共享面"))) return {};
        if (detail.startsWith(QStringLiteral("多区 CHT："))) {
            static const QRegularExpression regionCount(QStringLiteral("(?:拆|合|共|为)\\s*(\\d+)\\s*区"));
            const auto match = regionCount.match(detail);
            if (match.hasMatch())
                return QStringLiteral("[仿真分析] 已识别 %1 个计算区，请检查材料和边界条件。")
                    .arg(match.captured(1));
            return QStringLiteral("[仿真分析] 已建立多区域计算，请检查材料和边界条件。");
        }
        if (detail.startsWith(QStringLiteral("网格已转换："))) {
            static const QRegularExpression patchCount(QStringLiteral("(\\d+)\\s*个边界"));
            const auto match = patchCount.match(detail);
            if (match.hasMatch())
                return QStringLiteral("[仿真分析] 已识别 %1 个边界组。").arg(match.captured(1));
            return QStringLiteral("[仿真分析] 求解网格已准备完成。");
        }
    }

    // Public logs should not advertise algorithm/vendor implementation
    // details. Detailed native messages remain available in diagnostics.
    static const struct { const char* term; const char* label; } terms[] = {
        {"CAE_SMESHNetgenRunner", "网格计算组件"},
        {"SMESHBridge", "网格计算组件"},
        {"OpenCASCADE", "几何处理组件"},
        {"OccPartition", "几何分块"},
        {"SALOME", "网格生成器"},
        {"SMESH", "网格生成器"},
        {"NETGEN", "网格生成器"},
        {"Gmsh", "网格生成器"},
        {"ThorSwan", "仿真分析"},
        {"ThorMesh", "求解网格"},
        {"thorToVTK", "结果转换"},
        {"Base_PostProcessing", "后处理"},
        {"OpenFOAM", "求解组件"},
        {"外部网格", "网格生成器"},
        {"BOPAlgo_", "几何操作"},
        {"TopoDS_", "几何对象"},
        {"BRepTools", "几何数据组件"},
        {"OpenCascade", "几何处理组件"},
        {"OCCT", "几何处理组件"},
        {"OCC", "几何处理组件"},
        {"VTK", "网格显示组件"},
        {"Prism_3D", "扫掠算法"},
        {"SubMeshes", "网格区域"},
        {"ShapeID", "几何面编号"},
        {"ShapeId", "几何面编号"}
    };
    for (const auto& term : terms)
        raw.replace(QString::fromLatin1(term.term), QString::fromUtf8(term.label), Qt::CaseInsensitive);
    return raw;
}

} // namespace UserLogPresentation
