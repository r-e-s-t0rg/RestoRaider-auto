// Resto Raider - settings, validation, persistence, and the ARC Raiders Auto-Brightness engine.
#pragma once
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <system_error>

#include "rr_core.h"

namespace rr {

constexpr int kConfigVersion = 2;

struct Settings {
    bool enabled = false;               // armed off until user enables; active only in PioneerGame.exe
    int intervalMs = 250;               // 4 Hz default for smooth continuous transitions
    int weights[kRegionCount] = {2, 2, 4, 1, 1};
    SamplingGeometry geometry{};        // 32x32 blocks at 18% X / 22% Y HUD-safe inset

    // Calibrated from user reference screenshots:
    // - Dark / Metro max boost ("Brighter"): Gamma 2.00, Contrast 1.10, Vibrance 70, ShadowLift 0.12
    // - Bright / Outdoor min boost ("ARC Raiders Own Colours"): Gamma 1.30, Contrast 1.10, Vibrance 70, ShadowLift 0.00
    Profile dark{2.00, 1.10, 70.0, 0.12};
    Profile bright{1.30, 1.10, 70.0, 0.00};

    int calDark = 25;
    int calBright = 165;

    // Smoothness & outdoor stability controls:
    double tauDarkSec = 1.20;           // EMA time constant (s) entering dark scenes
    double tauBrightSec = 2.50;         // EMA time constant (s) returning to bright scenes
    double deadbandPercent = 6.0;       // Schmitt deadband (%) ignoring minor camera pans
    double outdoorFloorPercent = 75.0;  // scenes >= this % stay locked to the outdoor profile
    double maxGammaPerSec = 0.35;       // slew-rate cap (max gamma change per second)
    int outlierDeviation = 55;          // max luma deviation before cross-zone outlier clamping

