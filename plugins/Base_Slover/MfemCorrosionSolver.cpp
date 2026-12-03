#include "MfemCorrosionSolver.h"

#include "mfem.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace Corrosion
{
namespace
{
constexpr double kLn10 = 2.302585092994046;
constexpr double kFaraday = 96485.33212;
constexpr double kGasR = 8.31446;
constexpr double kSecondsPerYear = 365.25 * 24.0 * 3600.0;
constexpr double kMmPerCm = 10.0;

inline int normDof(int dof) { return (dof < 0) ? (-1 - dof) : dof; }
inline double dofSign(int dof) { return (dof < 0) ? -1.0 : 1.0; }

double faradayRateFromCurrentDensityAM2(double jAM2, const BoundaryCondition* bc)
{
    if (jAM2 <= 0.0 || !bc)
        return 0.0;
    const double jACm2 = jAM2 * 1.0e-4;
    const double m = std::max(1.0, bc->molarMassGMol);
    const double rho = std::max(0.1, bc->densityGCm3);
    const double n = std::max(0.5, bc->electrons);
    const double vCmS = jACm2 * m / (n * kFaraday * rho);
    return vCmS * kMmPerCm * kSecondsPerYear;
}

void evalElectrodeKinetics(
    double phiE,
    const BoundaryCondition& bc,
    double& outJ,
    double& outDjDphiE)
{
    outJ = 0.0;
    outDjDphiE = 0.0;

    if (bc.type != BoundaryType::ElectrodeSurface)
        return;

    if (bc.kineticModel == ElectrodeKineticModel::PolarizationCurve && !bc.curvePointsV_AM2.isEmpty())
    {
        // Electrode potential relative to solution: E = phiM - phiE
        const double eEff = bc.phiMetalV - phiE;
        double djDe = 0.0;
        evaluatePolarizationCurveSI(eEff, bc.curvePointsV_AM2, outJ, djDe);
        outDjDphiE = -djDe;
        return;
    }

    const double eta = bc.phiMetalV - phiE - bc.eeqV;

    if (bc.kineticModel == ElectrodeKineticModel::Tafel)
    {
        double djdEta = 0.0;
        if (bc.useAnodicTafel)
        {
            const double betaA = std::max(1e-6, std::abs(bc.betaAVDec));
            const double arg = std::clamp(eta / betaA, -30.0, 30.0);
            const double ja = bc.i0AAM2 * std::pow(10.0, arg);
            outJ += ja;
            djdEta += (kLn10 / betaA) * ja;
        }
        if (bc.useCathodicTafel)
        {
            const double betaC = std::max(1e-6, std::abs(bc.betaCVDec));
            const double arg = std::clamp(-eta / betaC, -30.0, 30.0);
            const double t = std::pow(10.0, arg);
            outJ += -bc.i0CAM2 * t;
            djdEta += (kLn10 / betaC) * bc.i0CAM2 * t;
        }
        outDjDphiE = -djdEta;
        return;
    }

    if (bc.kineticModel == ElectrodeKineticModel::ButlerVolmer)
    {
        const double tempK = std::max(200.0, bc.temperatureK);
        const double ka = bc.alphaA * kFaraday / (kGasR * tempK);
        const double kc = bc.alphaC * kFaraday / (kGasR * tempK);
        const double expA = std::exp(std::clamp(ka * eta, -40.0, 40.0));
        const double expC = std::exp(std::clamp(-kc * eta, -40.0, 40.0));
        outJ = bc.i0BvAM2 * (expA - expC);
        const double djdEta = bc.i0BvAM2 * (ka * expA + kc * expC);
        outDjDphiE = -djdEta;
    }
}

class BdrDirichletPhiCoef final : public mfem::Coefficient
{
public:
    BdrDirichletPhiCoef(const mfem::Mesh& mesh, const std::map<int, double>& bdrPhi)
        : m_mesh(mesh), m_bdrPhi(bdrPhi) {}

    double Eval(mfem::ElementTransformation& T, const mfem::IntegrationPoint&) override
    {
        const int battr = m_mesh.GetBdrAttribute(T.ElementNo);
        auto it = m_bdrPhi.find(battr);
        return (it != m_bdrPhi.end()) ? it->second : 0.0;
    }

private:
    const mfem::Mesh& m_mesh;
    const std::map<int, double>& m_bdrPhi;
};

class BdrItotCoef final : public mfem::Coefficient
{
public:
    BdrItotCoef(
        const mfem::GridFunction& phi,
        const mfem::Mesh& mesh,
        const std::map<int, const BoundaryCondition*>& bcMap,
        const std::map<int, double>& iccpDensityMap)
        : m_phi(phi), m_mesh(mesh), m_bcMap(bcMap), m_iccpMap(iccpDensityMap) {}

    double Eval(mfem::ElementTransformation& T, const mfem::IntegrationPoint& ip) override
    {
        const int battr = m_mesh.GetBdrAttribute(T.ElementNo);
        auto itIccp = m_iccpMap.find(battr);
        if (itIccp != m_iccpMap.end())
            return itIccp->second;

        auto it = m_bcMap.find(battr);
        if (it == m_bcMap.end() || !it->second)
            return 0.0;
        const BoundaryCondition& bc = *it->second;
        if (bc.type != BoundaryType::ElectrodeSurface ||
            bc.kineticModel == ElectrodeKineticModel::PrimaryFixedPotential)
            return 0.0;
        const double phiE = m_phi.GetValue(T, ip);
        double j = 0.0, dj = 0.0;
        evalElectrodeKinetics(phiE, bc, j, dj);
        return j;
    }

private:
    const mfem::GridFunction& m_phi;
    const mfem::Mesh& m_mesh;
    const std::map<int, const BoundaryCondition*>& m_bcMap;
    const std::map<int, double>& m_iccpMap;
};

class BdrCorrosionRateCoef final : public mfem::Coefficient
{
public:
    BdrCorrosionRateCoef(
        const mfem::GridFunction& phi,
        const mfem::Mesh& mesh,
        const std::map<int, const BoundaryCondition*>& bcMap,
        const std::map<int, double>& iccpDensityMap)
        : m_itot(phi, mesh, bcMap, iccpDensityMap), m_mesh(mesh), m_bcMap(bcMap) {}

    double Eval(mfem::ElementTransformation& T, const mfem::IntegrationPoint& ip) override
    {
        const int battr = m_mesh.GetBdrAttribute(T.ElementNo);
        auto it = m_bcMap.find(battr);
        if (it == m_bcMap.end() || !it->second)
            return 0.0;
        const double j = m_itot.Eval(T, ip);
        return faradayRateFromCurrentDensityAM2(j, it->second);
    }

private:
    BdrItotCoef m_itot;
    const mfem::Mesh& m_mesh;
    const std::map<int, const BoundaryCondition*>& m_bcMap;
};

double interpolateEnvSeries(const QVector<QPair<double, double>>& pts, double t, bool stepPrev)
{
    if (pts.isEmpty())
        return 0.0;
    if (t <= pts.first().first)
        return pts.first().second;
    if (t >= pts.last().first)
        return pts.last().second;
    auto it = std::upper_bound(pts.cbegin(), pts.cend(), t,
                               [](double v, const QPair<double, double>& p) { return v < p.first; });
    const int idx = std::clamp(static_cast<int>(std::distance(pts.cbegin(), it)) - 1,
                               0,
                               static_cast<int>(pts.size()) - 2);
    if (stepPrev)
        return pts[idx].second;
    const double dt = pts[idx + 1].first - pts[idx].first;
    if (std::abs(dt) < 1e-15)
        return pts[idx].second;
    return pts[idx].second + (t - pts[idx].first) / dt * (pts[idx + 1].second - pts[idx].second);
}

QString exportVtuStep(
    mfem::Mesh& mesh,
    int order,
    const QString& vtkDir,
    const QString& stepName,
    double timeVal,
    int cycleIdx,
    mfem::GridFunction& phi,
    mfem::GridFunction& IlMag,
    mfem::GridFunction& Javg,
    mfem::GridFunction& Jx,
    mfem::GridFunction& Jy,
    mfem::GridFunction& Jz,
    mfem::GridFunction& itot,
    mfem::GridFunction& absItot,
    mfem::GridFunction& corrRate)
{
    QDir().mkpath(vtkDir);
    const std::string collection = stepName.toStdString();
    const std::string prefix = vtkDir.toStdString();

    mfem::ParaViewDataCollection dc(collection, &mesh);
    dc.SetPrefixPath(prefix);
    dc.SetDataFormat(mfem::VTKFormat::BINARY);
    dc.SetHighOrderOutput(false);
    dc.SetLevelsOfDetail(1);
    dc.RegisterField("phil", &phi);
    dc.RegisterField("IlMag", &IlMag);
    dc.RegisterField("J", &Javg);
    dc.RegisterField("Jx", &Jx);
    dc.RegisterField("Jy", &Jy);
    dc.RegisterField("Jz", &Jz);
    dc.RegisterField("itot", &itot);
    dc.RegisterField("abs_itot", &absItot);
    dc.RegisterField("corrosion_rate_mm_year", &corrRate);
    dc.SetCycle(cycleIdx);
    dc.SetTime(timeVal);
    dc.Save();

    const QString rawVtu = QDir(vtkDir).filePath(
        QStringLiteral("%1/Cycle%2/proc000000.vtu")
            .arg(stepName)
            .arg(cycleIdx, 6, 10, QLatin1Char('0')));
    const QString flatVtu = QDir(vtkDir).filePath(stepName + QStringLiteral(".vtu"));
    if (QFileInfo::exists(rawVtu))
    {
        QFile::remove(flatVtu);
        if (QFile::copy(rawVtu, flatVtu))
            return flatVtu;
        return rawVtu;
    }
    Q_UNUSED(order);
    return {};
}

MfemSolveResult solveSingleState(
    mfem::Mesh& mesh,
    const MfemSolveConfig& config,
    const QMap<int, double>& attrSigma,
    const QVector<BoundaryCondition>& bcs,
    int stepIndex,
    double timeHours,
    const std::atomic<bool>* cancelFlag,
    const MfemCorrosionSolver::LogCallback& logCb,
    const MfemCorrosionSolver::ProgressCallback& progressCb)
{
    using namespace mfem;
    MfemSolveResult res;

    const int dim = mesh.Dimension();
    if (dim < 2 || mesh.GetNE() <= 0)
    {
        res.errorMessage = QStringLiteral("网格维度或单元数无效 (dim=%1, NE=%2)。").arg(dim).arg(mesh.GetNE());
        return res;
    }

    H1_FECollection fec(std::clamp(config.feOrder, 1, 3), dim);
    FiniteElementSpace fespace(&mesh, &fec);
    const int ndofs = fespace.GetVSize();

    // 1. Element-wise conductivity sigma
    Vector sigmaVec(mesh.GetNE());
    const double fallbackSigma = attrSigma.isEmpty() ? 5.0 : attrSigma.first();
    for (int e = 0; e < mesh.GetNE(); ++e)
    {
        const int attr = mesh.GetAttribute(e);
        sigmaVec(e) = attrSigma.contains(attr) ? std::max(1e-8, attrSigma.value(attr)) : fallbackSigma;
    }
    PWConstCoefficient sigmaCoef(sigmaVec);

    // 2. Partition boundary conditions
    std::map<int, double> dirichletPhi;
    std::map<int, const BoundaryCondition*> bcMap;
    std::map<int, double> iccpNeumannDensity;
    QMap<int, double> bdrArea;

    for (const auto& bc : bcs)
        bcMap[bc.physId] = &bc;

    for (int be = 0; be < mesh.GetNBE(); ++be)
    {
        const int battr = mesh.GetBdrAttribute(be);
        ElementTransformation* Ttr = fespace.GetBdrElementTransformation(be);
        Geometry::Type geom = mesh.GetBdrElementBaseGeometry(be);
        const IntegrationRule& ir = IntRules.Get(geom, std::max(2, 2 * config.feOrder));
        double area = 0.0;
        for (int k = 0; k < ir.GetNPoints(); ++k)
        {
            const IntegrationPoint& ip = ir.IntPoint(k);
            Ttr->SetIntPoint(&ip);
            area += ip.weight * Ttr->Weight();
        }
        bdrArea[battr] = bdrArea.value(battr, 0.0) + area;
    }

    bool hasNonlinearElectrode = false;
    for (const auto& bc : bcs)
    {
        if (bc.type == BoundaryType::FixedPotential)
        {
            dirichletPhi[bc.physId] = bc.fixedPotentialV;
        }
        else if (bc.type == BoundaryType::Ground)
        {
            dirichletPhi[bc.physId] = 0.0;
        }
        else if (bc.type == BoundaryType::ElectrodeSurface)
        {
            if (config.mode == SolveMode::PrimaryCurrent ||
                bc.kineticModel == ElectrodeKineticModel::PrimaryFixedPotential)
            {
                dirichletPhi[bc.physId] = bc.phiMetalV;
            }
            else
            {
                hasNonlinearElectrode = true;
            }
        }
        else if (bc.type == BoundaryType::ImpressedCurrent)
        {
            if (bc.impressedCurrentIsTotal)
            {
                const double a = std::max(1e-15, bdrArea.value(bc.physId, 1.0));
                iccpNeumannDensity[bc.physId] = bc.impressedTotalCurrentA / a;
            }
            else
            {
                iccpNeumannDensity[bc.physId] = bc.impressedCurrentDensityAM2;
            }
        }
    }

    if (dirichletPhi.empty() && !hasNonlinearElectrode)
    {
        res.errorMessage = QStringLiteral("未设置任何电极或电位边界条件，问题欠定无法求解。");
        return res;
    }

    // 3. Stiffness matrix K = int sigma * grad(u) . grad(v)
    BilinearForm aLin(&fespace);
    aLin.AddDomainIntegrator(new DiffusionIntegrator(sigmaCoef));
    aLin.Assemble(0);
    aLin.Finalize(0);
    const SparseMatrix& K = aLin.SpMat();

    // Dirichlet markers & essential true DOFs
    const int maxBdrAttr = mesh.bdr_attributes.Size() > 0 ? mesh.bdr_attributes.Max() : 1;
    Array<int> essBdr(maxBdrAttr);
    essBdr = 0;
    for (const auto& kv : dirichletPhi)
    {
        if (kv.first >= 1 && kv.first <= essBdr.Size())
            essBdr[kv.first - 1] = 1;
    }
    Array<int> essTdofList;
    fespace.GetEssentialTrueDofs(essBdr, essTdofList);

    GridFunction phi(&fespace);
    phi = 0.0;
    BdrDirichletPhiCoef dirCoef(mesh, dirichletPhi);
    if (!dirichletPhi.empty())
        phi.ProjectBdrCoefficient(dirCoef, essBdr);

    // Helper: assemble linear system for Primary solve or warm start
    auto runLinearPrimary = [&](GridFunction& targetPhi) {
        LinearForm bLin(&fespace);
        bLin = 0.0;
        if (!iccpNeumannDensity.empty())
        {
            Vector neumannVec(maxBdrAttr);
            neumannVec = 0.0;
            for (const auto& kv : iccpNeumannDensity)
            {
                if (kv.first >= 1 && kv.first <= neumannVec.Size())
                    neumannVec(kv.first - 1) = kv.second;
            }
            PWConstCoefficient jNeumann(neumannVec);
            bLin.AddBoundaryIntegrator(new BoundaryLFIntegrator(jNeumann));
            bLin.Assemble();
        }
        SparseMatrix A;
        Vector B, X;
        aLin.FormLinearSystem(essTdofList, targetPhi, bLin, A, X, B);
        CGSolver cg;
        cg.SetOperator(A);
        cg.SetRelTol(config.linRelTol);
        cg.SetMaxIter(config.linMaxIter);
        cg.SetPrintLevel(0);
        GSSmoother M(A);
        cg.SetPreconditioner(M);
        cg.Mult(B, X);
        aLin.RecoverFEMSolution(X, bLin, targetPhi);
    };

    if (!hasNonlinearElectrode)
    {
        // Pure Primary Current Distribution
        if (dirichletPhi.empty())
        {
            res.errorMessage = QStringLiteral("一次电流分布需要至少一个电位或接地边界条件。");
            return res;
        }
        runLinearPrimary(phi);
        res.newtonIterations = 1;
        res.finalRelativeResidual = 0.0;
        if (logCb)
            logCb(QStringLiteral("[Primary] 线性求解完成：φ ∈ [%1, %2] V").arg(phi.Min()).arg(phi.Max()));
    }
    else
    {
        // Secondary Current Distribution (Newton-Raphson with backtracking line search)
        if (!dirichletPhi.empty() && config.usePrimaryWarmStart)
        {
            runLinearPrimary(phi);
        }
        else if (dirichletPhi.empty())
        {
            // Area-weighted initial guess for pure Robin galvanic problem so eta ~ 0 initially
            double weightedSum = 0.0;
            double totalArea = 0.0;
            for (const auto& bc : bcs)
            {
                if (bc.type == BoundaryType::ElectrodeSurface &&
                    bc.kineticModel != ElectrodeKineticModel::PrimaryFixedPotential)
                {
                    const double area = std::max(1e-12, bdrArea.value(bc.physId, 0.0));
                    double eTarget = bc.phiMetalV - bc.eeqV;
                    if (bc.kineticModel == ElectrodeKineticModel::PolarizationCurve && !bc.curvePointsV_AM2.isEmpty())
                    {
                        // Estimate zero-crossing potential
                        double bestE = bc.curvePointsV_AM2.first().first;
                        double bestAbsJ = std::abs(bc.curvePointsV_AM2.first().second);
                        for (const auto& pt : bc.curvePointsV_AM2)
                        {
                            if (std::abs(pt.second) < bestAbsJ)
                            {
                                bestAbsJ = std::abs(pt.second);
                                bestE = pt.first;
                            }
                        }
                        eTarget = bc.phiMetalV - bestE;
                    }
                    weightedSum += area * eTarget;
                    totalArea += area;
                }
            }
            if (totalArea > 0.0)
                phi = weightedSum / totalArea;
        }

        auto computeResidual = [&](const Vector& xVec, Vector& rVec) {
            rVec.SetSize(ndofs);
            rVec = 0.0;
            K.Mult(xVec, rVec);

            for (int be = 0; be < mesh.GetNBE(); ++be)
            {
                const int battr = mesh.GetBdrAttribute(be);
                auto itIccp = iccpNeumannDensity.find(battr);
                auto itBC = bcMap.find(battr);
                const bool isIccp = (itIccp != iccpNeumannDensity.end());
                const bool isElec = (itBC != bcMap.end() && itBC->second &&
                                     itBC->second->type == BoundaryType::ElectrodeSurface &&
                                     itBC->second->kineticModel != ElectrodeKineticModel::PrimaryFixedPotential);
                if (!isIccp && !isElec)
                    continue;

                Array<int> vdofsRaw;
                fespace.GetBdrElementDofs(be, vdofsRaw);
                const FiniteElement& fe = *fespace.GetBE(be);
                const int nd = fe.GetDof();
                Array<int> gdofs(nd);
                Vector sgn(nd), elX(nd), elRes(nd), shape(nd);
                elRes = 0.0;
                for (int i = 0; i < nd; ++i)
                {
                    gdofs[i] = normDof(vdofsRaw[i]);
                    sgn[i] = dofSign(vdofsRaw[i]);
                    elX[i] = sgn[i] * xVec[gdofs[i]];
                }

                ElementTransformation* Ttr = fespace.GetBdrElementTransformation(be);
                Geometry::Type geom = mesh.GetBdrElementBaseGeometry(be);
                const IntegrationRule& ir = IntRules.Get(geom, std::max(2, 2 * config.feOrder));
                for (int k = 0; k < ir.GetNPoints(); ++k)
                {
                    const IntegrationPoint& ip = ir.IntPoint(k);
                    Ttr->SetIntPoint(&ip);
                    const double w = ip.weight * Ttr->Weight();
                    fe.CalcShape(ip, shape);

                    double jVal = 0.0;
                    if (isIccp)
                    {
                        jVal = itIccp->second;
                    }
                    else
                    {
                        double phiE = 0.0;
                        for (int j = 0; j < nd; ++j)
                            phiE += elX[j] * shape[j];
                        double dj = 0.0;
                        evalElectrodeKinetics(phiE, *itBC->second, jVal, dj);
                    }
                    for (int i = 0; i < nd; ++i)
                        elRes[i] += (-jVal) * shape[i] * w;
                }

                for (int i = 0; i < nd; ++i)
                    rVec[gdofs[i]] += sgn[i] * elRes[i];
            }

            // Enforce zero residual on Dirichlet essential DOFs
            for (int i = 0; i < essTdofList.Size(); ++i)
                rVec[essTdofList[i]] = 0.0;
        };

        Vector xVec(phi.GetData(), ndofs);
        Vector residual(ndofs), delta(ndofs), candidateX(ndofs), candidateR(ndofs);
        double r0 = -1.0;
        bool converged = false;

        for (int it = 0; it < config.newtonMaxIter; ++it)
        {
            if (cancelFlag && cancelFlag->load())
            {
                res.errorMessage = QStringLiteral("计算已被用户取消。");
                return res;
            }

            computeResidual(xVec, residual);
            const double rnorm = residual.Norml2();
            if (it == 0)
                r0 = std::max(rnorm, 1e-30);
            const double relR = rnorm / r0;
            res.residualHistory.push_back(relR);
            res.newtonIterations = it + 1;
            res.finalRelativeResidual = relR;

            if (progressCb)
                progressCb(stepIndex, std::max(1, config.seriesSteps), relR);
            if (logCb)
                logCb(QStringLiteral("[Newton] iter %1: ||R||=%2, relR=%3")
                          .arg(it).arg(rnorm, 0, 'e', 3).arg(relR, 0, 'e', 3));

            const double absTol = std::max(1e-10, config.newtonRelTol);
            if ((rnorm < absTol || (relR < config.newtonRelTol && rnorm < 1e-5)) && it > 0)
            {
                converged = true;
                break;
            }

            // Assemble Jacobian J = K + J_bdr
            SparseMatrix J(K);
            for (int be = 0; be < mesh.GetNBE(); ++be)
            {
                const int battr = mesh.GetBdrAttribute(be);
                auto itBC = bcMap.find(battr);
                if (itBC == bcMap.end() || !itBC->second)
                    continue;
                const BoundaryCondition& bc = *itBC->second;
                if (bc.type != BoundaryType::ElectrodeSurface ||
                    bc.kineticModel == ElectrodeKineticModel::PrimaryFixedPotential)
                    continue;

                Array<int> vdofsRaw;
                fespace.GetBdrElementDofs(be, vdofsRaw);
                const FiniteElement& fe = *fespace.GetBE(be);
                const int nd = fe.GetDof();
                Array<int> gdofs(nd);
                Vector sgn(nd), elX(nd), shape(nd);
                DenseMatrix elJ(nd);
                elJ = 0.0;
                for (int i = 0; i < nd; ++i)
                {
                    gdofs[i] = normDof(vdofsRaw[i]);
                    sgn[i] = dofSign(vdofsRaw[i]);
                    elX[i] = sgn[i] * xVec[gdofs[i]];
                }

                ElementTransformation* Ttr = fespace.GetBdrElementTransformation(be);
                Geometry::Type geom = mesh.GetBdrElementBaseGeometry(be);
                const IntegrationRule& ir = IntRules.Get(geom, std::max(2, 2 * config.feOrder));
                for (int k = 0; k < ir.GetNPoints(); ++k)
                {
                    const IntegrationPoint& ip = ir.IntPoint(k);
                    Ttr->SetIntPoint(&ip);
                    const double w = ip.weight * Ttr->Weight();
                    fe.CalcShape(ip, shape);
                    double phiE = 0.0;
                    for (int j = 0; j < nd; ++j)
                        phiE += elX[j] * shape[j];
                    double jVal = 0.0, djDphi = 0.0;
                    evalElectrodeKinetics(phiE, bc, jVal, djDphi);
                    const double coef = std::max(1e-12, -djDphi);
                    for (int i = 0; i < nd; ++i)
                        for (int j = 0; j < nd; ++j)
                            elJ(i, j) += coef * shape[i] * shape[j] * w;
                }
                for (int i = 0; i < nd; ++i)
                    for (int j = 0; j < nd; ++j)
                        elJ(i, j) *= (sgn[i] * sgn[j]);
                J.AddSubMatrix(gdofs, gdofs, elJ);
            }

            // Apply essential Dirichlet DOFs symmetrically to Jacobian
            for (int i = 0; i < essTdofList.Size(); ++i)
                J.EliminateRowCol(essTdofList[i], mfem::Matrix::DIAG_ONE);

            Vector rhs(ndofs);
            rhs = residual;
            rhs *= -1.0;

            CGSolver linSolver;
            linSolver.SetOperator(J);
            linSolver.SetRelTol(config.linRelTol);
            linSolver.SetMaxIter(config.linMaxIter);
            linSolver.SetPrintLevel(0);
            GSSmoother prec(J);
            linSolver.SetPreconditioner(prec);
            delta = 0.0;
            linSolver.Mult(rhs, delta);

            // Backtracking line search
            double alpha = config.newtonDamping;
            if (config.useLineSearch)
            {
                for (int ls = 0; ls < 8; ++ls)
                {
                    candidateX = xVec;
                    candidateX.Add(alpha, delta);
                    computeResidual(candidateX, candidateR);
                    if (candidateR.Norml2() < rnorm)
                        break;
                    alpha *= 0.5;
                }
            }
            xVec.Add(alpha, delta);

            const double relStep = (alpha * delta.Norml2()) / (xVec.Norml2() + 1e-16);
            if ((rnorm < absTol || ((rnorm / r0) < config.newtonRelTol && rnorm < 1e-5)) &&
                relStep < 10.0 * config.newtonRelTol)
            {
                computeResidual(xVec, residual);
                res.finalRelativeResidual = residual.Norml2() / r0;
                res.residualHistory.push_back(res.finalRelativeResidual);
                converged = true;
                break;
            }
        }

        if (!converged && res.finalRelativeResidual > 1e-3)
        {
            res.errorMessage = QStringLiteral("Newton 迭代未完全收敛（最终相对残差 %1）。").arg(res.finalRelativeResidual);
            return res;
        }
    }

    // 4. Post-process fields: J = -sigma * grad(phi), IlMag, itot, corrosion_rate
    L2_FECollection l2c0(0, dim);
    FiniteElementSpace l2fes0(&mesh, &l2c0);
    FiniteElementSpace l2vfes0(&mesh, &l2c0, 3);

    GridFunction IlMag(&l2fes0);  IlMag = 0.0;
    GridFunction Jx(&l2fes0);     Jx = 0.0;
    GridFunction Jy(&l2fes0);     Jy = 0.0;
    GridFunction Jz(&l2fes0);     Jz = 0.0;
    GridFunction Javg(&l2vfes0);  Javg = 0.0;

    Array<int> sdofs, vdofs;
    double maxJ = 0.0;
    for (int e = 0; e < mesh.GetNE(); ++e)
    {
        ElementTransformation* T = fespace.GetElementTransformation(e);
        Geometry::Type geom = mesh.GetElementBaseGeometry(e);
        const IntegrationRule& ir = IntRules.Get(geom, std::max(2, 2 * config.feOrder + 2));
        const double sigma = sigmaVec(e);

        double vol = 0.0, magInt = 0.0;
        Vector Jint(dim); Jint = 0.0;
        Vector grad(dim);
        for (int k = 0; k < ir.GetNPoints(); ++k)
        {
            const IntegrationPoint& ip = ir.IntPoint(k);
            T->SetIntPoint(&ip);
            const double w = ip.weight * T->Weight();
            vol += w;
            phi.GetGradient(*T, grad);
            grad *= (-sigma);
            magInt += grad.Norml2() * w;
            Jint.Add(w, grad);
        }

        Vector Je(dim);
        if (vol > 0.0) { Je = Jint; Je /= vol; } else Je = 0.0;

        l2fes0.GetElementDofs(e, sdofs);
        const int sdof = sdofs[0];
        const double magVal = (vol > 0.0) ? (magInt / vol) : 0.0;
        IlMag(sdof) = magVal;
        maxJ = std::max(maxJ, magVal);
        Jx(sdof) = (dim >= 1) ? Je(0) : 0.0;
        Jy(sdof) = (dim >= 2) ? Je(1) : 0.0;
        Jz(sdof) = (dim >= 3) ? Je(2) : 0.0;

        l2vfes0.GetElementVDofs(e, vdofs);
        Javg(vdofs[0]) = Jx(sdof);
        Javg(vdofs[1]) = Jy(sdof);
        Javg(vdofs[2]) = Jz(sdof);
    }

    // Boundary currents & Faraday corrosion rate
    Array<int> elecBdr(maxBdrAttr);
    elecBdr = 0;
    for (const auto& bc : bcs)
    {
        if (bc.physId >= 1 && bc.physId <= elecBdr.Size() &&
            (bc.type == BoundaryType::ElectrodeSurface || bc.type == BoundaryType::ImpressedCurrent))
            elecBdr[bc.physId - 1] = 1;
    }

    GridFunction itot(&fespace);     itot = 0.0;
    GridFunction absItot(&fespace);  absItot = 0.0;
    GridFunction corrRate(&fespace); corrRate = 0.0;

    BdrItotCoef itotCoef(phi, mesh, bcMap, iccpNeumannDensity);
    BdrCorrosionRateCoef corrCoef(phi, mesh, bcMap, iccpNeumannDensity);
    itot.ProjectBdrCoefficient(itotCoef, elecBdr);
    corrRate.ProjectBdrCoefficient(corrCoef, elecBdr);
    for (int i = 0; i < absItot.Size(); ++i)
        absItot(i) = std::abs(itot(i));

    // Integrate per-boundary current & corrosion summary
    QMap<int, double> sumI, maxAbsJ, maxRate, sumRateArea;
    for (int be = 0; be < mesh.GetNBE(); ++be)
    {
        const int battr = mesh.GetBdrAttribute(be);
        auto itBC = bcMap.find(battr);
        if (itBC == bcMap.end() || !itBC->second)
            continue;
        const BoundaryCondition& bc = *itBC->second;
        if (bc.type == BoundaryType::Insulation)
            continue;

        ElementTransformation* Ttr = fespace.GetBdrElementTransformation(be);
        Geometry::Type geom = mesh.GetBdrElementBaseGeometry(be);
        const IntegrationRule& ir = IntRules.Get(geom, std::max(2, 2 * config.feOrder));
        Vector grad(dim);
        for (int k = 0; k < ir.GetNPoints(); ++k)
        {
            const IntegrationPoint& ip = ir.IntPoint(k);
            Ttr->SetIntPoint(&ip);
            const double w = ip.weight * Ttr->Weight();
            double jLocal = 0.0;
            if (bc.type == BoundaryType::ElectrodeSurface &&
                bc.kineticModel != ElectrodeKineticModel::PrimaryFixedPotential &&
                config.mode != SolveMode::PrimaryCurrent)
            {
                jLocal = itotCoef.Eval(*Ttr, ip);
            }
            else if (iccpNeumannDensity.count(battr))
            {
                jLocal = iccpNeumannDensity[battr];
            }
            else
            {
                // For Dirichlet faces, compute normal flux into domain: sigma * grad(phi) . n
                // Approximate using cell normal from Element1 or boundary normal
                FaceElementTransformations* ftr = mesh.GetBdrFaceTransformations(be);
                if (ftr && ftr->Elem1No >= 0)
                {
                    Vector normal(dim);
                    CalcOrtho(ftr->Jacobian(), normal);
                    normal /= std::max(normal.Norml2(), 1e-15);
                    phi.GetGradient(*ftr, grad);
                    const double sig = sigmaVec(ftr->Elem1No);
                    jLocal = sig * (grad * normal);
                }
            }
            sumI[battr] = sumI.value(battr, 0.0) + jLocal * w;
            maxAbsJ[battr] = std::max(maxAbsJ.value(battr, 0.0), std::abs(jLocal));
            const double rLocal = faradayRateFromCurrentDensityAM2(jLocal, &bc);
            maxRate[battr] = std::max(maxRate.value(battr, 0.0), rLocal);
            sumRateArea[battr] = sumRateArea.value(battr, 0.0) + rLocal * w;
        }
    }

    double netI = 0.0;
    double maxCorrAll = 0.0;
    for (const auto& bc : bcs)
    {
        if (bc.type == BoundaryType::Insulation)
            continue;
        ElectrodeSummary s;
        s.physId = bc.physId;
        s.name = bc.name;
        s.areaM2 = bdrArea.value(bc.physId, 0.0);
        s.totalCurrentA = sumI.value(bc.physId, 0.0);
        s.meanCurrentDensityAM2 = (s.areaM2 > 0.0) ? (s.totalCurrentA / s.areaM2) : 0.0;
        s.maxCurrentDensityAM2 = maxAbsJ.value(bc.physId, 0.0);
        s.meanCorrosionRateMmYear = (s.areaM2 > 0.0) ? (sumRateArea.value(bc.physId, 0.0) / s.areaM2) : 0.0;
        s.maxCorrosionRateMmYear = maxRate.value(bc.physId, 0.0);
        s.role = (s.totalCurrentA > 1e-9)
                     ? QStringLiteral("阳极(失电子腐蚀)")
                     : ((s.totalCurrentA < -1e-9) ? QStringLiteral("阴极(受保护)") : QStringLiteral("平衡/极小电流"));
        netI += s.totalCurrentA;
        maxCorrAll = std::max(maxCorrAll, s.maxCorrosionRateMmYear);
        res.electrodeSummaries.push_back(s);
    }

    res.phiMinV = phi.Min();
    res.phiMaxV = phi.Max();
    res.maxCurrentDensityAM2 = maxJ;
    res.maxCorrosionRateMmYear = maxCorrAll;
    res.netCurrentBalanceA = netI;

    if (!config.outputDir.isEmpty())
    {
        const QString vtkDir = QDir(config.outputDir).filePath(QStringLiteral("VTK"));
        const QString stepName = QStringLiteral("%1_step%2")
                                     .arg(config.outputPrefix.isEmpty() ? QStringLiteral("corrosion") : config.outputPrefix)
                                     .arg(stepIndex, 4, 10, QLatin1Char('0'));
        const QString vtuPath = exportVtuStep(
            mesh, config.feOrder, vtkDir, stepName, timeHours, stepIndex,
            phi, IlMag, Javg, Jx, Jy, Jz, itot, absItot, corrRate);
        if (!vtuPath.isEmpty())
            res.vtuFilePaths.push_back(vtuPath);
        res.pvdFilePath = QDir(vtkDir).filePath(stepName + QStringLiteral("/") + stepName + QStringLiteral(".pvd"));
    }

    res.success = true;
    return res;
}

} // namespace

bool MfemCorrosionSolver::validateGmshMeshFile(const QString& meshPath, QString* errorMsg)
{
    const QFileInfo info(meshPath);
    if (!info.exists() || !info.isFile() || info.size() <= 0)
    {
        if (errorMsg) *errorMsg = QStringLiteral("网格文件不存在或为空：%1").arg(meshPath);
        return false;
    }

    QFile f(meshPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorMsg) *errorMsg = QStringLiteral("无法读取网格文件：%1").arg(meshPath);
        return false;
    }

    bool hasMeshFormat = false;
    bool hasNodes = false;
    bool hasElements = false;
    QTextStream in(&f);
    while (!in.atEnd())
    {
        const QString line = in.readLine().trimmed();
        if (line == QLatin1String("$MeshFormat"))
            hasMeshFormat = true;
        else if (line == QLatin1String("$Nodes"))
            hasNodes = true;
        else if (line == QLatin1String("$Elements"))
            hasElements = true;
        if (hasMeshFormat && hasNodes && hasElements)
            return true;
    }

    if (errorMsg) *errorMsg = QStringLiteral("网格文件不是有效的 Gmsh 2.2 格式：%1").arg(meshPath);
    return false;
}

