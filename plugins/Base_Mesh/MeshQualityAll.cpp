#include "MeshQualityAll.h"

#include <array>
#include <cctype>
#include <numeric>
#include <sstream>

namespace
{
constexpr double PI = 3.1415926535897932384626433832795;
constexpr double RAD2DEG = 180.0 / PI;
constexpr double EPS = 1e-14;

std::string makeFaceKey(std::vector<std::size_t> nodes)
{
    std::sort(nodes.begin(), nodes.end());
    std::ostringstream os;
    for (const auto n : nodes) os << n << '_';
    return os.str();
}

std::string makeEdgeKey(std::size_t a, std::size_t b)
{
    if (a > b) std::swap(a, b);
    return std::to_string(a) + "_" + std::to_string(b);
}

std::string lowerCopy(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

double clampUnit(double v)
{
    return std::max(-1.0, std::min(1.0, v));
}
}

CellFamily MeshQualityAll::familyFromElementName(const std::string& elementName, int primaryNodes)
{
    const std::string n = lowerCopy(elementName);
    if (n.find("tetra") != std::string::npos || primaryNodes == 4) return CellFamily::Tetrahedron;
    if (n.find("hexa") != std::string::npos || primaryNodes == 8) return CellFamily::Hexahedron;
    if (n.find("prism") != std::string::npos || n.find("wedge") != std::string::npos || primaryNodes == 6) return CellFamily::Prism;
    if (n.find("pyramid") != std::string::npos || primaryNodes == 5) return CellFamily::Pyramid;
    return CellFamily::Unknown;
}

std::vector<std::vector<int>> MeshQualityAll::localFaces(CellFamily family)
{
    switch (family)
    {
    case CellFamily::Tetrahedron:
        return {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {2, 0, 3}};
    case CellFamily::Hexahedron:
        return {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4},
                {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    case CellFamily::Prism:
        return {{0, 2, 1}, {3, 4, 5}, {0, 1, 4, 3}, {1, 2, 5, 4}, {2, 0, 3, 5}};
    case CellFamily::Pyramid:
        return {{0, 3, 2, 1}, {0, 1, 4}, {1, 2, 4}, {2, 3, 4}, {3, 0, 4}};
    default:
        return {};
    }
}

std::vector<std::pair<int, int>> MeshQualityAll::localEdges(CellFamily family)
{
    switch (family)
    {
    case CellFamily::Tetrahedron:
        return {{0,1},{1,2},{2,0},{0,3},{1,3},{2,3}};
    case CellFamily::Hexahedron:
        return {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},
                {0,4},{1,5},{2,6},{3,7}};
    case CellFamily::Prism:
        return {{0,1},{1,2},{2,0},{3,4},{4,5},{5,3},{0,3},{1,4},{2,5}};
    case CellFamily::Pyramid:
        return {{0,1},{1,2},{2,3},{3,0},{0,4},{1,4},{2,4},{3,4}};
    default:
        return {};
    }
}

bool MeshQualityAll::buildFromGmsh()
{
    m_nodeCoords.clear();
    m_nodeTagToIndex.clear();
    m_allNodeTags.clear();
    m_usedNodeTags.clear();
    m_faces.clear();
    m_cells.clear();
    m_duplicateFaceCount = 0;
    m_duplicateFaceTags.clear();
    m_unsupportedCellCount = 0;

    std::vector<std::size_t> nodeTags;
    std::vector<double> coords, parametricCoords;
    gmsh::model::mesh::getNodes(nodeTags, coords, parametricCoords);
    if (coords.size() < nodeTags.size() * 3) return false;

    m_nodeCoords.reserve(nodeTags.size());
    for (std::size_t i = 0; i < nodeTags.size(); ++i)
    {
        m_nodeTagToIndex[nodeTags[i]] = i;
        m_allNodeTags.insert(nodeTags[i]);
        m_nodeCoords.emplace_back(coords[3 * i], coords[3 * i + 1], coords[3 * i + 2]);
    }

    std::vector<int> elemTypes;
    std::vector<std::vector<std::size_t>> elemTags, elemNodeTags;
    gmsh::model::mesh::getElements(elemTypes, elemTags, elemNodeTags, 3);

    std::size_t totalCells = 0;
    for (const auto& tags : elemTags) totalCells += tags.size();
    m_cells.reserve(totalCells);

    std::unordered_map<std::string, std::size_t> faceHashToIdx;
    std::unordered_map<std::string, std::unordered_set<std::size_t>> faceOwners;

    for (std::size_t i = 0; i < elemTypes.size(); ++i)
    {
        std::string elementName;
        int dim = 0, order = 0, numNodesPerElem = 0, numPrimaryNodes = 0;
        std::vector<double> localNodeCoord;
        gmsh::model::mesh::getElementProperties(elemTypes[i], elementName, dim, order,
                                                numNodesPerElem, localNodeCoord, numPrimaryNodes);
        if (dim != 3 || numNodesPerElem <= 0 || numPrimaryNodes <= 0) continue;

        const CellFamily family = familyFromElementName(elementName, numPrimaryNodes);
        const auto faces = localFaces(family);
        if (family == CellFamily::Unknown || faces.empty())
        {
            m_unsupportedCellCount += elemTags[i].size();
            continue;
        }

        const auto& flatNodes = elemNodeTags[i];
        for (std::size_t j = 0; j < elemTags[i].size(); ++j)
        {
            const std::size_t base = j * static_cast<std::size_t>(numNodesPerElem);
            if (base + static_cast<std::size_t>(numNodesPerElem) > flatNodes.size()) break;

            for (int k = 0; k < numNodesPerElem; ++k)
                m_usedNodeTags.insert(flatNodes[base + static_cast<std::size_t>(k)]);

            if (numPrimaryNodes > numNodesPerElem) continue;
            Cell cell;
            cell.tag = elemTags[i][j];
            cell.elementType = elemTypes[i];
            cell.family = family;
            cell.nodeTags.assign(flatNodes.begin() + static_cast<std::ptrdiff_t>(base),
                                 flatNodes.begin() + static_cast<std::ptrdiff_t>(base + numPrimaryNodes));

            bool coordsOk = true;
            for (const auto n : cell.nodeTags)
            {
                if (m_nodeTagToIndex.find(n) == m_nodeTagToIndex.end()) { coordsOk = false; break; }
            }
            if (!coordsOk) continue;

            const std::size_t cellIdx = m_cells.size();
            m_cells.push_back(std::move(cell));
            extractFacesFromElement(cellIdx, m_cells.back().nodeTags, faceHashToIdx, faceOwners);
        }
    }

    // 额外检查显式 2D 面单元是否出现完全重复的节点集合。
    // 体单元的共享内部面本来就会被两个 Cell 各定义一次，那是正常拓扑，不能算“重复面”；
    // 真正需要报告的是网格里存在两张节点完全相同的 Surface Element。
    try
    {
        std::vector<int> faceTypes;
        std::vector<std::vector<std::size_t>> faceElemTags, faceElemNodes;
        gmsh::model::mesh::getElements(faceTypes, faceElemTags, faceElemNodes, 2);
        std::unordered_set<std::string> seenSurfaceElements;
        for (std::size_t i = 0; i < faceTypes.size(); ++i)
        {
            std::string elementName;
            int dim = 0, order = 0, numNodesPerElem = 0, numPrimaryNodes = 0;
            std::vector<double> localNodeCoord;
            gmsh::model::mesh::getElementProperties(faceTypes[i], elementName, dim, order,
                                                    numNodesPerElem, localNodeCoord, numPrimaryNodes);
            if (dim != 2 || numNodesPerElem <= 0 || numPrimaryNodes < 3) continue;
            const auto& flat = faceElemNodes[i];
            for (std::size_t j = 0; j < faceElemTags[i].size(); ++j)
            {
                const std::size_t base = j * static_cast<std::size_t>(numNodesPerElem);
                if (base + static_cast<std::size_t>(numNodesPerElem) > flat.size()) break;
                std::vector<std::size_t> primary;
                primary.reserve(static_cast<std::size_t>(numPrimaryNodes));
                for (int k = 0; k < numPrimaryNodes; ++k)
                    primary.push_back(flat[base + static_cast<std::size_t>(k)]);
                const std::string key = makeFaceKey(std::move(primary));
                if (!seenSurfaceElements.insert(key).second) {
                    ++m_duplicateFaceCount;
                    const auto face=faceHashToIdx.find(key);
                    if(face!=faceHashToIdx.end())m_duplicateFaceTags.push_back(m_faces[face->second].tag);
                }
            }
        }
    }
    catch (...)
    {
        // Surface elements are optional for the quality core. Failure here must not
        // invalidate otherwise usable 3D quality data.
    }

    return !m_cells.empty();
}

void MeshQualityAll::extractFacesFromElement(
    std::size_t cellIndex,
    const std::vector<std::size_t>& primaryNodes,
    std::unordered_map<std::string, std::size_t>& faceHashToIdx,
    std::unordered_map<std::string, std::unordered_set<std::size_t>>& faceOwners)
{
    const auto definitions = localFaces(m_cells[cellIndex].family);
    for (const auto& local : definitions)
    {
        std::vector<std::size_t> nodes;
        nodes.reserve(local.size());
        bool valid = true;
        for (const int idx : local)
        {
            if (idx < 0 || static_cast<std::size_t>(idx) >= primaryNodes.size()) { valid = false; break; }
            nodes.push_back(primaryNodes[static_cast<std::size_t>(idx)]);
        }
        if (!valid) continue;

        const std::string key = makeFaceKey(nodes);
        auto& owners = faceOwners[key];
        if (!owners.insert(cellIndex).second)
        {
            ++m_duplicateFaceCount; // 同一个单元重复定义同一拓扑面
            const auto face=faceHashToIdx.find(key);
            if(face!=faceHashToIdx.end())m_duplicateFaceTags.push_back(m_faces[face->second].tag);
            continue;
        }

        auto it = faceHashToIdx.find(key);
        if (it == faceHashToIdx.end())
        {
            Face f;
            f.tag = m_faces.size() + 1;
            f.nodeTags = std::move(nodes);
            f.ownerCell = static_cast<int>(cellIndex);
            f.incidenceCount = 1;
            const std::size_t idx = m_faces.size();
            m_faces.push_back(std::move(f));
            faceHashToIdx[key] = idx;
            m_cells[cellIndex].faceIndices.push_back(idx);
        }
        else
        {
            Face& f = m_faces[it->second];
            ++f.incidenceCount;
            if (f.neighborCell < 0) f.neighborCell = static_cast<int>(cellIndex);
            m_cells[cellIndex].faceIndices.push_back(it->second);
        }
    }
}

Vec3 MeshQualityAll::getNodeCoord(std::size_t nodeTag) const
{
    const auto it = m_nodeTagToIndex.find(nodeTag);
    return it == m_nodeTagToIndex.end() ? Vec3{} : m_nodeCoords[it->second];
}

Vec3 MeshQualityAll::faceCenter(const Face& face) const
{
    if (face.nodeTags.empty()) return {};
    Vec3 c;
    for (const auto n : face.nodeTags) c += getNodeCoord(n);
    return c / static_cast<double>(face.nodeTags.size());
}

Vec3 MeshQualityAll::faceNormal(const Face& face) const
{
    if (face.nodeTags.size() < 3) return {};
    const Vec3 c = faceCenter(face);
    Vec3 n;
    for (std::size_t i = 0; i < face.nodeTags.size(); ++i)
    {
        const Vec3 a = getNodeCoord(face.nodeTags[i]) - c;
        const Vec3 b = getNodeCoord(face.nodeTags[(i + 1) % face.nodeTags.size()]) - c;
        n += a.cross(b) * 0.5;
    }
    return n;
}

Vec3 MeshQualityAll::faceUnitNormal(const Face& face) const { return faceNormal(face).normalized(); }
double MeshQualityAll::faceArea(const Face& face) const { return faceNormal(face).length(); }

Vec3 MeshQualityAll::cellCenter(const Cell& cell) const
{
    if (cell.nodeTags.empty()) return {};
    Vec3 c;
    for (const auto n : cell.nodeTags) c += getNodeCoord(n);
    return c / static_cast<double>(cell.nodeTags.size());
}

Vec3 MeshQualityAll::orientedFaceNormal(const Face& face, const Cell& cell) const
{
    Vec3 n = faceNormal(face);
    if (n.dot(faceCenter(face) - cellCenter(cell)) < 0.0) n = n * -1.0;
    return n;
}

double MeshQualityAll::pyramidVolume(const Face& face, const Vec3& cellC) const
{
    Vec3 n = faceNormal(face);
    const Vec3 fc = faceCenter(face);
    if (n.dot(fc - cellC) < 0.0) n = n * -1.0;
    return (fc - cellC).dot(n) / 3.0;
}

double MeshQualityAll::signedTetVolume6(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) const
{
    return (b - a).dot((c - a).cross(d - a));
}

double MeshQualityAll::cellVolume(const Cell& cell) const
{
    const auto p = [&](int i) { return getNodeCoord(cell.nodeTags[static_cast<std::size_t>(i)]); };
    double v6 = 0.0;
    switch (cell.family)
    {
    case CellFamily::Tetrahedron:
        if (cell.nodeTags.size() < 4) return 0.0;
        v6 = signedTetVolume6(p(0), p(1), p(2), p(3));
        break;
    case CellFamily::Hexahedron:
        if (cell.nodeTags.size() < 8) return 0.0;
        v6 = signedTetVolume6(p(0),p(1),p(3),p(4))
           + signedTetVolume6(p(1),p(2),p(3),p(6))
           + signedTetVolume6(p(1),p(3),p(4),p(6))
           + signedTetVolume6(p(1),p(4),p(5),p(6))
           + signedTetVolume6(p(3),p(4),p(6),p(7));
        break;
    case CellFamily::Prism:
        if (cell.nodeTags.size() < 6) return 0.0;
        v6 = signedTetVolume6(p(0),p(1),p(2),p(3))
           + signedTetVolume6(p(1),p(4),p(2),p(3))
           + signedTetVolume6(p(2),p(4),p(5),p(3));
        break;
    case CellFamily::Pyramid:
        if (cell.nodeTags.size() < 5) return 0.0;
        v6 = signedTetVolume6(p(0),p(1),p(2),p(4))
           + signedTetVolume6(p(0),p(2),p(3),p(4));
        break;
    default:
        return 0.0;
    }
    return v6 / 6.0;
}

bool MeshQualityAll::isCellCenterValid(const Cell& cell) const
{
    const Vec3 c = cellCenter(cell);
    return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z);
}

