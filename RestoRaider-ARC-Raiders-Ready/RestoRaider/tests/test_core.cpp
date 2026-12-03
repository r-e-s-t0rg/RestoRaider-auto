// Resto Raider core tests. Plain asserts, no framework, runs on any OS.
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../core/rr_engine.h"
#include "../core/rr_process.h"
#include "../core/rr_tray.h"
#include "../core/rr_vibrance.h"

static int g_fail = 0, g_run = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_run;                                                                 \
        if (!(cond)) { ++g_fail; std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))
#define TEST(name) static void name(); struct R_##name { R_##name() { tests().push_back({#name, name}); } } r_##name; static void name()

struct T { const char* n; void (*f)(); };
static std::vector<T>& tests() { static std::vector<T> v; return v; }

using namespace rr;
namespace fs = std::filesystem;

static void fillBGRA(std::vector<uint8_t>& b, int n, uint8_t gray) {
    b.assign(static_cast<size_t>(n) * 4, 0);
    for (int i = 0; i < n; ++i) { b[i*4] = b[i*4+1] = b[i*4+2] = gray; b[i*4+3] = 255; }
}

static Settings directSettings() {
    Settings s;
    s.tauDarkSec = 0.0;
    s.tauBrightSec = 0.0;
    s.deadbandPercent = 0.0;
    s.outdoorFloorPercent = 100.0;
    s.maxGammaPerSec = 0.0;
    s.outlierDeviation = 255;
    return s;
}

TEST(regions_are_five_32x32_and_inside_screen) {
    const int res[][2] = {{1920,1080},{2560,1440},{3840,2160},{1366,768},{800,600}};
    for (auto& r : res) {
        auto reg = computeRegions(r[0], r[1]);
        CHECK(reg.size() == 5);
        for (int i = 0; i < 5; ++i) {
            CHECK(reg[i].w == 32 && reg[i].h == 32);
            CHECK(reg[i].x >= 0 && reg[i].y >= 0);
            CHECK(reg[i].x + 32 <= r[0] && reg[i].y + 32 <= r[1]);
        }
        CHECK(reg[TopLeft].x < reg[Center].x && reg[Center].x < reg[TopRight].x);
        CHECK(reg[TopLeft].y < reg[Center].y && reg[Center].y < reg[BottomLeft].y);
        CHECK(reg[TopLeft].x == reg[BottomLeft].x && reg[TopRight].x == reg[BottomRight].x);
        CHECK(std::abs(reg[Center].x + 16 - r[0] / 2) <= 1);
        CHECK(std::abs(reg[Center].y + 16 - r[1] / 2) <= 1);
    }
}

TEST(hud_safe_regions_avoid_arc_raiders_bottom_and_top_hud) {
    auto reg = computeRegions(1920, 1080);
    CHECK(reg[TopLeft].y >= 200);
    CHECK(reg[TopRight].y >= 200);
    CHECK(reg[BottomLeft].y + 32 <= 860);
    CHECK(reg[BottomRight].y + 32 <= 860);
    CHECK(reg[BottomLeft].x >= 300);
    CHECK(reg[BottomRight].x + 32 <= 1620);
}

TEST(median_basic_and_outlier_robustness) {
    uint32_t h[256] = {};
    h[10] = 3; h[20] = 1; h[30] = 3;
    CHECK(medianFromHistogram(h, 7) == 20);
    uint32_t h2[256] = {};
    h2[100] = 1000; h2[255] = 24;
    CHECK(medianFromHistogram(h2, 1024) == 100);
    uint32_t h3[256] = {};
    h3[5] = 2; h3[9] = 2;
    CHECK(medianFromHistogram(h3, 4) == 5);
    uint32_t h4[256] = {};
    CHECK(medianFromHistogram(h4, 0) == 0);
}

TEST(median_is_not_the_mean) {
    std::vector<uint8_t> b(1024 * 4, 0);
    for (int i = 600; i < 1024; ++i) { b[i*4] = b[i*4+1] = b[i*4+2] = 255; }
    CHECK(regionMedianBGRA(b.data(), 32 * 4, 32, 32) == 0);
}

