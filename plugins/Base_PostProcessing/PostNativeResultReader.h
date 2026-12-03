#pragma once
#include <QString>
#include <QStringList>
#include <vtkSmartPointer.h>
class vtkUnstructuredGrid;
namespace PostNativeResultReader {
void addDerivedMagnitudes(vtkUnstructuredGrid* grid);
QStringList resultDirectories(const QString& projectDir);
QStringList frameDirectories(const QString& sourceDir);
bool isNativeCase(const QString& sourceDir);
vtkSmartPointer<vtkUnstructuredGrid> readVolumeFrame(const QString& frameDir);
enum class SurfaceFieldSource { Boundary, InternalCells };
vtkSmartPointer<vtkUnstructuredGrid> readSurfaceFrame(
    const QString& frameDir, SurfaceFieldSource source = SurfaceFieldSource::Boundary);
}
