#pragma once
#include <vtkLookupTable.h>
#include <algorithm>
#include <cmath>

// Palette and interpolation transferred from base_cae/PostVisualUtils.h.
inline void applyCloudLookupTable(vtkLookupTable* lut, double minV, double maxV, bool reverseColors)
{
    if (!lut)
        return;

    if (!std::isfinite(minV) || !std::isfinite(maxV))
    {
        minV = 0.0;
        maxV = 1.0;
    }
    if (maxV < minV)
        std::swap(minV, maxV);
    if (std::abs(maxV - minV) < 1.0e-14)
    {
        const double delta = std::max(std::abs(minV) * 1.0e-6, 1.0e-9);
        minV -= delta;
        maxV += delta;
    }

    struct ColorStop
    {
        double t;
        double r;
        double g;
        double b;
    };
    static constexpr ColorStop kStops[] = {
        {0.00, 0.10, 0.20, 0.72},
        {0.16, 0.05, 0.43, 0.92},
        {0.32, 0.00, 0.72, 0.88},
        {0.48, 0.13, 0.78, 0.55},
        {0.64, 0.72, 0.84, 0.22},
        {0.80, 0.98, 0.65, 0.12},
        {0.92, 0.94, 0.28, 0.10},
        {1.00, 0.72, 0.04, 0.08},
    };

    constexpr int tableSize = 512;
    constexpr int stopCount = int(sizeof(kStops) / sizeof(kStops[0]));
    lut->SetNumberOfTableValues(tableSize);
    lut->SetTableRange(minV, maxV);
    for (int i = 0; i < tableSize; ++i)
    {
        const double tableT = double(i) / double(tableSize - 1);
        const double t = reverseColors ? 1.0 - tableT : tableT;
        int hi = 1;
        while (hi < stopCount && t > kStops[hi].t)
            ++hi;
        hi = std::min(hi, stopCount - 1);
        const int lo = std::max(0, hi - 1);
        const double span = std::max(kStops[hi].t - kStops[lo].t, 1.0e-12);
        const double u = std::clamp((t - kStops[lo].t) / span, 0.0, 1.0);
        lut->SetTableValue(
            i,
            kStops[lo].r + (kStops[hi].r - kStops[lo].r) * u,
            kStops[lo].g + (kStops[hi].g - kStops[lo].g) * u,
            kStops[lo].b + (kStops[hi].b - kStops[lo].b) * u,
            1.0);
    }
    lut->SetNanColor(0.55, 0.55, 0.55, 1.0);
    lut->Build();
}