TEST(region_median_uniform_and_channel_order) {
    std::vector<uint8_t> b;
    fillBGRA(b, 1024, 77);
    CHECK(regionMedianBGRA(b.data(), 128, 32, 32) == 77);
    for (int i = 0; i < 1024; ++i) { b[i*4] = 0; b[i*4+1] = 0; b[i*4+2] = 255; }
    CHECK(regionMedianBGRA(b.data(), 128, 32, 32) == luma(255, 0, 0));
    CHECK(luma(255, 0, 0) == 76 && luma(0, 255, 0) == 150 && luma(0, 0, 255) == 29);
    CHECK(luma(255,255,255) == 255 && luma(0,0,0) == 0);
}

TEST(region_median_respects_stride) {
    const int stride = 40 * 4;
    std::vector<uint8_t> b(static_cast<size_t>(stride) * 32, 255);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) { uint8_t* p = &b[y*stride + x*4]; p[0]=p[1]=p[2]=77; p[3]=255; }
    CHECK(regionMedianBGRA(b.data(), stride, 32, 32) == 77);
}

TEST(weighted_brightness_and_cross_zone_outlier_clamping) {
    const int def[5] = {1, 1, 2, 1, 1};
    const int m[5] = {10, 20, 100, 30, 40};
    double v = 0;
    CHECK(weightedBrightness(m, def, v));
    NEAR(v, (10 + 20 + 200 + 30 + 40) / 6.0, 1e-9);

    const int w0[5] = {0, 1, 2, 1, 1};
    CHECK(weightedBrightness(m, w0, v));
    NEAR(v, (20 + 200 + 30 + 40) / 5.0, 1e-9);

    const int c[5] = {0, 0, 5, 0, 0};
    CHECK(weightedBrightness(m, c, v)); NEAR(v, 100.0, 1e-9);

    const int w10[5] = {10, 10, 10, 10, 10};
    CHECK(weightedBrightness(m, w10, v)); NEAR(v, 40.0, 1e-9);

    const int bad[5] = {-5, 0, 99, 0, 0};
    CHECK(weightedBrightness(m, bad, v)); NEAR(v, 100.0, 1e-9);

    const int z[5] = {0, 0, 0, 0, 0};
    CHECK(!weightedBrightness(m, z, v));

    const int metroWithFlash[5] = {20, 22, 18, 240, 20};
    const int arcW[5] = {2, 2, 4, 1, 1};
    double rawMean = 0, robustMean = 0;
    CHECK(weightedBrightness(metroWithFlash, arcW, rawMean));
    CHECK(robustWeightedBrightness(metroWithFlash, arcW, robustMean, 55));
    CHECK(robustMean < rawMean - 15.0);
    NEAR(robustMean, (2*20 + 2*22 + 4*18 + 1*75 + 1*20) / 10.0, 1e-9);
}

TEST(normalize_and_calibration) {
    NEAR(normalizePercent(20, 20, 180), 0.0, 1e-9);
    NEAR(normalizePercent(180, 20, 180), 100.0, 1e-9);
    NEAR(normalizePercent(100, 20, 180), 50.0, 1e-9);
    NEAR(normalizePercent(0, 20, 180), 0.0, 1e-9);
    NEAR(normalizePercent(255, 20, 180), 100.0, 1e-9);
    NEAR(normalizePercent(50, 0, 255), 50.0 / 255.0 * 100.0, 1e-9);
    CHECK(normalizePercent(100, 180, 20) == 0.0);
    CHECK(normalizePercent(110, 100, 120) > normalizePercent(110, 0, 255));
}

