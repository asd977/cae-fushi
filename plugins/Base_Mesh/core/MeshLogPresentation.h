#pragma once

#include <QString>
#include <QStringList>
#include <QRegularExpression>

// Translate legacy worker/SDK messages at the mesh module's UI boundary.
// Empty output means diagnostic-only; the caller retains the original message
// in the tmsr.mesh.diagnostics logging category.
namespace MeshLogPresentation {

inline QString userTerms(QString text)
{
    text.replace(QStringLiteral("CAE_SMESHNetgenRunner"), QStringLiteral("独立网格组件"));
    text.replace(QStringLiteral("SMESHBridge"), QStringLiteral("网格组件"));
    text.replace(QStringLiteral("SMESH NETGEN"), QStringLiteral("网格生成器"));
    text.replace(QStringLiteral("SMESH/NETGEN"), QStringLiteral("网格生成器"));
    text.replace(QStringLiteral("SMESH"), QStringLiteral("网格生成器"));
    text.replace(QStringLiteral("SALOME"), QStringLiteral("网格生成器"));
    text.replace(QStringLiteral("NETGEN"), QStringLiteral("网格生成器"));
    text.replace(QStringLiteral("OpenCASCADE"), QStringLiteral("几何组件"));
    text.replace(QStringLiteral("OccPartition"), QStringLiteral("几何分块"));
    return text;
}

inline QString message(QString raw)
{
    raw = raw.trimmed();
    if (raw.startsWith(QStringLiteral("[网格计算] ")))
        raw = raw.mid(QStringLiteral("[网格计算] ").size());
    if (raw.isEmpty()) return {};
    if (raw.startsWith(QStringLiteral("[MESH_PROGRESS]"))) {
        static const QRegularExpression pattern(
            QStringLiteral("^\\[MESH_PROGRESS\\](\\d+)/(\\d+)(?:;eta=(\\d+))?$"));
        const auto match = pattern.match(raw);
        if (!match.hasMatch()) return {};
        bool goodDone = false, goodTotal = false;
        const qlonglong done = match.captured(1).toLongLong(&goodDone);
        const qlonglong total = match.captured(2).toLongLong(&goodTotal);
        if (!goodDone || !goodTotal || total < 1 || done < 0 || done > total) return {};
        if (done == total)
            return QStringLiteral("[网格] 全部 %1 个区域已划分，正在整理并检查结果。").arg(total);
        QString etaText;
        if (!match.captured(3).isEmpty() && done < total) {
            bool goodEta = false;
            const qlonglong eta = match.captured(3).toLongLong(&goodEta);
            if (goodEta && eta > 0 && eta < 86400) {
                etaText = eta >= 60 ? QStringLiteral("，预计约 %1 分 %2 秒")
                    .arg(eta / 60).arg(eta % 60)
                    : QStringLiteral("，预计约 %1 秒").arg(eta);
            }
        }
        return QStringLiteral("[网格] 已完成 %1/%2 个区域，剩余 %3 个%4。")
            .arg(done).arg(total).arg(total - done).arg(etaText);
    }

    // CAD/mesh volume differences belong in an explicit CAD-aware mesh
    // inspection, not unsolicited warnings during mesh generation.
    // Native diagnostics and the bridge's quality report retain the values.
    if (raw.startsWith(QStringLiteral("CAD volume audit:")) ||
        raw.startsWith(QStringLiteral("WARNING: mixed CAD/mesh solid-volume difference")) ||
        raw.startsWith(QStringLiteral("[SMESH几何核对]"))) return {};
    if (raw.startsWith(QStringLiteral("[网格边界] 已建立"))) return {};

    // An explicitly reported warning/error must never be swallowed by a
    // diagnostic prefix or by timing/parameter words in its detail.
    for (const auto& level : {QStringLiteral("[ERROR]"), QStringLiteral("[错误]"),
                              QStringLiteral("[WARN]"), QStringLiteral("[WARNING]"),
                              QStringLiteral("[警告]")}) {
        if (raw.startsWith(level, Qt::CaseInsensitive)) {
            QString detail = raw.mid(level.size()).trimmed();
            if (detail.startsWith(QStringLiteral("[SMESH"))) {
                const auto end = detail.indexOf(QLatin1Char(']'));
                if (end >= 0) detail = detail.mid(end + 1).trimmed();
            }
            return level + userTerms(detail);
        }
    }

    if (raw.startsWith(QStringLiteral("No shared interfaces in this scope:")))
        return QStringLiteral("[WARN][网格] 当前网格范围未检测到共享界面，尚不能验证区域间的共形性。");
    if (raw.startsWith(QStringLiteral("FAILED:")))
        return {}; // The caller reports its classified result as [ERROR][网格].
    if (raw.startsWith(QStringLiteral("[SMESH提交]")) &&
        (raw.contains(QStringLiteral("失败")) || raw.contains(QStringLiteral("无法"))))
        return QStringLiteral("[WARN][网格] 生成结果未能保存为完整网格，原有结果已保留。");
    if (raw.startsWith(QStringLiteral("[SMESH面作用域提醒]")))
        return QStringLiteral("[WARN][网格] 部分面尺寸设置不在当前作用域内，请检查面选择。");
    if (raw.startsWith(QStringLiteral("[SMESH共形未验证]")) && raw.contains(QStringLiteral("多个实体")))
        return QStringLiteral("[WARN][网格] 各区域之间没有共享接口，请检查接触面是否已连接。");
    if (raw.startsWith(QStringLiteral("[SMESH网格量提醒]"))) {
        if (raw.contains(QStringLiteral("100 万")))
            return QStringLiteral("[WARN][网格] 体单元已超过 100 万，生成和显示可能需要较长时间。");
        return {}; // Individual domain counts belong in diagnostics.
    }
    if (raw.startsWith(QStringLiteral("[SMESH恢复]")) && raw.contains(QStringLiteral("正在")))
        return QStringLiteral("[网格] 正在恢复已完成区域。");
    if (raw.startsWith(QStringLiteral("[SMESH终止]")) && raw.contains(QStringLiteral("未部署")))
        return QStringLiteral("[WARN][网格] 当前任务需等待本区域计算结束后才能停止。");
    if (raw.contains(QStringLiteral("[错误]")))
        return QStringLiteral("[ERROR]") + userTerms(raw);
    if (raw.contains(QStringLiteral("[警告]")))
        return QStringLiteral("[WARN]") + userTerms(raw);
    if (raw.startsWith(QStringLiteral("[SMESH"))) {
        // Intermediate retry diagnostics are followed by a final result/error.
        if (raw.contains(QStringLiteral("诊断")) || raw.startsWith(QStringLiteral("[SMESH几何最终化]"))) return {};
        if (raw.contains(QStringLiteral("[警告]")) || raw.contains(QStringLiteral("[错误]")) ||
            raw.contains(QStringLiteral("失败")) || raw.contains(QStringLiteral("不可用")))
            return QStringLiteral("[WARN][网格] ") + userTerms(raw.mid(raw.indexOf(QLatin1Char(']')) + 1).trimmed());
        return {};
    }

    static const QStringList diagnosticPrefixes = {
        QStringLiteral("[网格耗时]"), QStringLiteral("[原生几何耗时]"),
        QStringLiteral("[区域网格预览][耗时]"), QStringLiteral("[网格单位]"),
        QStringLiteral("[网格启动快照]"), QStringLiteral("[网格方案]"), QStringLiteral("[网格参数]"),
        QStringLiteral("[网格诊断]"), QStringLiteral("[边界层][诊断]"),
        QStringLiteral("[边界层] 混合网格尝试官方挤出方法："),
        QStringLiteral("[边界层] 自动模式成功，采用："),
        QStringLiteral("[Gmsh尺寸]"), QStringLiteral("[Gmsh线程]"),
        QStringLiteral("[Gmsh 3D Recombine]"), QStringLiteral("[原生几何]"),
        QStringLiteral("几何源："), QStringLiteral("读取局部控制："),
        QStringLiteral("准备临时目录："), QStringLiteral("边界层参数："),
        QStringLiteral("自适应网格尺寸："), QStringLiteral("局部尺寸控制已按实体生效："),
        QStringLiteral("原生拓扑映射校验通过："), QStringLiteral("已输出 NAS："),
        QStringLiteral("已输出 VTK："), QStringLiteral("已输出 MSH："),
        QStringLiteral("原生域进度："),
        QStringLiteral("[OccPartition]"),
        QStringLiteral("SALOME "),
        QStringLiteral("SALOME:"),
        QStringLiteral("Prism_3D"),
        QStringLiteral("NETGEN "),
        QStringLiteral("[NETGEN"),
        QStringLiteral("[SMESH"),
        QStringLiteral("Native "),
        QStringLiteral("[CAD Partition]"),
        QStringLiteral("[扫掠分块] 保留原始几何面身份："),
        QStringLiteral("[扫掠分块] 预览与正式分块一致："),
        QStringLiteral("[尺寸控制] 扫掠对象"),
        QStringLiteral("[尺寸控制] 已加入分块局部尺寸请求："),
        QStringLiteral("[尺寸控制] 本次生成："),
        QStringLiteral("Native parent Compute completed:"),
        QStringLiteral("Cell type check passed:"),
        QStringLiteral("One parent SMESH_Mesh was used throughout;"),
        QStringLiteral("Interface check:"),
        QStringLiteral("Native CAD face identity propagated:"),
        QStringLiteral("Original CAD faces preserved:"),
        QStringLiteral("SUCCESS: mixed mesh published;"),
        QStringLiteral("Compute parent Mesh once;"),
        QStringLiteral("All local SubMeshes configured before first Compute:"),
        QStringLiteral("SMESH mixed mesh:"),
        QStringLiteral("NETGEN mixed hypothesis:"),
        QStringLiteral("Prism_3D native geometry precheck passed;"),
        QStringLiteral("SMESH Partition topology indexed:"),
        QStringLiteral("OCC Partition topology:"),
        QStringLiteral("CAD Partition started:"),
        QStringLiteral("CAD Partition completed:"),
        QStringLiteral("SMESH geometry ="),
        QStringLiteral("SALOME GUI hierarchy:"),
        QStringLiteral("Sweep UI V"),
        QStringLiteral("Mixed local controls:")
    };
    for (const auto& prefix : diagnosticPrefixes)
        if (raw.startsWith(prefix)) return {};
    if (raw == QStringLiteral("开始生成网格...") || raw == QStringLiteral("网格生成完成") ||
        raw.startsWith(QStringLiteral("开始生成 2D 网格")) ||
        raw.startsWith(QStringLiteral("开始生成 3D 网格"))) return {};
    return userTerms(raw);
}

} // namespace MeshLogPresentation
