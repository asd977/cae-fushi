#include "PolarizationAnalyzer.h"

#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace Corrosion
{
namespace
{
constexpr double kEps = 1e-30;
constexpr double kFaradayCMol = 96485.33212;
constexpr double kSecondsPerYear = 365.25 * 24.0 * 3600.0;
constexpr double kMmPerCm = 10.0;

QString normalizeUnitText(const QString& raw)
{
    QString t = raw.trimmed().toLower();
    t.replace(QStringLiteral("²"), QStringLiteral("2"));
    t.replace(QStringLiteral("^2"), QStringLiteral("2"));
    t.replace(QStringLiteral("μ"), QStringLiteral("u"));
    t.replace(QStringLiteral("µ"), QStringLiteral("u"));
    return t;
}

bool tryParseDouble(const QString& s, double& out)
{
    QString cleaned = s.trimmed();
    if (cleaned.startsWith('"') && cleaned.endsWith('"') && cleaned.size() >= 2)
        cleaned = cleaned.mid(1, cleaned.size() - 2).trimmed();
    bool ok = false;
    const double v = cleaned.toDouble(&ok);
    if (!ok || !std::isfinite(v))
        return false;
    out = v;
    return true;
}

struct UnitDetection
{
    bool found = false;
    QString unit;
    double factor = 1.0;
    bool isTotalCurrent = false;
};

UnitDetection detectUnit(const QString& rawText, const QString& role)
{
    QString t = normalizeUnitText(rawText);
    t.remove(' ');
    if (role == QLatin1String("potential"))
    {
        if (t.contains(QStringLiteral("mv")) || t.contains(QStringLiteral("毫伏")))
            return {true, QStringLiteral("mV"), 1e-3, false};
        static const QRegularExpression reVolt(QStringLiteral("(^|[^a-z])v($|[^a-z])"));
        if (reVolt.match(t).hasMatch() || t.contains(QStringLiteral("伏")) ||
            t.contains(QStringLiteral("potential")) || t.contains(QStringLiteral("电位")))
            return {true, QStringLiteral("V"), 1.0, false};
        return {};
    }

    struct Pattern
    {
        QStringList aliases;
        const char* unit;
        double factor;
    };
    const QVector<Pattern> densityPatterns = {
        {{QStringLiteral("ua/cm2"), QStringLiteral("微安/平方厘米"), QStringLiteral("微安每平方厘米")}, "uA/cm²", 1e-6},
        {{QStringLiteral("ma/cm2"), QStringLiteral("毫安/平方厘米"), QStringLiteral("毫安每平方厘米")}, "mA/cm²", 1e-3},
        {{QStringLiteral("a/cm2"), QStringLiteral("安/平方厘米"), QStringLiteral("安每平方厘米")}, "A/cm²", 1.0},
        {{QStringLiteral("ma/m2"), QStringLiteral("毫安/平方米"), QStringLiteral("毫安每平方米")}, "mA/m²", 1e-7},
        {{QStringLiteral("a/m2"), QStringLiteral("安/平方米"), QStringLiteral("安每平方米")}, "A/m²", 1e-4},
    };
    for (const auto& p : densityPatterns)
    {
        for (const auto& alias : p.aliases)
        {
            if (t.contains(alias))
                return {true, QString::fromUtf8(p.unit), p.factor, false};
        }
    }

    struct TotalPattern
    {
        const char* regex;
        const char* unit;
        double factor;
    };
    const QVector<TotalPattern> totalPatterns = {
        {"(^|[^a-z])na($|[^a-z])|纳安", "nA", 1e-9},
        {"(^|[^a-z])ua($|[^a-z])|微安", "uA", 1e-6},
        {"(^|[^a-z])ma($|[^a-z])|毫安", "mA", 1e-3},
        {"(^|[^a-z])a($|[^a-z])|(^|[^毫微纳])安($|[^每/])", "A", 1.0},
    };
    for (const auto& tp : totalPatterns)
    {
        QRegularExpression re(QString::fromUtf8(tp.regex));
        if (re.match(t).hasMatch())
            return {true, QString::fromUtf8(tp.unit), tp.factor, true};
    }
    return {};
}

QString detectRoleFromText(const QString& text)
{
    const QString t = normalizeUnitText(text);
    if (detectUnit(t, QStringLiteral("potential")).found ||
        t.contains(QStringLiteral("potential")) || t.contains(QStringLiteral("voltage")) ||
        t.contains(QStringLiteral("电位")) || t.contains(QStringLiteral("电压")))
        return QStringLiteral("potential");
    if (detectUnit(t, QStringLiteral("current")).found ||
        t.contains(QStringLiteral("current")) || t.contains(QStringLiteral("density")) ||
        t.contains(QStringLiteral("电流")))
        return QStringLiteral("current");
    return {};
}

double percentileSorted(const QVector<double>& sorted, double q)
{
    if (sorted.isEmpty())
        return 0.0;
    const double pos = q * (sorted.size() - 1);
    const int lo = static_cast<int>(std::floor(pos));
    const int hi = static_cast<int>(std::ceil(pos));
    const double frac = pos - lo;
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

double medianValue(QVector<double> vals)
{
    if (vals.isEmpty())
        return 0.0;
    std::sort(vals.begin(), vals.end());
    const int n = vals.size();
    if (n % 2 == 1)
        return vals[n / 2];
    return 0.5 * (vals[n / 2 - 1] + vals[n / 2]);
}

struct ScanFeatures
{
    double monotonic = 0.0;
    double stepStability = 0.0;
    double dynamicDecades = 0.0;
};

ScanFeatures computeScanFeatures(const QVector<double>& v)
{
    ScanFeatures f;
    if (v.size() < 2)
        return f;
    QVector<double> diffs;
    diffs.reserve(v.size() - 1);
    int nonNeg = 0, nonPos = 0;
    for (int i = 0; i + 1 < v.size(); ++i)
    {
        const double d = v[i + 1] - v[i];
        if (std::isfinite(d))
        {
            diffs.push_back(d);
            if (d >= 0.0) ++nonNeg;
            if (d <= 0.0) ++nonPos;
        }
    }
    QVector<double> nz;
    for (double val : v)
    {
        if (std::isfinite(val) && std::abs(val) > kEps)
            nz.push_back(std::abs(val));
    }
    if (diffs.isEmpty() || nz.size() < 3)
        return f;
    f.monotonic = std::max(double(nonNeg), double(nonPos)) / double(diffs.size());

    QVector<double> absDiffs;
    absDiffs.reserve(diffs.size());
    for (double d : diffs)
        absDiffs.push_back(std::abs(d));
    const double med = std::max(medianValue(absDiffs), kEps);
    QVector<double> dev;
    dev.reserve(absDiffs.size());
    for (double ad : absDiffs)
        dev.push_back(std::abs(ad - med));
    const double mad = medianValue(dev);
    f.stepStability = 1.0 / (1.0 + mad / med);

    std::sort(nz.begin(), nz.end());
    const double p5 = percentileSorted(nz, 0.05);
    const double p95 = percentileSorted(nz, 0.95);
    f.dynamicDecades = std::max(0.0, std::log10(std::max(p95 / std::max(p5, kEps), 1.0)));
    return f;
}

void detectColumnRoles(
    const QVector<double>& first,
    const QVector<double>& second,
    const QString& firstText,
    const QString& secondText,
    const QString& defaultOrder,
    int& outPIdx,
    int& outCIdx,
    QString& outMethod,
    double& outConfidence)
{
    const QString r0 = detectRoleFromText(firstText);
    const QString r1 = detectRoleFromText(secondText);
    if (!r0.isEmpty() && !r1.isEmpty() && r0 != r1)
    {
        outPIdx = (r0 == QLatin1String("potential")) ? 0 : 1;
        outCIdx = 1 - outPIdx;
        outMethod = QStringLiteral("header_or_unit");
        outConfidence = 1.0;
        return;
    }

    const ScanFeatures f0 = computeScanFeatures(first);
    const ScanFeatures f1 = computeScanFeatures(second);
    const double pscore0 = 1.5 * f0.monotonic + 1.5 * f0.stepStability - 0.25 * std::min(f0.dynamicDecades, 4.0);
    const double pscore1 = 1.5 * f1.monotonic + 1.5 * f1.stepStability - 0.25 * std::min(f1.dynamicDecades, 4.0);
    const double diff = std::abs(pscore0 - pscore1);
    if (diff >= 0.35)
    {
        outPIdx = (pscore0 > pscore1) ? 0 : 1;
        outCIdx = 1 - outPIdx;
        outMethod = QStringLiteral("numeric_shape");
        outConfidence = std::min(0.99, 0.55 + diff / 3.0);
        return;
    }

    outPIdx = (defaultOrder == QLatin1String("current-potential")) ? 1 : 0;
    outCIdx = 1 - outPIdx;
    outMethod = QStringLiteral("default_order");
    outConfidence = 0.35;
}

double estimateEcorr(const QVector<double>& e, const QVector<double>& cur)
{
    const int n = e.size();
    int bestCross = -1;
    double bestAbsSum = std::numeric_limits<double>::infinity();
    for (int i = 0; i + 1 < n; ++i)
    {
        if (std::signbit(cur[i]) != std::signbit(cur[i + 1]))
        {
            const double s = std::abs(cur[i]) + std::abs(cur[i + 1]);
            if (s < bestAbsSum)
            {
                bestAbsSum = s;
                bestCross = i;
            }
        }
    }
    if (bestCross >= 0)
    {
        const int j = bestCross;
        return e[j] - cur[j] * (e[j + 1] - e[j]) / (cur[j + 1] - cur[j] + kEps);
    }
    int minIdx = 0;
    for (int i = 1; i < n; ++i)
    {
        if (std::abs(cur[i]) < std::abs(cur[minIdx]))
            minIdx = i;
    }
    return e[minIdx];
}

QVector<double> computeGradient(const QVector<double>& y, const QVector<double>& x)
{
    const int n = y.size();
    QVector<double> g(n, 0.0);
    if (n < 2)
        return g;
    g[0] = (y[1] - y[0]) / std::max(x[1] - x[0], kEps);
    g[n - 1] = (y[n - 1] - y[n - 2]) / std::max(x[n - 1] - x[n - 2], kEps);
    for (int i = 1; i + 1 < n; ++i)
    {
        const double dx1 = x[i] - x[i - 1];
        const double dx2 = x[i + 1] - x[i];
        const double denom = std::max(dx1 + dx2, kEps);
        g[i] = (y[i + 1] - y[i - 1]) / denom;
    }
    return g;
}

QVector<double> robustUnitScale(const QVector<double>& values)
{
    QVector<double> absVals;
    absVals.reserve(values.size());
    for (double v : values)
        absVals.push_back(std::isfinite(v) ? std::abs(v) : 0.0);
    QVector<double> sorted = absVals;
    std::sort(sorted.begin(), sorted.end());
    const double cap = std::max(percentileSorted(sorted, 0.95), kEps);
    QVector<double> out(values.size(), 0.0);
    for (int i = 0; i < values.size(); ++i)
        out[i] = std::clamp(absVals[i] / cap, 0.0, 1.0);
    return out;
}

void adaptiveSample(
    const QVector<double>& e,
    const QVector<double>& cur,
    int maxPoints,
    QVector<double>& outE,
    QVector<double>& outCur)
{
    const int n = e.size();
    if (n <= maxPoints)
    {
        outE = e;
        outCur = cur;
        return;
    }
    maxPoints = std::max(12, maxPoints);
    QVector<double> absCur;
    absCur.reserve(n);
    double maxAbs = 0.0;
    for (double c : cur)
    {
        const double ac = std::abs(c);
        absCur.push_back(ac);
        maxAbs = std::max(maxAbs, ac);
    }
    std::sort(absCur.begin(), absCur.end());
    const double scale = std::max({percentileSorted(absCur, 0.10), maxAbs * 1e-8, 1e-12});

    const double eSpan = std::max(e.last() - e.first(), kEps);
    QVector<double> x(n), y(n);
    for (int i = 0; i < n; ++i)
    {
        x[i] = (e[i] - e.first()) / eSpan;
        y[i] = std::asinh(cur[i] / scale);
    }
    const QVector<double> slope = computeGradient(y, x);
    const QVector<double> curv = computeGradient(slope, x);
    const QVector<double> sNorm = robustUnitScale(slope);
    const QVector<double> cNorm = robustUnitScale(curv);

    const double ecorr = estimateEcorr(e, cur);
    const double width = std::max(0.035 * eSpan, 0.015);

    QVector<double> feature(n, 0.0);
    for (int i = 0; i < n; ++i)
    {
        const double z = (e[i] - ecorr) / width;
        feature[i] = 0.20 * sNorm[i] + 0.50 * cNorm[i] + 0.30 * std::exp(-0.5 * z * z);
    }

    QVector<bool> chosen(n, false);
    int selectedCount = 0;
    auto mark = [&](int idx) {
        if (idx >= 0 && idx < n && !chosen[idx])
        {
            chosen[idx] = true;
            ++selectedCount;
        }
    };

    mark(0);
    mark(n - 1);
    int minAbsIdx = 0;
    for (int i = 1; i < n; ++i)
        if (std::abs(cur[i]) < std::abs(cur[minAbsIdx]))
            minAbsIdx = i;
    mark(minAbsIdx);

    for (int i = 0; i + 1 < n; ++i)
    {
        if (std::signbit(cur[i]) != std::signbit(cur[i + 1]))
        {
            for (int k = std::max(0, i - 2); k < std::min(n, i + 4); ++k)
            {
                mark(k);
                feature[k] += 3.0;
            }
        }
    }

    const int linCount = std::max(2, static_cast<int>(std::llround(maxPoints * 0.55)));
    for (int k = 0; k < linCount; ++k)
    {
        const int idx = static_cast<int>(std::llround(double(k) * double(n - 1) / double(linCount - 1)));
        mark(idx);
    }

    QVector<int> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return feature[a] > feature[b]; });

    const int minGap = std::max(1, n / (maxPoints * 3));
    for (int idx : order)
    {
        if (selectedCount >= maxPoints)
            break;
        if (chosen[idx])
            continue;
        bool tooClose = false;
        for (int k = std::max(0, idx - minGap + 1); k < std::min(n, idx + minGap); ++k)
        {
            if (chosen[k])
            {
                tooClose = true;
                break;
            }
        }
        if (!tooClose)
            mark(idx);
    }
    for (int idx : order)
    {
        if (selectedCount >= maxPoints)
            break;
        mark(idx);
    }

    outE.clear();
    outCur.clear();
    outE.reserve(selectedCount);
    outCur.reserve(selectedCount);
    for (int i = 0; i < n; ++i)
    {
        if (chosen[i])
        {
            outE.push_back(e[i]);
            outCur.push_back(cur[i]);
        }
    }
}

bool fitOlsLine(const QVector<double>& x, const QVector<double>& y, double& slope, double& intercept, double& r2)
{
    const int n = x.size();
    if (n < 2)
        return false;
    double sx = 0.0, sy = 0.0;
    for (int i = 0; i < n; ++i)
    {
        sx += x[i];
        sy += y[i];
    }
    const double mx = sx / n;
    const double my = sy / n;
    double sxx = 0.0, sxy = 0.0, syy = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double dx = x[i] - mx;
        const double dy = y[i] - my;
        sxx += dx * dx;
        sxy += dx * dy;
        syy += dy * dy;
    }
    if (sxx <= 1e-30)
        return false;
    slope = sxy / sxx;
    intercept = my - slope * mx;
    double ssRes = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double diff = y[i] - (slope * x[i] + intercept);
        ssRes += diff * diff;
    }
    r2 = (syy > 1e-30) ? (1.0 - ssRes / syy) : std::numeric_limits<double>::quiet_NaN();
    return std::isfinite(slope) && std::isfinite(intercept);
}