TEST(profile_interpolation_gamma_contrast_vibrance_shadow) {
    Profile d{2.0, 1.1, 70, 0.12}, b{1.3, 1.1, 70, 0.0};
    auto p0 = interpolate(d, b, 0), p100 = interpolate(d, b, 100), p50 = interpolate(d, b, 50);
    NEAR(p0.gamma, 2.0, 1e-12);   NEAR(p0.contrast, 1.1, 1e-12);  NEAR(p0.vibrance, 70, 1e-12); NEAR(p0.shadowLift, 0.12, 1e-12);
    NEAR(p100.gamma, 1.3, 1e-12); NEAR(p100.contrast, 1.1, 1e-12); NEAR(p100.vibrance, 70, 1e-12); NEAR(p100.shadowLift, 0.0, 1e-12);
    NEAR(p50.gamma, 1.65, 1e-12); NEAR(p50.shadowLift, 0.06, 1e-12);
    NEAR(interpolate(d, b, -50).gamma, 2.0, 1e-12);
    NEAR(interpolate(d, b, 500).gamma, 1.3, 1e-12);
    double prev = 1e9;
    for (int i = 0; i <= 100; ++i) { double g = interpolate(d, b, i).gamma; CHECK(g <= prev + 1e-12); prev = g; }
}

TEST(dark_bright_profile_selection_end_to_end) {
    Settings s = directSettings();
    s.calDark = 20; s.calBright = 180;
    Engine e(s);
    int dark[5] = {20,20,20,20,20}, bright[5] = {180,180,180,180,180}, mid[5] = {100,100,100,100,100};
    auto rd = e.process(dark);   CHECK(rd.measured && rd.darkLeaning);  NEAR(rd.target.gamma, s.dark.gamma, 1e-12);
    auto rb = e.process(bright); CHECK(rb.measured && !rb.darkLeaning); NEAR(rb.target.gamma, s.bright.gamma, 1e-12);
    auto rm = e.process(mid);    NEAR(rm.percent, 50.0, 1e-9);
    NEAR(rm.target.gamma, (s.dark.gamma + s.bright.gamma) / 2, 1e-12);

    Settings s2 = s; s2.weights[Center] = 10; s2.weights[0] = s2.weights[1] = s2.weights[3] = s2.weights[4] = 0;
    Engine e2(s2);
    int m2[5] = {180, 180, 20, 180, 180};
    CHECK(e2.process(m2).darkLeaning);

    Settings s3 = s; for (int& w : s3.weights) w = 0;
    CHECK(!Engine(s3).process(mid).measured);
}

TEST(gpu_update_suppression) {
    Settings s = directSettings();
    Engine e(s);
    int m[5] = {100,100,100,100,100};
    auto r1 = e.process(m);
    CHECK(r1.applyNeeded);
    e.notifyApplied(r1.target);
    for (int i = 0; i < 50; ++i) { auto r = e.process(m); CHECK(!r.applyNeeded); }
    int tiny[5] = {101,101,101,101,101};
    CHECK(!e.process(tiny).applyNeeded);
    int big[5] = {30,30,30,30,30};
    auto rbg = e.process(big);
    CHECK(rbg.applyNeeded);
    CHECK(e.process(big).applyNeeded);
    e.notifyApplied(rbg.target);
    CHECK(!e.process(big).applyNeeded);
    bool applied = false;
    for (int v = 30; v <= 120 && !applied; ++v) { int d[5] = {v,v,v,v,v}; applied = e.process(d).applyNeeded; }
    CHECK(applied);
}

TEST(asymmetric_ema_smoothing_and_convergence) {
    Settings s;
    s.calDark = 20; s.calBright = 180;
    s.tauDarkSec = 1.0;
    s.tauBrightSec = 3.0;
    s.deadbandPercent = 0.0;
    s.outdoorFloorPercent = 100.0;
    s.maxGammaPerSec = 0.0;
    Engine e(s);

    int dark[5] = {20,20,20,20,20}, bright[5] = {180,180,180,180,180};
    e.process(dark, 0.25);

    const double gAfterBrightStep = e.process(bright, 0.5).target.gamma;
    const double brightProgress = (s.dark.gamma - gAfterBrightStep) / (s.dark.gamma - s.bright.gamma);

    e.reset();
    e.process(bright, 0.25);
    const double gAfterDarkStep = e.process(dark, 0.5).target.gamma;
    const double darkProgress = (gAfterDarkStep - s.bright.gamma) / (s.dark.gamma - s.bright.gamma);

    CHECK(darkProgress > brightProgress);
    CHECK(darkProgress > 0.30 && darkProgress < 0.50);
    CHECK(brightProgress > 0.10 && brightProgress < 0.25);

    for (int i = 0; i < 120; ++i) e.process(dark, 0.25);
    NEAR(e.process(dark, 0.25).target.gamma, s.dark.gamma, 1e-4);
}