bool MeshQualityAll::isFaceCenterValid(const Face& face) const
{
    const Vec3 c = faceCenter(face);
    return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z);
}

double MeshQualityAll::calcAspectRatio(const Cell& cell) const
{
    const auto edges = localEdges(cell.family);
    if (edges.empty()) return std::numeric_limits<double>::infinity();
    double maxEdge = 0.0;
    for (const auto& e : edges)
    {
        const double l = (getNodeCoord(cell.nodeTags[e.first]) - getNodeCoord(cell.nodeTags[e.second])).length();
        maxEdge = std::max(maxEdge, l);
    }
    const double vol = std::abs(cellVolume(cell));
    if (vol <= EPS) return std::numeric_limits<double>::infinity();
    const double characteristic = std::cbrt(vol);
    return characteristic > EPS ? maxEdge / characteristic : std::numeric_limits<double>::infinity();
}

double MeshQualityAll::calcSkewness(const Face& face) const
{
    if (face.ownerCell < 0 || face.neighborCell < 0) return 0.0;
    const Vec3 fc = faceCenter(face);
    const Vec3 c1 = cellCenter(m_cells[static_cast<std::size_t>(face.ownerCell)]);
    const Vec3 c2 = cellCenter(m_cells[static_cast<std::size_t>(face.neighborCell)]);
    const Vec3 d = c2 - c1;
    const Vec3 n = faceUnitNormal(face);
    const double dLen = d.length();
    const double denom = d.dot(n);
    if (dLen <= EPS || std::abs(denom) <= EPS) return 1.0;
    const Vec3 intersection = c1 + d * ((fc - c1).dot(n) / denom);
    return (fc - intersection).length() / dLen;
}

