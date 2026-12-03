// Resto Raider core tests. Plain asserts, no framework, runs on any OS.
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../core/rr_engine.h"
#include "../core/rr_tray.h"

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
        // corner/center ordering
        CHECK(reg[TopLeft].x < reg[Center].x && reg[Center].x < reg[TopRight].x);
        CHECK(reg[TopLeft].y < reg[Center].y && reg[Center].y < reg[BottomLeft].y);
        CHECK(reg[TopLeft].x == reg[BottomLeft].x && reg[TopRight].x == reg[BottomRight].x);
        // center is centered (+-1 px)
        CHECK(std::abs(reg[Center].x + 16 - r[0] / 2) <= 1);
        CHECK(std::abs(reg[Center].y + 16 - r[1] / 2) <= 1);
    }
}

TEST(median_basic_and_outlier_robustness) {
    uint32_t h[256] = {};
    h[10] = 3; h[20] = 1; h[30] = 3;           // sorted: 10 10 10 20 30 30 30 -> median 20
    CHECK(medianFromHistogram(h, 7) == 20);
    uint32_t h2[256] = {};
    h2[100] = 1000; h2[255] = 24;              // 24 white outliers do not move the median
    CHECK(medianFromHistogram(h2, 1024) == 100);
    uint32_t h3[256] = {};
    h3[5] = 2; h3[9] = 2;                      // even n: lower middle
    CHECK(medianFromHistogram(h3, 4) == 5);
    uint32_t h4[256] = {};
    CHECK(medianFromHistogram(h4, 0) == 0);
}

TEST(median_is_not_the_mean) {
    // 1024 pixels: 600 black, 424 white. Mean ~ 105, median 0.
    std::vector<uint8_t> b(1024 * 4, 0);
    for (int i = 600; i < 1024; ++i) { b[i*4] = b[i*4+1] = b[i*4+2] = 255; }
    CHECK(regionMedianBGRA(b.data(), 32 * 4, 32, 32) == 0);
}

TEST(region_median_uniform_and_channel_order) {
    std::vector<uint8_t> b;
    fillBGRA(b, 1024, 77);
    CHECK(regionMedianBGRA(b.data(), 128, 32, 32) == 77);
    // pure red (BGRA order B=0,G=0,R=255) -> luma ~ 0.299*255
    for (int i = 0; i < 1024; ++i) { b[i*4] = 0; b[i*4+1] = 0; b[i*4+2] = 255; }
    CHECK(regionMedianBGRA(b.data(), 128, 32, 32) == luma(255, 0, 0));
    CHECK(luma(255, 0, 0) == 76 && luma(0, 255, 0) == 150 && luma(0, 0, 255) == 29);
    CHECK(luma(255,255,255) == 255 && luma(0,0,0) == 0);
}

TEST(region_median_respects_stride) {
    // 40-px-wide rows; the sampled 32 columns are 77, padding is 255 and must be ignored.
    const int stride = 40 * 4;
    std::vector<uint8_t> b(static_cast<size_t>(stride) * 32, 255);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) { uint8_t* p = &b[y*stride + x*4]; p[0]=p[1]=p[2]=77; p[3]=255; }
    CHECK(regionMedianBGRA(b.data(), stride, 32, 32) == 77);
}

TEST(weighted_brightness_defaults_and_weights_0_to_10) {
    const int def[5] = {1, 1, 2, 1, 1};
    const int m[5] = {10, 20, 100, 30, 40};
    double v = 0;
    CHECK(weightedBrightness(m, def, v));
    NEAR(v, (10 + 20 + 200 + 30 + 40) / 6.0, 1e-9);
    // Zero weight ignores a zone completely
    const int w0[5] = {0, 1, 2, 1, 1};
    CHECK(weightedBrightness(m, w0, v));
    NEAR(v, (20 + 200 + 30 + 40) / 5.0, 1e-9);
    // Center-only
    const int c[5] = {0, 0, 5, 0, 0};
    CHECK(weightedBrightness(m, c, v)); NEAR(v, 100.0, 1e-9);
    // Max weights 10 behave like equal weights
    const int w10[5] = {10, 10, 10, 10, 10};
    CHECK(weightedBrightness(m, w10, v)); NEAR(v, 40.0, 1e-9);
    // Out-of-range weights are clamped to 0..10
    const int bad[5] = {-5, 0, 99, 0, 0};
    CHECK(weightedBrightness(m, bad, v)); NEAR(v, 100.0, 1e-9);
    // All zero -> not measurable
    const int z[5] = {0, 0, 0, 0, 0};
    CHECK(!weightedBrightness(m, z, v));
    // every integer weight 0..10 for center, others 1
    for (int w = 0; w <= 10; ++w) {
        const int ww[5] = {1, 1, w, 1, 1};
        CHECK(weightedBrightness(m, ww, v));
        NEAR(v, (10 + 20 + 100.0 * w + 30 + 40) / (4 + w), 1e-9);
    }
}