TEST(outdoor_stability_and_deadband_prevent_pumping) {
    Settings s;
    Engine e(s);

    int outdoorSamples[][5] = {
        {140, 145, 138, 142, 140},
        {165, 162, 158, 160, 164},
        {135, 132, 136, 134, 133},
        {155, 150, 148, 152, 154},
    };
    double firstGamma = 0.0;
    for (int step = 0; step < 40; ++step) {
        auto r = e.process(outdoorSamples[step % 4], 0.25);
        CHECK(r.outdoorStable);
        if (step == 0) {
            firstGamma = r.target.gamma;
            e.notifyApplied(r.target);
        } else {
            NEAR(r.target.gamma, firstGamma, 1e-12);
            CHECK(!r.applyNeeded);
        }
    }
    NEAR(firstGamma, s.bright.gamma, 1e-12);

    e.reset();
    int indoorBase[5] = {60, 60, 60, 60, 60};
    auto rInit = e.process(indoorBase, 0.25);
    e.notifyApplied(rInit.target);
    int indoorWobble[5] = {63, 62, 63, 62, 63};
    for (int i = 0; i < 10; ++i) {
        auto r = e.process(indoorWobble, 0.25);
        NEAR(r.target.gamma, rInit.target.gamma, 1e-12);
        CHECK(!r.applyNeeded);
    }
}

TEST(slew_rate_limiter_caps_sudden_jumps) {
    Settings s;
    s.tauDarkSec = 0.0;
    s.tauBrightSec = 0.0;
    s.deadbandPercent = 0.0;
    s.outdoorFloorPercent = 100.0;
    s.maxGammaPerSec = 0.40;
    Engine e(s);

    int bright[5] = {165,165,165,165,165}, dark[5] = {25,25,25,25,25};
    auto r0 = e.process(bright, 0.25);
    NEAR(r0.target.gamma, 1.30, 1e-9);

    auto r1 = e.process(dark, 0.25);
    NEAR(r1.target.gamma, 1.40, 1e-9);
    auto r2 = e.process(dark, 0.25);
    NEAR(r2.target.gamma, 1.50, 1e-9);
}

TEST(ramp_neutral_reproduces_baseline_and_preserves_calibration) {
    uint16_t base[3][256], out[3][256];
    for (int i = 0; i < 256; ++i) { base[0][i] = i * 257; base[1][i] = std::min(65535, i * 257 + 300); base[2][i] = (i * 257) / 2 + 100; }
    buildRamp(Profile{1.0, 1.0, 50, 0.0}, base, out);
    for (int c = 0; c < 3; ++c) for (int i = 0; i < 256; ++i) CHECK(out[c][i] == base[c][i]);
}

TEST(ramp_gamma_contrast_and_shadow_lift_behaviour) {
    uint16_t base[3][256], out[3][256], oLift[3][256], o2[3][256];
    for (int i = 0; i < 256; ++i) base[0][i] = base[1][i] = base[2][i] = i * 257;

    buildRamp(Profile{2.0, 1.0, 50, 0.0}, base, out);
    CHECK(out[0][0] == 0 && out[0][255] == 65535);
    CHECK(out[0][128] > base[0][128]);
    for (int i = 1; i < 256; ++i) CHECK(out[0][i] >= out[0][i-1]);

    buildRamp(Profile{2.0, 1.1, 70, 0.0}, base, out);
    buildRamp(Profile{2.0, 1.1, 70, 0.15}, base, oLift);
    CHECK(oLift[0][0] == 0 && oLift[0][255] == 65535);
    CHECK(oLift[0][20] > out[0][20]);
    for (int i = 1; i < 256; ++i) CHECK(oLift[0][i] >= oLift[0][i-1]);

    buildRamp(Profile{1.0, 1.4, 50, 0.0}, base, o2);
    CHECK(o2[0][64] < base[0][64] && o2[0][192] > base[0][192]);
    for (int i = 1; i < 256; ++i) CHECK(o2[0][i] >= o2[0][i-1]);

    buildRamp(Profile{0.5, 0.5, 50, 0.0}, base, o2);
    for (int i = 1; i < 256; ++i) CHECK(o2[1][i] >= o2[1][i-1]);
}