double MeshQualityAll::calcNonOrthogonality(const Face& face) const
{
    if (face.ownerCell < 0 || face.neighborCell < 0) return 0.0;
    const Vec3 d = (cellCenter(m_cells[static_cast<std::size_t>(face.neighborCell)]) -
                    cellCenter(m_cells[static_cast<std::size_t>(face.ownerCell)])).normalized();
    const Vec3 n = faceUnitNormal(face);
    if (d.length() <= EPS || n.length() <= EPS) return 90.0;
    return std::acos(std::max(0.0, std::min(1.0, std::abs(d.dot(n))))) * RAD2DEG;
}

double MeshQualityAll::calcOrthogonalQuality(const Face& face) const
{
    return std::max(0.0, std::cos(calcNonOrthogonality(face) / RAD2DEG));
}

double MeshQualityAll::calcFacePyramidVolume(const Face& face, const Cell& cell) const
{
    const Vec3 fc = faceCenter(face);
    const Vec3 cc = cellCenter(cell);
    return (fc - cc).dot(orientedFaceNormal(face, cell)) / 3.0;
}

double MeshQualityAll::calcPyramidVolumeRatio(const Cell& cell) const
{
    const double vol = std::abs(cellVolume(cell));
    if (vol <= EPS || cell.faceIndices.empty()) return 0.0;
    double minP = std::numeric_limits<double>::infinity();
    for (const auto idx : cell.faceIndices)
        minP = std::min(minP, std::max(0.0, calcFacePyramidVolume(m_faces[idx], cell)));
    return std::isfinite(minP) ? minP / vol : 0.0;
}

