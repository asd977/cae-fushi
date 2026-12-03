#pragma once
#include <QHash>
#include <QString>
#include <vector>
#include <cstddef>
class vtkUnstructuredGrid;
class MeshInspectionOverlay {
public:
    explicit MeshInspectionOverlay(const QString& id) : m_id(id) {}
    ~MeshInspectionOverlay() { clear(); }
    void clear();
    bool show(vtkUnstructuredGrid* grid, const std::vector<std::size_t>& cells,
              const std::vector<std::size_t>& points = {}, bool isolate = false);
private:
    QString m_id;
    QHash<QString,bool> m_visibility;
};