TEST(pioneer_game_process_detection_and_session_gate) {
    CHECK(isTargetGameExecutable(L"PioneerGame.exe"));
    CHECK(isTargetGameExecutable(L"pioneergame.exe"));
    CHECK(isTargetGameExecutable(L"C:\\SteamLibrary\\steamapps\\common\\Arc Raiders\\PioneerGame.exe"));
    CHECK(!isTargetGameExecutable(L"PioneerGameHelper.exe"));
    CHECK(!isTargetGameExecutable(L"PioneerGame.exe.bak"));
    CHECK(!isTargetGameExecutable(L"ARC Raiders"));
    CHECK(!isTargetGameExecutable(L"explorer.exe"));
    CHECK(!isTargetGameExecutable(L""));

    GameSessionGate gate;
    gate.setArmed(true);
    CHECK(gate.update(false) == SessionAction::None);
    CHECK(!gate.isEngineActive());

    CHECK(gate.update(true) == SessionAction::ActivateEngine);
    CHECK(gate.isEngineActive());
    CHECK(gate.update(true) == SessionAction::None);

    CHECK(gate.update(false) == SessionAction::DeactivateRestore);
    CHECK(!gate.isEngineActive());

    CHECK(gate.update(true) == SessionAction::ActivateEngine);
    CHECK(gate.isEngineActive());

    gate.setArmed(false);
    CHECK(gate.update(true) == SessionAction::DeactivateRestore);
    CHECK(!gate.isEngineActive());
}

TEST(vibrance_driver_range_mapping) {
    DriverVibranceCaps nv{0, 100, 50, 50};
    CHECK(mapVibranceToDriver(50.0, nv) == 50);
    CHECK(mapVibranceToDriver(70.0, nv) == 70);
    CHECK(mapVibranceToDriver(100.0, nv) == 100);
    CHECK(mapVibranceToDriver(0.0, nv) == 0);

    DriverVibranceCaps nvCustom{0, 100, 50, 60};
    CHECK(mapVibranceToDriver(50.0, nvCustom) == 60);
    CHECK(mapVibranceToDriver(100.0, nvCustom) == 100);

    DriverVibranceCaps amd{-100, 100, 0, 0};
    CHECK(mapVibranceToDriver(50.0, amd) == 0);
    CHECK(mapVibranceToDriver(70.0, amd) == 40);
}

TEST(sanitize_clamps_everything) {
    Settings s;
    s.intervalMs = 5; for (int& w : s.weights) w = 99; s.dark.gamma = 99; s.dark.contrast = -3;
    s.dark.shadowLift = 2.0; s.bright.vibrance = 1e9; s.calDark = -4; s.calBright = 900;
    s.tauDarkSec = -1.0; s.deadbandPercent = 99.0; s.outdoorFloorPercent = 5.0; s.maxGammaPerSec = -2.0;
    CHECK(sanitize(s));
    CHECK(s.intervalMs == kMinIntervalMs);
    for (int w : s.weights) CHECK(w == 10);
    CHECK(s.dark.gamma == kGammaMax && s.dark.contrast == kContrastMin && s.dark.shadowLift == kShadowLiftMax);
    CHECK(s.bright.vibrance == kVibMax);
    CHECK(s.calDark == 0 && s.calBright == 255);
    CHECK(s.tauDarkSec == 0.0 && s.deadbandPercent == 30.0 && s.outdoorFloorPercent == 20.0 && s.maxGammaPerSec == 0.0);

    s = Settings{}; s.intervalMs = 20000; sanitize(s); CHECK(s.intervalMs == kMaxIntervalMs);
    s = Settings{}; s.calDark = 100; s.calBright = 105; sanitize(s);
    CHECK(s.calBright - s.calDark >= 10);
    s = Settings{}; s.dark.gamma = std::nan(""); sanitize(s); CHECK(std::isfinite(s.dark.gamma));
    s = Settings{}; CHECK(!sanitize(s));
}

