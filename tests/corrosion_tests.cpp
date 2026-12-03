#include "PolarizationAnalyzer.h"
#include "ThinFilmAnalyzer.h"
#include "MfemCorrosionSolver.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTextStream>

#include <vtkCellData.h>
#include <vtkPointData.h>
#include <vtkSmartPointer.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <cmath>
#include <iostream>
#include <vector>

using namespace Corrosion;

namespace
{

int g_failures = 0;

void check(bool cond, const QString& label, const QString& detail = QString())
{
    if (cond)
    {
        std::cout << "[PASS] " << label.toStdString();
        if (!detail.isEmpty())
            std::cout << " (" << detail.toStdString() << ")";
        std::cout << std::endl;
    }
    else
    {
        ++g_failures;
        std::cerr << "[FAIL] " << label.toStdString();
        if (!detail.isEmpty())
            std::cerr << " (" << detail.toStdString() << ")";
        std::cerr << std::endl;
    }
}

bool writeUnitCubeGmsh22(const QString& mshPath)
{
    QFile f(mshPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&f);
    out << "$MeshFormat\n2.2 0 8\n$EndMeshFormat\n";
    out << "$PhysicalNames\n4\n"
        << "2 10 \"Anode\"\n"
        << "2 11 \"Cathode\"\n"
        << "2 12 \"InsulatedWalls\"\n"
        << "3 1 \"Electrolyte\"\n"
        << "$EndPhysicalNames\n";
    out << "$Nodes\n8\n"
        << "1 0 0 0\n"
        << "2 1 0 0\n"
        << "3 1 1 0\n"
        << "4 0 1 0\n"
        << "5 0 0 1\n"
        << "6 1 0 1\n"
        << "7 1 1 1\n"
        << "8 0 1 1\n"
        << "$EndNodes\n";
    // 12 boundary triangles + 6 Kuhn tetrahedra covering [0,1]^3
    out << "$Elements\n18\n"
        // x=0 (tag 10)
        << "1 2 2 10 1 1 4 8\n"
        << "2 2 2 10 1 1 8 5\n"
        // x=1 (tag 11)
        << "3 2 2 11 2 2 3 7\n"
        << "4 2 2 11 2 2 7 6\n"
        // y=0 (tag 12)
        << "5 2 2 12 3 1 6 2\n"
        << "6 2 2 12 3 1 5 6\n"
        // y=1 (tag 12)
        << "7 2 2 12 4 3 4 7\n"
        << "8 2 2 12 4 4 8 7\n"
        // z=0 (tag 12)
        << "9 2 2 12 5 1 2 3\n"
        << "10 2 2 12 5 1 3 4\n"
        // z=1 (tag 12)
        << "11 2 2 12 6 5 6 7\n"
        << "12 2 2 12 6 8 5 7\n"
        // 6 tets (tag 1)
        << "13 4 2 1 1 1 2 3 7\n"
        << "14 4 2 1 1 1 6 2 7\n"
        << "15 4 2 1 1 1 3 4 7\n"
        << "16 4 2 1 1 1 4 8 7\n"
        << "17 4 2 1 1 1 5 6 7\n"
        << "18 4 2 1 1 1 8 5 7\n"
        << "$EndElements\n";
    f.close();
    return true;
}

void testPolarizationLinearAnalysis(const QString& resDir, QVector<QPair<double, double>>& outSteelCurveSI)
{
    std::cout << "\n=== Test 1: Polarization Linear Analysis ===" << std::endl;

    QFile matFile(QDir(resDir).filePath(QStringLiteral("materials.json")));
    check(matFile.open(QIODevice::ReadOnly), QStringLiteral("Open materials.json"));
    const QJsonDocument doc = QJsonDocument::fromJson(matFile.readAll());
    check(doc.isArray() && doc.array().size() >= 37,
          QStringLiteral("materials.json contains >= 37 entries"),
          QString::number(doc.array().size()));

    struct TargetMat
    {
        QString file;
        double molar;
        double density;
        double electrons;
    };
    const QVector<TargetMat> targets = {
        {QStringLiteral("20#碳素钢.txt"), 55.9, 7.85, 2.0},
        {QStringLiteral("Q235碳素钢.txt"), 55.9, 7.85, 2.0},
        {QStringLiteral("304奥氏体不锈钢.txt"), 55.8, 7.93, 2.5},
        {QStringLiteral("Al-Zn-In牺牲阳极.txt"), 27.0, 2.75, 3.0}
    };

    const PolarizationAnalysisParams params;
    for (const auto& t : targets)
    {
        const QString curvePath = QDir(resDir).filePath(QStringLiteral("polarization_curves/%1").arg(t.file));
        QString errMsg;
        const auto parsed = PolarizationAnalyzer::loadCurvesFromFile(
            curvePath, QStringLiteral("current-potential"), 1.0, &errMsg);
        check(!parsed.isEmpty(), QStringLiteral("Load %1").arg(t.file), errMsg);
        if (parsed.isEmpty())
            continue;

        const auto res = PolarizationAnalyzer::analyzeLinear(
            parsed.first().points, params, t.molar, t.density, t.electrons);
        check(res.valid && std::isfinite(res.ecorrV) && std::isfinite(res.icorrACm2) &&
                  std::isfinite(res.corrosionRateMmYear),
              QStringLiteral("Analyze %1").arg(t.file),
              QStringLiteral("Ecorr=%1V icorr=%2A/cm2 ba=%3 bc=%4 Vcorr=%5mm/y")
                  .arg(res.ecorrV, 0, 'f', 4)
                  .arg(res.icorrACm2, 0, 'e', 3)
                  .arg(res.betaAMvDec, 0, 'f', 1)
                  .arg(res.betaCMvDec, 0, 'f', 1)
                  .arg(res.corrosionRateMmYear, 0, 'f', 3));

        if (t.file == QStringLiteral("20#碳素钢.txt"))
        {
            check(std::abs(res.ecorrV - (-0.74)) <= 0.025,
                  QStringLiteral("20# steel Ecorr ~ -0.74 V"),
                  QString::number(res.ecorrV, 'f', 4));
            check(std::abs(res.icorrACm2 - 0.00103) <= 0.00103 * 0.20,
                  QStringLiteral("20# steel icorr ~ 1.03e-3 A/cm2"),
                  QString::number(res.icorrACm2, 'e', 3));
            check(std::abs(res.betaAMvDec - 80.1) <= 10.0,
                  QStringLiteral("20# steel beta_a ~ +80.1 mV/dec"),
                  QString::number(res.betaAMvDec, 'f', 2));
            check(std::abs(res.betaCMvDec - (-101.0)) <= 12.0,
                  QStringLiteral("20# steel beta_c ~ -101 mV/dec"),
                  QString::number(res.betaCMvDec, 'f', 2));
            check(std::abs(res.corrosionRateMmYear - 12.012) <= 12.012 * 0.20,
                  QStringLiteral("20# steel Vcorr ~ 12.012 mm/year"),
                  QString::number(res.corrosionRateMmYear, 'f', 3));

            // Save monotonic SI curve (V, A/m^2) for integration test 4b
            outSteelCurveSI.clear();
            for (const auto& pt : res.processedCurve)
                outSteelCurveSI.push_back({pt.potentialV, pt.currentDensityACm2 * 10000.0});
        }
    }
}

void testThinFilmAnalysis(const QString& resDir)
{
    std::cout << "\n=== Test 2: Thin-Film 365-Day Analysis ===" << std::endl;

    auto loadEnv = [&](const QString& fileName) {
        QString err;
        const QString p = QDir(resDir).filePath(QStringLiteral("environment_curves/%1").arg(fileName));
        const auto ser = ThinFilmAnalyzer::loadTimeSeriesTxt(p, &err);
        check(!ser.isEmpty(), QStringLiteral("Load %1").arg(fileName), QStringLiteral("points=%1 %2").arg(ser.size()).arg(err));
        return ser;
    };

    const auto tSer = loadEnv(QStringLiteral("温度365.txt"));
    const auto rhSer = loadEnv(QStringLiteral("湿度365.txt"));
    const auto phSer = loadEnv(QStringLiteral("ph365.txt"));
    const auto pSer = loadEnv(QStringLiteral("P365.txt"));
    const auto ldSer = loadEnv(QStringLiteral("LD365.txt"));

    const auto tf = ThinFilmAnalyzer::analyzeFromSeries(
        QStringLiteral("TestRegionThinFilm"), QStringLiteral("Marine365"),
        tSer, rhSer, phSer, pSer, ldSer, 0.1);

    check(!tf.points.isEmpty(), QStringLiteral("ThinFilm produces output points"), QString::number(tf.points.size()));
    check(tf.dryHours + tf.dampHours + tf.wetHours == tf.points.size(),
          QStringLiteral("Dry+Damp+Wet sum equals point count"),
          QStringLiteral("%1+%2+%3=%4").arg(tf.dryHours).arg(tf.dampHours).arg(tf.wetHours).arg(tf.points.size()));
    check(std::isfinite(tf.meanConductivitySm) && tf.meanConductivitySm > 0.0,
          QStringLiteral("Mean conductivity finite > 0"),
          QString::number(tf.meanConductivitySm, 'f', 4));
    check(std::isfinite(tf.meanFilmThicknessM) && tf.meanFilmThicknessM > 0.0,
          QStringLiteral("Mean film thickness finite > 0"),
          QString::number(tf.meanFilmThicknessM, 'e', 3));
}

bool verifyVtuArrays(const QString& vtuPath, const QStringList& expectedArrays)
{
    if (!QFile::exists(vtuPath))
        return false;
    auto reader = vtkSmartPointer<vtkXMLUnstructuredGridReader>::New();
    const QByteArray local = QDir::toNativeSeparators(vtuPath).toLocal8Bit();
    reader->SetFileName(local.constData());
    reader->Update();
    vtkUnstructuredGrid* grid = reader->GetOutput();
    if (!grid || grid->GetNumberOfPoints() <= 0 || grid->GetNumberOfCells() <= 0)
        return false;

    for (const QString& arr : expectedArrays)
    {
        const QByteArray name = arr.toUtf8();
        const bool inPt = grid->GetPointData() && grid->GetPointData()->GetArray(name.constData()) != nullptr;
        const bool inCell = grid->GetCellData() && grid->GetCellData()->GetArray(name.constData()) != nullptr;
        if (!inPt && !inCell)
        {
            std::cerr << "  Missing VTU array: " << arr.toStdString() << std::endl;
            return false;
        }
    }
    return true;
}

void testMfemPrimaryCurrent(const QString& meshPath, const QString& outBaseDir)
{
    std::cout << "\n=== Test 3: MFEM Primary Current Distribution [0,1]^3 ===" << std::endl;

    MfemSolveConfig cfg;
    cfg.meshFilePath = meshPath;
    cfg.outputDir = QDir(outBaseDir).filePath(QStringLiteral("primary_vtk"));
    QDir().mkpath(cfg.outputDir);
    cfg.outputPrefix = QStringLiteral("primary");
    cfg.mode = SolveMode::PrimaryCurrent;
    cfg.feOrder = 1;
    cfg.refineLevels = 1;
    cfg.attrSigma[1] = 5.0;

    BoundaryCondition bc0;
    bc0.physId = 10;
    bc0.name = QStringLiteral("Left");
    bc0.type = BoundaryType::FixedPotential;
    bc0.fixedPotentialV = 0.0;

    BoundaryCondition bc1;
    bc1.physId = 11;
    bc1.name = QStringLiteral("Right");
    bc1.type = BoundaryType::FixedPotential;
    bc1.fixedPotentialV = 1.0;

    BoundaryCondition bcWall;
    bcWall.physId = 12;
    bcWall.name = QStringLiteral("Walls");
    bcWall.type = BoundaryType::Insulation;

    cfg.boundaryConditions = {bc0, bc1, bcWall};

    const auto res = MfemCorrosionSolver::solve(cfg);
    check(res.success, QStringLiteral("Primary solve succeeded"), res.errorMessage);
    check(std::abs(res.phiMinV - 0.0) <= 1e-4 && std::abs(res.phiMaxV - 1.0) <= 1e-4,
          QStringLiteral("Primary potential range [0, 1] V"),
          QStringLiteral("[%1, %2]").arg(res.phiMinV, 0, 'f', 5).arg(res.phiMaxV, 0, 'f', 5));
    check(std::abs(res.maxCurrentDensityAM2 - 5.0) <= 0.1,
          QStringLiteral("Primary current density |J| ~ 5.0 A/m2 (sigma=5, dPhi/dx=1)"),
          QString::number(res.maxCurrentDensityAM2, 'f', 4));
    check(!res.vtuFilePaths.isEmpty() &&
              verifyVtuArrays(res.vtuFilePaths.first(), {QStringLiteral("phil"), QStringLiteral("IlMag"), QStringLiteral("J")}),
          QStringLiteral("Primary VTU readable by VTK with phil/IlMag/J"));
}

void testMfemSecondaryCurrent(
    const QString& meshPath,
    const QString& outBaseDir,
    const QVector<QPair<double, double>>& steelCurveSI)
{
    std::cout << "\n=== Test 4: MFEM Secondary Current Nonlinear Solver ===" << std::endl;

    // 4a: Galvanic couple: Anode Tafel (tag 10) vs Cathode Butler-Volmer (tag 11)
    {
        MfemSolveConfig cfg;
        cfg.meshFilePath = meshPath;
        cfg.outputDir = QDir(outBaseDir).filePath(QStringLiteral("secondary_galvanic_vtk"));
        QDir().mkpath(cfg.outputDir);
        cfg.outputPrefix = QStringLiteral("galvanic");
        cfg.mode = SolveMode::SecondaryCurrent;
        cfg.feOrder = 1;
        cfg.refineLevels = 1;
        cfg.newtonRelTol = 1e-6;
        cfg.newtonMaxIter = 60;
        cfg.useLineSearch = true;
        cfg.usePrimaryWarmStart = true;
        cfg.attrSigma[1] = 5.0;

        BoundaryCondition anode;
        anode.physId = 10;
        anode.name = QStringLiteral("SteelAnode");
        anode.type = BoundaryType::ElectrodeSurface;
        anode.kineticModel = ElectrodeKineticModel::Tafel;
        anode.phiMetalV = 0.0;
        anode.eeqV = -0.74;
        anode.useAnodicTafel = true;
        anode.betaAVDec = 0.08;
        anode.i0AAM2 = 10.0;
        anode.useCathodicTafel = true;
        anode.betaCVDec = 0.10;
        anode.i0CAM2 = 10.0;
        anode.molarMassGMol = 55.9;
        anode.densityGCm3 = 7.85;
        anode.electrons = 2.0;

        BoundaryCondition cathode;
        cathode.physId = 11;
        cathode.name = QStringLiteral("NobelCathode");
        cathode.type = BoundaryType::ElectrodeSurface;
        cathode.kineticModel = ElectrodeKineticModel::ButlerVolmer;
        cathode.phiMetalV = 0.0;
        cathode.eeqV = -0.10;
        cathode.i0BvAM2 = 5.0;
        cathode.alphaA = 0.5;
        cathode.alphaC = 0.5;
        cathode.temperatureK = 298.15;

        BoundaryCondition wall;
        wall.physId = 12;
        wall.name = QStringLiteral("Walls");
        wall.type = BoundaryType::Insulation;

        cfg.boundaryConditions = {anode, cathode, wall};

        const auto res = MfemCorrosionSolver::solve(cfg);
        check(res.success, QStringLiteral("4a Galvanic Tafel+BV solve succeeded"), res.errorMessage);
        check(res.finalRelativeResidual < 1e-5,
              QStringLiteral("4a Newton converged (<1e-5)"),
              QString::number(res.finalRelativeResidual, 'e', 3));
        check(std::abs(res.netCurrentBalanceA) < 1e-4,
              QStringLiteral("4a Net current charge balance ~ 0"),
              QString::number(res.netCurrentBalanceA, 'e', 3));

        double anodeI = 0.0;
        double cathodeI = 0.0;
        double anodeRate = 0.0;
        for (const auto& s : res.electrodeSummaries)
        {
            if (s.physId == 10) { anodeI = s.totalCurrentA; anodeRate = s.maxCorrosionRateMmYear; }
            if (s.physId == 11) { cathodeI = s.totalCurrentA; }
        }
        check(anodeI > 0.0 && anodeRate > 0.0 && cathodeI < 0.0,
              QStringLiteral("4a Anode dissolves (+) while cathode is protected (-)"),
              QStringLiteral("Ia=%1A Rate=%2mm/y Ic=%3A").arg(anodeI, 0, 'f', 3).arg(anodeRate, 0, 'f', 3).arg(cathodeI, 0, 'f', 3));
        check(!res.vtuFilePaths.isEmpty() &&
                  verifyVtuArrays(res.vtuFilePaths.first(),
                                  {QStringLiteral("phil"), QStringLiteral("IlMag"), QStringLiteral("J"),
                                   QStringLiteral("itot"), QStringLiteral("corrosion_rate_mm_year")}),
              QStringLiteral("4a VTU readable by VTK with phil/IlMag/J/itot/corrosion_rate_mm_year"));
    }

    // 4b: Real parsed PolarizationCurve (20# steel) + ImpressedCurrent (ICCP)
    if (!steelCurveSI.isEmpty())
    {
        MfemSolveConfig cfg;
        cfg.meshFilePath = meshPath;
        cfg.outputDir = QDir(outBaseDir).filePath(QStringLiteral("secondary_iccp_vtk"));
        QDir().mkpath(cfg.outputDir);
        cfg.outputPrefix = QStringLiteral("iccp");
        cfg.mode = SolveMode::SecondaryCurrent;
        cfg.feOrder = 1;
        cfg.refineLevels = 1;
        cfg.newtonRelTol = 1e-5;
        cfg.newtonMaxIter = 80;
        cfg.useLineSearch = true;
        cfg.usePrimaryWarmStart = true;
        cfg.attrSigma[1] = 5.0;

        BoundaryCondition steel;
        steel.physId = 10;
        steel.name = QStringLiteral("20SteelCurve");
        steel.type = BoundaryType::ElectrodeSurface;
        steel.kineticModel = ElectrodeKineticModel::PolarizationCurve;
        steel.phiMetalV = 0.0;
        steel.eeqV = -0.74;
        steel.curvePointsV_AM2 = steelCurveSI;

        BoundaryCondition iccp;
        iccp.physId = 11;
        iccp.name = QStringLiteral("ICCP_Anode");
        iccp.type = BoundaryType::ImpressedCurrent;
        iccp.impressedCurrentIsTotal = false;
        iccp.impressedCurrentDensityAM2 = 2.0; // inject +2 A/m^2 from ICCP anode into electrolyte

        BoundaryCondition wall;
        wall.physId = 12;
        wall.name = QStringLiteral("Walls");
        wall.type = BoundaryType::Insulation;

        cfg.boundaryConditions = {steel, iccp, wall};

        const auto res = MfemCorrosionSolver::solve(cfg);
        check(res.success, QStringLiteral("4b PolarizationCurve + ICCP solve succeeded"), res.errorMessage);
        check(!res.vtuFilePaths.isEmpty() &&
                  verifyVtuArrays(res.vtuFilePaths.first(),
                                  {QStringLiteral("phil"), QStringLiteral("itot"), QStringLiteral("corrosion_rate_mm_year")}),
              QStringLiteral("4b VTU readable by VTK"));
    }

    // 4c: 3-body conformal assembly (Steel Tag 2 + Seawater Tag 1 + 304SS Tag 3)
    {
        const QString assemblyMeshPath = QDir(outBaseDir).filePath(QStringLiteral("assembly_3body.msh"));
        const int nxSteel = 2, nxElec = 6, nxSS = 2;
        const int nxTotal = nxSteel + nxElec + nxSS;
        const int ny = 3, nz = 3;
        const double ly = 0.4, lz = 0.4;
        auto xAt = [&](int i) -> double {
            if (i <= nxSteel) return -0.08 + 0.08 * double(i) / double(nxSteel);
            if (i <= nxSteel + nxElec) return 0.8 * double(i - nxSteel) / double(nxElec);
            return 0.8 + 0.08 * double(i - nxSteel - nxElec) / double(nxSS);
        };
        auto nid = [&](int i, int j, int k) -> int {
            return 1 + i * (ny + 1) * (nz + 1) + j * (nz + 1) + k;
        };

        QFile mf(assemblyMeshPath);
        check(mf.open(QIODevice::WriteOnly | QIODevice::Text), QStringLiteral("4c Write 3-body assembly Gmsh 2.2 mesh"));
        if (mf.isOpen())
        {
            QTextStream mout(&mf);
            mout << "$MeshFormat\n2.2 0 8\n$EndMeshFormat\n";
            mout << "$PhysicalNames\n7\n"
                 << "2 10 \"Interface_20Steel_Seawater\"\n"
                 << "2 11 \"Interface_304SS_Seawater\"\n"
                 << "2 12 \"Insulated_TankWalls\"\n"
                 << "2 13 \"Metal_OuterWalls\"\n"
                 << "3 1 \"Seawater_Electrolyte\"\n"
                 << "3 2 \"SteelPlate_20Steel\"\n"
                 << "3 3 \"StainlessPlate_304SS\"\n"
                 << "$EndPhysicalNames\n";

            const int nNodes = (nxTotal + 1) * (ny + 1) * (nz + 1);
            mout << "$Nodes\n" << nNodes << "\n";
            for (int i = 0; i <= nxTotal; ++i)
            {
                const double x = xAt(i);
                for (int j = 0; j <= ny; ++j)
                {
                    const double y = ly * double(j) / double(ny);
                    for (int k = 0; k <= nz; ++k)
                    {
                        const double z = lz * double(k) / double(nz);
                        mout << nid(i, j, k) << " " << x << " " << y << " " << z << "\n";
                    }
                }
            }
            mout << "$EndNodes\n";

            struct RawEl { int type; int phys; int ent; std::vector<int> nodes; };
            std::vector<RawEl> els;
            auto pushTri = [&](int phys, int ent, int a, int b, int c) {
                els.push_back({2, phys, ent, {a, b, c}});
            };

            // x-planes: metal outer (x=0 -> 13), interface Steel/Elec (x=nxSteel -> 10),
            // interface Elec/SS (x=nxSteel+nxElec -> 11), metal outer (x=nxTotal -> 13)
            for (int j = 0; j < ny; ++j)
            {
                for (int k = 0; k < nz; ++k)
                {
                    auto addXFace = [&](int i, int phys, int ent) {
                        const int v1 = nid(i, j, k), v4 = nid(i, j + 1, k), v8 = nid(i, j + 1, k + 1), v5 = nid(i, j, k + 1);
                        pushTri(phys, ent, v1, v4, v8);
                        pushTri(phys, ent, v1, v8, v5);
                    };
                    addXFace(0, 13, 1);
                    addXFace(nxSteel, 10, 2);
                    addXFace(nxSteel + nxElec, 11, 3);
                    addXFace(nxTotal, 13, 4);
                }
            }
            for (int i = 0; i < nxTotal; ++i)
            {
                const bool inElec = (i >= nxSteel && i < nxSteel + nxElec);
                const int wallPhys = inElec ? 12 : 13;
                for (int k = 0; k < nz; ++k)
                {
                    {
                        const int v1 = nid(i, 0, k), v2 = nid(i + 1, 0, k), v6 = nid(i + 1, 0, k + 1), v5 = nid(i, 0, k + 1);
                        pushTri(wallPhys, 5, v1, v6, v2);
                        pushTri(wallPhys, 5, v1, v5, v6);
                    }
                    {
                        const int v4 = nid(i, ny, k), v3 = nid(i + 1, ny, k), v7 = nid(i + 1, ny, k + 1), v8 = nid(i, ny, k + 1);
                        pushTri(wallPhys, 6, v3, v4, v7);
                        pushTri(wallPhys, 6, v4, v8, v7);
                    }
                }
                for (int j = 0; j < ny; ++j)
                {
                    {
                        const int v1 = nid(i, j, 0), v2 = nid(i + 1, j, 0), v3 = nid(i + 1, j + 1, 0), v4 = nid(i, j + 1, 0);
                        pushTri(wallPhys, 7, v1, v2, v3);
                        pushTri(wallPhys, 7, v1, v3, v4);
                    }
                    {
                        const int v5 = nid(i, j, nz), v6 = nid(i + 1, j, nz), v7 = nid(i + 1, j + 1, nz), v8 = nid(i, j + 1, nz);
                        pushTri(wallPhys, 8, v5, v6, v7);
                        pushTri(wallPhys, 8, v8, v5, v7);
                    }
                }
            }
            for (int i = 0; i < nxTotal; ++i)
            {
                const int volPhys = (i < nxSteel) ? 2 : ((i < nxSteel + nxElec) ? 1 : 3);
                for (int j = 0; j < ny; ++j)
                {
                    for (int k = 0; k < nz; ++k)
                    {
                        const int v1 = nid(i, j, k), v2 = nid(i + 1, j, k), v3 = nid(i + 1, j + 1, k), v4 = nid(i, j + 1, k);
                        const int v5 = nid(i, j, k + 1), v6 = nid(i + 1, j, k + 1), v7 = nid(i + 1, j + 1, k + 1), v8 = nid(i, j + 1, k + 1);
                        els.push_back({4, volPhys, volPhys, {v1, v2, v3, v7}});
                        els.push_back({4, volPhys, volPhys, {v1, v6, v2, v7}});
                        els.push_back({4, volPhys, volPhys, {v1, v3, v4, v7}});
                        els.push_back({4, volPhys, volPhys, {v1, v4, v8, v7}});
                        els.push_back({4, volPhys, volPhys, {v1, v5, v6, v7}});
                        els.push_back({4, volPhys, volPhys, {v1, v8, v5, v7}});
                    }
                }
            }

            mout << "$Elements\n" << els.size() << "\n";
            for (size_t idx = 0; idx < els.size(); ++idx)
            {
                const auto& e = els[idx];
                mout << (idx + 1) << " " << e.type << " 2 " << e.phys << " " << e.ent;
                for (int nv : e.nodes)
                    mout << " " << nv;
                mout << "\n";
            }
            mout << "$EndElements\n";
            mf.close();
        }

        MfemSolveConfig cfg;
        cfg.meshFilePath = assemblyMeshPath;
        cfg.outputDir = QDir(outBaseDir).filePath(QStringLiteral("assembly_3body_vtk"));
        QDir().mkpath(cfg.outputDir);
        cfg.outputPrefix = QStringLiteral("assembly3");
        cfg.mode = SolveMode::SecondaryCurrent;
        cfg.feOrder = 1;
        cfg.refineLevels = 0;
        cfg.newtonRelTol = 1e-5;
        cfg.newtonMaxIter = 80;
        cfg.useLineSearch = true;
        cfg.usePrimaryWarmStart = true;
        cfg.attrSigma[1] = 4.0; // Only Seawater Tag 1 is electrolyte; Tags 2 & 3 are solid metals

        BoundaryCondition anode;
        anode.physId = 10;
        anode.name = QStringLiteral("20Steel_Interface");
        anode.type = BoundaryType::ElectrodeSurface;
        anode.kineticModel = ElectrodeKineticModel::Tafel;
        anode.eeqV = -0.68;
        anode.useAnodicTafel = true;
        anode.betaAVDec = 0.07;
        anode.i0AAM2 = 2.0;
        anode.useCathodicTafel = true;
        anode.betaCVDec = 0.12;
        anode.i0CAM2 = 2.0;

        BoundaryCondition cathode;
        cathode.physId = 11;
        cathode.name = QStringLiteral("304SS_Interface");
        cathode.type = BoundaryType::ElectrodeSurface;
        cathode.kineticModel = ElectrodeKineticModel::Tafel;
        cathode.eeqV = -0.22;
        cathode.useAnodicTafel = true;
        cathode.betaAVDec = 0.12;
        cathode.i0AAM2 = 0.5;
        cathode.useCathodicTafel = true;
        cathode.betaCVDec = 0.11;
        cathode.i0CAM2 = 0.5;

        BoundaryCondition wall;
        wall.physId = 12;
        wall.name = QStringLiteral("TankWalls");
        wall.type = BoundaryType::Insulation;

        cfg.boundaryConditions = {anode, cathode, wall};

        const auto res = MfemCorrosionSolver::solve(cfg);
        check(res.success, QStringLiteral("4c 3-body assembly submesh solve succeeded"), res.errorMessage);
        double iA = 0.0, iC = 0.0;
        for (const auto& s : res.electrodeSummaries)
        {
            if (s.physId == 10) iA = s.totalCurrentA;
            if (s.physId == 11) iC = s.totalCurrentA;
        }
        const double relBal = std::abs(iA + iC) / std::max(std::abs(iA), 1e-12);
        check(iA > 0.0 && iC < 0.0 && relBal < 1e-2,
              QStringLiteral("4c 3-body charge conservation (Ia>0, Ic<0, |Ia+Ic|/|Ia|<1%)"),
              QStringLiteral("Ia=%1A Ic=%2A rel=%3").arg(iA, 0, 'f', 4).arg(iC, 0, 'f', 4).arg(relBal, 0, 'e', 2));
        check(!res.vtuFilePaths.isEmpty() &&
                  verifyVtuArrays(res.vtuFilePaths.first(),
                                  {QStringLiteral("phil"), QStringLiteral("IlMag"), QStringLiteral("J"), QStringLiteral("itot")}),
              QStringLiteral("4c 3-body VTU readable by VTK"));
    }
}

} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    const QString resDir = QStringLiteral(ELECTROCORR_RESOURCES_DIR);
    QVector<QPair<double, double>> steelCurveSI;

    testPolarizationLinearAnalysis(resDir, steelCurveSI);
    testThinFilmAnalysis(resDir);

    QTemporaryDir tempDir;
    check(tempDir.isValid(), QStringLiteral("Create temporary directory for MFEM mesh tests"));
    if (tempDir.isValid())
    {
        const QString meshPath = tempDir.filePath(QStringLiteral("unit_cube.msh"));
        check(writeUnitCubeGmsh22(meshPath), QStringLiteral("Write unit cube Gmsh 2.2 mesh"));
        testMfemPrimaryCurrent(meshPath, tempDir.path());
        testMfemSecondaryCurrent(meshPath, tempDir.path(), steelCurveSI);
    }

    std::cout << "\nSummary: failures = " << g_failures << std::endl;
    return (g_failures == 0) ? 0 : 1;
}
