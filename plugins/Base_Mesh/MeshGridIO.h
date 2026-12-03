#pragma once

#include <struct/MeshMap.h>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>

#include <QString>


class MeshGridIO
{
public:
	// ===== 单例入口 =====
	static MeshGridIO& instance();
	// Worker-local reader. Parsing state remains private to the returned task
	// result and is committed to the singleton only on the GUI thread.
	MeshGridIO() = default;

	// 禁止拷贝/移动
	MeshGridIO(const MeshGridIO&) = delete;
	MeshGridIO& operator=(const MeshGridIO&) = delete;
	MeshGridIO(MeshGridIO&&) = delete;
	MeshGridIO& operator=(MeshGridIO&&) = delete;

public:
	// Worker-local readers have automatic lifetime.
	~MeshGridIO() = default;

public:
	// 直接返回 vtk 网格
	vtkSmartPointer<vtkUnstructuredGrid> importFlac3D(const QString& fileName, QString* errMsg = nullptr);
	vtkSmartPointer<vtkUnstructuredGrid> importInp(const QString& fileName, QString* errMsg = nullptr);
	vtkSmartPointer<vtkUnstructuredGrid> loadPolyMeshFile(const QString& polyMeshDir, QString* errMsg = nullptr);
	bool exportOpenFoamPolyMesh(const QString& polyMeshDir, vtkUnstructuredGrid* grid, const MshPickMap& pickMap, QString* errMsg = nullptr, double coordinateScale = 0.0);
	bool exportGmshMsh(const QString& fileName, vtkUnstructuredGrid* grid, const MshPickMap& pickMap, QString* errMsg = nullptr);
	bool exportFluentMsh(const QString& fileName, vtkUnstructuredGrid* grid, const MshPickMap& pickMap, QString* errMsg = nullptr);
	bool exportEnsightGold(const QString& casePath, vtkUnstructuredGrid* grid, const MshPickMap& pickMap, QString* errMsg = nullptr);
	bool exportThorSwanMesh(const QString& thorMeshDir, vtkUnstructuredGrid* grid, const MshPickMap& pickMap, QString* errMsg = nullptr, double coordinateScale = 0.0);
	vtkSmartPointer<vtkUnstructuredGrid> loadMshFile(const QString& fileName, QString* errMsg = nullptr);
	vtkSmartPointer<vtkUnstructuredGrid> loadFluentMshFile(const QString& fileName, QString* errMsg = nullptr);
	vtkSmartPointer<vtkUnstructuredGrid> loadVTKMshFile(const QString& fileName, QString* errMsg = nullptr);
	vtkSmartPointer<vtkUnstructuredGrid> loadEnsightMshFile(const QString& fileName, QString* errMsg = nullptr);
	vtkSmartPointer<vtkUnstructuredGrid> loadCurrentGmshMesh(QString* errMsg = nullptr);


	MshPickMap getMeshMap();
	const MshPickMap& getMeshMapRef() const;
	void setMeshMap(const MshPickMap& pickMap);
	quint64 meshMapRevision() const { return m_meshMapRevision; }

private:
	/**
	 * @brief 统一后置处理：无多物理分区网格填充标准单元元数据+PickMap
	 * @param grid 待填充的非结构化网格
	 * @param sourceTag 网格来源标记(OpenFOAM/FluentMsh/VTKFile/EnSightCase)
	 * @param domainName 区域显示名称
	 * @param defaultPhysId 默认物理域 ID；域维度按网格实际最高单元维度自动确定
	 */
	void setupUniformCellMetaData(vtkSmartPointer<vtkUnstructuredGrid> grid, const QString& sourceTag, const std::string& domainName, int defaultPhysId = 1);

	vtkSmartPointer<vtkUnstructuredGrid> loadFlac3dGrid(const QString& fileName) const;
	vtkSmartPointer<vtkUnstructuredGrid> loadAbaqusInpGrid(const QString& fileName);

	// 确保网格上有这些数组：point: node_id；cell:
	// node_id / elem_id / src_part / CELL_DIM；KETYPE仅作为旧接口兼容元数据保留，不参与OpenFOAM业务
	void ensureDefaultArrays(vtkUnstructuredGrid* grid) const;

	void clearPickMap();

	MshPickMap m_mshPickMap;
	quint64 m_meshMapRevision = 0;
};
