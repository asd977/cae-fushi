#include "ReactorTemplateBuilder.h"

#include "GeometryBuildUtils.h"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
constexpr double kEps = 1.0e-9;
constexpr double kSqrt3 = 1.7320508075688772935;

struct Point2
{
    double x = 0.0;
    double y = 0.0;
};

bool validPositive(double value)
{
    return std::isfinite(value) && value > kEps;
}

std::vector<Point2> rectangularPoints(int rows, int columns, double pitchX, double pitchY,
                                      bool staggered)
{
    std::vector<Point2> points;
    if (rows <= 0 || columns <= 0 || !validPositive(pitchX) || !validPositive(pitchY))
        return points;

    points.reserve(static_cast<std::size_t>(rows * columns));
    const double y0 = -0.5 * double(rows - 1) * pitchY;
    const double x0 = -0.5 * double(columns - 1) * pitchX;
    for (int r = 0; r < rows; ++r)
    {
        const double rowShift = staggered && (r & 1) ? 0.5 * pitchX : 0.0;
        const double y = y0 + double(r) * pitchY;
        for (int c = 0; c < columns; ++c)
            points.push_back({x0 + double(c) * pitchX + rowShift, y});
    }

    // Staggered rows shift the raw bounding box by half a pitch. Recenter the
    // whole lattice so block/core parameters stay symmetric around the origin.
    double minX = points.front().x, maxX = points.front().x;
    double minY = points.front().y, maxY = points.front().y;
    for (const Point2& point : points)
    {
        minX = std::min(minX, point.x);
        maxX = std::max(maxX, point.x);
        minY = std::min(minY, point.y);
        maxY = std::max(maxY, point.y);
    }
    const double cx = 0.5 * (minX + maxX);
    const double cy = 0.5 * (minY + maxY);
    for (Point2& point : points)
    {
        point.x -= cx;
        point.y -= cy;
    }
    return points;
}

std::vector<Point2> hexagonalPoints(int rings, double pitch)
{
    std::vector<Point2> points;
    if (rings <= 0 || !validPositive(pitch))
        return points;

    // rings includes the central position: 1 -> 1 channel, 2 -> 7, 3 -> 19 ...
    const int radius = rings - 1;
    points.reserve(static_cast<std::size_t>(1 + 3 * radius * (radius + 1)));
    for (int q = -radius; q <= radius; ++q)
    {
        const int rMin = std::max(-radius, -q - radius);
        const int rMax = std::min(radius, -q + radius);
        for (int r = rMin; r <= rMax; ++r)
        {
            const double x = pitch * (double(q) + 0.5 * double(r));
            const double y = pitch * (0.5 * kSqrt3 * double(r));
            points.push_back({x, y});
        }
    }
    return points;
}

std::vector<Point2> latticePoints(ReactorLatticeType lattice,
                                  int rows, int columns, int rings,
                                  double pitchX, double pitchY)
{
    switch (lattice)
    {
    case ReactorLatticeType::Triangular:
        return rectangularPoints(rows, columns, pitchX,
                                 validPositive(pitchY) ? pitchY : pitchX * 0.5 * kSqrt3,
                                 true);
    case ReactorLatticeType::Hexagonal:
        return hexagonalPoints(rings, pitchX);
    case ReactorLatticeType::Rectangular:
    default:
        return rectangularPoints(rows, columns, pitchX, pitchY, false);
    }
}

bool pointInsideRectangle(const Point2& point, double halfWidth, double halfDepth, double radius)
{
    return std::abs(point.x) + radius <= halfWidth + kEps &&
           std::abs(point.y) + radius <= halfDepth + kEps;
}

bool pointInsideCircle(const Point2& point, double outerRadius, double innerRadius)
{
    return std::hypot(point.x, point.y) + innerRadius <= outerRadius + kEps;
}

TopoDS_Shape makeCylinder(double radius, double height, double x, double y, double z)
{
    if (!validPositive(radius) || !validPositive(height))
        return {};
    BRepPrimAPI_MakeCylinder maker(gp_Ax2(gp_Pnt(x, y, z), gp_Dir(0.0, 0.0, 1.0)),
                                   radius, height);
    return maker.Shape();
}

TopoDS_Compound compoundOf(const std::vector<TopoDS_Shape>& shapes)
{
    BRep_Builder builder;
    TopoDS_Compound compound;
    builder.MakeCompound(compound);
    for (const TopoDS_Shape& shape : shapes)
    {
        if (!shape.IsNull())
            builder.Add(compound, shape);
    }
    return compound;
}

bool cutShape(const TopoDS_Shape& base, const TopoDS_Shape& tools, TopoDS_Shape& result)
{
    if (base.IsNull() || tools.IsNull())
        return false;
    BRepAlgoAPI_Cut operation(base, tools);
    operation.Build();
    if (!operation.IsDone() || operation.Shape().IsNull())
        return false;
    result = operation.Shape();
    return true;
}

