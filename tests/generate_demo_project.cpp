#include "CorrosionMaterialStore.h"
#include "PolarizationAnalyzer.h"
#include "ThinFilmAnalyzer.h"
#include "MfemCorrosionSolver.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>
#include <QXmlStreamWriter>

#include <vtkCellData.h>
#include <vtkPointData.h>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <algorithm>
#include <iostream>
#include <vector>

using namespace Corrosion;

namespace
{

bool writeJsonFile(const QString& path, const QJsonObject& obj)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    return f.commit();
}

bool writeGalvanicTankMesh(const QString& mshPath)
{
    const int nxSteel = 2;
    const int nxElec = 8;
    const int nxSS = 2;
    const int nxTotal = nxSteel + nxElec + nxSS;
    const int ny = 4;
    const int nz = 4;
    const double lx = 0.8;
    const double ly = 0.4;
    const double lz = 0.4;
    const double plateThickness = 0.08;

    auto xAt = [&](int i) -> double {
        if (i <= nxSteel)
            return -plateThickness + plateThickness * double(i) / double(nxSteel);
        if (i <= nxSteel + nxElec)
            return lx * double(i - nxSteel) / double(nxElec);
        return lx + plateThickness * double(i - nxSteel - nxElec) / double(nxSS);
    };

    auto nid = [&](int i, int j, int k) -> int {
        return 1 + i * (ny + 1) * (nz + 1) + j * (nz + 1) + k;
    };

    const int nNodes = (nxTotal + 1) * (ny + 1) * (nz + 1);
    const int nBdrX = 4 * 2 * ny * nz;
    const int nBdrWalls = nxTotal * 2 * (nz + ny) * 2;
    const int nTets = 6 * nxTotal * ny * nz;

    QFile f(mshPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&f);
    out << "$MeshFormat\n2.2 0 8\n$EndMeshFormat\n";
    out << "$PhysicalNames\n7\n"
        << "2 10 \"Interface_20Steel_Seawater\"\n"
        << "2 11 \"Interface_304SS_Seawater\"\n"
        << "2 12 \"Insulated_TankWalls\"\n"
        << "2 13 \"Metal_OuterWalls\"\n"
        << "3 1 \"Seawater_Electrolyte\"\n"
        << "3 2 \"SteelPlate_20Steel\"\n"
        << "3 3 \"StainlessPlate_304SS\"\n"
        << "$EndPhysicalNames\n";

    out << "$Nodes\n" << nNodes << "\n";
    for (int i = 0; i <= nxTotal; ++i)
    {
        const double x = xAt(i);
        for (int j = 0; j <= ny; ++j)
        {
            const double y = ly * j / ny;
            for (int k = 0; k <= nz; ++k)
            {
                const double z = lz * k / nz;
                out << nid(i, j, k) << " " << x << " " << y << " " << z << "\n";
            }
        }
    }
    out << "$EndNodes\n";

    out << "$Elements\n" << (nBdrX + nBdrWalls + nTets) << "\n";
    int elemId = 1;

    // x-normal faces: Steel outer (i=0, Tag 13), Steel/Seawater interface (i=nxSteel, Tag 10),
    // Seawater/304SS interface (i=nxSteel+nxElec, Tag 11), 304SS outer (i=nxTotal, Tag 13)
    for (int j = 0; j < ny; ++j)
    {
        for (int k = 0; k < nz; ++k)
        {
            auto writeXFace = [&](int i, int physTag, int entTag) {
                const int v1 = nid(i, j, k), v4 = nid(i, j + 1, k), v8 = nid(i, j + 1, k + 1), v5 = nid(i, j, k + 1);
                out << elemId++ << " 2 2 " << physTag << " " << entTag << " " << v1 << " " << v4 << " " << v8 << "\n";
                out << elemId++ << " 2 2 " << physTag << " " << entTag << " " << v1 << " " << v8 << " " << v5 << "\n";
            };
            writeXFace(0, 13, 1);
            writeXFace(nxSteel, 10, 2);
            writeXFace(nxSteel + nxElec, 11, 3);
            writeXFace(nxTotal, 13, 4);
        }
    }
    for (int i = 0; i < nxTotal; ++i)
    {
        const bool inElec = (i >= nxSteel && i < nxSteel + nxElec);
        const int wallTag = inElec ? 12 : 13;
        for (int k = 0; k < nz; ++k)
        {
            // y = 0
            {
                const int v1 = nid(i, 0, k), v2 = nid(i + 1, 0, k), v6 = nid(i + 1, 0, k + 1), v5 = nid(i, 0, k + 1);
                out << elemId++ << " 2 2 " << wallTag << " 5 " << v1 << " " << v6 << " " << v2 << "\n";
                out << elemId++ << " 2 2 " << wallTag << " 5 " << v1 << " " << v5 << " " << v6 << "\n";
            }
            // y = ly
            {
                const int v4 = nid(i, ny, k), v3 = nid(i + 1, ny, k), v7 = nid(i + 1, ny, k + 1), v8 = nid(i, ny, k + 1);
                out << elemId++ << " 2 2 " << wallTag << " 6 " << v3 << " " << v4 << " " << v7 << "\n";
                out << elemId++ << " 2 2 " << wallTag << " 6 " << v4 << " " << v8 << " " << v7 << "\n";
            }
        }
    }
    for (int i = 0; i < nxTotal; ++i)
    {
        const bool inElec = (i >= nxSteel && i < nxSteel + nxElec);
        const int wallTag = inElec ? 12 : 13;
        for (int j = 0; j < ny; ++j)
        {
            // z = 0
            {
                const int v1 = nid(i, j, 0), v2 = nid(i + 1, j, 0), v3 = nid(i + 1, j + 1, 0), v4 = nid(i, j + 1, 0);
                out << elemId++ << " 2 2 " << wallTag << " 7 " << v1 << " " << v2 << " " << v3 << "\n";
                out << elemId++ << " 2 2 " << wallTag << " 7 " << v1 << " " << v3 << " " << v4 << "\n";
            }
            // z = lz
            {
                const int v5 = nid(i, j, nz), v6 = nid(i + 1, j, nz), v7 = nid(i + 1, j + 1, nz), v8 = nid(i, j + 1, nz);
                out << elemId++ << " 2 2 " << wallTag << " 8 " << v5 << " " << v6 << " " << v7 << "\n";
                out << elemId++ << " 2 2 " << wallTag << " 8 " << v8 << " " << v5 << " " << v7 << "\n";
            }
        }
    }

    // 6 Kuhn tetrahedra per cell across all 3 volume bodies (conformal at x=0 and x=lx)
    for (int i = 0; i < nxTotal; ++i)
    {
        const int volPhys = (i < nxSteel) ? 2 : ((i < nxSteel + nxElec) ? 1 : 3);
        for (int j = 0; j < ny; ++j)
        {
            for (int k = 0; k < nz; ++k)
            {
                const int v1 = nid(i, j, k);
                const int v2 = nid(i + 1, j, k);
                const int v3 = nid(i + 1, j + 1, k);
                const int v4 = nid(i, j + 1, k);
                const int v5 = nid(i, j, k + 1);
                const int v6 = nid(i + 1, j, k + 1);
                const int v7 = nid(i + 1, j + 1, k + 1);
                const int v8 = nid(i, j + 1, k + 1);
                out << elemId++ << " 4 2 " << volPhys << " " << volPhys << " " << v1 << " " << v2 << " " << v3 << " " << v7 << "\n";
                out << elemId++ << " 4 2 " << volPhys << " " << volPhys << " " << v1 << " " << v6 << " " << v2 << " " << v7 << "\n";
                out << elemId++ << " 4 2 " << volPhys << " " << volPhys << " " << v1 << " " << v3 << " " << v4 << " " << v7 << "\n";
                out << elemId++ << " 4 2 " << volPhys << " " << volPhys << " " << v1 << " " << v4 << " " << v8 << " " << v7 << "\n";
                out << elemId++ << " 4 2 " << volPhys << " " << volPhys << " " << v1 << " " << v5 << " " << v6 << " " << v7 << "\n";
                out << elemId++ << " 4 2 " << volPhys << " " << volPhys << " " << v1 << " " << v8 << " " << v5 << " " << v7 << "\n";
            }
        }
    }
    out << "$EndElements\n";
    f.close();
    return true;
}

