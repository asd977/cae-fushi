#pragma once
#include "../MeshSubEntityKey.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <vtkCellData.h>
#include <vtkIdTypeArray.h>
#include <vtkPolyData.h>
#include <vtkPolyDataReader.h>
#include <vtkPolyDataWriter.h>
#include <vtkUnstructuredGrid.h>

namespace MeshDisplaySnapshot {
// A derived display cache, separate from the authoritative volume snapshot.
// Reuse uses the existing mesh id and cheap file metadata, never CAD fingerprints.
inline QJsonObject identity(const QString& source,const QString& meshId,vtkUnstructuredGrid* grid) {
    const QFileInfo file(source);
    if (!grid || meshId.isEmpty() || !file.isFile()) return {};
    return {{"format",2},{"meshId",meshId},{"source",file.fileName()},
        {"sourceBytes",QString::number(file.size())},
        {"sourceModified",QString::number(file.lastModified().toMSecsSinceEpoch())},
        {"points",QString::number(grid->GetNumberOfPoints())},
        {"cells",QString::number(grid->GetNumberOfCells())}};
}
inline QString directory(const QString& source) { return QFileInfo(source).dir().filePath("display-cache"); }
inline vtkSmartPointer<vtkPolyData> load(const QString& source,const QString& meshId,vtkUnstructuredGrid* grid) {
    const auto expected=identity(source,meshId,grid);
    if (expected.isEmpty()) return nullptr;
    const QDir dir(directory(source));
    QFile metadata(dir.filePath("mesh_surface.json"));
    if (!metadata.open(QIODevice::ReadOnly)) return nullptr;
    auto saved=QJsonDocument::fromJson(metadata.readAll()).object();
    const QString bytes=saved.take("surfaceBytes").toString();
    const QFileInfo cache(dir.filePath("mesh_surface.vtk"));
    if (saved!=expected || !cache.isFile() || QString::number(cache.size())!=bytes) return nullptr;
    auto reader=vtkSmartPointer<vtkPolyDataReader>::New();
    reader->SetFileName(cache.absoluteFilePath().toUtf8().constData());
    reader->ReadAllFieldsOn(); reader->ReadAllScalarsOn(); reader->Update();
    auto* surface=reader->GetOutput();
    if (reader->GetErrorCode()!=0 || !surface || surface->GetNumberOfPolys()==0 ||
        surface->GetNumberOfPoints()!=grid->GetNumberOfPoints()) return nullptr;
    for (const char* name : {"vtkOriginalCellIds","vtkOriginalFaceIds","vtkNeighbourCellIds"}) {
        auto* array=vtkIdTypeArray::SafeDownCast(surface->GetCellData()->GetArray(name));
        if (!array || array->GetNumberOfValues()!=surface->GetNumberOfCells()) return nullptr;
    }
    auto result=vtkSmartPointer<vtkPolyData>::New(); result->ShallowCopy(surface);
    result->SetPoints(grid->GetPoints()); // Keep point IDs identical to the volume grid.
    // Packed face keys use all 64 bits. Persist their two integer components
    // and recreate keys exactly, avoiding legacy VTK scalar conversion loss.
    auto* owners=vtkIdTypeArray::SafeDownCast(result->GetCellData()->GetArray("vtkOriginalCellIds"));
    auto* faces=vtkIdTypeArray::SafeDownCast(result->GetCellData()->GetArray("vtkOriginalFaceIds"));
    auto keys=vtkSmartPointer<vtkIdTypeArray>::New(); keys->SetName("vtkOriginalFaceKeys");
    const vtkIdType numSurfaceCells = result->GetNumberOfCells();
    const vtkIdType numGridCells = grid->GetNumberOfCells();
    keys->SetNumberOfValues(numSurfaceCells);
    const vtkIdType* ownerPtr = owners->GetPointer(0);
    const vtkIdType* facePtr = faces->GetPointer(0);
    vtkIdType* keyPtr = keys->GetPointer(0);
    for (vtkIdType fid = 0; fid < numSurfaceCells; ++fid) {
        const auto owner = ownerPtr[fid], face = facePtr[fid];
        if (owner < 0 || owner >= numGridCells || face < 0 || face > 0x7fffffff) return nullptr;
        keyPtr[fid] = MeshSubEntityKey::encode(owner, static_cast<int>(face));
    }
    result->GetCellData()->AddArray(keys);
    return result;
}
inline bool save(const QString& source,const QString& meshId,vtkUnstructuredGrid* grid,vtkPolyData* surface) {
    auto metadata=identity(source,meshId,grid);
    if (metadata.isEmpty() || !surface || surface->GetPoints()!=grid->GetPoints() ||
        surface->GetNumberOfPolys()==0) return false;
    const QDir dir(directory(source));
    if (!QDir().mkpath(dir.absolutePath())) return false;
    auto writer=vtkSmartPointer<vtkPolyDataWriter>::New();
    auto stored=vtkSmartPointer<vtkPolyData>::New(); stored->ShallowCopy(surface);
    stored->GetCellData()->RemoveArray("vtkOriginalFaceKeys");
    writer->SetInputData(stored); writer->SetFileTypeToBinary(); writer->WriteToOutputStringOn();
    if (!writer->Write() || writer->GetErrorCode()!=0) return false;
    const auto size=writer->GetOutputStringLength();
    QSaveFile data(dir.filePath("mesh_surface.vtk"));
    if (!data.open(QIODevice::WriteOnly) || data.write(writer->GetOutputString(),size)!=size || !data.commit()) return false;
    metadata["surfaceBytes"]=QString::number(size);
    QSaveFile marker(dir.filePath("mesh_surface.json"));
    const auto bytes=QJsonDocument(metadata).toJson(QJsonDocument::Compact);
    return marker.open(QIODevice::WriteOnly) && marker.write(bytes)==bytes.size() && marker.commit();
}
}