bool fuseShape(const TopoDS_Shape& first, const TopoDS_Shape& second, TopoDS_Shape& result)
{
    if (first.IsNull() || second.IsNull())
        return false;
    BRepAlgoAPI_Fuse operation(first, second);
    operation.Build();
    if (!operation.IsDone() || operation.Shape().IsNull())
        return false;
    result = operation.Shape();
    return true;
}

bool registerCompoundResult(const QString& uuid, const QString& name,
                            const std::vector<TopoDS_Shape>& parts)
{
    std::vector<TopoDS_Shape> valid;
    valid.reserve(parts.size());
    for (const TopoDS_Shape& part : parts)
    {
        if (!part.IsNull())
            valid.push_back(part);
    }
    if (valid.empty())
        return false;

    TopoDS_Shape result;
    if (valid.size() == 1)
        result = valid.front();
    else
        result = compoundOf(valid);

    if (result.IsNull())
        return false;
    GeometryBuildUtils::registerShape(uuid, name, new TopoDS_Shape(result));
    return true;
}
}

bool ReactorTemplateBuilder::recreateSingleChannel(const QString& uuid, const QString& name,
                                                   const SingleChannelParameters& p)
{
    if (uuid.isEmpty() || !validPositive(p.diameter) || !validPositive(p.length) ||
        p.inletExtension < 0.0 || p.outletExtension < 0.0)
    {
        return false;
    }

    const double totalLength = p.inletExtension + p.length + p.outletExtension;
    if (!validPositive(totalLength))
        return false;

    const TopoDS_Shape fluid = makeCylinder(0.5 * p.diameter, totalLength,
                                            0.0, 0.0, -p.inletExtension);
    if (fluid.IsNull())
        return false;

    GeometryBuildUtils::registerShape(uuid, name, new TopoDS_Shape(fluid));
    return true;
}

bool ReactorTemplateBuilder::recreateChannelArray(const QString& uuid, const QString& name,
                                                  const ChannelArrayParameters& p)
{
    if (uuid.isEmpty() || !validPositive(p.channelDiameter) ||
        !validPositive(p.blockWidth) || !validPositive(p.blockDepth) ||
        !validPositive(p.blockHeight) || !validPositive(p.pitchX) ||
        !validPositive(p.pitchY) || (!p.createGraphite && !p.createFluid))
    {
        return false;
    }

    const double radius = 0.5 * p.channelDiameter;
    const bool spacingInvalid =
        p.lattice == ReactorLatticeType::Rectangular
            ? (p.pitchX <= p.channelDiameter + kEps ||
               p.pitchY <= p.channelDiameter + kEps)
            : p.lattice == ReactorLatticeType::Triangular
                  ? (std::hypot(0.5 * p.pitchX, p.pitchY) <= p.channelDiameter + kEps)
                  : (p.pitchX <= p.channelDiameter + kEps);
    if (spacingInvalid)
        return false;

    const std::vector<Point2> points =
        latticePoints(p.lattice, p.rows, p.columns, p.rings, p.pitchX, p.pitchY);
    if (points.empty())
        return false;

    std::vector<TopoDS_Shape> channels;
    channels.reserve(points.size());
    for (const Point2& point : points)
    {
        if (!pointInsideRectangle(point, 0.5 * p.blockWidth, 0.5 * p.blockDepth, radius))
            return false;
        TopoDS_Shape channel = makeCylinder(radius, p.blockHeight, point.x, point.y, 0.0);
        if (channel.IsNull())
            return false;
        channels.push_back(channel);
    }

    const TopoDS_Compound fluidCompound = compoundOf(channels);
    std::vector<TopoDS_Shape> resultParts;

    if (p.createGraphite)
    {
        const TopoDS_Shape block =
            BRepPrimAPI_MakeBox(gp_Pnt(-0.5 * p.blockWidth, -0.5 * p.blockDepth, 0.0),
                                p.blockWidth, p.blockDepth, p.blockHeight).Shape();
        if (block.IsNull())
            return false;

        TopoDS_Shape graphite;
        if (!cutShape(block, fluidCompound, graphite))
            return false;
        resultParts.push_back(graphite);
    }

    if (p.createFluid)
        resultParts.push_back(fluidCompound);

    return registerCompoundResult(uuid, name, resultParts);
}