TEST(sampling_interval_and_arc_raiders_defaults) {
    Settings s;
    CHECK(s.intervalMs == 250);
    CHECK(!s.startWithWindows);
    NEAR(s.dark.gamma, 2.00, 1e-9);
    NEAR(s.dark.contrast, 1.10, 1e-9);
    NEAR(s.dark.vibrance, 70.0, 1e-9);
    NEAR(s.bright.gamma, 1.30, 1e-9);
    NEAR(s.bright.contrast, 1.10, 1e-9);
    NEAR(s.bright.vibrance, 70.0, 1e-9);
}

static fs::path tmpdir(const char* name) {
    auto p = fs::temp_directory_path() / (std::string("restoraider_test_") + name);
    std::error_code ec; fs::remove_all(p, ec); fs::create_directories(p, ec);
    return p;
}

TEST(config_roundtrip_and_v1_migration) {
    auto dir = tmpdir("rt"); auto f = dir / "settings.ini";
    Settings s; s.enabled = true; s.intervalMs = 350; s.weights[Center] = 7; s.weights[TopLeft] = 0;
    s.dark = {2.15, 1.125, 70, 0.14}; s.bright = {1.25, 1.05, 65.5, 0.02}; s.calDark = 33; s.calBright = 222;
    s.tauDarkSec = 1.4; s.tauBrightSec = 2.8; s.deadbandPercent = 5.5; s.outdoorFloorPercent = 72.0;
    s.maxGammaPerSec = 0.4; s.startWithWindows = true; s.backgroundMode = false;
    CHECK(saveSettings(f, s));
    Settings l; CHECK(loadSettings(f, l) == LoadStatus::Ok);
    CHECK(l.enabled && l.intervalMs == 350 && l.weights[Center] == 7 && l.weights[TopLeft] == 0);
    NEAR(l.dark.gamma, 2.15, 1e-9); NEAR(l.dark.contrast, 1.125, 1e-9); NEAR(l.dark.shadowLift, 0.14, 1e-9);
    NEAR(l.bright.vibrance, 65.5, 1e-9); NEAR(l.bright.shadowLift, 0.02, 1e-9);
    NEAR(l.tauDarkSec, 1.4, 1e-9); NEAR(l.tauBrightSec, 2.8, 1e-9);
    NEAR(l.deadbandPercent, 5.5, 1e-9); NEAR(l.outdoorFloorPercent, 72.0, 1e-9); NEAR(l.maxGammaPerSec, 0.4, 1e-9);
    CHECK(l.calDark == 33 && l.calBright == 222 && l.startWithWindows && !l.backgroundMode);
    CHECK(!fs::exists(f.string() + ".tmp"));

    auto f1 = dir / "v1.ini";
    { std::ofstream o(f1); o << "version=1\nenabled=1\ninterval_ms=400\ndark_gamma=1.9\nbright_gamma=1.2\n"; }
    Settings l1; CHECK(loadSettings(f1, l1) == LoadStatus::Ok);
    CHECK(l1.enabled && l1.intervalMs == 400);
    NEAR(l1.dark.gamma, 1.9, 1e-9); NEAR(l1.bright.gamma, 1.2, 1e-9);
}

TEST(config_missing_gives_defaults) {
    auto dir = tmpdir("missing"); Settings l; l.intervalMs = 777;
    CHECK(loadSettings(dir / "nope.ini", l) == LoadStatus::Missing);
    CHECK(l.intervalMs == 250);
}