bool writeSingleDomainTankMesh(const QString& mshPath)
{
    const int nx = 8;
    const int ny = 4;
    const int nz = 4;
    const double lx = 0.8;
    const double ly = 0.4;
    const double lz = 0.4;

    auto nid = [&](int i, int j, int k) -> int {
        return 1 + i * (ny + 1) * (nz + 1) + j * (nz + 1) + k;
    };

    const int nNodes = (nx + 1) * (ny + 1) * (nz + 1);
    const int nBdr = 2 * (ny * nz + ny * nz + nx * nz + nx * nz + nx * ny + nx * ny);
    const int nTets = 6 * nx * ny * nz;

    QFile f(mshPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&f);
    out << "$MeshFormat\n2.2 0 8\n$EndMeshFormat\n";
    out << "$PhysicalNames\n4\n"
        << "2 10 \"Anode_CarbonSteel_Face\"\n"
        << "2 11 \"Cathode_Bronze_Face\"\n"
        << "2 12 \"Insulated_TankWalls\"\n"
        << "3 1 \"Seawater_Electrolyte\"\n"
        << "$EndPhysicalNames\n";

    out << "$Nodes\n" << nNodes << "\n";
    for (int i = 0; i <= nx; ++i)
    {
        const double x = lx * double(i) / double(nx);
        for (int j = 0; j <= ny; ++j)
        {
            const double y = ly * double(j) / double(ny);
            for (int k = 0; k <= nz; ++k)
            {
                const double z = lz * double(k) / double(nz);
                out << nid(i, j, k) << " " << x << " " << y << " " << z << "\n";
            }
        }
    }
    out << "$EndNodes\n";

    out << "$Elements\n" << (nBdr + nTets) << "\n";
    int elemId = 1;

    for (int j = 0; j < ny; ++j)
    {
        for (int k = 0; k < nz; ++k)
        {
            {
                const int v1 = nid(0, j, k), v4 = nid(0, j + 1, k), v8 = nid(0, j + 1, k + 1), v5 = nid(0, j, k + 1);
                out << elemId++ << " 2 2 10 1 " << v1 << " " << v4 << " " << v8 << "\n";
                out << elemId++ << " 2 2 10 1 " << v1 << " " << v8 << " " << v5 << "\n";
            }
            {
                const int v2 = nid(nx, j, k), v3 = nid(nx, j + 1, k), v7 = nid(nx, j + 1, k + 1), v6 = nid(nx, j, k + 1);
                out << elemId++ << " 2 2 11 2 " << v2 << " " << v3 << " " << v7 << "\n";
                out << elemId++ << " 2 2 11 2 " << v2 << " " << v7 << " " << v6 << "\n";
            }
        }
    }
    for (int i = 0; i < nx; ++i)
    {
        for (int k = 0; k < nz; ++k)
        {
            {
                const int v1 = nid(i, 0, k), v2 = nid(i + 1, 0, k), v6 = nid(i + 1, 0, k + 1), v5 = nid(i, 0, k + 1);
                out << elemId++ << " 2 2 12 3 " << v1 << " " << v6 << " " << v2 << "\n";
                out << elemId++ << " 2 2 12 3 " << v1 << " " << v5 << " " << v6 << "\n";
            }
            {
                const int v4 = nid(i, ny, k), v3 = nid(i + 1, ny, k), v7 = nid(i + 1, ny, k + 1), v8 = nid(i, ny, k + 1);
                out << elemId++ << " 2 2 12 4 " << v3 << " " << v4 << " " << v7 << "\n";
                out << elemId++ << " 2 2 12 4 " << v4 << " " << v8 << " " << v7 << "\n";
            }
        }
    }
    for (int i = 0; i < nx; ++i)
    {
        for (int j = 0; j < ny; ++j)
        {
            {
                const int v1 = nid(i, j, 0), v2 = nid(i + 1, j, 0), v3 = nid(i + 1, j + 1, 0), v4 = nid(i, j + 1, 0);
                out << elemId++ << " 2 2 12 5 " << v1 << " " << v2 << " " << v3 << "\n";
                out << elemId++ << " 2 2 12 5 " << v1 << " " << v3 << " " << v4 << "\n";
            }
            {
                const int v5 = nid(i, j, nz), v6 = nid(i + 1, j, nz), v7 = nid(i + 1, j + 1, nz), v8 = nid(i, j + 1, nz);
                out << elemId++ << " 2 2 12 6 " << v5 << " " << v6 << " " << v7 << "\n";
                out << elemId++ << " 2 2 12 6 " << v8 << " " << v5 << " " << v7 << "\n";
            }
        }
    }

    for (int i = 0; i < nx; ++i)
    {
        for (int j = 0; j < ny; ++j)
        {
            for (int k = 0; k < nz; ++k)
            {
                const int v1 = nid(i, j, k), v2 = nid(i + 1, j, k), v3 = nid(i + 1, j + 1, k), v4 = nid(i, j + 1, k);
                const int v5 = nid(i, j, k + 1), v6 = nid(i + 1, j, k + 1), v7 = nid(i + 1, j + 1, k + 1), v8 = nid(i, j + 1, k + 1);
                out << elemId++ << " 4 2 1 1 " << v1 << " " << v2 << " " << v3 << " " << v7 << "\n";
                out << elemId++ << " 4 2 1 1 " << v1 << " " << v6 << " " << v2 << " " << v7 << "\n";
                out << elemId++ << " 4 2 1 1 " << v1 << " " << v3 << " " << v4 << " " << v7 << "\n";
                out << elemId++ << " 4 2 1 1 " << v1 << " " << v4 << " " << v8 << " " << v7 << "\n";
                out << elemId++ << " 4 2 1 1 " << v1 << " " << v5 << " " << v6 << " " << v7 << "\n";
                out << elemId++ << " 4 2 1 1 " << v1 << " " << v8 << " " << v5 << " " << v7 << "\n";
            }
        }
    }
    out << "$EndElements\n";
    f.close();
    return true;
}