    bool startWithWindows = false;
    bool backgroundMode = true;
};

constexpr double kGammaMin = 0.5, kGammaMax = 3.0;
constexpr double kContrastMin = 0.5, kContrastMax = 1.5;
constexpr double kVibMin = 0.0, kVibMax = 100.0;
constexpr double kShadowLiftMin = 0.0, kShadowLiftMax = 0.35;

inline double sane(double v, double lo, double hi, double dflt) {
    if (!std::isfinite(v)) return dflt;
    return std::clamp(v, lo, hi);
}

inline bool sanitize(Settings& s) {
    const Settings before = s;
    const Settings d;
    s.intervalMs = std::clamp(s.intervalMs, kMinIntervalMs, kMaxIntervalMs);
    for (int i = 0; i < kRegionCount; ++i) s.weights[i] = std::clamp(s.weights[i], 0, kMaxWeight);
    s.geometry.regionSize = std::clamp(s.geometry.regionSize, 8, 128);
    s.geometry.insetXPercent = std::clamp(s.geometry.insetXPercent, 0, 40);
    s.geometry.insetYPercent = std::clamp(s.geometry.insetYPercent, 0, 40);

    auto fix = [](Profile& p, const Profile& dp) {
        p.gamma = sane(p.gamma, kGammaMin, kGammaMax, dp.gamma);
        p.contrast = sane(p.contrast, kContrastMin, kContrastMax, dp.contrast);
        p.vibrance = sane(p.vibrance, kVibMin, kVibMax, dp.vibrance);
        p.shadowLift = sane(p.shadowLift, kShadowLiftMin, kShadowLiftMax, dp.shadowLift);
    };
    fix(s.dark, d.dark);
    fix(s.bright, d.bright);

    s.calDark = std::clamp(s.calDark, 0, 255);
    s.calBright = std::clamp(s.calBright, 0, 255);
    if (s.calBright - s.calDark < 10) { s.calDark = d.calDark; s.calBright = d.calBright; }

    s.tauDarkSec = sane(s.tauDarkSec, 0.0, 15.0, d.tauDarkSec);
    s.tauBrightSec = sane(s.tauBrightSec, 0.0, 15.0, d.tauBrightSec);
    s.deadbandPercent = sane(s.deadbandPercent, 0.0, 30.0, d.deadbandPercent);
    s.outdoorFloorPercent = sane(s.outdoorFloorPercent, 20.0, 100.0, d.outdoorFloorPercent);
    s.maxGammaPerSec = sane(s.maxGammaPerSec, 0.0, 5.0, d.maxGammaPerSec);
    s.outlierDeviation = std::clamp(s.outlierDeviation, 10, 255);

    const bool same = before.intervalMs == s.intervalMs &&
                      before.geometry.regionSize == s.geometry.regionSize &&
                      before.geometry.insetXPercent == s.geometry.insetXPercent &&
                      before.geometry.insetYPercent == s.geometry.insetYPercent &&
                      before.calDark == s.calDark && before.calBright == s.calBright &&
                      before.tauDarkSec == s.tauDarkSec && before.tauBrightSec == s.tauBrightSec &&
                      before.deadbandPercent == s.deadbandPercent &&
                      before.outdoorFloorPercent == s.outdoorFloorPercent &&
                      before.maxGammaPerSec == s.maxGammaPerSec &&
                      before.outlierDeviation == s.outlierDeviation &&
                      before.dark.gamma == s.dark.gamma && before.dark.contrast == s.dark.contrast &&
                      before.dark.vibrance == s.dark.vibrance && before.dark.shadowLift == s.dark.shadowLift &&
                      before.bright.gamma == s.bright.gamma && before.bright.contrast == s.bright.contrast &&
                      before.bright.vibrance == s.bright.vibrance && before.bright.shadowLift == s.bright.shadowLift &&
                      std::equal(before.weights, before.weights + kRegionCount, s.weights);
    return !same;
}

enum class LoadStatus { Ok, Missing, Repaired, Corrupt, NewerVersion };

inline std::string serialize(const Settings& s) {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o << "# Resto Raider settings (ARC Raiders edition)\n"
      << "version=" << kConfigVersion << "\n"
      << "enabled=" << s.enabled << "\n"
      << "interval_ms=" << s.intervalMs << "\n"
      << "weight_tl=" << s.weights[TopLeft] << "\nweight_tr=" << s.weights[TopRight]
      << "\nweight_center=" << s.weights[Center] << "\nweight_bl=" << s.weights[BottomLeft]
      << "\nweight_br=" << s.weights[BottomRight] << "\n"
      << "region_size=" << s.geometry.regionSize << "\n"
      << "inset_x_pct=" << s.geometry.insetXPercent << "\n"
      << "inset_y_pct=" << s.geometry.insetYPercent << "\n"
      << "dark_gamma=" << s.dark.gamma << "\ndark_contrast=" << s.dark.contrast
      << "\ndark_vibrance=" << s.dark.vibrance << "\ndark_shadow_lift=" << s.dark.shadowLift << "\n"
      << "bright_gamma=" << s.bright.gamma << "\nbright_contrast=" << s.bright.contrast
      << "\nbright_vibrance=" << s.bright.vibrance << "\nbright_shadow_lift=" << s.bright.shadowLift << "\n"
      << "cal_dark=" << s.calDark << "\ncal_bright=" << s.calBright << "\n"
      << "tau_dark_sec=" << s.tauDarkSec << "\n"
      << "tau_bright_sec=" << s.tauBrightSec << "\n"
      << "deadband_pct=" << s.deadbandPercent << "\n"
      << "outdoor_floor_pct=" << s.outdoorFloorPercent << "\n"
      << "max_gamma_per_sec=" << s.maxGammaPerSec << "\n"
      << "outlier_deviation=" << s.outlierDeviation << "\n"
      << "start_with_windows=" << s.startWithWindows << "\n"
      << "background_mode=" << s.backgroundMode << "\n";
    return o.str();
}

inline bool parseInt(const std::string& v, int& out) {
    int x = 0;
    auto r = std::from_chars(v.data(), v.data() + v.size(), x);
    if (r.ec != std::errc() || r.ptr != v.data() + v.size()) return false;
    out = x;
    return true;
}
inline bool parseDouble(const std::string& v, double& out) {
    double x = 0;
    auto r = std::from_chars(v.data(), v.data() + v.size(), x);
    if (r.ec != std::errc() || r.ptr != v.data() + v.size() || !std::isfinite(x)) return false;
    out = x;
    return true;
}

inline LoadStatus parseSettings(const std::string& text, Settings& s, int& bad) {
    bad = 0;
    s = Settings{};
    if (text.size() > 65536 || text.find('\0') != std::string::npos) return LoadStatus::Corrupt;
    std::map<std::string, std::string> kv;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        kv[line.substr(0, eq)] = line.substr(eq + 1);
    }
    int ver = 0;
    if (!kv.count("version") || !parseInt(kv["version"], ver) || ver < 1) return LoadStatus::Corrupt;
    if (ver > kConfigVersion) return LoadStatus::NewerVersion;

