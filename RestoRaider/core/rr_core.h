// Resto Raider - core Auto-Brightness engine.
// Portable C++17, no OS dependencies, so it can be unit-tested anywhere.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace rr {

constexpr int kRegionSize = 32;   // documented: 32x32 px per zone
constexpr int kRegionCount = 5;
constexpr int kMinIntervalMs = 200;   // documented: 5 Hz maximum rate
constexpr int kMaxIntervalMs = 10000;
constexpr int kMaxWeight = 10;        // documented: weights 0-10

// Order is part of the config format and the UI; do not reorder.
enum Region { TopLeft = 0, TopRight = 1, Center = 2, BottomLeft = 3, BottomRight = 4 };

struct Rect { int x, y, w, h; };

struct Profile {
    double gamma = 1.0;     // 1.0 = neutral
    double contrast = 1.0;  // 1.0 = neutral
    double vibrance = 50.0; // percent, 50 = neutral (needs a vendor backend to apply)
};

struct Thresholds {         // change-suppression thresholds (my choice, see docs)
    double gamma = 0.005;
    double contrast = 0.005;
    double vibrance = 0.5;
};

// ---- Sampling geometry -----------------------------------------------------
// ASSUMPTION: the reference docs say "one center, four corners" but not the
// corner inset. I use 5% of width/height from each edge.
inline std::array<Rect, kRegionCount> computeRegions(int sw, int sh) {
    const int s = kRegionSize;
    const int ix = std::max(0, sw / 20), iy = std::max(0, sh / 20);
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

// ---- Brightness ------------------------------------------------------------
// ASSUMPTION: per-pixel brightness = Rec.601 luma, integer math, range 0-255.
inline int luma(uint8_t r, uint8_t g, uint8_t b) {
    return (299 * r + 587 * g + 114 * b + 500) / 1000;
}

// Exact median of n values given as a 256-bin histogram (no allocation).
// For even n this returns the lower of the two middle values.
inline int medianFromHistogram(const uint32_t hist[256], uint32_t n) {
    if (n == 0) return 0;
    const uint32_t rank = (n - 1) / 2;  // 0-based
    uint32_t cum = 0;
    for (int v = 0; v < 256; ++v) {
        cum += hist[v];
        if (cum > rank) return v;
    }
    return 255;
}

// Median brightness of a top-down BGRA pixel block. stride in bytes.
inline int regionMedianBGRA(const uint8_t* px, int stride, int w, int h) {
    uint32_t hist[256] = {};
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = px + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x, row += 4) ++hist[luma(row[2], row[1], row[0])];
    }
    return medianFromHistogram(hist, static_cast<uint32_t>(w) * h);
}

// Weighted mean of region medians. Returns false if every weight is 0.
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

// Map 0-255 brightness to 0-100 % using calibration: dark -> 0 %, bright -> 100 %.
inline double normalizePercent(double value, int calDark, int calBright) {
    if (calBright <= calDark) return 0.0;
    return std::clamp((value - calDark) / double(calBright - calDark), 0.0, 1.0) * 100.0;
}

// ---- Profiles --------------------------------------------------------------
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }

// percent 0 -> dark profile, 100 -> bright profile; linear per parameter.
inline Profile interpolate(const Profile& dark, const Profile& bright, double percent) {
    const double t = std::clamp(percent, 0.0, 100.0) / 100.0;
    return {lerp(dark.gamma, bright.gamma, t), lerp(dark.contrast, bright.contrast, t),
            lerp(dark.vibrance, bright.vibrance, t)};
}

inline bool profileChanged(const Profile& a, const Profile& b, const Thresholds& t) {
    return std::fabs(a.gamma - b.gamma) >= t.gamma ||
           std::fabs(a.contrast - b.contrast) >= t.contrast ||
           std::fabs(a.vibrance - b.vibrance) >= t.vibrance;
}

// ---- Gamma ramp ------------------------------------------------------------
// y = x^(1/gamma); y = (y-0.5)*contrast+0.5; then looked up in the user's saved
// baseline ramp (linear interpolation) so existing ICC/DisplayCAL calibration
// is preserved. Neutral profile reproduces the baseline exactly.
// ASSUMPTION: these gamma/contrast semantics are mine; the reference docs do
// not define them.
inline void buildRamp(const Profile& p, const uint16_t base[3][256], uint16_t out[3][256]) {
    const double g = p.gamma > 0.01 ? p.gamma : 0.01;
    for (int i = 0; i < 256; ++i) {
        double y = std::pow(i / 255.0, 1.0 / g);
        y = std::clamp((y - 0.5) * p.contrast + 0.5, 0.0, 1.0);
        const double pos = y * 255.0;
        const int lo = std::min(255, static_cast<int>(std::floor(pos + 1e-9)));
        const int hi = std::min(255, lo + 1);
        const double f = std::clamp(pos - lo, 0.0, 1.0);
        for (int c = 0; c < 3; ++c)
            out[c][i] = static_cast<uint16_t>(std::lround(base[c][lo] * (1.0 - f) + base[c][hi] * f));
    }
}

}  // namespace rr
