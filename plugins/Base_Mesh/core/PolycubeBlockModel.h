#pragma once

#include <QFile>
#include <QTextStream>
#include <QVector>
#include <QString>
#include <array>
#include <cmath>

namespace PolycubeBlockModel
{
struct Point
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    std::array<double, 3> blockCoord{0.0, 0.0, 0.0};
    std::array<double, 3> floatCoord{0.0, 0.0, 0.0};
    std::array<double, 3> intCoord{0.0, 0.0, 0.0};
};

struct Chart
{
    int id = -1;
    int dim = -1; // 0=X, 1=Y, 2=Z
    double value = 0.0;
};

struct Block
{
    std::array<int, 8> vertices{}; // tensor-product order: 000,100,010,110,001,101,011,111
    double volume = 0.0;
    std::array<int, 6> boundaryChart{{-1, -1, -1, -1, -1, -1}};
    std::array<int, 6> issuingChart{{-1, -1, -1, -1, -1, -1}};

    // 0 = automatic quantization for this direction.
    // >0 = requested number of integer intervals in the coarse Block.
    std::array<int, 3> requestedCells{{0, 0, 0}};
};

struct Model
{
    bool valid = false;
    QString error;
    QVector<Point> points;
    QVector<Chart> charts;
    QVector<Block> blocks;
};

// Product-owned persistence format. Version 1 is compatible with the old WSL
// reference exporter; version 2 additionally stores Block Editor interval overrides.
inline bool read(const QString& path, Model& model, QString* errorText = nullptr)
{
    model = Model{};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorText) *errorText = QStringLiteral("无法读取 Polycube Block 文件：%1").arg(path);
        return false;
    }
    QTextStream in(&f);
    QString magic; int version = 0;
    in >> magic >> version;
    if (magic != QStringLiteral("POLYCUBE_BLOCKS") || (version != 1 && version != 2))
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block 文件头无效。");
        return false;
    }
    QString section; int n = 0;
    in >> section >> n;
    if (section != QStringLiteral("POINTS") || n <= 0)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block POINTS 段无效。");
        return false;
    }
    model.points.resize(n);
    for (int i=0;i<n;++i)
    {
        Point& p=model.points[i];
        in >> p.x >> p.y >> p.z
           >> p.blockCoord[0] >> p.blockCoord[1] >> p.blockCoord[2]
           >> p.floatCoord[0] >> p.floatCoord[1] >> p.floatCoord[2]
           >> p.intCoord[0] >> p.intCoord[1] >> p.intCoord[2];
    }
    in >> section >> n;
    if (section != QStringLiteral("BLOCKS") || n <= 0)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block BLOCKS 段无效。");
        return false;
    }
    model.blocks.resize(n);
    for (int i=0;i<n;++i)
    {
        Block& b=model.blocks[i];
        for (int k=0;k<8;++k) in >> b.vertices[k];
        in >> b.volume;
        if (version >= 2) in >> b.requestedCells[0] >> b.requestedCells[1] >> b.requestedCells[2];
    }
    int faceRows=0; in >> section >> faceRows;
    if (section != QStringLiteral("FACES") || faceRows != model.blocks.size()*6)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block FACES 段无效。");
        return false;
    }
    for (int row=0;row<faceRows;++row)
    {
        int c=-1,cf=-1,bnd=-1,iss=-1; in >> c >> cf >> bnd >> iss;
        if (c<0 || c>=model.blocks.size() || cf<0 || cf>=6)
        {
            if (errorText) *errorText = QStringLiteral("Polycube Block face 索引越界。");
            return false;
        }
        model.blocks[c].boundaryChart[cf]=bnd; model.blocks[c].issuingChart[cf]=iss;
    }
    in >> section >> n;
    if (section != QStringLiteral("CHARTS") || n < 0)
    {
        if (errorText) *errorText = QStringLiteral("Polycube Block CHARTS 段无效。");
        return false;
    }
    model.charts.resize(n);
    for (int i=0;i<n;++i)
    {
        Chart& c=model.charts[i]; in >> c.id >> c.dim >> c.value;
    }
    for (const Block& b:model.blocks)
        for (int v:b.vertices)
            if (v<0 || v>=model.points.size())
            {
                if (errorText) *errorText = QStringLiteral("Polycube Block 顶点索引越界。");
                return false;
            }
    model.valid=!model.points.isEmpty()&&!model.blocks.isEmpty();
    if (!model.valid)
    {
        model.error=QStringLiteral("Polycube Block_decomposition 为空。");
        if (errorText) *errorText=model.error;
        return false;
    }
    return true;
}

inline bool write(const QString& path, const Model& model, QString* errorText = nullptr)
{
    if (!model.valid || model.points.isEmpty() || model.blocks.isEmpty())
    {
        if (errorText) *errorText=QStringLiteral("没有可保存的 Polycube Block_decomposition。");
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly|QIODevice::Text|QIODevice::Truncate))
    {
        if (errorText) *errorText=QStringLiteral("无法写入 Polycube Block 文件：%1").arg(path);
        return false;
    }
    QTextStream out(&f); out.setRealNumberNotation(QTextStream::ScientificNotation); out.setRealNumberPrecision(17);
    out << "POLYCUBE_BLOCKS 2\n";
    out << "POINTS " << model.points.size() << "\n";
    for (const Point& p:model.points)
        out << p.x << ' ' << p.y << ' ' << p.z << ' '
            << p.blockCoord[0] << ' ' << p.blockCoord[1] << ' ' << p.blockCoord[2] << ' '
            << p.floatCoord[0] << ' ' << p.floatCoord[1] << ' ' << p.floatCoord[2] << ' '
            << p.intCoord[0] << ' ' << p.intCoord[1] << ' ' << p.intCoord[2] << '\n';
    out << "BLOCKS " << model.blocks.size() << "\n";
    for (const Block& b:model.blocks)
    {
        for (int k=0;k<8;++k) out << b.vertices[k] << ' ';
        out << b.volume << ' ' << b.requestedCells[0] << ' ' << b.requestedCells[1] << ' ' << b.requestedCells[2] << '\n';
    }
    out << "FACES " << model.blocks.size()*6 << "\n";
    for (int bi=0;bi<model.blocks.size();++bi)
        for (int fidx=0;fidx<6;++fidx)
            out << bi << ' ' << fidx << ' ' << model.blocks[bi].boundaryChart[fidx] << ' ' << model.blocks[bi].issuingChart[fidx] << '\n';
    out << "CHARTS " << model.charts.size() << "\n";
    for (const Chart& c:model.charts) out << c.id << ' ' << c.dim << ' ' << c.value << '\n';
    return true;
}
}
