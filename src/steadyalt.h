#pragma once
// Keeps the altimeter steady in flight while the weather under it is moved to new values (5.1.15). The indicated altitude depends on the
// sea-level pressure and on the temperature of the whole column under the aircraft, and X-Plane's autopilot follows both. See baseSteady
// and pushRegionWinds in plugin.cpp.
#include <algorithm>
#include <cmath>

#include "geo.h"

namespace wx {

constexpr float kMaxSlpStepPa = 100.0f;     // sea-level pressure per write (20 s): 1 hPa, about 27 ft
constexpr float kMaxColumnStepFt = 40.0f;   // what the temperatures may move the altimeter per write

// One write of the sea-level pressure towards `want`, from what was written last (0: nothing yet - straight there).
inline float slpStep(float wrote, float want, bool inFlight) {
    if (!inFlight || !(wrote > 0.0f)) return want;
    return wrote + std::max(-kMaxSlpStepPa, std::min(kMaxSlpStepPa, want - wrote));
}

// How far changing the temperatures t[] (C, at the heights lv[] in m, ascending) by d[] moves the pressure surfaces at altM (ft).
inline float columnShiftFt(const float* lv, const float* t, const float* d, int n, float altM) {
    if (n < 2 || !(altM > 0)) return 0.0f;
    double s = 0;
    const double dz = 100.0;
    int k = 1;
    for (double z = 0.5 * dz; z < altM; z += dz) {
        while (k < n - 1 && z > lv[k]) ++k;
        const double span = lv[k] - lv[k - 1], f = span > 0 ? std::max(0.0, std::min(1.0, (z - lv[k - 1]) / span)) : 0.0;
        const double tk = 273.15 + t[k - 1] + f * (t[k] - t[k - 1]), dd = d[k - 1] + f * (d[k] - d[k - 1]);
        s += dz * dd / std::max(150.0, tk);
    }
    return (float)(s / 0.3048);
}

// The share (0..1) of the temperature steps d[] that keeps that under maxFt.
inline float columnStepShare(const float* lv, const float* t, const float* d, int n, float altM, float maxFt) {
    const float s = std::fabs(columnShiftFt(lv, t, d, n, altM));
    return s > maxFt && std::isfinite(s) ? maxFt / s : 1.0f;
}

inline double wrapLon(double lon) { return !std::isfinite(lon) ? lon : lon > 180.0 ? lon - 360.0 : lon < -180.0 ? lon + 360.0 : lon; }

} // namespace wx
