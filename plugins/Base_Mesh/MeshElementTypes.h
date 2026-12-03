#pragma once

#include <vtkCellType.h>

namespace MeshElementTypes
{
struct Info
{
    int gmshType = 0;
    int dim = -1;
    int order = 0;
    int gmshNodeCount = 0;
    int vtkType = -1;
    int vtkNodeCount = 0; // may be primary-node count when an exact VTK cell is unavailable
    // Solver KETYPE, not a VTK/Gmsh type number. 0 means the CAE can display
    // the cell but the connected SOLVER has no directly compatible element.
    // The mapping is aligned with SOLVER/KEATT_CON.DAT:
    //   1 Line2, 2 Line3, 3 Quad4, 5 Quad8, 6 Hex8,
    //   29 Quad9, 31 Tri3, 32 Tri6, 35 Tet4, 37 Hex20.
    int ketype = 0;
    const char* name = "Unknown";
    bool linearized = false;
};

inline bool fromGmsh(int type, Info& out)
{
    switch (type)
    {
    case 15: out = {15, 0, 1, 1, VTK_VERTEX, 1, 0, "Point1", false}; return true;
    case 1:  out = {1, 1, 1, 2, VTK_LINE, 2, 1, "Line2", false}; return true;
    case 8:  out = {8, 1, 2, 3, VTK_QUADRATIC_EDGE, 3, 2, "Line3", false}; return true;

    case 2:  out = {2, 2, 1, 3, VTK_TRIANGLE, 3, 31, "Tri3", false}; return true;
    case 9:  out = {9, 2, 2, 6, VTK_QUADRATIC_TRIANGLE, 6, 32, "Tri6", false}; return true;
    case 3:  out = {3, 2, 1, 4, VTK_QUAD, 4, 3, "Quad4", false}; return true;
    case 16: out = {16, 2, 2, 8, VTK_QUADRATIC_QUAD, 8, 5, "Quad8", false}; return true;
    case 10: out = {10, 2, 2, 9, VTK_BIQUADRATIC_QUAD, 9, 29, "Quad9", false}; return true;

    case 4:  out = {4, 3, 1, 4, VTK_TETRA, 4, 35, "Tet4", false}; return true;
    // SOLVER has no Tet10 KETYPE (KETYPE 36 is a 14-node 6-face solid, not Tet10).
    case 11: out = {11, 3, 2, 10, VTK_QUADRATIC_TETRA, 10, 0, "Tet10", false}; return true;
    case 5:  out = {5, 3, 1, 8, VTK_HEXAHEDRON, 8, 6, "Hex8", false}; return true;
    case 17: out = {17, 3, 2, 20, VTK_QUADRATIC_HEXAHEDRON, 20, 37, "Hex20", false}; return true;
    case 12: out = {12, 3, 2, 27, VTK_TRIQUADRATIC_HEXAHEDRON, 27, 0, "Hex27", false}; return true;

    case 6:  out = {6, 3, 1, 6, VTK_WEDGE, 6, 0, "Prism6", false}; return true;
    case 18: out = {18, 3, 2, 15, VTK_QUADRATIC_WEDGE, 15, 0, "Prism15", false}; return true;
    case 13: out = {13, 3, 2, 18, VTK_BIQUADRATIC_QUADRATIC_WEDGE, 18, 0, "Prism18", false}; return true;

    case 7:  out = {7, 3, 1, 5, VTK_PYRAMID, 5, 0, "Pyramid5", false}; return true;
    case 19: out = {19, 3, 2, 13, VTK_QUADRATIC_PYRAMID, 13, 0, "Pyramid13", false}; return true;
    // Gmsh Pyramid14 has no portable exact VTK 9.2 equivalent used by this
    // application. Import its five primary nodes instead of dropping the cell.
    case 14: out = {14, 3, 2, 14, VTK_PYRAMID, 5, 0, "Pyramid14", true}; return true;
    default: return false;
    }
}

inline bool fromVtk(int vtkType, int nodeCount, int& ketype)
{
    ketype = 0;
    switch (vtkType)
    {
    case VTK_LINE: ketype = 1; return nodeCount == 2;
    case VTK_QUADRATIC_EDGE: ketype = 2; return nodeCount == 3;
    case VTK_TRIANGLE: ketype = 31; return nodeCount == 3;
    case VTK_QUADRATIC_TRIANGLE: ketype = 32; return nodeCount == 6;
    case VTK_QUAD: ketype = 3; return nodeCount == 4;
    case VTK_QUADRATIC_LINEAR_QUAD: ketype = 4; return nodeCount == 6;
    case VTK_QUADRATIC_QUAD: ketype = 5; return nodeCount == 8;
    case VTK_BIQUADRATIC_QUAD: ketype = 29; return nodeCount == 9;
    case VTK_TETRA: ketype = 35; return nodeCount == 4;
    case VTK_QUADRATIC_TETRA: ketype = 0; return nodeCount == 10;
    case VTK_HEXAHEDRON: ketype = 6; return nodeCount == 8;
    case VTK_QUADRATIC_HEXAHEDRON: ketype = 37; return nodeCount == 20;
    case VTK_TRIQUADRATIC_HEXAHEDRON: ketype = 0; return nodeCount == 27;
    case VTK_WEDGE: ketype = 0; return nodeCount == 6;
    case VTK_QUADRATIC_WEDGE: ketype = 0; return nodeCount == 15;
    case VTK_BIQUADRATIC_QUADRATIC_WEDGE: ketype = 0; return nodeCount == 18;
    case VTK_PYRAMID: ketype = 0; return nodeCount == 5;
    case VTK_QUADRATIC_PYRAMID: ketype = 0; return nodeCount == 13;
    default: return false;
    }
}

inline bool gmshTypeFromVtk(int vtkType, int nodeCount, int& gmshType)
{
    gmshType = 0;
    switch (vtkType)
    {
    case VTK_VERTEX: gmshType = 15; return nodeCount == 1;
    case VTK_LINE: gmshType = 1; return nodeCount == 2;
    case VTK_QUADRATIC_EDGE: gmshType = 8; return nodeCount == 3;
    case VTK_TRIANGLE: gmshType = 2; return nodeCount == 3;
    case VTK_QUADRATIC_TRIANGLE: gmshType = 9; return nodeCount == 6;
    case VTK_QUAD: gmshType = 3; return nodeCount == 4;
    case VTK_QUADRATIC_QUAD: gmshType = 16; return nodeCount == 8;
    case VTK_BIQUADRATIC_QUAD: gmshType = 10; return nodeCount == 9;
    case VTK_TETRA: gmshType = 4; return nodeCount == 4;
    case VTK_QUADRATIC_TETRA: gmshType = 11; return nodeCount == 10;
    case VTK_HEXAHEDRON: gmshType = 5; return nodeCount == 8;
    case VTK_QUADRATIC_HEXAHEDRON: gmshType = 17; return nodeCount == 20;
    case VTK_TRIQUADRATIC_HEXAHEDRON: gmshType = 12; return nodeCount == 27;
    case VTK_WEDGE: gmshType = 6; return nodeCount == 6;
    case VTK_QUADRATIC_WEDGE: gmshType = 18; return nodeCount == 15;
    case VTK_BIQUADRATIC_QUADRATIC_WEDGE: gmshType = 13; return nodeCount == 18;
    case VTK_PYRAMID: gmshType = 7; return nodeCount == 5;
    case VTK_QUADRATIC_PYRAMID: gmshType = 19; return nodeCount == 13;
    default: return false;
    }
}

// Return the Gmsh-local node position that should be placed at a given VTK
// local node position. Gmsh and VTK use different conventions for a small
// set of cells; applying these permutations prevents twisted high-order cells.
inline int gmshNodeIndexForVtk(int gmshType, int vtkLocalIndex)
{
    static constexpr int wedge6[] = {0, 2, 1, 3, 5, 4};
    static constexpr int tet10[] = {0, 1, 2, 3, 4, 5, 6, 7, 9, 8};
    static constexpr int hex20[] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 11, 13, 9, 16, 18, 19, 17, 10, 12, 14, 15
    };
    static constexpr int hex27[] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 11, 13, 9, 16, 18, 19, 17, 10, 12, 14, 15,
        22, 23, 21, 24, 20, 25, 26
    };
    static constexpr int wedge15[] = {
        0, 1, 2, 3, 4, 5, 6, 9, 7, 12, 14, 13, 8, 10, 11
    };
    static constexpr int pyramid13[] = {0, 1, 2, 3, 4, 5, 8, 10, 6, 7, 9, 11, 12};

    switch (gmshType)
    {
    case 6:  return (vtkLocalIndex >= 0 && vtkLocalIndex < 6) ? wedge6[vtkLocalIndex] : vtkLocalIndex;
    case 11: return (vtkLocalIndex >= 0 && vtkLocalIndex < 10) ? tet10[vtkLocalIndex] : vtkLocalIndex;
    case 17: return (vtkLocalIndex >= 0 && vtkLocalIndex < 20) ? hex20[vtkLocalIndex] : vtkLocalIndex;
    case 12: return (vtkLocalIndex >= 0 && vtkLocalIndex < 27) ? hex27[vtkLocalIndex] : vtkLocalIndex;
    case 18: return (vtkLocalIndex >= 0 && vtkLocalIndex < 15) ? wedge15[vtkLocalIndex] : vtkLocalIndex;
    case 19: return (vtkLocalIndex >= 0 && vtkLocalIndex < 13) ? pyramid13[vtkLocalIndex] : vtkLocalIndex;
    default: return vtkLocalIndex;
    }
}