double computeLineR2(const QVector<double>& x, const QVector<double>& y, double slope, double intercept)
{
    const int n = x.size();
    if (n < 2)
        return std::numeric_limits<double>::quiet_NaN();
    double meanY = 0.0;
    for (double v : y)
        meanY += v;
    meanY /= n;
    double ssRes = 0.0, ssTot = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double pred = slope * x[i] + intercept;
        ssRes += (y[i] - pred) * (y[i] - pred);
        ssTot += (y[i] - meanY) * (y[i] - meanY);
    }
    if (ssTot <= 1e-30)
        return std::numeric_limits<double>::quiet_NaN();
    return 1.0 - ssRes / ssTot;
}

QStringList splitRowTokens(const QString& line)
{
    if (line.contains(','))
        return line.split(',');
    if (line.contains(';'))
        return line.split(';');
    if (line.contains('\t'))
        return line.split('\t');
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    return line.trimmed().split(ws, Qt::SkipEmptyParts);
}

} // namespace

QVector<ParsedCurveEntry> PolarizationAnalyzer::loadCurvesFromFile(
    const QString& filePath,
    const QString& defaultOrder,
    double electrodeAreaCm2,
    QString* errorMsg)
{
    if (errorMsg)
        errorMsg->clear();

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorMsg)
            *errorMsg = QStringLiteral("无法打开文件：%1").arg(filePath);
        return {};
    }

    QVector<QStringList> table;
    QTextStream in(&file);
    in.setEncoding(QStringConverter::Utf8);
    int maxCols = 0;
    while (!in.atEnd())
    {
        QString line = in.readLine();
        if (table.isEmpty() && !line.isEmpty() && line.at(0) == QChar(0xFEFF))
            line.remove(0, 1);
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QStringList cols = splitRowTokens(line);
        if (cols.size() >= 2)
        {
            maxCols = std::max<int>(maxCols, cols.size());
            table.push_back(cols);
        }
    }

    if (table.isEmpty() || maxCols < 2)
    {
        if (errorMsg)
            *errorMsg = QStringLiteral("文件中未找到至少两列的数据。");
        return {};
    }

    const QString baseName = QFileInfo(filePath).completeBaseName();
    QVector<ParsedCurveEntry> result;

    for (int c0 = 0; c0 + 1 < maxCols; c0 += 2)
    {
        QStringList tokens0, tokens1;
        int dataStart = 0;
        bool foundStart = false;
        const int probeRows = std::min<int>(table.size(), 8);
        for (int r = 0; r < probeRows; ++r)
        {
            const QString s0 = c0 < table[r].size() ? table[r][c0].trimmed() : QString();
            const QString s1 = (c0 + 1) < table[r].size() ? table[r][c0 + 1].trimmed() : QString();
            double d0 = 0.0, d1 = 0.0;
            if (tryParseDouble(s0, d0) && tryParseDouble(s1, d1))
            {
                dataStart = r;
                foundStart = true;
                break;
            }
            if (!s0.isEmpty()) tokens0.push_back(s0);
            if (!s1.isEmpty()) tokens1.push_back(s1);
        }
        if (!foundStart)
            dataStart = 0;

        const QString text0 = tokens0.join(' ');
        const QString text1 = tokens1.join(' ');
        QString label;
        for (const QString& tok : tokens0 + tokens1)
        {
            if (detectRoleFromText(tok).isEmpty())
            {
                label = tok;
                break;
            }
        }
        if (label.isEmpty())
            label = (c0 == 0) ? baseName : QStringLiteral("%1_curve_%2").arg(baseName).arg(c0 / 2 + 1);

        QVector<double> col0, col1;
        for (int r = dataStart; r < table.size(); ++r)
        {
            if (c0 + 1 >= table[r].size())
                continue;
            double v0 = 0.0, v1 = 0.0;
            if (tryParseDouble(table[r][c0], v0) && tryParseDouble(table[r][c0 + 1], v1))
            {
                col0.push_back(v0);
                col1.push_back(v1);
            }
        }
        if (col0.size() < 12)
            continue;

        int pIdx = 0, cIdx = 1;
        QString method;
        double confidence = 0.0;
        detectColumnRoles(col0, col1, text0, text1, defaultOrder, pIdx, cIdx, method, confidence);

        const QString pText = (pIdx == 0) ? text0 : text1;
        const QString cText = (cIdx == 0) ? text0 : text1;
        const UnitDetection pUnit = detectUnit(pText, QStringLiteral("potential"));
        const UnitDetection cUnit = detectUnit(cText, QStringLiteral("current"));

        const double pFactor = pUnit.found ? pUnit.factor : 1.0;
        double cFactor = cUnit.found ? cUnit.factor : 1.0;
        if (cUnit.found && cUnit.isTotalCurrent)
        {
            if (electrodeAreaCm2 <= 0.0)
            {
                if (errorMsg)
                    *errorMsg = QStringLiteral("总电流单位需要正的电极面积 (cm²)。");
                return {};
            }
            cFactor /= electrodeAreaCm2;
        }

        const QVector<double>& rawP = (pIdx == 0) ? col0 : col1;
        const QVector<double>& rawC = (cIdx == 0) ? col0 : col1;

        ParsedCurveEntry entry;
        entry.name = label;
        entry.potentialUnit = pUnit.found ? pUnit.unit : QStringLiteral("V");
        entry.currentUnit = cUnit.found ? cUnit.unit : QStringLiteral("A/cm²");
        entry.detectionMethod = method;
        entry.detectionConfidence = confidence;
        entry.points.reserve(rawP.size());
        for (int i = 0; i < rawP.size(); ++i)
            entry.points.push_back({rawP[i] * pFactor, rawC[i] * cFactor});
        result.push_back(std::move(entry));
    }

    if (result.isEmpty() && errorMsg && errorMsg->isEmpty())
        *errorMsg = QStringLiteral("没有识别出至少 12 个有效点的极化曲线数据。");
    return result;
}