double MeshQualityAll::scaledTetJacobian(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) const
{
    const Vec3 e1 = b - a, e2 = c - a, e3 = d - a;
    const double denom = e1.length() * e2.length() * e3.length();
    return denom > EPS ? e1.dot(e2.cross(e3)) / denom : -1.0;
}

double MeshQualityAll::calcMinJacobian(const Cell& cell) const
{
    const auto p = [&](int i) { return getNodeCoord(cell.nodeTags[static_cast<std::size_t>(i)]); };
    if (cell.family == CellFamily::Tetrahedron && cell.nodeTags.size() >= 4)
    {
        // Evaluate at all four vertices, not only vertex 0. A right tetra
        // can report 1 at vertex 0 even though its other corners are skewed.
        // The order of the three incident edges preserves the signed volume.
        return std::min({
            scaledTetJacobian(p(0), p(1), p(2), p(3)),
            scaledTetJacobian(p(1), p(0), p(3), p(2)),
            scaledTetJacobian(p(2), p(0), p(1), p(3)),
            scaledTetJacobian(p(3), p(0), p(2), p(1))});
    }

    if (cell.family == CellFamily::Hexahedron && cell.nodeTags.size() >= 8)
    {
        // 标准八节点 Hex 的自然坐标；在 8 个角点计算 trilinear scaled Jacobian。
        static constexpr int S[8][3] = {
            {-1,-1,-1},{ 1,-1,-1},{ 1, 1,-1},{-1, 1,-1},
            {-1,-1, 1},{ 1,-1, 1},{ 1, 1, 1},{-1, 1, 1}
        };
        double minJ = std::numeric_limits<double>::infinity();
        for (int q = 0; q < 8; ++q)
        {
            const double xi = static_cast<double>(S[q][0]);
            const double eta = static_cast<double>(S[q][1]);
            const double zeta = static_cast<double>(S[q][2]);
            Vec3 dx, de, dz;
            for (int i = 0; i < 8; ++i)
            {
                const double sx = static_cast<double>(S[i][0]);
                const double se = static_cast<double>(S[i][1]);
                const double sz = static_cast<double>(S[i][2]);
                const double dNdx = sx * (1.0 + eta * se) * (1.0 + zeta * sz) / 8.0;
                const double dNde = se * (1.0 + xi * sx) * (1.0 + zeta * sz) / 8.0;
                const double dNdz = sz * (1.0 + xi * sx) * (1.0 + eta * se) / 8.0;
                const Vec3 pi = p(i);
                dx += pi * dNdx; de += pi * dNde; dz += pi * dNdz;
            }
            const double denom = dx.length() * de.length() * dz.length();
            const double j = denom > EPS ? dx.dot(de.cross(dz)) / denom : -1.0;
            minJ = std::min(minJ, j);
        }
        return std::isfinite(minJ) ? minJ : -1.0;
    }

    if (cell.family == CellFamily::Prism && cell.nodeTags.size() >= 6)
    {
        return std::min({scaledTetJacobian(p(0),p(1),p(2),p(3)),
                         scaledTetJacobian(p(1),p(4),p(2),p(3)),
                         scaledTetJacobian(p(2),p(4),p(5),p(3))});
    }

    if (cell.family == CellFamily::Pyramid && cell.nodeTags.size() >= 5)
    {
        return std::min(scaledTetJacobian(p(0),p(1),p(2),p(4)),
                        scaledTetJacobian(p(0),p(2),p(3),p(4)));
    }
    return -1.0;
}