TEST(normalize_and_calibration) {
    NEAR(normalizePercent(20, 20, 180), 0.0, 1e-9);
    NEAR(normalizePercent(180, 20, 180), 100.0, 1e-9);
    NEAR(normalizePercent(100, 20, 180), 50.0, 1e-9);
    NEAR(normalizePercent(0, 20, 180), 0.0, 1e-9);      // below dark clamps
    NEAR(normalizePercent(255, 20, 180), 100.0, 1e-9);  // above bright clamps
    NEAR(normalizePercent(50, 0, 255), 50.0 / 255.0 * 100.0, 1e-9);
    CHECK(normalizePercent(100, 180, 20) == 0.0);       // inverted calibration is safe
    // narrower calibration range = more sensitive (docs' pulsing FAQ)
    CHECK(normalizePercent(110, 100, 120) > normalizePercent(110, 0, 255));
}

TEST(profile_interpolation_gamma_contrast_vibrance) {
    Profile d{2.0, 1.2, 80}, b{1.0, 1.0, 40};
    auto p0 = interpolate(d, b, 0), p100 = interpolate(d, b, 100), p50 = interpolate(d, b, 50),
         p25 = interpolate(d, b, 25);
    NEAR(p0.gamma, 2.0, 1e-12);  NEAR(p0.contrast, 1.2, 1e-12);  NEAR(p0.vibrance, 80, 1e-12);
    NEAR(p100.gamma, 1.0, 1e-12); NEAR(p100.contrast, 1.0, 1e-12); NEAR(p100.vibrance, 40, 1e-12);
    NEAR(p50.gamma, 1.5, 1e-12);  NEAR(p50.contrast, 1.1, 1e-12);  NEAR(p50.vibrance, 60, 1e-12);
    NEAR(p25.gamma, 1.75, 1e-12); NEAR(p25.contrast, 1.15, 1e-12); NEAR(p25.vibrance, 70, 1e-12);
    NEAR(interpolate(d, b, -50).gamma, 2.0, 1e-12);     // clamps
    NEAR(interpolate(d, b, 500).gamma, 1.0, 1e-12);
    // monotone between endpoints
    double prev = 1e9;
    for (int i = 0; i <= 100; ++i) { double g = interpolate(d, b, i).gamma; CHECK(g <= prev + 1e-12); prev = g; }
}

TEST(dark_bright_profile_selection_end_to_end) {
    Settings s; s.calDark = 20; s.calBright = 180;
    Engine e(s);
    int dark[5] = {20,20,20,20,20}, bright[5] = {180,180,180,180,180}, mid[5] = {100,100,100,100,100};
    auto rd = e.process(dark);   CHECK(rd.measured && rd.darkLeaning);  NEAR(rd.target.gamma, s.dark.gamma, 1e-12);
    auto rb = e.process(bright); CHECK(rb.measured && !rb.darkLeaning); NEAR(rb.target.gamma, s.bright.gamma, 1e-12);
    auto rm = e.process(mid);    NEAR(rm.percent, 50.0, 1e-9);
    NEAR(rm.target.gamma, (s.dark.gamma + s.bright.gamma) / 2, 1e-12);
    // weights actually steer the result
    Settings s2 = s; s2.weights[Center] = 10; s2.weights[0] = s2.weights[1] = s2.weights[3] = s2.weights[4] = 0;
    Engine e2(s2);
    int m2[5] = {180, 180, 20, 180, 180};
    CHECK(e2.process(m2).darkLeaning);  // only center counts -> dark
    Settings s3 = s; for (int& w : s3.weights) w = 0;
    CHECK(!Engine(s3).process(mid).measured);
}

