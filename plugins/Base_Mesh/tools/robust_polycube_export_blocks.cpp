#include <ultimaille/all.h>

#include <deformation/tools.h>
#include <deformation/deformation.h>
#include <quantization/blockExtraction.h>
#include <quantization/chartCleaning.h>
#include <quantization/dataStructure.h>
#include <utils/trace.h>

#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>

using namespace UM;
using namespace rb_data_structure;

#define FOR(i, n) for (int i = 0; i < int(n); ++i)

static bool load_surface_flagging(const std::string& filename, Triangles& surf, FacetAttribute<int>& flag)
{
    std::ifstream ifs(filename);
    if (!ifs.is_open())
    {
        std::cerr << "Unable to open flagging file: " << filename << '\n';
        return false;
    }
    FOR(f, surf.nfacets())
    {
        if (!(ifs >> flag[f]))
        {
            std::cerr << "Flagging file has fewer entries than surface facets.\n";
            return false;
        }
    }
    return true;
}

static bool write_blocks(const std::string& filename,
                         const Block_decomposition& blocks,
                         const Sorted_charts& charts)
{
    std::ofstream out(filename);
    if (!out.is_open())
    {
        std::cerr << "Unable to open block output: " << filename << '\n';
        return false;
    }

    out << std::setprecision(17);
    out << "POLYCUBE_BLOCKS 1\n";
    out << "POINTS " << blocks.m.nverts() << "\n";
    FOR(v, blocks.m.nverts())
    {
        const vec3& p = blocks.m.points[v];
        const vec3& bc = blocks.block_coord[v];
        const vec3& fc = blocks.float_coord[v];
        const vec3& ic = blocks.int_coord[v];
        out << p[0] << ' ' << p[1] << ' ' << p[2] << ' '
            << bc[0] << ' ' << bc[1] << ' ' << bc[2] << ' '
            << fc[0] << ' ' << fc[1] << ' ' << fc[2] << ' '
            << ic[0] << ' ' << ic[1] << ' ' << ic[2] << '\n';
    }

    out << "BLOCKS " << blocks.m.ncells() << "\n";
    FOR(c, blocks.m.ncells())
    {
        FOR(cv, 8) out << blocks.m.vert(c, cv) << ' ';
        out << blocks.cell_volume[c] << '\n';
    }

    out << "FACES " << (blocks.m.ncells() * 6) << "\n";
    FOR(c, blocks.m.ncells())
    {
        FOR(cf, 6)
        {
            out << c << ' ' << cf << ' '
                << blocks.bnd_chart_id[6 * c + cf] << ' '
                << blocks.issuing_chart_id[6 * c + cf] << '\n';
        }
    }

    out << "CHARTS " << charts.size() << "\n";
    FOR(c, charts.size())
        out << charts[c].id << ' ' << charts[c].dim << ' ' << charts[c].value << '\n';

    out << "END\n";
    return true;
}

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        std::cerr << "Usage: " << argv[0] << " surface.mesh labeling.txt blocks.pblock\n";
        return 1;
    }

    Trace::initialize();

    const std::string inputname = argv[1];
    const std::string flaggingname = argv[2];
    const std::string outputname = argv[3];

    Triangles surf;
    read_by_extension(inputname, surf);
    if (surf.nfacets() == 0)
    {
        std::cerr << "Input surface is empty.\n";
        Trace::conclude();
        return 2;
    }

    FacetAttribute<int> flag(surf);
    if (!load_surface_flagging(flaggingname, surf, flag))
    {
        Trace::conclude();
        return 3;
    }

    // The exact same deformation/block-extraction path used by rb_fromscratch,
    // but intentionally stop before quantization so Base_Mesh can show/edit the
    // coarse Polycube block topology first.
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
        std::cerr << "Flagging is locally invalid; block extraction stopped.\n";
        Trace::conclude();
        return 4;
    }

    Sorted_charts charts;
    compute_charts(m, polycuboid, cfflags, charts);

    Block_decomposition blocks;
    chart_voxelisation(m, polycuboid, charts, blocks);
    if (blocks.m.ncells() == 0)
    {
        std::cerr << "Polycube block extraction produced zero blocks.\n";
        Trace::conclude();
        return 5;
    }

    // chart_voxelisation maps block vertices back to the normalized input domain.
    // Bring only the display geometry back to the original CAD coordinates; keep
    // block_coord/float_coord/int_coord in Polycube parameter coordinates.
    scale_back(blocks.m, scale, shift);

    if (!write_blocks(outputname, blocks, charts))
    {
        Trace::conclude();
        return 6;
    }

    std::cout << "CAE_POLYCUBE_BLOCKS blocks=" << blocks.m.ncells()
              << " points=" << blocks.m.nverts()
              << " charts=" << charts.size() << '\n';
    Trace::conclude();
    return 0;
}