TEST(config_corrupt_recovery) {
    auto dir = tmpdir("corrupt"); auto f = dir / "settings.ini";
    { std::ofstream o(f, std::ios::binary); o << "\x01\x02garbage\0\xff not an ini"; o.write("\0\0", 2); }
    Settings l; CHECK(loadSettings(f, l) == LoadStatus::Corrupt);
    CHECK(l.intervalMs == 250 && l.weights[Center] == 4);
    CHECK(!fs::exists(f) && fs::exists(f.string() + ".corrupt"));
    { std::ofstream o(f); o << "interval_ms=500\n"; }
    CHECK(loadSettings(f, l) == LoadStatus::Corrupt);
    { std::ofstream o(f); o << std::string(70000, 'a'); }
    CHECK(loadSettings(f, l) == LoadStatus::Corrupt);
    { std::ofstream o(f); }
    CHECK(loadSettings(f, l) == LoadStatus::Corrupt);
}

TEST(config_partial_bad_values_repaired) {
    auto dir = tmpdir("repair"); auto f = dir / "settings.ini";
    { std::ofstream o(f); o << "version=2\ninterval_ms=abc\nweight_center=99\ndark_gamma=nan\nunknown_key=5\ncal_dark=50\ncal_bright=60\n"; }
    Settings l; CHECK(loadSettings(f, l) == LoadStatus::Repaired);
    CHECK(l.intervalMs == 250 && l.weights[Center] == 10);
    CHECK(std::isfinite(l.dark.gamma));
    CHECK(l.calBright - l.calDark >= 10);
    CHECK(fs::exists(f));
}

TEST(config_newer_version_is_not_overwritten) {
    auto dir = tmpdir("newer"); auto f = dir / "settings.ini";
    { std::ofstream o(f); o << "version=99\ninterval_ms=500\n"; }
    Settings l; CHECK(loadSettings(f, l) == LoadStatus::NewerVersion);
    CHECK(l.intervalMs == 250 && fs::exists(f.string() + ".newer"));
}

TEST(locale_independent_serialization) {
    Settings s; s.dark.gamma = 1.75;
    const std::string t = serialize(s);
    CHECK(t.find("dark_gamma=1.75") != std::string::npos);
    CHECK(t.find(',') == std::string::npos);
}

TEST(tray_menu_and_tooltip_reflect_arc_raiders_state) {
    auto a = trayMenuModel(false, true, false);
    CHECK(a.enableClickable && !a.disableClickable && !a.startWithWindowsChecked);
    auto b = trayMenuModel(true, true, true);
    CHECK(!b.enableClickable && b.disableClickable && b.startWithWindowsChecked);
    auto c = trayMenuModel(false, false, false);
    CHECK(!c.enableClickable && !c.disableClickable);

    CHECK(trayTooltip(true, true, true).find(L"Active") != std::wstring::npos);
    CHECK(trayTooltip(true, true, false).find(L"PioneerGame.exe") != std::wstring::npos);
    CHECK(trayTooltip(false, true, false).find(L"OFF") != std::wstring::npos);
    CHECK(trayTooltip(true, false, false).find(L"unavailable") != std::wstring::npos);
    for (int i = 0; i < 8; ++i) CHECK(trayTooltip(i & 1, i & 2, i & 4).size() < 128);
}

TEST(autostart_command_line_and_arg_parsing) {
    const std::wstring c = autostartCommandLine(L"C:\\Program Files\\Resto Raider\\RestoRaider.exe");
    CHECK(c == L"\"C:\\Program Files\\Resto Raider\\RestoRaider.exe\" --minimized");
    CHECK(hasArg(L"--minimized", L"--minimized"));
    CHECK(hasArg(L"  --MINIMIZED  ", L"--minimized"));
    CHECK(!hasArg(L"--minimizedX", L"--minimized"));
    CHECK(closeHidesToTray(true));
    CHECK(!closeHidesToTray(false));
}

int main() {
    for (auto& t : tests()) {
        const int before = g_fail;
        t.f();
        std::printf("[%s] %s\n", g_fail == before ? " OK " : "FAIL", t.n);
    }
    std::printf("\n%d tests, %d checks, %d failed\n", (int)tests().size(), g_run, g_fail);
    return g_fail ? 1 : 0;
}