namespace
{

bool isVolumeGmshType(int t)
{
    return t == 4 || t == 5 || t == 6 || t == 7 || t == 11 || t == 12 || t == 13 || t == 14;
}

bool isSurfaceGmshType(int t)
{
    return t == 2 || t == 3 || t == 9 || t == 10;
}

std::array<int, 4> makeFaceKey3(int a, int b, int c)
{
    std::array<int, 3> s{a, b, c};
    std::sort(s.begin(), s.end());
    return {s[0], s[1], s[2], -1};
}

std::array<int, 4> makeFaceKey4(int a, int b, int c, int d)
{
    std::array<int, 4> s{a, b, c, d};
    std::sort(s.begin(), s.end());
    return s;
}

void accumulateVolumeFaces(int elemType, const std::vector<int>& n, std::map<std::array<int, 4>, int>& faceCounts)
{
    if (elemType == 4 || elemType == 11) // Tet (first 4 corners)
    {
        if (n.size() < 4) return;
        faceCounts[makeFaceKey3(n[0], n[1], n[2])]++;
        faceCounts[makeFaceKey3(n[0], n[1], n[3])]++;
        faceCounts[makeFaceKey3(n[0], n[2], n[3])]++;
        faceCounts[makeFaceKey3(n[1], n[2], n[3])]++;
    }
    else if (elemType == 5 || elemType == 12) // Hex (first 8 corners)
    {
        if (n.size() < 8) return;
        faceCounts[makeFaceKey4(n[0], n[1], n[2], n[3])]++;
        faceCounts[makeFaceKey4(n[4], n[5], n[6], n[7])]++;
        faceCounts[makeFaceKey4(n[0], n[1], n[5], n[4])]++;
        faceCounts[makeFaceKey4(n[1], n[2], n[6], n[5])]++;
        faceCounts[makeFaceKey4(n[2], n[3], n[7], n[6])]++;
        faceCounts[makeFaceKey4(n[3], n[0], n[4], n[7])]++;
    }
    else if (elemType == 6 || elemType == 13) // Prism (first 6 corners)
    {
        if (n.size() < 6) return;
        faceCounts[makeFaceKey3(n[0], n[1], n[2])]++;
        faceCounts[makeFaceKey3(n[3], n[4], n[5])]++;
        faceCounts[makeFaceKey4(n[0], n[1], n[4], n[3])]++;
        faceCounts[makeFaceKey4(n[1], n[2], n[5], n[4])]++;
        faceCounts[makeFaceKey4(n[2], n[0], n[3], n[5])]++;
    }
    else if (elemType == 7 || elemType == 14) // Pyramid (first 5 corners)
    {
        if (n.size() < 5) return;
        faceCounts[makeFaceKey4(n[0], n[1], n[2], n[3])]++;
        faceCounts[makeFaceKey3(n[0], n[1], n[4])]++;
        faceCounts[makeFaceKey3(n[1], n[2], n[4])]++;
        faceCounts[makeFaceKey3(n[2], n[3], n[4])]++;
        faceCounts[makeFaceKey3(n[3], n[0], n[4])]++;
    }
}

std::array<int, 4> surfaceElementFaceKey(int elemType, const std::vector<int>& n)
{
    if ((elemType == 2 || elemType == 9) && n.size() >= 3)
        return makeFaceKey3(n[0], n[1], n[2]);
    if ((elemType == 3 || elemType == 10) && n.size() >= 4)
        return makeFaceKey4(n[0], n[1], n[2], n[3]);
    return {-1, -1, -1, -1};
}

bool extractElectrolyteGmshSubmesh(
    const QString& srcMshPath,
    const QMap<int, double>& attrSigma,
    const QString& targetOutPath,
    QString& outSubmeshPath,
    QString* logSummary,
    QString* errorMsg)
{
    outSubmeshPath = srcMshPath;
    if (attrSigma.isEmpty())
        return true;

    std::ifstream in(std::filesystem::path(srcMshPath.toStdWString()), std::ios::in);
    if (!in.is_open())
    {
        if (errorMsg) *errorMsg = QStringLiteral("无法打开网格文件：%1").arg(srcMshPath);
        return false;
    }

    struct PhysNameEntry
    {
        int dim = 0;
        int id = 0;
        std::string quotedName;
    };
    struct NodeEntry
    {
        int id = 0;
        double x = 0.0, y = 0.0, z = 0.0;
    };
    struct ElemEntry
    {
        int id = 0;
        int type = 0;
        std::vector<int> tags;
        std::vector<int> nodes;
    };

    std::string formatHeader = "2.2 0 8";
    std::vector<PhysNameEntry> physNames;
    std::vector<NodeEntry> nodes;
    std::vector<ElemEntry> elements;

    std::string line;
    while (std::getline(in, line))
    {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        if (line == "$MeshFormat")
        {
            if (std::getline(in, line))
            {
                while (!line.empty() && line.back() == '\r')
                    line.pop_back();
                formatHeader = line;
            }
            while (std::getline(in, line) && line.find("$EndMeshFormat") == std::string::npos) {}
        }
        else if (line == "$PhysicalNames")
        {
            int nNames = 0;
            if (in >> nNames)
            {
                std::getline(in, line);
                for (int i = 0; i < nNames && std::getline(in, line); ++i)
                {
                    std::istringstream iss(line);
                    PhysNameEntry p;
                    if (iss >> p.dim >> p.id)
                    {
                        std::getline(iss >> std::ws, p.quotedName);
                        while (!p.quotedName.empty() && p.quotedName.back() == '\r')
                            p.quotedName.pop_back();
                        physNames.push_back(std::move(p));
                    }
                }
            }
            while (std::getline(in, line) && line.find("$EndPhysicalNames") == std::string::npos) {}
        }
        else if (line == "$Nodes")
        {
            int nNodes = 0;
            if (in >> nNodes)
            {
                nodes.reserve(static_cast<size_t>(std::max(0, nNodes)));
                for (int i = 0; i < nNodes; ++i)
                {
                    NodeEntry n;
                    if (in >> n.id >> n.x >> n.y >> n.z)
                        nodes.push_back(n);
                }
            }
            std::getline(in, line);
            while (std::getline(in, line) && line.find("$EndNodes") == std::string::npos) {}
        }
        else if (line == "$Elements")
        {
            int nElems = 0;
            if (in >> nElems)
            {
                std::getline(in, line);
                elements.reserve(static_cast<size_t>(std::max(0, nElems)));
                for (int i = 0; i < nElems && std::getline(in, line); ++i)
                {
                    std::istringstream iss(line);
                    ElemEntry e;
                    int nTags = 0;
                    if (!(iss >> e.id >> e.type >> nTags))
                        continue;
                    for (int t = 0; t < nTags; ++t)
                    {
                        int tv = 0;
                        if (iss >> tv)
                            e.tags.push_back(tv);
                    }
                    int nv = 0;
                    while (iss >> nv)
                        e.nodes.push_back(nv);
                    elements.push_back(std::move(e));
                }
            }
            while (std::getline(in, line) && line.find("$EndElements") == std::string::npos) {}
        }
    }

    int totalVol = 0;
    bool hasNonElectrolyteVol = false;
    for (const auto& e : elements)
    {
        if (!isVolumeGmshType(e.type))
            continue;
        totalVol++;
        const int physTag = e.tags.empty() ? 1 : e.tags[0];
        if (!attrSigma.contains(physTag) || attrSigma.value(physTag) <= 0.0)
            hasNonElectrolyteVol = true;
    }

    if (totalVol == 0 || !hasNonElectrolyteVol)
        return true;

    std::vector<ElemEntry> keptVolumes;
    std::map<std::array<int, 4>, int> faceCounts;
    for (const auto& e : elements)
    {
        if (!isVolumeGmshType(e.type))
            continue;
        const int physTag = e.tags.empty() ? 1 : e.tags[0];
        if (!attrSigma.contains(physTag) || attrSigma.value(physTag) <= 0.0)
            continue;
        accumulateVolumeFaces(e.type, e.nodes, faceCounts);
        keptVolumes.push_back(e);
    }

    if (keptVolumes.empty())
    {
        if (errorMsg)
            *errorMsg = QStringLiteral("未找到有效的三维电解质求解域，请先至少为一个体域分配电解液电导率（σ > 0）。");
        return false;
    }

    std::vector<ElemEntry> keptSurfaces;
    for (const auto& e : elements)
    {
        if (!isSurfaceGmshType(e.type))
            continue;
        const auto key = surfaceElementFaceKey(e.type, e.nodes);
        const auto it = faceCounts.find(key);
        if (it != faceCounts.end() && it->second == 1)
            keptSurfaces.push_back(e);
    }

    std::set<int> usedNodeIds;
    std::set<std::pair<int, int>> usedPhysTags;
    for (const auto& e : keptSurfaces)
    {
        if (!e.tags.empty())
            usedPhysTags.insert({2, e.tags[0]});
        for (int nid : e.nodes)
            usedNodeIds.insert(nid);
    }
    for (const auto& e : keptVolumes)
    {
        if (!e.tags.empty())
            usedPhysTags.insert({3, e.tags[0]});
        for (int nid : e.nodes)
            usedNodeIds.insert(nid);
    }

    std::map<int, int> nodeRemap;
    std::vector<NodeEntry> keptNodes;
    keptNodes.reserve(usedNodeIds.size());
    for (const auto& n : nodes)
    {
        if (usedNodeIds.count(n.id))
        {
            const int newId = static_cast<int>(keptNodes.size()) + 1;
            nodeRemap[n.id] = newId;
            NodeEntry rn = n;
            rn.id = newId;
            keptNodes.push_back(rn);
        }
    }

    const QFileInfo outInfo(targetOutPath);
    QDir().mkpath(outInfo.absolutePath());
    std::ofstream out(std::filesystem::path(targetOutPath.toStdWString()), std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        if (errorMsg) *errorMsg = QStringLiteral("无法写出电解质子网格：%1").arg(targetOutPath);
        return false;
    }

    out << "$MeshFormat\n" << formatHeader << "\n$EndMeshFormat\n";

    std::vector<PhysNameEntry> keptNames;
    for (const auto& p : physNames)
    {
        if (usedPhysTags.count({p.dim, p.id}))
            keptNames.push_back(p);
    }
    if (!keptNames.empty())
    {
        out << "$PhysicalNames\n" << keptNames.size() << "\n";
        for (const auto& p : keptNames)
            out << p.dim << " " << p.id << " " << p.quotedName << "\n";
        out << "$EndPhysicalNames\n";
    }

    out << "$Nodes\n" << keptNodes.size() << "\n" << std::setprecision(15);
    for (const auto& n : keptNodes)
        out << n.id << " " << n.x << " " << n.y << " " << n.z << "\n";
    out << "$EndNodes\n";

    out << "$Elements\n" << (keptSurfaces.size() + keptVolumes.size()) << "\n";
    int nextElemId = 1;
    auto writeElem = [&](const ElemEntry& e) {
        out << nextElemId++ << " " << e.type << " " << e.tags.size();
        for (int t : e.tags)
            out << " " << t;
        for (int nid : e.nodes)
            out << " " << nodeRemap[nid];
        out << "\n";
    };
    for (const auto& e : keptSurfaces)
        writeElem(e);
    for (const auto& e : keptVolumes)
        writeElem(e);
    out << "$EndElements\n";
    out.close();

    outSubmeshPath = targetOutPath;
    if (logSummary)
    {
        *logSummary = QStringLiteral("[Submesh] 多物理体域装配自动提取电解质求解子域：体单元 %1 -> %2，保留边界面/交界面 %3，节点 %4 -> %5")
                          .arg(totalVol)
                          .arg(keptVolumes.size())
                          .arg(keptSurfaces.size())
                          .arg(nodes.size())
                          .arg(keptNodes.size());
    }
    return true;
}

} // namespace