QVector<PolarizationPoint> PolarizationAnalyzer::preprocessPoints(
    const QVector<PolarizationPoint>& rawPoints,
    int maxPoints,
    QString* errorMsg)
{
    if (errorMsg)
        errorMsg->clear();

    QVector<PolarizationPoint> valid;
    valid.reserve(rawPoints.size());
    for (const auto& pt : rawPoints)
    {
        if (std::isfinite(pt.potentialV) && std::isfinite(pt.currentDensityACm2))
            valid.push_back(pt);
    }
    if (valid.size() < 12)
    {
        if (errorMsg)
            *errorMsg = QStringLiteral("有效极化数据点少于 12 个。");
        return {};
    }

    std::sort(valid.begin(), valid.end(), [](const PolarizationPoint& a, const PolarizationPoint& b) {
        return a.potentialV < b.potentialV;
    });

    // Group duplicate potentials by median current density (matches pandas groupby('e').median())
    QVector<double> groupedE;
    QVector<double> groupedI;
    groupedE.reserve(valid.size());
    groupedI.reserve(valid.size());
    int i = 0;
    while (i < valid.size())
    {
        const double eVal = valid[i].potentialV;
        QVector<double> currents;
        currents.push_back(valid[i].currentDensityACm2);
        int j = i + 1;
        while (j < valid.size() && valid[j].potentialV == eVal)
        {
            currents.push_back(valid[j].currentDensityACm2);
            ++j;
        }
        groupedE.push_back(eVal);
        groupedI.push_back(medianValue(std::move(currents)));
        i = j;
    }

    QVector<double> sampledE, sampledI;
    adaptiveSample(groupedE, groupedI, maxPoints, sampledE, sampledI);

    QVector<PolarizationPoint> out;
    out.reserve(sampledE.size());
    for (int k = 0; k < sampledE.size(); ++k)
        out.push_back({sampledE[k], sampledI[k]});
    return out;
}