// Inverse of gmshNodeIndexForVtk(): return the VTK-local position that
// should be written at a given Gmsh-local node position. This is used when a
// displayed VTK grid is copied into a temporary Gmsh discrete model for
// quality evaluation.
inline int vtkNodeIndexForGmsh(int gmshType, int gmshLocalIndex)
{
    Info info;
    if (!fromGmsh(gmshType, info) || gmshLocalIndex < 0 || gmshLocalIndex >= info.gmshNodeCount)
        return gmshLocalIndex;
    // Exact VTK representations contain all Gmsh nodes. Linearized import
    // (currently Pyramid14) cannot be reconstructed and is intentionally not
    // reported by gmshTypeFromVtk().
    for (int vtkLocal = 0; vtkLocal < info.vtkNodeCount; ++vtkLocal)
        if (gmshNodeIndexForVtk(gmshType, vtkLocal) == gmshLocalIndex)
            return vtkLocal;
    return gmshLocalIndex;
}

inline int dimensionFromKetype(int ketype)
{
    switch (ketype)
    {
    case 1: case 2: case 10: case 21: return 1;
    case 3: case 4: case 5: case 11: case 12: case 29:
    case 31: case 32: case 33: case 34: return 2;
    case 6: case 9: case 13: case 17: case 35: case 36:
    case 37: case 38: return 3;
    default: return 0;
    }
}
} // namespace MeshElementTypes