TEST(gpu_update_suppression) {
    Settings s; Engine e(s);
    int m[5] = {100,100,100,100,100};
    auto r1 = e.process(m);
    CHECK(r1.applyNeeded);                 // first value always applied
    e.notifyApplied(r1.target);
    for (int i = 0; i < 50; ++i) { auto r = e.process(m); CHECK(!r.applyNeeded); }  // unchanged -> no GPU call
    // tiny change below thresholds -> still suppressed
    int tiny[5] = {101,101,101,101,101};
    auto rt = e.process(tiny);
    CHECK(!rt.applyNeeded);
    // large change -> apply
    int big[5] = {30,30,30,30,30};
    auto rbg = e.process(big);
    CHECK(rbg.applyNeeded);
    // not notified (backend failed) -> keeps asking, i.e. retry
    CHECK(e.process(big).applyNeeded);
    e.notifyApplied(rbg.target);
    CHECK(!e.process(big).applyNeeded);
    // slow drift accumulates against the last APPLIED value, so it eventually applies
    bool applied = false;
    for (int v = 30; v <= 120 && !applied; ++v) { int d[5] = {v,v,v,v,v}; applied = e.process(d).applyNeeded; }
    CHECK(applied);
}

TEST(smoothing_eases_but_converges) {
    Settings s; s.smoothing = 0.5; Engine e(s);
    int dark[5] = {20,20,20,20,20}, bright[5] = {180,180,180,180,180};
    e.process(dark);
    double target = s.bright.gamma, g = e.process(bright).target.gamma;
    CHECK(g > target && g < s.dark.gamma);          // moved partway only
    for (int i = 0; i < 60; ++i) g = e.process(bright).target.gamma;
    NEAR(g, target, 1e-6);
}

TEST(ramp_neutral_reproduces_baseline_and_preserves_calibration) {
    uint16_t base[3][256], out[3][256];
    for (int i = 0; i < 256; ++i) { base[0][i] = i * 257; base[1][i] = std::min(65535, i * 257 + 300); base[2][i] = (i * 257) / 2 + 100; }
    buildRamp(Profile{1.0, 1.0, 50}, base, out);
    for (int c = 0; c < 3; ++c) for (int i = 0; i < 256; ++i) CHECK(out[c][i] == base[c][i]);
}

TEST(ramp_gamma_contrast_behaviour) {
    uint16_t base[3][256], out[3][256], o2[3][256];
    for (int i = 0; i < 256; ++i) base[0][i] = base[1][i] = base[2][i] = i * 257;
    buildRamp(Profile{2.0, 1.0, 50}, base, out);    // gamma > 1 brightens midtones
    CHECK(out[0][0] == 0 && out[0][255] == 65535);
    CHECK(out[0][128] > base[0][128]);
    for (int i = 1; i < 256; ++i) CHECK(out[0][i] >= out[0][i-1]);   // monotonic (Windows requires it)
    buildRamp(Profile{1.0, 1.4, 50}, base, o2);     // contrast > 1 steepens around mid
    CHECK(o2[0][64] < base[0][64] && o2[0][192] > base[0][192]);
    for (int i = 1; i < 256; ++i) CHECK(o2[0][i] >= o2[0][i-1]);
    buildRamp(Profile{0.5, 0.5, 50}, base, o2);     // extremes remain in range & monotonic
    for (int i = 1; i < 256; ++i) CHECK(o2[1][i] >= o2[1][i-1]);
}