bool writeManifestXml(const QString& xmlPath, const QString& projectName)
{
    QSaveFile f(xmlPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QXmlStreamWriter xml(&f);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("SmartCAEProject"));
    xml.writeAttribute(QStringLiteral("version"), QStringLiteral("1.0"));
    xml.writeTextElement(QStringLiteral("Name"), projectName);

    xml.writeStartElement(QStringLiteral("ProjectFiles"));
    xml.writeTextElement(QStringLiteral("PreProcessing"), QStringLiteral("preprocessing.json"));
    xml.writeTextElement(QStringLiteral("PostProcessing"), QStringLiteral("postprocessing.json"));
    xml.writeTextElement(QStringLiteral("Mesh"), QStringLiteral("mesh.json"));
    xml.writeTextElement(QStringLiteral("Material"), QStringLiteral("material.json"));
    xml.writeTextElement(QStringLiteral("Solver"), QStringLiteral("solver.json"));
    xml.writeTextElement(QStringLiteral("Surrogate"), QStringLiteral("surrogate_model.json"));
    xml.writeEndElement();

    xml.writeStartElement(QStringLiteral("GlobalValues"));
    auto writeVal = [&](const QString& key, const QString& type, const QString& val) {
        xml.writeStartElement(QStringLiteral("Value"));
        xml.writeAttribute(QStringLiteral("key"), key);
        xml.writeAttribute(QStringLiteral("type"), type);
        xml.writeCharacters(val);
        xml.writeEndElement();
    };
    writeVal(QStringLiteral("mesh_dimension"), QStringLiteral("int"), QStringLiteral("3"));
    writeVal(QStringLiteral("project.cad.lengthUnit"), QStringLiteral("string"), QStringLiteral("m"));
    writeVal(QStringLiteral("project.lengthSystemVersion"), QStringLiteral("int"), QStringLiteral("1"));
    xml.writeEndElement();

    xml.writeEndElement();
    xml.writeEndDocument();
    return !xml.hasError() && f.commit();
}

