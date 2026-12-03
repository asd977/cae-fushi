#pragma once

#include "CorrosionBoundaryNodeTypes.h"
#include <BasePage.h>

class QLabel;
class QTableWidget;

namespace Corrosion
{

class CorrosionBoundaryOverviewPage : public BasePage
{
    Q_OBJECT
public:
    explicit CorrosionBoundaryOverviewPage(QWidget* parent = nullptr);

    void beforeLoad() override;
    void beforeUnload() override;

    void refreshSummary(const QVector<BoundaryNodeData>& nodes);

signals:
    void addBoundaryNodeRequested(Corrosion::BoundaryType type);
    void activateBoundaryNodeRequested(const QString& nodeId);

private:
    QTableWidget* m_table = nullptr;
    QLabel* m_coverageLabel = nullptr;
    QVector<QString> m_rowNodeIds;
    QVector<QVector<int>> m_rowPhysIds;
};

} // namespace Corrosion