TEST(sanitize_clamps_everything) {
    Settings s;
    s.intervalMs = 5; for (int& w : s.weights) w = 99; s.dark.gamma = 99; s.dark.contrast = -3;
    s.bright.vibrance = 1e9; s.calDark = -4; s.calBright = 900; s.smoothing = 0;
    CHECK(sanitize(s));
    CHECK(s.intervalMs == kMinIntervalMs);
    for (int w : s.weights) CHECK(w == 10);
    CHECK(s.dark.gamma == kGammaMax && s.dark.contrast == kContrastMin && s.bright.vibrance == kVibMax);
    CHECK(s.calDark == 0 && s.calBright == 255);
    CHECK(s.smoothing == 0.05);
    s = Settings{}; s.intervalMs = 20000; sanitize(s); CHECK(s.intervalMs == kMaxIntervalMs);
    s = Settings{}; s.calDark = 100; s.calBright = 105; sanitize(s);   // range too small -> defaults
    CHECK(s.calBright - s.calDark >= 10);
    s = Settings{}; s.dark.gamma = std::nan(""); sanitize(s); CHECK(std::isfinite(s.dark.gamma));
    s = Settings{}; CHECK(!sanitize(s));    // defaults are already valid
}

TEST(sampling_interval_bounds) {
    Settings s; s.intervalMs = 200; sanitize(s); CHECK(s.intervalMs == 200);
    s.intervalMs = 199; sanitize(s); CHECK(s.intervalMs == 200);
    s.intervalMs = 1000; sanitize(s); CHECK(s.intervalMs == 1000);
    CHECK(Settings{}.intervalMs == 1000);
    CHECK(!Settings{}.startWithWindows);     // documented: off by default
}

static fs::path tmpdir(const char* name) {
    auto p = fs::temp_directory_path() / (std::string("restoraider_test_") + name);
    std::error_code ec; fs::remove_all(p, ec); fs::create_directories(p, ec);
    return p;
}

TEST(config_roundtrip) {
    auto dir = tmpdir("rt"); auto f = dir / "settings.ini";
    Settings s; s.enabled = true; s.intervalMs = 350; s.weights[Center] = 7; s.weights[TopLeft] = 0;
    s.dark = {2.25, 1.125, 70}; s.bright = {1.05, 0.95, 45.5}; s.calDark = 33; s.calBright = 222;
    s.smoothing = 0.25; s.startWithWindows = true; s.backgroundMode = false;
    CHECK(saveSettings(f, s));
    Settings l; CHECK(loadSettings(f, l) == LoadStatus::Ok);
    CHECK(l.enabled && l.intervalMs == 350 && l.weights[Center] == 7 && l.weights[TopLeft] == 0);
    NEAR(l.dark.gamma, 2.25, 1e-9); NEAR(l.dark.contrast, 1.125, 1e-9); NEAR(l.bright.vibrance, 45.5, 1e-9);
    CHECK(l.calDark == 33 && l.calBright == 222 && l.startWithWindows && !l.backgroundMode);
    NEAR(l.smoothing, 0.25, 1e-9);
    CHECK(!fs::exists(f.string() + ".tmp"));
}

TEST(config_missing_gives_defaults) {
    auto dir = tmpdir("missing"); Settings l; l.intervalMs = 777;
    CHECK(loadSettings(dir / "nope.ini", l) == LoadStatus::Missing);
    CHECK(l.intervalMs == 1000);
}

TEST(config_corrupt_recovery) {
    auto dir = tmpdir("corrupt"); auto f = dir / "settings.ini";
    { std::ofstream o(f, std::ios::binary); o << "\x01\x02garbage\0\xff not an ini"; o.write("\0\0", 2); }
    Settings l; CHECK(loadSettings(f, l) == LoadStatus::Corrupt);
    CHECK(l.intervalMs == 1000 && l.weights[Center] == 2);
    CHECK(!fs::exists(f) && fs::exists(f.string() + ".corrupt"));   // moved aside, not destroyed
    { std::ofstream o(f); o << "interval_ms=500\n"; }               // no version line
    CHECK(loadSettings(f, l) == LoadStatus::Corrupt);
    { std::ofstream o(f); o << std::string(70000, 'a'); }           // oversized
    CHECK(loadSettings(f, l) == LoadStatus::Corrupt);
    { std::ofstream o(f); }                                         // empty file
    CHECK(loadSettings(f, l) == LoadStatus::Corrupt);
}