QJsonObject bcParamsToJson(const BoundaryCondition& bc)
{
    QJsonObject obj;
    obj[QStringLiteral("type")] = static_cast<int>(bc.type);
    obj[QStringLiteral("inheritFromDomainMaterial")] = bc.inheritFromDomainMaterial;
    obj[QStringLiteral("kineticModel")] = static_cast<int>(bc.kineticModel);
    obj[QStringLiteral("materialId")] = bc.materialId;
    obj[QStringLiteral("phiMetalV")] = bc.phiMetalV;
    obj[QStringLiteral("eeqV")] = bc.eeqV;
    obj[QStringLiteral("useAnodicTafel")] = bc.useAnodicTafel;
    obj[QStringLiteral("betaAVDec")] = bc.betaAVDec;
    obj[QStringLiteral("i0AAM2")] = bc.i0AAM2;
    obj[QStringLiteral("useCathodicTafel")] = bc.useCathodicTafel;
    obj[QStringLiteral("betaCVDec")] = bc.betaCVDec;
    obj[QStringLiteral("i0CAM2")] = bc.i0CAM2;
    obj[QStringLiteral("i0BvAM2")] = bc.i0BvAM2;
    obj[QStringLiteral("alphaA")] = bc.alphaA;
    obj[QStringLiteral("alphaC")] = bc.alphaC;
    obj[QStringLiteral("temperatureK")] = bc.temperatureK;
    obj[QStringLiteral("fixedPotentialV")] = bc.fixedPotentialV;
    obj[QStringLiteral("potentialReference")] = bc.potentialReference;
    obj[QStringLiteral("impressedCurrentIsTotal")] = bc.impressedCurrentIsTotal;
    obj[QStringLiteral("impressedCurrentDensityAM2")] = bc.impressedCurrentDensityAM2;
    obj[QStringLiteral("impressedTotalCurrentA")] = bc.impressedTotalCurrentA;
    obj[QStringLiteral("molarMassGMol")] = bc.molarMassGMol;
    obj[QStringLiteral("densityGCm3")] = bc.densityGCm3;
    obj[QStringLiteral("electrons")] = bc.electrons;
    QJsonArray curveArr;
    for (const auto& pt : bc.curvePointsV_AM2)
        curveArr.append(QJsonArray{pt.first, pt.second});
    obj[QStringLiteral("curvePointsV_AM2")] = curveArr;
    return obj;
}