void MeshQualityAll::calcFaceAngles(const Face& face, double& minAngle, double& maxAngle) const
{
    minAngle = 0.0; maxAngle = 0.0;
    const std::size_t n = face.nodeTags.size();
    if (n < 3) return;
    minAngle = 360.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const Vec3 a = getNodeCoord(face.nodeTags[(i + n - 1) % n]) - getNodeCoord(face.nodeTags[i]);
        const Vec3 b = getNodeCoord(face.nodeTags[(i + 1) % n]) - getNodeCoord(face.nodeTags[i]);
        const double denom = a.length() * b.length();
        if (denom <= EPS) { minAngle = 0.0; maxAngle = 180.0; return; }
        const double angle = std::acos(clampUnit(a.dot(b) / denom)) * RAD2DEG;
        minAngle = std::min(minAngle, angle);
        maxAngle = std::max(maxAngle, angle);
    }
}

double MeshQualityAll::calcEdgeRatio(const Cell& cell) const
{
    const auto edges = localEdges(cell.family);
    if (edges.empty()) return std::numeric_limits<double>::infinity();
    double minLen = std::numeric_limits<double>::infinity();
    double maxLen = 0.0;
    for (const auto& e : edges)
    {
        const double l = (getNodeCoord(cell.nodeTags[e.first]) - getNodeCoord(cell.nodeTags[e.second])).length();
        minLen = std::min(minLen, l);
        maxLen = std::max(maxLen, l);
    }
    return minLen > EPS ? maxLen / minLen : std::numeric_limits<double>::infinity();
}