bool ReactorTemplateBuilder::recreateFuelBundle(const QString& uuid, const QString& name,
                                                const FuelBundleParameters& p)
{
    if (uuid.isEmpty() || !validPositive(p.rodDiameter) || !validPositive(p.rodLength) ||
        !validPositive(p.pitch) || p.pitch <= p.rodDiameter + kEps ||
        p.channelMargin < 0.0 || (!p.createSolid && !p.createFluid))
    {
        return false;
    }

    const double rodRadius = 0.5 * p.rodDiameter;
    std::vector<Point2> points =
        latticePoints(p.lattice, p.rows, p.columns, p.rings,
                      p.pitch, p.lattice == ReactorLatticeType::Triangular
                                   ? p.pitch * 0.5 * kSqrt3
                                   : p.pitch);
    if (points.empty())
        return false;

    std::vector<TopoDS_Shape> rods;
    rods.reserve(points.size());
    double minX = 1.0e300, maxX = -1.0e300, minY = 1.0e300, maxY = -1.0e300;
    for (const Point2& point : points)
    {
        TopoDS_Shape rod = makeCylinder(rodRadius, p.rodLength, point.x, point.y, 0.0);
        if (rod.IsNull())
            return false;
        rods.push_back(rod);
        minX = std::min(minX, point.x - rodRadius);
        maxX = std::max(maxX, point.x + rodRadius);
        minY = std::min(minY, point.y - rodRadius);
        maxY = std::max(maxY, point.y + rodRadius);
    }

    const TopoDS_Compound rodsCompound = compoundOf(rods);
    std::vector<TopoDS_Shape> resultParts;
    if (p.createSolid)
        resultParts.push_back(rodsCompound);

    if (p.createFluid)
    {
        const double xMin = minX - p.channelMargin;
        const double yMin = minY - p.channelMargin;
        const double width = (maxX - minX) + 2.0 * p.channelMargin;
        const double depth = (maxY - minY) + 2.0 * p.channelMargin;
        if (!validPositive(width) || !validPositive(depth))
            return false;

        const TopoDS_Shape outer =
            BRepPrimAPI_MakeBox(gp_Pnt(xMin, yMin, 0.0), width, depth, p.rodLength).Shape();
        TopoDS_Shape fluid;
        if (!cutShape(outer, rodsCompound, fluid))
            return false;
        resultParts.insert(resultParts.begin(), fluid);
    }

    return registerCompoundResult(uuid, name, resultParts);
}

bool ReactorTemplateBuilder::recreateCoreThermalDomain(const QString& uuid, const QString& name,
                                                       const CoreThermalDomainParameters& p)
{
    if (uuid.isEmpty() || !validPositive(p.coreDiameter) || !validPositive(p.coreHeight) ||
        !validPositive(p.channelDiameter) || !validPositive(p.pitch) ||
        !validPositive(p.upperPlenumHeight) || !validPositive(p.lowerPlenumHeight) ||
        !validPositive(p.inletDiameter) || !validPositive(p.outletDiameter) ||
        p.inletExtension < 0.0 || p.outletExtension < 0.0 ||
        p.pitch <= p.channelDiameter + kEps)
    {
        return false;
    }

    const double coreRadius = 0.5 * p.coreDiameter;
    const double channelRadius = 0.5 * p.channelDiameter;
    std::vector<Point2> candidates =
        latticePoints(p.lattice, p.rows, p.columns, p.rings,
                      p.pitch, p.lattice == ReactorLatticeType::Triangular
                                   ? p.pitch * 0.5 * kSqrt3
                                   : p.pitch);
    if (candidates.empty())
        return false;

    std::vector<TopoDS_Shape> channelShapes;
    for (const Point2& point : candidates)
    {
        if (!pointInsideCircle(point, coreRadius, channelRadius))
            continue;
        TopoDS_Shape channel = makeCylinder(channelRadius, p.coreHeight,
                                            point.x, point.y, p.lowerPlenumHeight);
        if (channel.IsNull())
            return false;
        channelShapes.push_back(channel);
    }
    if (channelShapes.empty())
        return false;

    const TopoDS_Compound channelCompound = compoundOf(channelShapes);
    const double coreTop = p.lowerPlenumHeight + p.coreHeight;
    const double totalTop = coreTop + p.upperPlenumHeight;

    TopoDS_Shape lower = makeCylinder(coreRadius, p.lowerPlenumHeight, 0.0, 0.0, 0.0);
    TopoDS_Shape upper = makeCylinder(coreRadius, p.upperPlenumHeight, 0.0, 0.0, coreTop);
    if (lower.IsNull() || upper.IsNull())
        return false;

    TopoDS_Shape fluid;
    if (!fuseShape(lower, channelCompound, fluid))
        return false;
    TopoDS_Shape fused;
    if (!fuseShape(fluid, upper, fused))
        return false;
    fluid = fused;

    if (p.inletExtension > kEps)
    {
        const TopoDS_Shape inlet = makeCylinder(0.5 * p.inletDiameter, p.inletExtension,
                                                0.0, 0.0, -p.inletExtension);
        if (inlet.IsNull() || !fuseShape(fluid, inlet, fused))
            return false;
        fluid = fused;
    }

    if (p.outletExtension > kEps)
    {
        const TopoDS_Shape outlet = makeCylinder(0.5 * p.outletDiameter, p.outletExtension,
                                                 0.0, 0.0, totalTop);
        if (outlet.IsNull() || !fuseShape(fluid, outlet, fused))
            return false;
        fluid = fused;
    }

    GeometryBuildUtils::registerShape(uuid, name, new TopoDS_Shape(fluid));
    return true;
}