bool solveAndWriteProjectMeta(
    const QDir& dir,
    const QString& targetDir,
    const QString& projectName,
    const QString& xmlFileName,
    const QString& mshFileName,
    const QString& caseName,
    const QString& caseRelDir,
    const QVector<BoundaryCondition>& solveBcs)
{
    const QString mshFile = dir.filePath(mshFileName);
    const QString caseDir = dir.filePath(caseRelDir);
    const QString vtkDir = QDir(caseDir).filePath(QStringLiteral("VTK"));
    QDir().mkpath(vtkDir);
    QFile::remove(QDir(caseDir).filePath(QStringLiteral("mesh.msh")));
    QFile::copy(mshFile, QDir(caseDir).filePath(QStringLiteral("mesh.msh")));

    MfemSolveConfig solveCfg;
    solveCfg.meshFilePath = mshFile;
    solveCfg.outputDir = caseDir;
    solveCfg.outputPrefix = QStringLiteral("corrosion");
    solveCfg.mode = SolveMode::SecondaryCurrent;
    solveCfg.feOrder = 1;
    solveCfg.refineLevels = 0;
    solveCfg.newtonRelTol = 1e-6;
    solveCfg.newtonMaxIter = 80;
    solveCfg.useLineSearch = true;
    solveCfg.usePrimaryWarmStart = true;
    solveCfg.attrSigma[1] = 5.0;
    solveCfg.boundaryConditions = solveBcs;

    const MfemSolveResult res = MfemCorrosionSolver::solve(solveCfg);
    if (!res.success || res.vtuFilePaths.isEmpty())
    {
        std::cerr << "MFEM solve failed for demo project: " << res.errorMessage.toStdString() << std::endl;
        return false;
    }

    auto reader = vtkSmartPointer<vtkXMLUnstructuredGridReader>::New();
    const QByteArray localVtu = QDir::toNativeSeparators(res.vtuFilePaths.first()).toLocal8Bit();
    reader->SetFileName(localVtu.constData());
    reader->Update();
    vtkUnstructuredGrid* grid = reader->GetOutput();
    if (!grid || grid->GetNumberOfPoints() <= 0 || !grid->GetPointData()->GetArray("phil"))
    {
        std::cerr << "Generated demo VTU is invalid or missing phil array." << std::endl;
        return false;
    }

    QJsonObject resMeta;
    resMeta[QStringLiteral("solver")] = QStringLiteral("MFEM_ElectroCorr");
    resMeta[QStringLiteral("caseDir")] = caseDir;
    resMeta[QStringLiteral("mode")] = static_cast<int>(solveCfg.mode);
    resMeta[QStringLiteral("primaryField")] = QStringLiteral("phil");
    resMeta[QStringLiteral("vectorField")] = QStringLiteral("J");
    resMeta[QStringLiteral("pvdFile")] = res.pvdFilePath;
    resMeta[QStringLiteral("phiMinV")] = res.phiMinV;
    resMeta[QStringLiteral("phiMaxV")] = res.phiMaxV;
    resMeta[QStringLiteral("maxCurrentDensityAM2")] = res.maxCurrentDensityAM2;
    resMeta[QStringLiteral("maxCorrosionRateMmYear")] = res.maxCorrosionRateMmYear;
    resMeta[QStringLiteral("netCurrentBalanceA")] = res.netCurrentBalanceA;
    resMeta[QStringLiteral("newtonIterations")] = res.newtonIterations;
    resMeta[QStringLiteral("finalRelativeResidual")] = res.finalRelativeResidual;
    QJsonArray vtuArr;
    for (const QString& vp : res.vtuFilePaths)
        vtuArr.append(QDir(caseDir).relativeFilePath(vp));
    resMeta[QStringLiteral("vtuFiles")] = vtuArr;
    QJsonArray elecArr;
    for (const auto& s : res.electrodeSummaries)
    {
        QJsonObject eo;
        eo[QStringLiteral("physId")] = s.physId;
        eo[QStringLiteral("name")] = s.name;
        eo[QStringLiteral("role")] = s.role;
        eo[QStringLiteral("areaM2")] = s.areaM2;
        eo[QStringLiteral("totalCurrentA")] = s.totalCurrentA;
        eo[QStringLiteral("meanCurrentDensityAM2")] = s.meanCurrentDensityAM2;
        eo[QStringLiteral("maxCurrentDensityAM2")] = s.maxCurrentDensityAM2;
        eo[QStringLiteral("meanCorrosionRateMmYear")] = s.meanCorrosionRateMmYear;
        eo[QStringLiteral("maxCorrosionRateMmYear")] = s.maxCorrosionRateMmYear;
        elecArr.append(eo);
    }
    resMeta[QStringLiteral("electrodes")] = elecArr;
    if (!writeJsonFile(QDir(caseDir).filePath(QStringLiteral("corrosion_result.json")), resMeta))
    {
        std::cerr << "Failed to write corrosion_result.json" << std::endl;
        return false;
    }

    QJsonObject preObj;
    preObj[QStringLiteral("geom_items")] = QJsonArray();
    writeJsonFile(dir.filePath(QStringLiteral("preprocessing.json")), preObj);

    QJsonObject meshObj;
    meshObj[QStringLiteral("has_grid")] = true;
    meshObj[QStringLiteral("mesh_restore_mode")] = QStringLiteral("msh");
    meshObj[QStringLiteral("snapshot_file")] = mshFileName;
    meshObj[QStringLiteral("active_mesh_plan_kind")] = QStringLiteral("MeshRoot");
    writeJsonFile(dir.filePath(QStringLiteral("mesh.json")), meshObj);

    QJsonObject solverSettings;
    solverSettings[QStringLiteral("caseName")] = caseName;
    solverSettings[QStringLiteral("mode")] = static_cast<int>(SolveMode::SecondaryCurrent);
    solverSettings[QStringLiteral("feOrder")] = 1;
    solverSettings[QStringLiteral("refineLevels")] = 0;
    solverSettings[QStringLiteral("linRelTol")] = QStringLiteral("1e-9");
    solverSettings[QStringLiteral("linMaxIter")] = 2000;
    solverSettings[QStringLiteral("newtonRelTol")] = QStringLiteral("1e-6");
    solverSettings[QStringLiteral("newtonMaxIter")] = 80;
    solverSettings[QStringLiteral("newtonDamping")] = 1.0;
    solverSettings[QStringLiteral("useLineSearch")] = true;
    solverSettings[QStringLiteral("usePrimaryWarmStart")] = true;
    solverSettings[QStringLiteral("seriesDurationHours")] = 240.0;
    solverSettings[QStringLiteral("seriesSteps")] = 5;

    QJsonObject solverRoot;
    solverRoot[QStringLiteral("schema")] = 1;
    solverRoot[QStringLiteral("solver")] = solverSettings;
    solverRoot[QStringLiteral("lastSuccessCaseDir")] = QDir::fromNativeSeparators(caseRelDir);
    writeJsonFile(dir.filePath(QStringLiteral("solver.json")), solverRoot);
    writeJsonFile(dir.filePath(QStringLiteral("postprocessing.json")), QJsonObject{});

    if (!writeManifestXml(dir.filePath(xmlFileName), projectName))
    {
        std::cerr << "Failed to write manifest xml" << std::endl;
        return false;
    }

    std::cout << "Demo project generated at: " << targetDir.toStdString() << std::endl;
    std::cout << "  Newton iters: " << res.newtonIterations
              << ", relRes: " << res.finalRelativeResidual
              << ", phi range: [" << res.phiMinV << ", " << res.phiMaxV << "] V"
              << ", maxRate: " << res.maxCorrosionRateMmYear << " mm/year"
              << ", balance: " << res.netCurrentBalanceA << " A" << std::endl;
    for (const auto& s : res.electrodeSummaries)
    {
        std::cout << "  Tag " << s.physId << " (" << s.name.toStdString() << "): "
                  << s.role.toStdString()
                  << ", Area=" << s.areaM2 << " m2, I=" << s.totalCurrentA
                  << " A, maxVcorr=" << s.maxCorrosionRateMmYear << " mm/year" << std::endl;
    }
    return true;
}

} // namespace

