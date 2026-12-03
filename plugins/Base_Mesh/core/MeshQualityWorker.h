#pragma once

#include <QObject>
#include <QString>
#include <unordered_map>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>

#include "MeshQualityAll.h"


struct MetricMeta
{
    std::string name;
    std::string standard;
    std::string description;
};

class MeshQualityWorker : public QObject
{
    Q_OBJECT
public:
    explicit MeshQualityWorker(vtkSmartPointer<vtkUnstructuredGrid> grid = nullptr, QObject* parent = nullptr);
    ~MeshQualityWorker() = default;
    const MetricResults& results() const { return m_metricResults; }

public slots:
    void runCheck();

signals:
    void log(const QString& s);
    void checkFinished(bool success, const QString& summaryReport, const MetricResults& results);

private:
    void runQualityChecks();
    bool buildTemporaryGmshSnapshot(QString& error);

private:
    MeshQualityAll m_meshCore;
    vtkSmartPointer<vtkUnstructuredGrid> m_grid;
    std::size_t m_inputUnsupported3D{0};
    MetricResults m_metricResults;

    const std::unordered_map<int, MetricMeta> s_metricMetaMap =
    {
        {1,  {"单元体积", "> 0", "检查单元是否退化或翻转，体积使用工程坐标单位的三次方。"}},
        {6,  {"长宽比", "≤ 10", "检查单元的伸长程度，数值越小越均匀。细长的边界层单元需结合用途判断。"}},
        {7,  {"偏斜度", "≤ 0.85", "检查内部面的中心偏移，数值越小越好；仅统计两侧都有体单元的面。"}},
        {8,  {"非正交角", "≤ 70°", "内部面法向与两侧单元中心连线的夹角，数值越小越好。"}},
        {12, {"雅可比质量", "> 0", "按单元顶点检查缩放雅可比。正值表示未翻转，越高通常越好；不同单元类型的数值不可直接等同。"}},
        {16, {"面翘曲角", "≤ 15°", "检查四边形面的不共面程度，数值越小越好；纯四面体网格不显示此项。"}},
        {21, {"孤立节点", "无孤立节点", "检查未被任何体单元引用的节点，包含高阶节点。"}},
        {23, {"拓扑完整性", "单元与边界闭合", "合并检查单元闭合、非流形面和外边界闭合。整体异常记为1，正常记为0。"}}
    };
};
