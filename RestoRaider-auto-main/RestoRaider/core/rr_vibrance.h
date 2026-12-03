// Resto Raider - hardware GPU Vibrance / Saturation range mapping (OS-independent).
#pragma once
#include <algorithm>
#include <cmath>

namespace rr {

struct DriverVibranceCaps {
    int minLevel = 0;
    int maxLevel = 100;
    int defaultLevel = 50;
    int baselineLevel = 50;
};

// Maps Resto Raider's 0..100 Vibrance scale (50 = neutral) into a GPU driver's native
// range while preserving any non-default baseline offset configured by the user.
inline int mapVibranceToDriver(double userVibrance, const DriverVibranceCaps& caps) {
    const int lo = std::min(caps.minLevel, caps.maxLevel);
    const int hi = std::max(caps.minLevel, caps.maxLevel);
    if (lo == hi) return lo;

    const int base = std::clamp(caps.baselineLevel, lo, hi);
    const double v = std::clamp(userVibrance, 0.0, 100.0);
    if (std::fabs(v - 50.0) < 1e-6) return base;

    double mapped = static_cast<double>(base);
    if (v > 50.0) {
        const double t = (v - 50.0) / 50.0;
        mapped = static_cast<double>(base) + t * static_cast<double>(hi - base);
    } else {
        const double t = (50.0 - v) / 50.0;
        mapped = static_cast<double>(base) - t * static_cast<double>(base - lo);
    }
    return std::clamp(static_cast<int>(std::lround(mapped)), lo, hi);
}

}  // namespace rr
