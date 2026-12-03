// Resto Raider - core Auto-Brightness engine.
// Portable C++17, no OS dependencies, so it can be unit-tested anywhere.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace rr {

constexpr int kRegionSize = 32;
constexpr int kRegionCount = 5;
constexpr int kMinIntervalMs = 100;
constexpr int kMaxIntervalMs = 10000;
constexpr int kMaxWeight = 10;

enum Region { TopLeft = 0, TopRight = 1, Center = 2, BottomLeft = 3, BottomRight = 4 };

struct Rect { int x, y, w, h; };

struct SamplingGeometry {
    int regionSize = kRegionSize;
    int insetXPercent = 18;  // clears left/right edge HUD widgets
    int insetYPercent = 22;  // clears top compass & bottom health/weapon HUD
};

struct Profile {
    double gamma = 1.0;      // 1.0 = neutral
    double contrast = 1.0;   // 1.0 = neutral
    double vibrance = 50.0;  // percent, 50 = neutral
    double shadowLift = 0.0; // 0.0..0.35, lifts deep shadows while keeping pure black (0) intact
};

struct Thresholds {
    double gamma = 0.006;
    double contrast = 0.005;
    double vibrance = 0.5;
    double shadowLift = 0.004;
};

inline std::array<Rect, kRegionCount> computeRegions(int sw, int sh, const SamplingGeometry& geom = SamplingGeometry{}) {
    const int s = std::clamp(geom.regionSize, 8, 128);
    const int ixPct = std::clamp(geom.insetXPercent, 0, 40);
    const int iyPct = std::clamp(geom.insetYPercent, 0, 40);
    const int ix = std::max(0, (sw * ixPct) / 100);
    const int iy = std::max(0, (sh * iyPct) / 100);
    auto clampx = [&](int v) { return std::clamp(v, 0, std::max(0, sw - s)); };
    auto clampy = [&](int v) { return std::clamp(v, 0, std::max(0, sh - s)); };
    std::array<Rect, kRegionCount> r{};
    r[TopLeft]     = {clampx(ix),              clampy(iy),              s, s};
    r[TopRight]    = {clampx(sw - ix - s),     clampy(iy),              s, s};
    r[Center]      = {clampx(sw / 2 - s / 2),  clampy(sh / 2 - s / 2),  s, s};
    r[BottomLeft]  = {clampx(ix),              clampy(sh - iy - s),     s, s};
    r[BottomRight] = {clampx(sw - ix - s),     clampy(sh - iy - s),     s, s};
    return r;
}

inline int luma(uint8_t r, uint8_t g, uint8_t b) {
    return (299 * r + 587 * g + 114 * b + 500) / 1000;
}

inline int medianFromHistogram(const uint32_t hist[256], uint32_t n) {
    if (n == 0) return 0;
    const uint32_t rank = (n - 1) / 2;
    uint32_t cum = 0;
    for (int v = 0; v < 256; ++v) {
        cum += hist[v];
        if (cum > rank) return v;
    }
    return 255;
}

inline int regionMedianBGRA(const uint8_t* px, int stride, int w, int h) {
    uint32_t hist[256] = {};
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = px + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x, row += 4) ++hist[luma(row[2], row[1], row[0])];
    }
    return medianFromHistogram(hist, static_cast<uint32_t>(w) * h);
}

inline bool weightedBrightness(const int medians[kRegionCount], const int weights[kRegionCount],
                               double& out) {
    double sum = 0, wsum = 0;
    for (int i = 0; i < kRegionCount; ++i) {
        const int w = std::clamp(weights[i], 0, kMaxWeight);
        sum += static_cast<double>(w) * medians[i];
        wsum += w;
    }
    if (wsum <= 0) return false;
    out = sum / wsum;
    return true;
}