double MeshQualityAll::calcWarpage(const Face& face) const
{
    if (face.nodeTags.size() != 4) return 0.0;
    const Vec3 p0 = getNodeCoord(face.nodeTags[0]);
    const Vec3 p1 = getNodeCoord(face.nodeTags[1]);
    const Vec3 p2 = getNodeCoord(face.nodeTags[2]);
    const Vec3 p3 = getNodeCoord(face.nodeTags[3]);
    const Vec3 n1 = (p1 - p0).cross(p2 - p0).normalized();
    const Vec3 n2 = (p2 - p0).cross(p3 - p0).normalized();
    if (n1.length() <= EPS || n2.length() <= EPS) return 180.0;
    // 共面时两个三角法向同向 => 0°。
    return std::acos(clampUnit(n1.dot(n2))) * RAD2DEG;
}

double MeshQualityAll::calcTwist(const Cell& cell) const
{
    double maxWarp = 0.0;
    for (const auto idx : cell.faceIndices) maxWarp = std::max(maxWarp, calcWarpage(m_faces[idx]));
    return maxWarp;
}

bool MeshQualityAll::isFaceConcave(const Face& face) const
{
    if (face.nodeTags.size() < 4) return false; // 三角形必为凸（忽略退化）
    const Vec3 n = faceNormal(face).normalized();
    if (n.length() <= EPS) return true;
    int sign = 0;
    const std::size_t count = face.nodeTags.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const Vec3 p0 = getNodeCoord(face.nodeTags[(i + count - 1) % count]);
        const Vec3 p1 = getNodeCoord(face.nodeTags[i]);
        const Vec3 p2 = getNodeCoord(face.nodeTags[(i + 1) % count]);
        const double turn = (p1 - p0).cross(p2 - p1).dot(n);
        if (std::abs(turn) <= 1e-12) continue;
        const int current = turn > 0.0 ? 1 : -1;
        if (sign == 0) sign = current;
        else if (sign != current) return true;
    }
    return false;
}