MfemSolveResult MfemCorrosionSolver::solve(
    const MfemSolveConfig& config,
    const std::atomic<bool>* cancelFlag,
    const LogCallback& logCb,
    const ProgressCallback& progressCb)
{
    MfemSolveResult overall;

    QString meshErr;
    if (!validateGmshMeshFile(config.meshFilePath, &meshErr))
    {
        overall.errorMessage = meshErr;
        return overall;
    }

    QString solveMeshPath = config.meshFilePath;
    const QString baseOutDir = !config.outputDir.isEmpty()
        ? config.outputDir
        : QFileInfo(config.meshFilePath).absolutePath();
    const QString submeshTarget = QDir(baseOutDir).filePath(QStringLiteral("electrolyte_submesh.msh"));
    QString submeshLog;
    if (!extractElectrolyteGmshSubmesh(config.meshFilePath, config.attrSigma, submeshTarget, solveMeshPath, &submeshLog, &meshErr))
    {
        overall.errorMessage = meshErr;
        return overall;
    }
    if (!submeshLog.isEmpty() && logCb)
        logCb(submeshLog);

    std::ifstream ifs(std::filesystem::path(solveMeshPath.toStdWString()), std::ios::in);
    if (!ifs.is_open())
    {
        overall.errorMessage = QStringLiteral("无法以文件流打开网格：%1").arg(solveMeshPath);
        return overall;
    }

    mfem::Mesh baseMesh(ifs, 1, 1, false);
    for (int l = 0; l < std::clamp(config.refineLevels, 0, 3); ++l)
        baseMesh.UniformRefinement();

    if (logCb)
        logCb(QStringLiteral("[Mesh] 维度=%1, 单元=%2, 节点=%3, 边界面元=%4")
                  .arg(baseMesh.Dimension()).arg(baseMesh.GetNE()).arg(baseMesh.GetNV()).arg(baseMesh.GetNBE()));

    if (config.mode != SolveMode::QuasiSteadySeries)
    {
        overall = solveSingleState(
            baseMesh, config, config.attrSigma, config.boundaryConditions,
            0, 0.0, cancelFlag, logCb, progressCb);
    }
    else
    {
        const int nSteps = std::max(1, config.seriesSteps);
        const double totalH = std::max(1.0, config.seriesDurationHours);
        const TimeSeriesCurve* tempCurve = nullptr;
        const TimeSeriesCurve* rhCurve = nullptr;
        for (const auto& c : config.environment.series)
        {
            if (c.fieldKey == QLatin1String("temperature")) tempCurve = &c;
            else if (c.fieldKey == QLatin1String("humidity")) rhCurve = &c;
        }

        for (int s = 0; s < nSteps; ++s)
        {
            if (cancelFlag && cancelFlag->load())
            {
                overall.errorMessage = QStringLiteral("计算已被用户取消。");
                overall.success = false;
                return overall;
            }
            const double tHours = (nSteps == 1) ? 0.0 : (totalH * double(s) / double(nSteps - 1));
            double tempC = config.environment.temperatureC;
            double rh = config.environment.humidityPct * 0.01;
            if (tempCurve && !tempCurve->points.isEmpty())
                tempC = interpolateEnvSeries(tempCurve->points, tHours, tempCurve->interpolation == QLatin1String("previous"));
            if (rhCurve && !rhCurve->points.isEmpty())
            {
                rh = interpolateEnvSeries(rhCurve->points, tHours, rhCurve->interpolation == QLatin1String("previous"));
                if (rh > 1.05) rh *= 0.01;
            }

            // Modulate electrolyte conductivity & kinetics temperature with environment curve
            const double tempFactor = std::max(0.2, 1.0 + 0.021 * (tempC - 25.0));
            const double rhFactor = (config.environment.mode == EnvironmentMode::Atmosphere)
                                        ? std::clamp((rh - 0.45) / 0.55, 0.05, 1.0)
                                        : 1.0;
            QMap<int, double> stepSigma;
            for (auto it = config.attrSigma.cbegin(); it != config.attrSigma.cend(); ++it)
                stepSigma[it.key()] = std::max(1e-5, it.value() * tempFactor * rhFactor);

            QVector<BoundaryCondition> stepBcs = config.boundaryConditions;
            for (auto& bc : stepBcs)
                bc.temperatureK = std::max(240.0, tempC + 273.15);

            if (logCb)
                logCb(QStringLiteral("[Series %1/%2] t=%3 h, T=%4 °C, RH=%5%, σ缩放=%6")
                          .arg(s + 1).arg(nSteps).arg(tHours, 0, 'f', 1)
                          .arg(tempC, 0, 'f', 1).arg(rh * 100.0, 0, 'f', 1).arg(tempFactor * rhFactor, 0, 'f', 3));

            mfem::Mesh stepMesh(baseMesh);
            MfemSolveResult stepRes = solveSingleState(
                stepMesh, config, stepSigma, stepBcs, s, tHours, cancelFlag, logCb, progressCb);
            if (!stepRes.success)
                return stepRes;

            overall.vtuFilePaths.append(stepRes.vtuFilePaths);
            overall.pvdFilePath = stepRes.pvdFilePath;
            overall.newtonIterations += stepRes.newtonIterations;
            overall.finalRelativeResidual = stepRes.finalRelativeResidual;
            overall.phiMinV = stepRes.phiMinV;
            overall.phiMaxV = stepRes.phiMaxV;
            overall.maxCurrentDensityAM2 = std::max(overall.maxCurrentDensityAM2, stepRes.maxCurrentDensityAM2);
            overall.maxCorrosionRateMmYear = std::max(overall.maxCorrosionRateMmYear, stepRes.maxCorrosionRateMmYear);
            overall.netCurrentBalanceA = stepRes.netCurrentBalanceA;
            overall.residualHistory.append(stepRes.residualHistory);
            overall.electrodeSummaries = stepRes.electrodeSummaries;
        }
        overall.success = true;
    }

    // Write corrosion result metadata manifest for Base_PostProcessing discovery
    if (overall.success && !config.outputDir.isEmpty())
    {
        QDir vtkDir(QDir(config.outputDir).filePath(QStringLiteral("VTK")));
        QJsonObject manifest;
        manifest[QStringLiteral("solver")] = QStringLiteral("MFEM-4.8-Corrosion");
        manifest[QStringLiteral("phiMinV")] = overall.phiMinV;
        manifest[QStringLiteral("phiMaxV")] = overall.phiMaxV;
        manifest[QStringLiteral("maxCurrentDensityAM2")] = overall.maxCurrentDensityAM2;
        manifest[QStringLiteral("maxCorrosionRateMmYear")] = overall.maxCorrosionRateMmYear;

        QJsonArray filesArr;
        for (int i = 0; i < overall.vtuFilePaths.size(); ++i)
        {
            const QString rel = vtkDir.relativeFilePath(overall.vtuFilePaths[i]);
            QJsonObject fo;
            fo[QStringLiteral("name")] = rel;
            fo[QStringLiteral("time")] = double(i);
            filesArr.append(fo);
        }
        manifest[QStringLiteral("files")] = filesArr;

        QSaveFile mf(QDir(config.outputDir).filePath(QStringLiteral("corrosion_result.json")));
        if (mf.open(QIODevice::WriteOnly))
        {
            mf.write(QJsonDocument(manifest).toJson(QJsonDocument::Indented));
            mf.commit();
        }
    }

    return overall;
}

} // namespace Corrosion