// Winsorizes any active zone median that deviates by more than `maxOutlierDeviation` luma steps
// from the median of active zones, preventing isolated flashes or HUD artifacts from skewing luma.
inline bool robustWeightedBrightness(const int medians[kRegionCount], const int weights[kRegionCount],
                                     double& out, int maxOutlierDeviation = 55) {
    int activeVals[kRegionCount];
    int activeCount = 0;
    for (int i = 0; i < kRegionCount; ++i) {
        if (std::clamp(weights[i], 0, kMaxWeight) > 0) {
            activeVals[activeCount++] = std::clamp(medians[i], 0, 255);
        }
    }
    if (activeCount == 0) return false;
    for (int i = 1; i < activeCount; ++i) {
        const int key = activeVals[i];
        int j = i - 1;
        while (j >= 0 && activeVals[j] > key) {
            activeVals[j + 1] = activeVals[j];
            --j;
        }
        activeVals[j + 1] = key;
    }
    const int centerMed = activeVals[(activeCount - 1) / 2];
    const int dev = std::max(0, maxOutlierDeviation);

    int clamped[kRegionCount];
    for (int i = 0; i < kRegionCount; ++i) {
        clamped[i] = std::clamp(medians[i], centerMed - dev, centerMed + dev);
    }
    return weightedBrightness(clamped, weights, out);
}

inline double normalizePercent(double value, int calDark, int calBright) {
    if (calBright <= calDark) return 0.0;
    return std::clamp((value - calDark) / double(calBright - calDark), 0.0, 1.0) * 100.0;
}

inline double lerp(double a, double b, double t) { return a + (b - a) * t; }

inline Profile interpolate(const Profile& dark, const Profile& bright, double percent) {
    const double t = std::clamp(percent, 0.0, 100.0) / 100.0;
    return {lerp(dark.gamma, bright.gamma, t),
            lerp(dark.contrast, bright.contrast, t),
            lerp(dark.vibrance, bright.vibrance, t),
            lerp(dark.shadowLift, bright.shadowLift, t)};
}

inline bool profileChanged(const Profile& a, const Profile& b, const Thresholds& t) {
    return std::fabs(a.gamma - b.gamma) >= t.gamma ||
           std::fabs(a.contrast - b.contrast) >= t.contrast ||
           std::fabs(a.vibrance - b.vibrance) >= t.vibrance ||
           std::fabs(a.shadowLift - b.shadowLift) >= t.shadowLift;
}

// Gamma + Contrast + Black-Preserving Shadow Lift LUT builder.
// shadowLift * 6.75 * x * (1 - x)^3 equals 0 at x=0 (true black preserved, zero OLED wash-out)
// and 0 at x=1 (highlights untouched), lifting dark shadow detail in Metro/interior scenes.
inline void buildRamp(const Profile& p, const uint16_t base[3][256], uint16_t out[3][256]) {
    const double g = p.gamma > 0.01 ? p.gamma : 0.01;
    const double lift = std::clamp(p.shadowLift, 0.0, 0.35);
    uint16_t prev[3] = {0, 0, 0};
    for (int i = 0; i < 256; ++i) {
        const double x = i / 255.0;
        double y = std::pow(x, 1.0 / g);
        y = std::clamp((y - 0.5) * p.contrast + 0.5, 0.0, 1.0);
        if (lift > 0.0) {
            const double oneMinusX = 1.0 - x;
            const double shadowCurve = lift * 6.75 * x * oneMinusX * oneMinusX * oneMinusX;
            y = std::clamp(y + shadowCurve, 0.0, 1.0);
        }
        const double pos = y * 255.0;
        const int lo = std::min(255, static_cast<int>(std::floor(pos + 1e-9)));
        const int hi = std::min(255, lo + 1);
        const double f = std::clamp(pos - lo, 0.0, 1.0);
        for (int c = 0; c < 3; ++c) {
            uint16_t val = static_cast<uint16_t>(std::lround(base[c][lo] * (1.0 - f) + base[c][hi] * f));
            if (i > 0 && val < prev[c]) val = prev[c];
            out[c][i] = val;
            prev[c] = val;
        }
    }
}

}  // namespace rr
