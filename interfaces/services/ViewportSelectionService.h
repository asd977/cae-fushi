#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

// 视口选择只描述“选中什么”；业务页面不直接创建或修改 VTK actor。
// CAD 编号和网格 cellId 属于同一选择，可由场景服务依据当前可见表示择一绘制。
struct ViewportSelectionRequest
{
    int cadDimension = 3;          // 1=边、2=面、3=体
    QList<int> cadEntityIds;       // CAD 全局 UI 编号（不是 VTK cellId）
    QVector<qint64> meshCellIds;  // VTK 体单元的 cellId
    bool entireMesh = false;
    QString meshRevision;           // 网格变化时，即使单元编号相同也必须更新高亮

    bool operator==(const ViewportSelectionRequest& rhs) const
    {
        return cadDimension == rhs.cadDimension && cadEntityIds == rhs.cadEntityIds &&
            meshCellIds == rhs.meshCellIds && entireMesh == rhs.entireMesh &&
            meshRevision == rhs.meshRevision;
    }
};

// 统一高亮生命周期：owner 应为功能实例稳定标识（如 material.domain 或 mesh.control.<地址>）。
// 不同 owner 相互隔离；释放最上层请求会恢复前一个 owner 的高亮。
// “高亮”只负责预览，不改变应用中的选中实体、actor 显隐、拾取或原始颜色。
struct ViewportSelectionService
{
    virtual ~ViewportSelectionService() = default;
    virtual void showSelection(const QString& owner, const ViewportSelectionRequest& request) = 0;
    virtual void clearSelection(const QString& owner) = 0;
};
