#include <ultimaille/all.h>

#include <deformation/tools.h>
#include <deformation/deformation.h>
#include <quantization/blockExtraction.h>
#include <quantization/chartCleaning.h>
#include <quantization/dataStructure.h>
#include <quantization/quantization.h>
#include <quantization/inversion.h>
#include <post_processing/pillowing.h>
#include <post_processing/CADaware_hexsmoothing.h>
#include <utils/trace.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <queue>
#include <string>
#include <vector>

using namespace UM;
using namespace rb_data_structure;
#define FOR(i, n) for (int i = 0; i < int(n); ++i)

static bool load_surface_flagging(const std::string& filename, Triangles& surf, FacetAttribute<int>& flag)
{
    std::ifstream ifs(filename);
    if (!ifs.is_open()) return false;
    FOR(f, surf.nfacets()) if (!(ifs >> flag[f])) return false;
    return true;
}

static bool load_block_edits(const std::string& filename, int blockCount,
                             std::vector<std::array<int, 3>>& requested)
{
    requested.assign(blockCount, {0, 0, 0});
    if (filename.empty()) return true;
    std::ifstream in(filename);
    if (!in.is_open())
    {
        std::cerr << "Unable to open CAE Polycube edit spec: " << filename << '\n';
        return false;
    }
    std::string magic, section;
    int version = 0, n = 0;
    in >> magic >> version;
    if (magic != "POLYCUBE_EDIT" || version != 1)
    {
        std::cerr << "Invalid CAE Polycube edit header.\n";
        return false;
    }
    in >> section >> n;
    if (section != "BLOCKS" || n != blockCount)
    {
        std::cerr << "Polycube edit Block count mismatch: edit=" << n << " actual=" << blockCount << '\n';
        return false;
    }
    FOR(i, n)
    {
        int id = -1, nx = 0, ny = 0, nz = 0;
        in >> id >> nx >> ny >> nz;
        if (!in || id < 0 || id >= blockCount || nx < 0 || ny < 0 || nz < 0)
        {
            std::cerr << "Invalid Polycube edit row " << i << '\n';
            return false;
        }
        requested[id] = {nx, ny, nz};
    }
    return true;
}

struct GraphEdge { int to = -1; int delta = 0; };

static bool apply_block_interval_constraints(const Sorted_charts& charts,
                                             Block_decomposition& blocks,
                                             const std::vector<std::array<int, 3>>& requested)
{
    if (int(requested.size()) != blocks.m.ncells()) return false;

    // quantize() has already created a valid default integer embedding. Read one
    // integer coordinate for every issuing Chart; unspecified Block directions keep
    // these default interval counts.
    const int unset = std::numeric_limits<int>::min();
    std::vector<int> defaultCoord(charts.size(), unset);
    FOR(c, blocks.m.ncells()) FOR(cf, 6)
    {
        const int ch = blocks.issuing_chart_id[6 * c + cf];
        if (ch < 0 || ch >= charts.size()) continue;
        const int dim = charts[ch].dim;
        const int v = blocks.m.facet_vert(c, cf, 0);
        const int q = int(std::lround(blocks.int_coord[v][dim]));
        if (defaultCoord[ch] == unset) defaultCoord[ch] = q;
    }
    FOR(ch, charts.size())
        if (defaultCoord[ch] == unset)
            defaultCoord[ch] = int(std::lround(charts[ch].value));

    std::vector<std::vector<GraphEdge>> graph(charts.size());
    int overrideCount = 0;

    // A Block interval is really a distance between two shared issuing Charts.
    // Several coarse Blocks can reference the same Chart pair.  An edit on one of
    // them therefore changes that shared interval globally; an "Auto" sibling must
    // adapt instead of pinning the old automatic value and creating a false conflict.
    struct PairConstraint
    {
        int count = 1;
        int explicitCount = 0;
    };
    std::array<std::map<std::pair<int, int>, PairConstraint>, 3> pairConstraints;
    FOR(c, blocks.m.ncells()) FOR(dim, 3)
    {
        int a = blocks.issuing_chart_id[6 * c + 2 * dim + 0];
        int b = blocks.issuing_chart_id[6 * c + 2 * dim + 1];
        if (a < 0 || a >= charts.size() || b < 0 || b >= charts.size() || charts[a].dim != dim || charts[b].dim != dim)
        {
            std::cerr << "Invalid issuing Chart on Block " << c << " dim " << dim << '\n';
            return false;
        }
        int low = a, high = b;
        if (charts[low].value > charts[high].value) std::swap(low, high);
        const auto key = std::make_pair(low, high);
        int automaticCount = std::abs(defaultCoord[high] - defaultCoord[low]);
        if (automaticCount < 1) automaticCount = 1;
        auto [it, inserted] = pairConstraints[dim].emplace(key, PairConstraint{automaticCount, 0});
        if (!inserted && it->second.explicitCount == 0)
            it->second.count = automaticCount;

        const int userCount = requested[c][dim];
        if (userCount > 0)
        {
            if (it->second.explicitCount > 0 && it->second.explicitCount != userCount)
            {
                std::cerr << "Conflicting explicit counts on shared Chart interval C"
                          << low << "-C" << high << ": " << it->second.explicitCount
                          << " vs " << userCount << '\n';
                return false;
            }
            if (it->second.explicitCount == 0) ++overrideCount;
            it->second.explicitCount = userCount;
            it->second.count = userCount;
        }
    }
    FOR(dim, 3)
    {
        for (const auto& kv : pairConstraints[dim])
        {
            const int low = kv.first.first;
            const int high = kv.first.second;
            const int count = kv.second.count;
            graph[low].push_back({high, count});
            graph[high].push_back({low, -count});
        }
    }

    std::vector<int> coord(charts.size(), unset);
    FOR(dim, 3)
    {
        FOR(r, charts.nb_charts(dim))
        {
            const int root = charts.ranked(dim, r);
            if (coord[root] != unset) continue;
            coord[root] = defaultCoord[root];
            std::queue<int> q;
            q.push(root);
            while (!q.empty())
            {
                const int u = q.front(); q.pop();
                for (const GraphEdge& e : graph[u])
                {
                    const int proposed = coord[u] + e.delta;
                    if (coord[e.to] == unset)
                    {
                        coord[e.to] = proposed;
                        q.push(e.to);
                    }
                    else if (coord[e.to] != proposed)
                    {
                        std::cerr << "Conflicting Block interval constraints between Charts "
                                  << u << " and " << e.to << ": existing=" << coord[e.to]
                                  << " proposed=" << proposed << '\n';
                        return false;
                    }
                }
            }
        }

        // Polycube global order cannot be inverted by a local user edit.
        FOR(r, charts.nb_charts(dim) - 1)
        {
            const int c0 = charts.ranked(dim, r);
            const int c1 = charts.ranked(dim, r + 1);
            if (coord[c1] <= coord[c0])
            {
                std::cerr << "Edited integer coordinates violate global Chart order in dim " << dim
                          << ": C" << c0 << "=" << coord[c0] << ", C" << c1 << "=" << coord[c1] << '\n';
                return false;
            }
        }
    }

    FOR(v, blocks.m.nverts()) FOR(dim, 3)
    {
        const int rank = int(std::lround(blocks.block_coord[v][dim]));
        if (rank < 0 || rank >= charts.nb_charts(dim))
        {
            std::cerr << "Invalid Block vertex Chart rank.\n";
            return false;
        }
        const int ch = charts.ranked(dim, rank);
        blocks.int_coord[v][dim] = coord[ch];
    }

    std::cout << "CAE_POLYCUBE_EDITS overrides=" << overrideCount << '\n';
    FOR(c, blocks.m.ncells())
    {
        std::cout << "CAE_BLOCK_INTERVALS block=" << c;
        FOR(dim, 3)
        {
            int a = blocks.issuing_chart_id[6 * c + 2 * dim + 0];
            int b = blocks.issuing_chart_id[6 * c + 2 * dim + 1];
            std::cout << ' ' << std::abs(coord[a] - coord[b]);
        }
        std::cout << '\n';
    }
    return true;
}