    auto geti = [&](const char* k, int& dst) {
        auto it = kv.find(k);
        if (it == kv.end()) return;
        int x;
        if (parseInt(it->second, x)) dst = x; else ++bad;
    };
    auto getd = [&](const char* k, double& dst) {
        auto it = kv.find(k);
        if (it == kv.end()) return;
        double x;
        if (parseDouble(it->second, x)) dst = x; else ++bad;
    };
    auto getb = [&](const char* k, bool& dst) {
        int x = dst;
        geti(k, x);
        dst = x != 0;
    };
    getb("enabled", s.enabled);
    geti("interval_ms", s.intervalMs);
    geti("weight_tl", s.weights[TopLeft]);
    geti("weight_tr", s.weights[TopRight]);
    geti("weight_center", s.weights[Center]);
    geti("weight_bl", s.weights[BottomLeft]);
    geti("weight_br", s.weights[BottomRight]);
    geti("region_size", s.geometry.regionSize);
    geti("inset_x_pct", s.geometry.insetXPercent);
    geti("inset_y_pct", s.geometry.insetYPercent);
    getd("dark_gamma", s.dark.gamma);
    getd("dark_contrast", s.dark.contrast);
    getd("dark_vibrance", s.dark.vibrance);
    getd("dark_shadow_lift", s.dark.shadowLift);
    getd("bright_gamma", s.bright.gamma);
    getd("bright_contrast", s.bright.contrast);
    getd("bright_vibrance", s.bright.vibrance);
    getd("bright_shadow_lift", s.bright.shadowLift);
    geti("cal_dark", s.calDark);
    geti("cal_bright", s.calBright);
    getd("tau_dark_sec", s.tauDarkSec);
    getd("tau_bright_sec", s.tauBrightSec);
    getd("deadband_pct", s.deadbandPercent);
    getd("outdoor_floor_pct", s.outdoorFloorPercent);
    getd("max_gamma_per_sec", s.maxGammaPerSec);
    geti("outlier_deviation", s.outlierDeviation);
    getb("start_with_windows", s.startWithWindows);
    getb("background_mode", s.backgroundMode);
    const bool clamped = sanitize(s);
    return (bad > 0 || clamped) ? LoadStatus::Repaired : LoadStatus::Ok;
}

inline bool readFile(const std::filesystem::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

inline bool saveSettings(const std::filesystem::path& path, const Settings& s) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto tmp = path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << serialize(s);
        if (!f.good()) return false;
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        std::filesystem::rename(tmp, path, ec);
    }
    return !ec;
}

inline LoadStatus loadSettings(const std::filesystem::path& path, Settings& s) {
    std::string text;
    if (!readFile(path, text)) { s = Settings{}; return LoadStatus::Missing; }
    int bad = 0;
    const LoadStatus st = parseSettings(text, s, bad);
    if (st == LoadStatus::Corrupt || st == LoadStatus::NewerVersion) {
        s = Settings{};
        auto aside = path;
        aside += (st == LoadStatus::Corrupt) ? ".corrupt" : ".newer";
        std::error_code ec;
        std::filesystem::remove(aside, ec);
        std::filesystem::rename(path, aside, ec);
    }
    return st;
}