int generateGalvanicAssemblyDemo(const QString& targetDir)
{
    QDir dir(targetDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral(".")))
    {
        std::cerr << "Failed to create project directory: " << targetDir.toStdString() << std::endl;
        return 1;
    }

    const QString mshFileName = QStringLiteral("galvanic_tank.msh");
    if (!writeGalvanicTankMesh(dir.filePath(mshFileName)))
    {
        std::cerr << "Failed to write galvanic_tank.msh" << std::endl;
        return 1;
    }

    CorrosionMaterialStore store;
    store.resetProjectToDefaults();

    auto findCatalogIdByName = [&](const QString& name) -> QString {
        for (const auto& m : store.catalogMetals())
        {
            if (m.name == name)
                return m.id;
        }
        return {};
    };

    MetalMaterialData steel, stainless, anode;
    if (!store.ensureCatalogMetalLoaded(findCatalogIdByName(QStringLiteral("20#碳素钢")), steel) ||
        !store.ensureCatalogMetalLoaded(findCatalogIdByName(QStringLiteral("304奥氏体不锈钢")), stainless) ||
        !store.ensureCatalogMetalLoaded(findCatalogIdByName(QStringLiteral("Al-Zn-In牺牲阳极")), anode))
    {
        std::cerr << "Failed to load catalog metals from corrosion resources." << std::endl;
        return 1;
    }

    steel.id = QStringLiteral("metal-20steel");
    steel.kineticMode = ElectrodeKineticModel::PolarizationCurve;
    stainless.id = QStringLiteral("metal-304ss");
    stainless.kineticMode = ElectrodeKineticModel::PolarizationCurve;
    anode.id = QStringLiteral("metal-alznin");
    anode.kineticMode = ElectrodeKineticModel::PolarizationCurve;

    store.upsertProjectMetal(steel);
    store.upsertProjectMetal(stainless);
    store.upsertProjectMetal(anode);

    store.assignDomainsToMaterial(QStringLiteral("elec-seawater"), {1});
    store.assignDomainsToMaterial(steel.id, {2});
    store.assignDomainsToMaterial(stainless.id, {3});

    const QString envResDir = QStringLiteral(ELECTROCORR_RESOURCES_DIR) + QStringLiteral("/environment_curves");
    const auto tSer = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envResDir).filePath(QStringLiteral("温度365.txt")));
    const auto rhSer = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envResDir).filePath(QStringLiteral("湿度365.txt")));
    const auto phSer = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envResDir).filePath(QStringLiteral("ph365.txt")));
    const auto pSer = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envResDir).filePath(QStringLiteral("P365.txt")));
    const auto ldSer = ThinFilmAnalyzer::loadTimeSeriesTxt(QDir(envResDir).filePath(QStringLiteral("LD365.txt")));
    ThinFilmMaterialData film = ThinFilmAnalyzer::analyzeFromSeries(
        QStringLiteral("海洋大气365天液膜示例"), QStringLiteral("Marine365"),
        tSer, rhSer, phSer, pSer, ldSer, 0.1);
    film.id = QStringLiteral("film-marine365");
    store.upsertProjectThinFilm(film);

    QString storeErr;
    if (!store.saveToProjectDir(targetDir, &storeErr))
    {
        std::cerr << "Failed to save material.json: " << storeErr.toStdString() << std::endl;
        return 1;
    }

    auto toSICurve = [](const MetalMaterialData& m) {
        QVector<QPair<double, double>> out;
        const auto& pts = m.analysisResult.processedCurve.isEmpty() ? m.rawPoints : m.analysisResult.processedCurve;
        for (const auto& p : pts)
            out.push_back({p.potentialV, p.currentDensityACm2 * 10000.0});
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        return out;
    };

    BoundaryCondition bcAnode;
    bcAnode.physId = 10;
    bcAnode.name = QStringLiteral("电极表面_20#碳素钢(自动继承域2)");
    bcAnode.type = BoundaryType::ElectrodeSurface;
    bcAnode.inheritFromDomainMaterial = true;
    bcAnode.kineticModel = ElectrodeKineticModel::PolarizationCurve;
    bcAnode.materialId = steel.id;
    bcAnode.phiMetalV = 0.0;
    bcAnode.eeqV = steel.analysisResult.valid ? steel.analysisResult.ecorrV : steel.eeqV;
    bcAnode.molarMassGMol = steel.molarMassGMol;
    bcAnode.densityGCm3 = steel.densityGCm3;
    bcAnode.electrons = steel.electrons;
    bcAnode.curvePointsV_AM2 = toSICurve(steel);

    BoundaryCondition bcCathode;
    bcCathode.physId = 11;
    bcCathode.name = QStringLiteral("电极表面_304不锈钢(自动继承域3)");
    bcCathode.type = BoundaryType::ElectrodeSurface;
    bcCathode.inheritFromDomainMaterial = true;
    bcCathode.kineticModel = ElectrodeKineticModel::PolarizationCurve;
    bcCathode.materialId = stainless.id;
    bcCathode.phiMetalV = 0.0;
    bcCathode.eeqV = stainless.analysisResult.valid ? stainless.analysisResult.ecorrV : stainless.eeqV;
    bcCathode.molarMassGMol = stainless.molarMassGMol;
    bcCathode.densityGCm3 = stainless.densityGCm3;
    bcCathode.electrons = stainless.electrons;
    bcCathode.curvePointsV_AM2 = toSICurve(stainless);

    BoundaryCondition bcWall;
    bcWall.physId = 12;
    bcWall.name = QStringLiteral("绝缘_电解槽壁面");
    bcWall.type = BoundaryType::Insulation;

    BoundaryCondition bcMetalOuter;
    bcMetalOuter.physId = 13;
    bcMetalOuter.name = QStringLiteral("绝缘_金属外表面");
    bcMetalOuter.type = BoundaryType::Insulation;

    QJsonObject pfRoot;
    pfRoot[QStringLiteral("schema")] = 2;

    QJsonObject envObj;
    envObj[QStringLiteral("mode")] = static_cast<int>(EnvironmentMode::Immersion);
    envObj[QStringLiteral("useTimeSeries")] = false;
    envObj[QStringLiteral("conductivitySm")] = 5.0;
    envObj[QStringLiteral("dissolvedOxygenMgL")] = 6.0;
    envObj[QStringLiteral("salinityPpt")] = 35.0;
    envObj[QStringLiteral("ph")] = 8.1;
    envObj[QStringLiteral("temperatureC")] = 25.0;
    envObj[QStringLiteral("pressureKpa")] = 101.325;
    envObj[QStringLiteral("humidityPct")] = 65.0;
    envObj[QStringLiteral("saltFallMg100Cm2")] = 43.0;
    envObj[QStringLiteral("series")] = QJsonArray();
    pfRoot[QStringLiteral("environment")] = envObj;

    QJsonObject domObj;
    domObj[QStringLiteral("physId")] = 1;
    domObj[QStringLiteral("name")] = QStringLiteral("Seawater_Electrolyte");
    domObj[QStringLiteral("materialId")] = QStringLiteral("elec-seawater");
    domObj[QStringLiteral("sigmaSm")] = 5.0;
    pfRoot[QStringLiteral("domains")] = QJsonArray{domObj};

    auto makeNodeJson = [&](const QString& id, const BoundaryCondition& bc) {
        QJsonObject no;
        no[QStringLiteral("id")] = id;
        no[QStringLiteral("name")] = bc.name;
        no[QStringLiteral("type")] = static_cast<int>(bc.type);
        no[QStringLiteral("physIds")] = QJsonArray{bc.physId};
        no[QStringLiteral("params")] = bcParamsToJson(bc);
        return no;
    };
    pfRoot[QStringLiteral("boundaryNodes")] = QJsonArray{
        makeNodeJson(QStringLiteral("bc-anode-steel"), bcAnode),
        makeNodeJson(QStringLiteral("bc-cathode-304ss"), bcCathode),
        makeNodeJson(QStringLiteral("bc-insulation-walls"), bcWall),
        makeNodeJson(QStringLiteral("bc-insulation-metal-outer"), bcMetalOuter)
    };
    if (!writeJsonFile(dir.filePath(QStringLiteral("physical_field.json")), pfRoot))
    {
        std::cerr << "Failed to write physical_field.json" << std::endl;
        return 1;
    }

    return solveAndWriteProjectMeta(
        dir, targetDir,
        QStringLiteral("海水中20号钢与304不锈钢电偶腐蚀示例"),
        QStringLiteral("GalvanicCorrosionDemo.xml"),
        mshFileName,
        QStringLiteral("galvanic_demo"),
        QStringLiteral("corrosion/galvanic_demo"),
        {bcAnode, bcCathode, bcWall}) ? 0 : 1;
}

