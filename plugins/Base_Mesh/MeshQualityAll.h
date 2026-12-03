#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <gmsh.h>
#include <QMetaType>

struct Vec3
{
    double x{0.0}, y{0.0}, z{0.0};

    Vec3() = default;
    Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}

    Vec3 operator+(const Vec3& v) const { return {x + v.x, y + v.y, z + v.z}; }
    Vec3 operator-(const Vec3& v) const { return {x - v.x, y - v.y, z - v.z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& v) { x += v.x; y += v.y; z += v.z; return *this; }

    double dot(const Vec3& v) const { return x * v.x + y * v.y + z * v.z; }
    Vec3 cross(const Vec3& v) const
    {
        return {y * v.z - z * v.y,
                z * v.x - x * v.z,
                x * v.y - y * v.x};
    }
    double length() const { return std::sqrt(dot(*this)); }
    Vec3 normalized() const
    {
        const double l = length();
        return l > 1e-14 ? (*this) / l : Vec3{};
    }
};

enum class CellFamily
{
    Unknown,
    Tetrahedron,
    Hexahedron,
    Prism,
    Pyramid
};

struct Face
{
    std::size_t tag{0};
    std::vector<std::size_t> nodeTags; // 只保存角点/主节点
    int ownerCell{-1};                 // m_cells 下标
    int neighborCell{-1};              // m_cells 下标；-1 表示外边界
    int incidenceCount{0};             // 1=边界，2=正常内部面，>2=非流形
};

struct Cell
{
    std::size_t tag{0};
    int elementType{0};
    CellFamily family{CellFamily::Unknown};
    std::vector<std::size_t> nodeTags; // 只保存角点/主节点
    std::vector<std::size_t> faceIndices;
};

struct MetricResult
{
    int id{0};
    std::string name;
    double minVal{1e30};
    double maxVal{-1e30};
    double avgVal{0.0};
    std::size_t failedCount{0};
    std::string standard;
    std::string description;
    bool isPassed{true};
    std::vector<std::size_t> failedTags;
    // Zero-based IDs in the checked VTK snapshot, never transient Gmsh face IDs.
    std::vector<std::size_t> failedCellIds;
    std::vector<std::size_t> failedPointIds;
};

using MetricResults = std::vector<MetricResult>;
Q_DECLARE_METATYPE(MetricResults)

// 通用 3D 网格质量核心：支持 Tet / Hex / Prism / Pyramid 及其高阶版本。
// 高阶单元的拓扑/几何质量使用主节点计算；所有节点仍参与“孤立节点”检查。
class MeshQualityAll
{
public:
    MeshQualityAll() = default;

    bool buildFromGmsh();

    Vec3 getNodeCoord(std::size_t nodeTag) const;
    Vec3 faceCenter(const Face& face) const;
    Vec3 faceNormal(const Face& face) const;
    Vec3 faceUnitNormal(const Face& face) const;
    double faceArea(const Face& face) const;

    Vec3 cellCenter(const Cell& cell) const;
    double pyramidVolume(const Face& face, const Vec3& cellC) const;
    double cellVolume(const Cell& cell) const;

    double calcCellVolume(const Cell& cell) const { return cellVolume(cell); }
    double calcFaceArea(const Face& face) const { return faceArea(face); }
    double calcFaceNormalMagnitude(const Face& face) const { return faceNormal(face).length(); }
    bool isCellCenterValid(const Cell& cell) const;
    bool isFaceCenterValid(const Face& face) const;
    double calcAspectRatio(const Cell& cell) const;
    double calcSkewness(const Face& face) const;
    double calcNonOrthogonality(const Face& face) const;
    double calcOrthogonalQuality(const Face& face) const;
    double calcFacePyramidVolume(const Face& face, const Cell& cell) const;
    double calcPyramidVolumeRatio(const Cell& cell) const;
    double calcMinJacobian(const Cell& cell) const; // scaled Jacobian，理想值接近 1
    void calcFaceAngles(const Face& face, double& minAngle, double& maxAngle) const;
    double calcEdgeRatio(const Cell& cell) const;
    double calcWarpage(const Face& face) const;
    double calcTwist(const Cell& cell) const;
    bool isFaceConcave(const Face& face) const;
    bool isCellClosed(const Cell& cell) const;
    std::size_t checkDuplicateFaces() const { return m_duplicateFaceCount; }
    const std::vector<std::size_t>& duplicateFaceTags() const { return m_duplicateFaceTags; }
    std::size_t checkUnusedNodes() const;
    bool isFaceNonManifold(const Face& face) const { return face.incidenceCount > 2; }
    // 兼容旧调用名；语义已修正为“非流形面”。
    bool isFaceHanging(const Face& face) const { return isFaceNonManifold(face); }
    bool checkBoundaryIntegrity() const;
    double calcCellQuality(const Cell& cell) const;

    const std::vector<Face>& faces() const { return m_faces; }
    const std::vector<Cell>& cells() const { return m_cells; }
    const std::vector<Vec3>& nodes() const { return m_nodeCoords; }
    std::size_t unsupportedCellCount() const { return m_unsupportedCellCount; }

private:
    std::vector<Vec3> m_nodeCoords;
    std::unordered_map<std::size_t, std::size_t> m_nodeTagToIndex;
    std::unordered_set<std::size_t> m_allNodeTags;
    std::unordered_set<std::size_t> m_usedNodeTags;
    std::vector<Face> m_faces;
    std::vector<Cell> m_cells;
    std::size_t m_duplicateFaceCount{0};
    std::vector<std::size_t> m_duplicateFaceTags;
    std::size_t m_unsupportedCellCount{0};

    static CellFamily familyFromElementName(const std::string& elementName, int primaryNodes);
    static std::vector<std::vector<int>> localFaces(CellFamily family);
    static std::vector<std::pair<int, int>> localEdges(CellFamily family);

    void extractFacesFromElement(std::size_t cellIndex,
                                 const std::vector<std::size_t>& primaryNodes,
                                 std::unordered_map<std::string, std::size_t>& faceHashToIdx,
                                 std::unordered_map<std::string, std::unordered_set<std::size_t>>& faceOwners);

    Vec3 orientedFaceNormal(const Face& face, const Cell& cell) const;
    double signedTetVolume6(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) const;
    double scaledTetJacobian(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) const;
};