struct TickResult {
    bool measured = false;
    double brightness = 0;
    double rawPercent = 0;
    double percent = 0;
    Profile target{};
    bool applyNeeded = false;
    bool darkLeaning = true;
    bool outdoorStable = false;
};

class Engine {
public:
    explicit Engine(const Settings& s = Settings{}) : s_(s) { sanitize(s_); }
    void setSettings(const Settings& s) { s_ = s; sanitize(s_); reset(); }
    const Settings& settings() const { return s_; }
    void reset() { hasCurrent_ = hasApplied_ = false; }

    TickResult process(const int medians[kRegionCount], double dtSeconds) {
        TickResult r;
        if (!robustWeightedBrightness(medians, s_.weights, r.brightness, s_.outlierDeviation)) return r;
        r.measured = true;

        const double rawPct = normalizePercent(r.brightness, s_.calDark, s_.calBright);
        r.rawPercent = rawPct;

        double effectivePct = rawPct;
        if (s_.outdoorFloorPercent > 0.0 && rawPct >= s_.outdoorFloorPercent) {
            effectivePct = 100.0;
            r.outdoorStable = true;
        } else if (s_.outdoorFloorPercent > 0.0) {
            effectivePct = (rawPct / s_.outdoorFloorPercent) * 100.0;
        }

        const double dt = std::clamp(std::isfinite(dtSeconds) ? dtSeconds : (s_.intervalMs / 1000.0), 0.0, 5.0);

        if (!hasCurrent_) {
            filteredPercent_ = effectivePct;
            committedPercent_ = effectivePct;
            current_ = interpolate(s_.dark, s_.bright, committedPercent_);
            hasCurrent_ = true;
        } else {
            const double tau = (effectivePct < filteredPercent_) ? s_.tauDarkSec : s_.tauBrightSec;
            if (tau <= 1e-4 || dt <= 0.0) {
                filteredPercent_ = effectivePct;
            } else {
                const double alpha = 1.0 - std::exp(-dt / tau);
                filteredPercent_ = lerp(filteredPercent_, effectivePct, alpha);
            }

            const double delta = filteredPercent_ - committedPercent_;
            if (std::fabs(delta) >= s_.deadbandPercent || filteredPercent_ <= 0.5 || filteredPercent_ >= 99.5) {
                committedPercent_ = filteredPercent_;
            }

            const Profile desired = interpolate(s_.dark, s_.bright, committedPercent_);
            if (s_.maxGammaPerSec > 0.0 && dt > 0.0) {
                const double maxStep = s_.maxGammaPerSec * dt;
                const double gDiff = desired.gamma - current_.gamma;
                if (std::fabs(gDiff) > maxStep) {
                    const double nextGamma = current_.gamma + (gDiff > 0.0 ? maxStep : -maxStep);
                    const double totalSpan = desired.gamma - current_.gamma;
                    const double frac = (std::fabs(totalSpan) > 1e-9)
                                            ? std::clamp((nextGamma - current_.gamma) / totalSpan, 0.0, 1.0)
                                            : 1.0;
                    current_ = {nextGamma,
                                lerp(current_.contrast, desired.contrast, frac),
                                lerp(current_.vibrance, desired.vibrance, frac),
                                lerp(current_.shadowLift, desired.shadowLift, frac)};
                } else {
                    current_ = desired;
                }
            } else {
                current_ = desired;
            }
        }

        r.percent = committedPercent_;
        r.darkLeaning = r.percent < 50.0;
        r.target = current_;
        r.applyNeeded = !hasApplied_ || profileChanged(current_, lastApplied_, thr_);
        return r;
    }

    TickResult process(const int medians[kRegionCount]) {
        return process(medians, static_cast<double>(s_.intervalMs) / 1000.0);
    }

    void notifyApplied(const Profile& p) { lastApplied_ = p; hasApplied_ = true; }

private:
    Settings s_;
    Thresholds thr_;
    double filteredPercent_ = 100.0;
    double committedPercent_ = 100.0;
    Profile current_{}, lastApplied_{};
    bool hasCurrent_ = false, hasApplied_ = false;
};

}  // namespace rr