bool MeshQualityAll::isCellClosed(const Cell& cell) const
{
    const std::size_t expectedFaces = localFaces(cell.family).size();
    if (expectedFaces == 0 || cell.faceIndices.size() != expectedFaces) return false;
    Vec3 vectorArea;
    double scalarArea = 0.0;
    for (const auto idx : cell.faceIndices)
    {
        const Vec3 n = orientedFaceNormal(m_faces[idx], cell);
        vectorArea += n;
        scalarArea += n.length();
    }
    return scalarArea > EPS && vectorArea.length() <= std::max(1e-10, scalarArea * 1e-8);
}

std::size_t MeshQualityAll::checkUnusedNodes() const
{
    std::size_t count = 0;
    for (const auto tag : m_allNodeTags)
        if (m_usedNodeTags.find(tag) == m_usedNodeTags.end()) ++count;
    return count;
}

bool MeshQualityAll::checkBoundaryIntegrity() const
{
    std::unordered_map<std::string, int> boundaryEdgeCount;
    bool hasBoundary = false;
    for (const auto& f : m_faces)
    {
        if (f.incidenceCount != 1) continue;
        hasBoundary = true;
        if (f.nodeTags.size() < 3) return false;
        for (std::size_t i = 0; i < f.nodeTags.size(); ++i)
            ++boundaryEdgeCount[makeEdgeKey(f.nodeTags[i], f.nodeTags[(i + 1) % f.nodeTags.size()])];
    }
    if (!hasBoundary) return false;
    for (const auto& item : boundaryEdgeCount)
        if (item.second != 2) return false;
    for (const auto& f : m_faces)
        if (f.incidenceCount > 2) return false;
    return true;
}

double MeshQualityAll::calcCellQuality(const Cell& cell) const
{
    const double jac = calcMinJacobian(cell);
    const double edgeRatio = calcEdgeRatio(cell);
    if (!std::isfinite(jac) || !std::isfinite(edgeRatio) || jac <= 0.0 || edgeRatio <= 0.0) return 0.0;
    const double jacScore = std::max(0.0, std::min(1.0, jac));
    const double edgeScore = 1.0 / std::max(1.0, edgeRatio);
    return std::sqrt(jacScore * edgeScore);
}