int generateManualBoundaryDemo(const QString& targetDir)
{
    QDir dir(targetDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral(".")))
    {
        std::cerr << "Failed to create manual project directory: " << targetDir.toStdString() << std::endl;
        return 1;
    }

    const QString mshFileName = QStringLiteral("seawater_tank.msh");
    if (!writeSingleDomainTankMesh(dir.filePath(mshFileName)))
    {
        std::cerr << "Failed to write seawater_tank.msh" << std::endl;
        return 1;
    }

    CorrosionMaterialStore store;
    store.resetProjectToDefaults();

    auto findCatalogIdByName = [&](const QString& name) -> QString {
        for (const auto& m : store.catalogMetals())
        {
            if (m.name == name)
                return m.id;
        }
        return {};
    };
    MetalMaterialData steel, stainless;
    if (store.ensureCatalogMetalLoaded(findCatalogIdByName(QStringLiteral("20#碳素钢")), steel))
    {
        steel.id = QStringLiteral("metal-20steel");
        steel.assignedDomainIds.clear();
        store.upsertProjectMetal(steel);
    }
    if (store.ensureCatalogMetalLoaded(findCatalogIdByName(QStringLiteral("304奥氏体不锈钢")), stainless))
    {
        stainless.id = QStringLiteral("metal-304ss");
        stainless.assignedDomainIds.clear();
        store.upsertProjectMetal(stainless);
    }
    // Single-domain seawater only; no solid metal domains exist in mesh.
    store.assignDomainsToMaterial(QStringLiteral("elec-seawater"), {1});

    QString storeErr;
    if (!store.saveToProjectDir(targetDir, &storeErr))
    {
        std::cerr << "Failed to save manual material.json: " << storeErr.toStdString() << std::endl;
        return 1;
    }

    // Non-inherited manual boundary conditions (Tafel + Butler-Volmer)
    BoundaryCondition bcAnode;
    bcAnode.physId = 10;
    bcAnode.name = QStringLiteral("电极表面_碳钢Tafel(手动参数)");
    bcAnode.type = BoundaryType::ElectrodeSurface;
    bcAnode.inheritFromDomainMaterial = false;
    bcAnode.kineticModel = ElectrodeKineticModel::Tafel;
    bcAnode.phiMetalV = 0.0;
    bcAnode.eeqV = -0.72;
    bcAnode.useAnodicTafel = true;
    bcAnode.i0AAM2 = 2.0;
    bcAnode.betaAVDec = 0.08;
    bcAnode.useCathodicTafel = true;
    bcAnode.i0CAM2 = 2.0;
    bcAnode.betaCVDec = 0.12;
    bcAnode.molarMassGMol = 55.85;
    bcAnode.densityGCm3 = 7.85;
    bcAnode.electrons = 2.0;

    BoundaryCondition bcCathode;
    bcCathode.physId = 11;
    bcCathode.name = QStringLiteral("电极表面_铜合金BV(手动参数)");
    bcCathode.type = BoundaryType::ElectrodeSurface;
    bcCathode.inheritFromDomainMaterial = false;
    bcCathode.kineticModel = ElectrodeKineticModel::ButlerVolmer;
    bcCathode.phiMetalV = 0.0;
    bcCathode.eeqV = -0.20;
    bcCathode.i0BvAM2 = 0.8;
    bcCathode.alphaA = 0.5;
    bcCathode.alphaC = 0.5;
    bcCathode.temperatureK = 298.15;
    bcCathode.molarMassGMol = 63.55;
    bcCathode.densityGCm3 = 8.96;
    bcCathode.electrons = 2.0;

    BoundaryCondition bcWall;
    bcWall.physId = 12;
    bcWall.name = QStringLiteral("绝缘_海水槽壁面");
    bcWall.type = BoundaryType::Insulation;

    QJsonObject pfRoot;
    pfRoot[QStringLiteral("schema")] = 2;

    QJsonObject envObj;
    envObj[QStringLiteral("mode")] = static_cast<int>(EnvironmentMode::Immersion);
    envObj[QStringLiteral("useTimeSeries")] = false;
    envObj[QStringLiteral("conductivitySm")] = 5.0;
    envObj[QStringLiteral("dissolvedOxygenMgL")] = 6.5;
    envObj[QStringLiteral("salinityPpt")] = 35.0;
    envObj[QStringLiteral("ph")] = 8.1;
    envObj[QStringLiteral("temperatureC")] = 25.0;
    envObj[QStringLiteral("pressureKpa")] = 101.325;
    envObj[QStringLiteral("humidityPct")] = 65.0;
    envObj[QStringLiteral("saltFallMg100Cm2")] = 43.0;
    envObj[QStringLiteral("series")] = QJsonArray();
    pfRoot[QStringLiteral("environment")] = envObj;

    QJsonObject domObj;
    domObj[QStringLiteral("physId")] = 1;
    domObj[QStringLiteral("name")] = QStringLiteral("Seawater_Electrolyte");
    domObj[QStringLiteral("materialId")] = QStringLiteral("elec-seawater");
    domObj[QStringLiteral("sigmaSm")] = 5.0;
    pfRoot[QStringLiteral("domains")] = QJsonArray{domObj};

    auto makeNodeJson = [&](const QString& id, const BoundaryCondition& bc) {
        QJsonObject no;
        no[QStringLiteral("id")] = id;
        no[QStringLiteral("name")] = bc.name;
        no[QStringLiteral("type")] = static_cast<int>(bc.type);
        no[QStringLiteral("physIds")] = QJsonArray{bc.physId};
        no[QStringLiteral("params")] = bcParamsToJson(bc);
        return no;
    };
    pfRoot[QStringLiteral("boundaryNodes")] = QJsonArray{
        makeNodeJson(QStringLiteral("bc-anode-manual-tafel"), bcAnode),
        makeNodeJson(QStringLiteral("bc-cathode-manual-bv"), bcCathode),
        makeNodeJson(QStringLiteral("bc-insulation-walls"), bcWall)
    };
    if (!writeJsonFile(dir.filePath(QStringLiteral("physical_field.json")), pfRoot))
    {
        std::cerr << "Failed to write manual physical_field.json" << std::endl;
        return 1;
    }

    return solveAndWriteProjectMeta(
        dir, targetDir,
        QStringLiteral("单域海水电偶腐蚀(边界面手动参数)示例"),
        QStringLiteral("ManualBoundaryDemo.xml"),
        mshFileName,
        QStringLiteral("manual_bc_demo"),
        QStringLiteral("corrosion/manual_bc_demo"),
        {bcAnode, bcCathode, bcWall}) ? 0 : 1;
}

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    if (argc > 1)
    {
        const QString arg1 = QDir::cleanPath(QString::fromLocal8Bit(argv[1]));
        if (arg1 == QLatin1String("--manual"))
        {
            const QString dir = (argc > 2)
                ? QDir::cleanPath(QString::fromLocal8Bit(argv[2]))
                : QStringLiteral("C:/project/CAE/ElectroCorrCAE/examples/ManualBoundaryDemo");
            return generateManualBoundaryDemo(dir);
        }
        return generateGalvanicAssemblyDemo(arg1);
    }

    const int r1 = generateGalvanicAssemblyDemo(
        QStringLiteral("C:/project/CAE/ElectroCorrCAE/examples/GalvanicCorrosionDemo"));
    if (r1 != 0)
        return r1;
    return generateManualBoundaryDemo(
        QStringLiteral("C:/project/CAE/ElectroCorrCAE/examples/ManualBoundaryDemo"));
}