double PolarizationAnalyzer::computeFaradayCorrosionRateMmYear(
    double icorrACm2,
    double molarMassGMol,
    double densityGCm3,
    double electrons)
{
    if (icorrACm2 <= 0.0 || molarMassGMol <= 0.0 || densityGCm3 <= 0.0 || electrons <= 0.0)
        return 0.0;
    const double vCmS = icorrACm2 * molarMassGMol / (electrons * kFaradayCMol * densityGCm3);
    return vCmS * kMmPerCm * kSecondsPerYear;
}

PolarizationAnalysisResult PolarizationAnalyzer::analyzeLinear(
    const QVector<PolarizationPoint>& rawPoints,
    const PolarizationAnalysisParams& params,
    double molarMassGMol,
    double densityGCm3,
    double electrons)
{
    PolarizationAnalysisResult res;
    QString prepErr;
    QVector<PolarizationPoint> sampled = preprocessPoints(rawPoints, params.maxPoints, &prepErr);
    if (sampled.isEmpty())
    {
        res.warning = prepErr;
        return res;
    }

    // Keep points with |i| > 1e-20 (matches load_linear_curve)
    QVector<PolarizationPoint> filtered;
    filtered.reserve(sampled.size());
    for (const auto& pt : sampled)
    {
        if (std::abs(pt.currentDensityACm2) > 1e-20)
            filtered.push_back(pt);
    }
    if (filtered.size() < 6)
    {
        res.warning = QStringLiteral("清洗后非零电流密度点不足。");
        res.processedCurve = sampled;
        return res;
    }
    res.processedCurve = filtered;

    const int n = filtered.size();
    QVector<double> e(n), logI(n);
    int idxMin = 0;
    for (int i = 0; i < n; ++i)
    {
        e[i] = filtered[i].potentialV;
        logI[i] = std::log10(std::max(std::abs(filtered[i].currentDensityACm2), 1e-300));
        if (logI[i] < logI[idxMin])
            idxMin = i;
    }

    const double e0 = e[idxMin];
    res.e0V = e0;

    const double cLo = e0 - params.cathodicStartOffsetV - params.cathodicRangeV;
    const double cHi = e0 - params.cathodicStartOffsetV;
    const double aLo = e0 + params.anodicStartOffsetV;
    const double aHi = e0 + params.anodicStartOffsetV + params.anodicRangeV;

    QVector<double> eC, logC, eA, logA;
    for (int i = 0; i < n; ++i)
    {
        if (e[i] >= cLo && e[i] <= cHi)
        {
            eC.push_back(e[i]);
            logC.push_back(logI[i]);
        }
        if (e[i] >= aLo && e[i] <= aHi)
        {
            eA.push_back(e[i]);
            logA.push_back(logI[i]);
        }
    }

    if (eC.size() < 3)
    {
        res.warning = QStringLiteral("阴极区间 [%1, %2] V 内数据点不足 3 个（当前 %3 个）。")
                          .arg(cLo, 0, 'f', 4).arg(cHi, 0, 'f', 4).arg(eC.size());
        return res;
    }

    double cathSlope = 0.0, cathIntercept = 0.0, cathR2 = 0.0;
    if (!fitOlsLine(logC, eC, cathSlope, cathIntercept, cathR2) || std::abs(cathSlope) <= 1e-15)
    {
        res.warning = QStringLiteral("阴极 Tafel 拟合失败或斜率过小。");
        return res;
    }

    const double logCross = (e0 - cathIntercept) / cathSlope;
    if (eA.isEmpty())
    {
        res.warning = QStringLiteral("阳极区间 [%1, %2] V 内没有数据点。")
                          .arg(aLo, 0, 'f', 4).arg(aHi, 0, 'f', 4);
        return res;
    }

    int chosenIdx = -1;
    double bestAbsSlope = std::numeric_limits<double>::infinity();
    for (int i = 0; i < eA.size(); ++i)
    {
        const double dLog = logA[i] - logCross;
        const double dE = eA[i] - e0;
        if (std::isfinite(dLog) && std::isfinite(dE) && std::abs(dLog) > 1e-15)
        {
            const double sAbs = std::abs(dE / dLog);
            if (sAbs < bestAbsSlope)
            {
                bestAbsSlope = sAbs;
                chosenIdx = i;
            }
        }
    }
    if (chosenIdx < 0)
    {
        res.warning = QStringLiteral("阳极区间内未能确定有效的 Tafel 割线。");
        return res;
    }

    const double anodSlope = (eA[chosenIdx] - e0) / (logA[chosenIdx] - logCross);
    const double anodIntercept = e0 - anodSlope * logCross;
    const double anodR2 = computeLineR2(logA, eA, anodSlope, anodIntercept);

    const double icorr = std::pow(10.0, logCross);
    const double absBa = std::abs(anodSlope);
    const double absBc = std::abs(cathSlope);
    const double rp = (icorr > 1e-20 && std::isfinite(absBa) && std::isfinite(absBc))
                          ? (absBa * absBc / (2.303 * (absBa + absBc))) / icorr
                          : std::numeric_limits<double>::infinity();

    res.valid = true;
    res.ecorrV = e0;
    res.logIcorrACm2 = logCross;
    res.icorrACm2 = icorr;
    res.betaAMvDec = anodSlope * 1000.0;
    res.betaCMvDec = cathSlope * 1000.0;
    res.rpOhmCm2 = rp;
    res.anodicR2 = anodR2;
    res.cathodicR2 = cathR2;
    res.anodicSlopeVDec = anodSlope;
    res.anodicInterceptV = anodIntercept;
    res.cathodicSlopeVDec = cathSlope;
    res.cathodicInterceptV = cathIntercept;
    res.anodicEStartV = e0;
    res.anodicEEndV = eA[chosenIdx];
    res.cathodicEStartV = *std::min_element(eC.cbegin(), eC.cend());
    res.cathodicEEndV = *std::max_element(eC.cbegin(), eC.cend());
    res.corrosionRateMmYear = computeFaradayCorrosionRateMmYear(icorr, molarMassGMol, densityGCm3, electrons);
    return res;
}

void PolarizationAnalyzer::evaluateCurveCurrentSI(
    double electrodePotentialV,
    const QVector<QPair<double, double>>& curveV_AM2,
    double& outJAM2,
    double& outDjDE)
{
    evaluatePolarizationCurveSI(electrodePotentialV, curveV_AM2, outJAM2, outDjDE);
}

} // namespace Corrosion
