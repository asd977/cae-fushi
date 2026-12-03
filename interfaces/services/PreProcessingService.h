#ifndef PREPROCESSINGSERVICE_H
#define PREPROCESSINGSERVICE_H

#include <QList>
#include <QStringList>
#include <QVector3D>
#include <QJsonArray>
#include <memory>

struct NativeCadSnapshot;

class QString;
class vtkActor;
class vtkPolyData;
class vtkSphereSource;
class vtkUnstructuredGrid;
template <typename T> class vtkSmartPointer;
class BasePage;
struct PreProcessingService
{
    virtual ~PreProcessingService()
    {
    }
    virtual void newProject() = 0;
    virtual bool saveProject() = 0;
    virtual bool loadProject() = 0;
    virtual void closeProject() = 0;
    virtual void generateStepFile() = 0;

    // dim: 1=edge, 2=face, 3=solid
    virtual QStringList listEntityIds(int dim) = 0;
    virtual bool entityCenter(int dim, int id, QVector3D& center) = 0;
    // dim: 1->长度, 2->面积, 3->体积
    virtual bool entityMeasure(int dim, int id, double& measure) = 0;
    virtual bool highlightEntity(int dim, int id) = 0;
    virtual bool highlightEntities(int dim, const QList<int>& ids, bool hoverPreview) = 0;
    virtual void clearEntityHoverHighlight() = 0;
    virtual void clearEntityHighlight() = 0;
    // Stable CAD references, independent of generated mesh numbering.
    virtual QJsonArray entityBindings(int dim) { Q_UNUSED(dim); return {}; }
    virtual std::shared_ptr<const NativeCadSnapshot> nativeCadSnapshot() { return {}; }
    virtual QJsonArray domainSelectionGroups() const { return {}; }
};

#endif // PREPROCESSINGSERVICE_H