TEST(config_partial_bad_values_repaired) {
    auto dir = tmpdir("repair"); auto f = dir / "settings.ini";
    { std::ofstream o(f); o << "version=1\ninterval_ms=abc\nweight_center=99\ndark_gamma=nan\nunknown_key=5\ncal_dark=50\ncal_bright=60\n"; }
    Settings l; CHECK(loadSettings(f, l) == LoadStatus::Repaired);
    CHECK(l.intervalMs == 1000 && l.weights[Center] == 10);
    CHECK(std::isfinite(l.dark.gamma));
    CHECK(l.calBright - l.calDark >= 10);
    CHECK(fs::exists(f));   // repaired files stay in place
}

TEST(config_newer_version_is_not_overwritten) {
    auto dir = tmpdir("newer"); auto f = dir / "settings.ini";
    { std::ofstream o(f); o << "version=99\ninterval_ms=500\n"; }
    Settings l; CHECK(loadSettings(f, l) == LoadStatus::NewerVersion);
    CHECK(l.intervalMs == 1000 && fs::exists(f.string() + ".newer"));
}

TEST(config_import_export_via_copy_of_same_format) {
    auto dir = tmpdir("export"); Settings s; s.intervalMs = 640; s.weights[BottomRight] = 9;
    CHECK(saveSettings(dir / "export.ini", s));
    Settings l; CHECK(loadSettings(dir / "export.ini", l) == LoadStatus::Ok);
    CHECK(l.intervalMs == 640 && l.weights[BottomRight] == 9);
}

TEST(locale_independent_serialization) {
    Settings s; s.dark.gamma = 1.75;
    const std::string t = serialize(s);
    CHECK(t.find("dark_gamma=1.75") != std::string::npos);
    CHECK(t.find(',') == std::string::npos);
}

TEST(tray_menu_reflects_actual_state) {
    auto a = trayMenuModel(false, true, false);     // off, backend ok, no autostart
    CHECK(a.enableClickable && !a.disableClickable && !a.startWithWindowsChecked);
    auto b = trayMenuModel(true, true, true);       // on
    CHECK(!b.enableClickable && b.disableClickable && b.startWithWindowsChecked);
    auto c = trayMenuModel(false, false, false);    // backend missing: cannot be enabled
    CHECK(!c.enableClickable && !c.disableClickable);
    // exactly one of enable/disable is ever clickable when the backend works
    for (int on = 0; on < 2; ++on) { auto m = trayMenuModel(on, true, false); CHECK(m.enableClickable != m.disableClickable); }
}

TEST(tray_tooltip_text_and_length) {
    CHECK(trayTooltip(true, true).find(L"ON") != std::wstring::npos);
    CHECK(trayTooltip(false, true).find(L"OFF") != std::wstring::npos);
    CHECK(trayTooltip(true, false).find(L"unavailable") != std::wstring::npos);
    for (int i = 0; i < 4; ++i) CHECK(trayTooltip(i & 1, i & 2).size() < 128);
}

TEST(autostart_command_line_quoted_and_minimized) {
    const std::wstring c = autostartCommandLine(L"C:\\Program Files\\Resto Raider\\RestoRaider.exe");
    CHECK(c == L"\"C:\\Program Files\\Resto Raider\\RestoRaider.exe\" --minimized");
    CHECK(c.front() == L'"');   // path with spaces must be quoted
}

TEST(command_line_arg_parsing) {
    CHECK(hasArg(L"--minimized", L"--minimized"));
    CHECK(hasArg(L"  --MINIMIZED  ", L"--minimized"));
    CHECK(hasArg(L"--foo --minimized", L"--minimized"));
    CHECK(!hasArg(L"--minimizedX", L"--minimized"));
    CHECK(!hasArg(L"", L"--minimized"));
    CHECK(!hasArg(L"\"--minimized now\"", L"--minimized"));
    auto t = splitArgs(L"a \"b c\" d");
    CHECK(t.size() == 3 && t[1] == L"b c");
    // round trip: what we write to the registry is parsed correctly by the next launch
    const std::wstring reg = autostartCommandLine(L"C:\\x y\\RestoRaider.exe");
    auto parts = splitArgs(reg);
    CHECK(parts.size() == 2 && parts[0] == L"C:\\x y\\RestoRaider.exe" && hasArg(parts[1], L"--minimized"));
}

TEST(close_hides_to_tray_only_when_icon_exists) {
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