int main(int argc, char** argv)
{
    if (argc < 6)
    {
        std::cerr << "Usage: " << argv[0]
                  << " surface.mesh labeling.txt output_hex.mesh elementSizing edits.txt\n";
        return 1;
    }
    Trace::initialize();

    const std::string inputname = argv[1];
    const std::string flaggingname = argv[2];
    const std::string outputname = argv[3];
    const double elementSizing = std::stod(argv[4]);
    const std::string editname = argv[5];
    if (!(elementSizing > 0.0)) return 2;
    const double scaling = 1.0 / elementSizing;

    Triangles surf;
    read_by_extension(inputname, surf);
    if (surf.nfacets() == 0)
    {
        std::cerr << "Input surface is empty.\n";
        return 3;
    }
    FacetAttribute<int> flag(surf);
    if (!load_surface_flagging(flaggingname, surf, flag))
    {
        std::cerr << "Unable to read surface flagging.\n";
        return 4;
    }

    auto [scale, shift] = center_and_normalise_mesh(surf);
    Tetrahedra m;
    CellAttribute<int> inside(m);
    CellFacetAttribute<int> cfflags(m);
    put_model_in_box(surf, flag, m, cfflags, inside);

    PointAttribute<vec3> U(m);
    cube_cover(m, cfflags, U);
    correct_param(m, cfflags, U);
    remove_outerbox(m, cfflags, inside);

    Tetrahedra polycuboid;
    *polycuboid.points.data = U.ptr->data;
    polycuboid.cells = m.cells;
    if (!cleanflags(m, polycuboid, cfflags))
    {
        std::cerr << "Flagging is locally invalid.\n";
        return 5;
    }

    Sorted_charts charts;
    compute_charts(m, polycuboid, cfflags, charts);
    Block_decomposition blocks;
    chart_voxelisation(m, polycuboid, charts, blocks);
    if (blocks.m.ncells() == 0) return 6;

    // First run the reference MILP-less quantizer. User edits are expressed as exact Block
    // interval constraints on top of this valid automatic integer embedding; this keeps
    // the CAE bridge independent of optional CPLEX/Gurobi/GLPK command-line solvers.
    MILPless_quantize(charts, blocks, scaling);

    std::vector<std::array<int, 3>> requested;
    if (!load_block_edits(editname, blocks.m.ncells(), requested)) return 7;
    if (!apply_block_interval_constraints(charts, blocks, requested)) return 8;

    Final_mesh hexmesh;
    inverse(m, polycuboid, charts, blocks, hexmesh);
    if (hexmesh.m.ncells() == 0)
    {
        std::cerr << "Inverse mapping produced zero Hex cells.\n";
        return 9;
    }

    // Keep the reference pipeline behavior after quantization. Requested Block
    // counts refer to the coarse quantization before this boundary pillow layer.
    add_a_pillow(hexmesh.m, hexmesh.original_bloc);
    smooth(hexmesh.m, surf, 1);
    scale_back(hexmesh.m, scale, shift);
    write_by_extension(outputname, hexmesh.m, { {},{},{},{} });

    std::cout << "CAE_POLYCUBE_EDITED_HEX hexes=" << hexmesh.m.ncells() << '\n';
    Trace::conclude();
    return 0;
}
