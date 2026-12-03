// Resto Raider - Windows front end (Win32, no external dependencies).
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../core/rr_engine.h"
#include "../core/rr_process.h"
#include "../core/rr_tray.h"
#include "vibrance.h"
#include "resource.h"

namespace fs = std::filesystem;

static const wchar_t kAppName[] = L"Resto Raider";
static const wchar_t kClass[] = L"RestoRaiderMain";
static const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
enum : UINT { WM_TRAY = WM_APP + 1 };
enum : UINT_PTR { TIMER_TICK = 1, TIMER_CAL = 2, TIMER_TRAY_RETRY = 3, TIMER_PROC = 4 };
enum {
    IDC_ENABLE = 100, IDC_PROC_STATUS, IDC_BRIGHT, IDC_PROFILE, IDC_LIVE, IDC_MSG,
    IDC_W0 = 110,
    IDC_WV0 = 120,
    IDC_INTERVAL = 130,
    IDC_D_G = 140, IDC_D_C, IDC_D_V, IDC_D_S,
    IDC_B_G = 144, IDC_B_C, IDC_B_V, IDC_B_S,
    IDC_CAL_D = 150, IDC_CAL_B, IDC_CAP_D, IDC_CAP_B,
    IDC_TAU_D = 155, IDC_TAU_B, IDC_DEADBAND, IDC_OUTDOOR_FLOOR, IDC_MAX_SLEW,
    IDC_AUTOSTART = 160, IDC_BG_NOTE,
    IDC_APPLY = 170, IDC_DEFAULTS, IDC_EXIT, IDC_VIB_STATUS,
    IDM_OPEN = 200, IDM_ENABLE, IDM_DISABLE, IDM_SETTINGS, IDM_AUTOSTART, IDM_EXIT,
};

struct App;
static App* g_app = nullptr;

// Lightweight, read-only check for ARC Raiders (`PioneerGame.exe`).
class ProcessMonitor {
public:
    static bool isPioneerGameRunning() {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return false;
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        bool found = false;
        if (Process32FirstW(snap, &pe)) {
            do {
                if (rr::isTargetGameExecutable(pe.szExeFile)) {
                    found = true;
                    break;
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        return found;
    }
};

class Capture {
public:
    ~Capture() { shutdown(); }
    bool init() {
        screen_ = GetDC(nullptr);
        if (!screen_) return false;
        mem_ = CreateCompatibleDC(screen_);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = rr::kRegionSize;
        bi.bmiHeader.biHeight = -rr::kRegionSize;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        bmp_ = CreateDIBSection(screen_, &bi, DIB_RGB_COLORS, &bits_, nullptr, 0);
        if (!mem_ || !bmp_ || !bits_) { shutdown(); return false; }
        old_ = SelectObject(mem_, bmp_);
        return true;
    }
    void shutdown() {
        if (mem_ && old_) SelectObject(mem_, old_);
        if (bmp_) DeleteObject(bmp_);
        if (mem_) DeleteDC(mem_);
        if (screen_) ReleaseDC(nullptr, screen_);
        screen_ = nullptr; mem_ = nullptr; bmp_ = nullptr; old_ = nullptr; bits_ = nullptr;
    }
    bool sample(const rr::SamplingGeometry& geom, int medians[rr::kRegionCount]) {
        if (!screen_) return false;
        const int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        const auto regs = rr::computeRegions(sw, sh, geom);
        for (int i = 0; i < rr::kRegionCount; ++i) {
            if (!BitBlt(mem_, 0, 0, rr::kRegionSize, rr::kRegionSize, screen_, regs[i].x, regs[i].y, SRCCOPY))
                return false;
            GdiFlush();
            medians[i] = rr::regionMedianBGRA(static_cast<const uint8_t*>(bits_), rr::kRegionSize * 4,
                                              rr::kRegionSize, rr::kRegionSize);
        }
        return true;
    }
private:
    HDC screen_ = nullptr, mem_ = nullptr;
    HBITMAP bmp_ = nullptr;
    HGDIOBJ old_ = nullptr;
    void* bits_ = nullptr;
};

class Display {
public:
    bool init(const fs::path& dir) {
        baselinePath_ = dir / L"baseline_ramp.bin";
        lockPath_ = dir / L"running.lock";
        std::error_code ec;
        fs::create_directories(dir, ec);
        HDC dc = GetDC(nullptr);
        if (!dc) return false;
        bool ok = false;
        if (fs::exists(lockPath_, ec) && loadBaseline()) {
            ok = SetDeviceGammaRamp(dc, base_) != FALSE;
            recovered_ = true;
        } else {
            ok = GetDeviceGammaRamp(dc, base_) != FALSE;
            if (ok) saveBaseline();
        }
        ReleaseDC(nullptr, dc);
        have_ = ok;
        if (ok) { std::ofstream l(lockPath_); l << "1"; }
        return ok;
    }
    bool available() const { return have_; }
    bool recoveredFromCrash() const { return recovered_; }
    bool apply(const rr::Profile& p) {
        if (!have_) return false;
        uint16_t out[3][256];
        rr::buildRamp(p, base_, out);
        HDC dc = GetDC(nullptr);
        if (!dc) return false;
        const BOOL ok = SetDeviceGammaRamp(dc, out);
        ReleaseDC(nullptr, dc);
        modified_ = modified_ || (ok != FALSE);
        return ok != FALSE;
    }
    void restore() {
        if (!have_ || !modified_) return;
        HDC dc = GetDC(nullptr);
        if (dc) { SetDeviceGammaRamp(dc, base_); ReleaseDC(nullptr, dc); }
        modified_ = false;
    }
    void shutdownClean() {
        restore();
        std::error_code ec;
        fs::remove(lockPath_, ec);
    }
    void emergencyRestore() {
        if (!have_) return;
        HDC dc = GetDC(nullptr);
        if (dc) { SetDeviceGammaRamp(dc, base_); ReleaseDC(nullptr, dc); }
    }
private:
    void saveBaseline() {
        std::ofstream f(baselinePath_, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(base_), sizeof(base_));
    }
    bool loadBaseline() {
        std::ifstream f(baselinePath_, std::ios::binary);
        if (!f) return false;
        f.read(reinterpret_cast<char*>(base_), sizeof(base_));
        return f.gcount() == static_cast<std::streamsize>(sizeof(base_));
    }
    uint16_t base_[3][256] = {};
    fs::path baselinePath_, lockPath_;
    bool have_ = false, modified_ = false, recovered_ = false;
};

struct App {
    HINSTANCE inst = nullptr;
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    UINT taskbarCreated = 0, showMsg = 0;
    bool backendOk = false;
    int trayRetries = 0;
    fs::path dir, cfg;
    rr::Settings s;
    rr::Engine engine;
    rr::GameSessionGate gate;
    Capture cap;
    Display disp;
    rr_win::VibranceController vib;
    LARGE_INTEGER qpcFreq = {};
    LARGE_INTEGER lastTickQpc = {};
    bool hasLastTickQpc = false;
    int failStreak = 0;
    int calCountdown = 0, calTarget = 0;
    bool quitting = false, trayAdded = false;
    std::wstring lastProcStatus, lastBright, lastProfile, lastLive;
};

static void updateTray(App* a);
static void showWindow(App* a);

static std::wstring W(const wchar_t* fmt, ...) {
    wchar_t buf[320];
    va_list ap; va_start(ap, fmt);
    _vsnwprintf_s(buf, sizeof(buf) / sizeof(buf[0]), _TRUNCATE, fmt, ap);
    va_end(ap);
    return buf;
}
static void setText(HWND h, int id, const std::wstring& t) { SetDlgItemTextW(h, id, t.c_str()); }
static void setTextIfChanged(HWND h, int id, const std::wstring& t, std::wstring& cache) {
    if (t != cache) { cache = t; setText(h, id, t); }
}
static double getNum(HWND h, int id, double dflt) {
    wchar_t b[64] = {};
    GetDlgItemTextW(h, id, b, 63);
    for (wchar_t* p = b; *p; ++p) if (*p == L',') *p = L'.';
    wchar_t* end = nullptr;
    const double v = wcstod(b, &end);
    return (end == b) ? dflt : v;
}

static fs::path configDir() {
    wchar_t* a = nullptr; size_t n = 0;
    fs::path base = (_wdupenv_s(&a, &n, L"APPDATA") == 0 && a) ? fs::path(a) : fs::temp_directory_path();
    free(a);
    return base / L"RestoRaider";
}

static bool autostartRegistered() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
    const bool present = RegQueryValueExW(k, L"RestoRaider", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(k);
    return present;
}

static bool setAutostart(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    LONG r;
    if (on) {
        wchar_t exe[MAX_PATH] = {};
        const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) { RegCloseKey(k); return false; }
        const std::wstring v = rr::autostartCommandLine(exe);
        r = RegSetValueExW(k, L"RestoRaider", 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()),
                           static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(k, L"RestoRaider");
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static HWND mk(App* a, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id,
               DWORD ex = 0) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, a->hwnd,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), a->inst, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(a->font), TRUE);
    return c;
}

static void settingsToUi(App* a) {
    HWND h = a->hwnd;
    CheckDlgButton(h, IDC_ENABLE, a->s.enabled ? BST_CHECKED : BST_UNCHECKED);
    for (int i = 0; i < 5; ++i) {
        SendDlgItemMessageW(h, IDC_W0 + i, TBM_SETPOS, TRUE, a->s.weights[i]);
        setText(h, IDC_WV0 + i, W(L"%d", a->s.weights[i]));
    }
    setText(h, IDC_INTERVAL, W(L"%d", a->s.intervalMs));
    setText(h, IDC_D_G, W(L"%.2f", a->s.dark.gamma));
    setText(h, IDC_D_C, W(L"%.2f", a->s.dark.contrast));
    setText(h, IDC_D_V, W(L"%.0f", a->s.dark.vibrance));
    setText(h, IDC_D_S, W(L"%.2f", a->s.dark.shadowLift));

    setText(h, IDC_B_G, W(L"%.2f", a->s.bright.gamma));
    setText(h, IDC_B_C, W(L"%.2f", a->s.bright.contrast));
    setText(h, IDC_B_V, W(L"%.0f", a->s.bright.vibrance));
    setText(h, IDC_B_S, W(L"%.2f", a->s.bright.shadowLift));

    setText(h, IDC_TAU_D, W(L"%.2f", a->s.tauDarkSec));
    setText(h, IDC_TAU_B, W(L"%.2f", a->s.tauBrightSec));
    setText(h, IDC_DEADBAND, W(L"%.1f", a->s.deadbandPercent));
    setText(h, IDC_OUTDOOR_FLOOR, W(L"%.0f", a->s.outdoorFloorPercent));
    setText(h, IDC_MAX_SLEW, W(L"%.2f", a->s.maxGammaPerSec));

    setText(h, IDC_CAL_D, W(L"%d", a->s.calDark));
    setText(h, IDC_CAL_B, W(L"%d", a->s.calBright));
    CheckDlgButton(h, IDC_AUTOSTART, a->s.startWithWindows ? BST_CHECKED : BST_UNCHECKED);
}

static void save(App* a) { rr::saveSettings(a->cfg, a->s); }

static void updateIdleLabels(App* a) {
    if (!a->s.enabled) {
        setTextIfChanged(a->hwnd, IDC_PROC_STATUS, L"ARC Raiders: monitoring off (Auto-Brightness OFF)", a->lastProcStatus);
        setTextIfChanged(a->hwnd, IDC_BRIGHT, L"Measured brightness: off", a->lastBright);
        setTextIfChanged(a->hwnd, IDC_PROFILE, L"Active profile: -", a->lastProfile);
        setTextIfChanged(a->hwnd, IDC_LIVE, L"Live values: base (auto-brightness off)", a->lastLive);
    } else if (!a->gate.isEngineActive()) {
        setTextIfChanged(a->hwnd, IDC_PROC_STATUS, L"ARC Raiders: not running (waiting for PioneerGame.exe...)", a->lastProcStatus);
        setTextIfChanged(a->hwnd, IDC_BRIGHT, L"Measured brightness: standby", a->lastBright);
        setTextIfChanged(a->hwnd, IDC_PROFILE, L"Active profile: Standby (desktop untouched)", a->lastProfile);
        setTextIfChanged(a->hwnd, IDC_LIVE, L"Live values: base (will auto-start with PioneerGame.exe)", a->lastLive);
    }
}

static void syncTimers(App* a) {
    KillTimer(a->hwnd, TIMER_PROC);
    KillTimer(a->hwnd, TIMER_TICK);
    if (a->s.enabled) {
        SetTimer(a->hwnd, TIMER_PROC, 750, nullptr);
        if (a->gate.isEngineActive()) {
            SetTimer(a->hwnd, TIMER_TICK, static_cast<UINT>(a->s.intervalMs), nullptr);
        }
    }
}

static void evaluateGamePresence(App* a) {
    a->gate.setArmed(a->s.enabled && a->backendOk);
    const bool running = a->gate.isArmed() ? ProcessMonitor::isPioneerGameRunning() : false;
    const rr::SessionAction act = a->gate.update(running);
    if (act == rr::SessionAction::ActivateEngine) {
        a->engine.reset();
        a->hasLastTickQpc = false;
        SetTimer(a->hwnd, TIMER_TICK, static_cast<UINT>(a->s.intervalMs), nullptr);
        setTextIfChanged(a->hwnd, IDC_PROC_STATUS, L"ARC Raiders: RUNNING (PioneerGame.exe) - Engine ACTIVE", a->lastProcStatus);
        updateTray(a);
    } else if (act == rr::SessionAction::DeactivateRestore) {
        KillTimer(a->hwnd, TIMER_TICK);
        a->engine.reset();
        a->hasLastTickQpc = false;
        a->disp.restore();
        a->vib.restore();
        updateIdleLabels(a);
        updateTray(a);
    } else {
        updateIdleLabels(a);
    }
}

static void setEnabled(App* a, bool on) {
    if (on && !a->backendOk) {
        setText(a->hwnd, IDC_MSG, L"Cannot enable: display control or screen capture is unavailable.");
        CheckDlgButton(a->hwnd, IDC_ENABLE, BST_UNCHECKED);
        return;
    }
    a->s.enabled = on;
    CheckDlgButton(a->hwnd, IDC_ENABLE, on ? BST_CHECKED : BST_UNCHECKED);
    evaluateGamePresence(a);
    syncTimers(a);
    save(a);
    updateTray(a);
}

static void applyFromUi(App* a) {
    HWND h = a->hwnd;
    rr::Settings n = a->s;
    for (int i = 0; i < 5; ++i) n.weights[i] = static_cast<int>(SendDlgItemMessageW(h, IDC_W0 + i, TBM_GETPOS, 0, 0));
    n.intervalMs = static_cast<int>(getNum(h, IDC_INTERVAL, n.intervalMs));
    n.dark.gamma = getNum(h, IDC_D_G, n.dark.gamma);
    n.dark.contrast = getNum(h, IDC_D_C, n.dark.contrast);
    n.dark.vibrance = getNum(h, IDC_D_V, n.dark.vibrance);
    n.dark.shadowLift = getNum(h, IDC_D_S, n.dark.shadowLift);

    n.bright.gamma = getNum(h, IDC_B_G, n.bright.gamma);
    n.bright.contrast = getNum(h, IDC_B_C, n.bright.contrast);
    n.bright.vibrance = getNum(h, IDC_B_V, n.bright.vibrance);
    n.bright.shadowLift = getNum(h, IDC_B_S, n.bright.shadowLift);

    n.tauDarkSec = getNum(h, IDC_TAU_D, n.tauDarkSec);
    n.tauBrightSec = getNum(h, IDC_TAU_B, n.tauBrightSec);
    n.deadbandPercent = getNum(h, IDC_DEADBAND, n.deadbandPercent);
    n.outdoorFloorPercent = getNum(h, IDC_OUTDOOR_FLOOR, n.outdoorFloorPercent);
    n.maxGammaPerSec = getNum(h, IDC_MAX_SLEW, n.maxGammaPerSec);

    n.calDark = static_cast<int>(getNum(h, IDC_CAL_D, n.calDark));
    n.calBright = static_cast<int>(getNum(h, IDC_CAL_B, n.calBright));
    const bool changed = rr::sanitize(n);
    a->s = n;
    a->engine.setSettings(a->s);
    a->hasLastTickQpc = false;
    syncTimers(a);
    save(a);
    settingsToUi(a);
    setText(h, IDC_MSG, changed ? L"Some values were out of range and were adjusted." : L"Settings applied.");
}

static void setStartWithWindows(App* a, bool on) {
    const bool ok = setAutostart(on);
    const bool actual = autostartRegistered();
    a->s.startWithWindows = actual;
    save(a);
    CheckDlgButton(a->hwnd, IDC_AUTOSTART, actual ? BST_CHECKED : BST_UNCHECKED);
    if (!ok || actual != on)
        setText(a->hwnd, IDC_MSG, L"Could not change the Windows startup entry.");
    else
        setText(a->hwnd, IDC_MSG, on ? L"Resto Raider will start with Windows (minimized to the tray)."
                                     : L"Start with Windows is off.");
}

static void tick(App* a) {
    if (!a->s.enabled) return;

    if (!ProcessMonitor::isPioneerGameRunning()) {
        evaluateGamePresence(a);
        return;
    }
    if (!a->gate.isEngineActive()) {
        evaluateGamePresence(a);
        if (!a->gate.isEngineActive()) return;
    }

    int m[rr::kRegionCount];
    if (!a->cap.sample(a->s.geometry, m)) {
        setText(a->hwnd, IDC_MSG, L"Screen capture failed (retrying).");
        if (++a->failStreak >= 5) { a->cap.shutdown(); a->cap.init(); a->failStreak = 0; }
        return;
    }
    a->failStreak = 0;

    double dt = static_cast<double>(a->s.intervalMs) / 1000.0;
    LARGE_INTEGER now = {};
    if (a->qpcFreq.QuadPart > 0 && QueryPerformanceCounter(&now)) {
        if (a->hasLastTickQpc && now.QuadPart > a->lastTickQpc.QuadPart) {
            dt = static_cast<double>(now.QuadPart - a->lastTickQpc.QuadPart) /
                 static_cast<double>(a->qpcFreq.QuadPart);
        }
        a->lastTickQpc = now;
        a->hasLastTickQpc = true;
    }

    const rr::TickResult r = a->engine.process(m, dt);
    if (!r.measured) {
        setText(a->hwnd, IDC_MSG, L"All zone weights are 0 - nothing to measure.");
        return;
    }
    if (r.applyNeeded) {
        const bool rampOk = a->disp.apply(r.target);
        if (a->vib.isSupported()) a->vib.apply(r.target.vibrance);
        if (rampOk) a->engine.notifyApplied(r.target);
        else setText(a->hwnd, IDC_MSG,
                     L"Windows rejected the gamma ramp (some drivers limit gamma changes). Try milder profiles.");
    }
    if (IsWindowVisible(a->hwnd) && !IsIconic(a->hwnd)) {
        setTextIfChanged(a->hwnd, IDC_PROC_STATUS, L"ARC Raiders: RUNNING (PioneerGame.exe) - Engine ACTIVE", a->lastProcStatus);
        setTextIfChanged(a->hwnd, IDC_BRIGHT,
                         W(L"Brightness: raw %.0f %% -> filtered %.0f %%  (luma %.0f / 255)", r.rawPercent, r.percent, r.brightness),
                         a->lastBright);
        setTextIfChanged(a->hwnd, IDC_PROFILE,
                         W(L"Mode: %s", r.outdoorStable ? L"Outdoor Stable (min boost)"
                                                        : (r.darkLeaning ? L"Dark / Metro Boost" : L"Transitional")),
                         a->lastProfile);
        const wchar_t* vibTag = a->vib.isSupported() ? L"applied" : L"unsupported on GPU";
        setTextIfChanged(a->hwnd, IDC_LIVE,
                         W(L"Live: gamma %.2f | contrast %.2f | shadow +%.2f | vibrance %.0f (%s)",
                           r.target.gamma, r.target.contrast, r.target.shadowLift, r.target.vibrance, vibTag),
                         a->lastLive);
    }
}

static void doCalibrationCapture(App* a) {
    const bool wasVisible = IsWindowVisible(a->hwnd) != FALSE;
    if (wasVisible) { ShowWindow(a->hwnd, SW_HIDE); Sleep(250); }
    int m[rr::kRegionCount];
    double v = 0;
    const bool ok = a->cap.sample(a->s.geometry, m) && rr::robustWeightedBrightness(m, a->s.weights, v, a->s.outlierDeviation);
    if (wasVisible) ShowWindow(a->hwnd, SW_SHOWNOACTIVATE);
    if (!ok) { setText(a->hwnd, IDC_MSG, L"Calibration capture failed."); return; }
    const int val = static_cast<int>(v + 0.5);
    if (a->calTarget == 1) a->s.calDark = val; else a->s.calBright = val;
    if (a->s.calBright - a->s.calDark < 10)
        setText(a->hwnd, IDC_MSG, L"Dark and bright captures are very close; recapture with more contrast between scenes.");
    else
        setText(a->hwnd, IDC_MSG, W(L"Captured %s calibration: %d.", a->calTarget == 1 ? L"dark" : L"bright", val));
    a->engine.setSettings(a->s);
    save(a);
    settingsToUi(a);
}

static HICON loadAppIcon(int w, int h) {
    HICON ic = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, w, h,
                                             LR_SHARED));
    return ic ? ic : LoadIconW(nullptr, IDI_APPLICATION);
}

static void initTrayData(App* a, NOTIFYICONDATAW& n, UINT flags) {
    n = NOTIFYICONDATAW{};
    n.cbSize = sizeof(n);
    n.hWnd = a->hwnd;
    n.uID = 1;
    n.uFlags = flags;
}

static void setTip(NOTIFYICONDATAW& n, const App* a) {
    const std::wstring tip = rr::trayTooltip(a->s.enabled, a->backendOk, a->gate.isEngineActive());
    wcsncpy_s(n.szTip, tip.c_str(), _TRUNCATE);
}

static void updateTray(App* a) {
    if (!a->trayAdded) return;
    NOTIFYICONDATAW n;
    initTrayData(a, n, NIF_TIP);
    setTip(n, a);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

static bool addTray(App* a) {
    if (a->trayAdded) { updateTray(a); return true; }
    NOTIFYICONDATAW n;
    initTrayData(a, n, NIF_ICON | NIF_MESSAGE | NIF_TIP);
    n.uCallbackMessage = WM_TRAY;
    n.hIcon = loadAppIcon(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
    setTip(n, a);
    bool ok = Shell_NotifyIconW(NIM_ADD, &n) != FALSE;
    if (!ok) {
        ok = Shell_NotifyIconW(NIM_MODIFY, &n) != FALSE;
    }
    a->trayAdded = ok;
    return ok;
}

static void removeTray(App* a) {
    if (!a->trayAdded) return;
    NOTIFYICONDATAW n;
    initTrayData(a, n, 0);
    Shell_NotifyIconW(NIM_DELETE, &n);
    a->trayAdded = false;
}

static void startTrayRetry(App* a) {
    a->trayRetries = 0;
    SetTimer(a->hwnd, TIMER_TRAY_RETRY, 2000, nullptr);
}

static void showWindow(App* a) {
    ShowWindow(a->hwnd, SW_SHOW);
    ShowWindow(a->hwnd, SW_RESTORE);
    SetForegroundWindow(a->hwnd);
}

static void quit(App* a) {
    if (a->quitting) return;
    a->quitting = true;
    KillTimer(a->hwnd, TIMER_TICK);
    KillTimer(a->hwnd, TIMER_PROC);
    KillTimer(a->hwnd, TIMER_CAL);
    KillTimer(a->hwnd, TIMER_TRAY_RETRY);
    a->vib.shutdown();
    a->disp.shutdownClean();
    removeTray(a);
    DestroyWindow(a->hwnd);
}

static void trayMenu(App* a) {
    const rr::TrayMenuModel mm = rr::trayMenuModel(a->s.enabled, a->backendOk, autostartRegistered());
    HMENU m = CreatePopupMenu();
    if (!m) return;
    AppendMenuW(m, MF_STRING, IDM_OPEN, L"Open Resto Raider");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (mm.enableClickable ? MF_ENABLED : MF_GRAYED), IDM_ENABLE, L"Enable Auto-Brightness");
    AppendMenuW(m, MF_STRING | (mm.disableClickable ? MF_ENABLED : MF_GRAYED), IDM_DISABLE, L"Disable Auto-Brightness");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_SETTINGS, L"Settings");
    AppendMenuW(m, MF_STRING | (mm.startWithWindowsChecked ? MF_CHECKED : MF_UNCHECKED), IDM_AUTOSTART, L"Start with Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"Exit");
    SetMenuDefaultItem(m, IDM_OPEN, FALSE);
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(a->hwnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, p.x, p.y, 0, a->hwnd, nullptr);
    PostMessageW(a->hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
}

static void buildUi(App* a) {
    const int X0 = 12, W2 = 516;
    int y = 10;
    mk(a, L"STATIC", L"ARC Raiders Automatic Dark-Scene Visibility & Color Engine (PioneerGame.exe only)", SS_LEFT, X0, y, W2, 18, 0); y += 22;
    mk(a, L"BUTTON", L"Auto-Brightness Armed (activates only in ARC Raiders)", BS_AUTOCHECKBOX | WS_TABSTOP, X0, y, 360, 22, IDC_ENABLE); y += 28;

    mk(a, L"BUTTON", L"Status (live telemetry)", BS_GROUPBOX, X0, y, W2, 114, 0);
    mk(a, L"STATIC", L"ARC Raiders: monitoring off", SS_LEFT, X0 + 10, y + 18, W2 - 20, 18, IDC_PROC_STATUS);
    mk(a, L"STATIC", L"Measured brightness: off", SS_LEFT, X0 + 10, y + 36, W2 - 20, 18, IDC_BRIGHT);
    mk(a, L"STATIC", L"Active profile: -", SS_LEFT, X0 + 10, y + 54, W2 - 20, 18, IDC_PROFILE);
    mk(a, L"STATIC", L"Live values: base", SS_LEFT, X0 + 10, y + 72, W2 - 20, 18, IDC_LIVE);
    mk(a, L"STATIC", L"", SS_LEFT, X0 + 10, y + 90, W2 - 20, 18, IDC_MSG);
    y += 122;

    mk(a, L"BUTTON", L"HUD-Safe Zone Weights (0-10; 18% X / 22% Y inset)", BS_GROUPBOX, X0, y, W2, 136, 0);
    static const wchar_t* names[5] = {L"Top-left", L"Top-right", L"Center", L"Bottom-left", L"Bottom-right"};
    for (int i = 0; i < 5; ++i) {
        const int ry = y + 18 + i * 22;
        mk(a, L"STATIC", names[i], SS_LEFT, X0 + 10, ry + 2, 95, 18, 0);
        HWND tb = mk(a, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, X0 + 105, ry, 330, 22, IDC_W0 + i);
        SendMessageW(tb, TBM_SETRANGE, TRUE, MAKELONG(0, 10));
        mk(a, L"STATIC", L"1", SS_LEFT, X0 + 445, ry + 2, 30, 18, IDC_WV0 + i);
    }
    y += 144;

    mk(a, L"BUTTON", L"Profiles (Dark = Metro Max Boost | Bright = Outdoor Min Boost)", BS_GROUPBOX, X0, y, W2, 84, 0);
    mk(a, L"STATIC", L"Dark (Metro):", SS_LEFT, X0 + 10, y + 30, 95, 18, 0);
    mk(a, L"STATIC", L"Bright (Outdoor):", SS_LEFT, X0 + 10, y + 56, 95, 18, 0);
    const wchar_t* lbl[4] = {L"Gamma", L"Contrast", L"Vibrance", L"Shadow Lift"};
    for (int c = 0; c < 4; ++c) {
        mk(a, L"STATIC", lbl[c], SS_LEFT, X0 + 112 + c * 98, y + 14, 80, 14, 0);
        mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 112 + c * 98, y + 27, 68, 22, IDC_D_G + c, WS_EX_CLIENTEDGE);
        mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 112 + c * 98, y + 53, 68, 22, IDC_B_G + c, WS_EX_CLIENTEDGE);
    }
    if (!a->vib.isSupported()) {
        EnableWindow(GetDlgItem(a->hwnd, IDC_D_V), FALSE);
        EnableWindow(GetDlgItem(a->hwnd, IDC_B_V), FALSE);
    }
    y += 92;

    mk(a, L"BUTTON", L"Smoothness & Outdoor Stability", BS_GROUPBOX, X0, y, W2, 84, 0);
    mk(a, L"STATIC", L"Interval (ms):", SS_LEFT, X0 + 10, y + 22, 82, 18, 0);
    mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 95, y + 19, 55, 22, IDC_INTERVAL, WS_EX_CLIENTEDGE);
    mk(a, L"STATIC", L"Dark Tau (s):", SS_LEFT, X0 + 165, y + 22, 78, 18, 0);
    mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 245, y + 19, 50, 22, IDC_TAU_D, WS_EX_CLIENTEDGE);
    mk(a, L"STATIC", L"Bright Tau (s):", SS_LEFT, X0 + 310, y + 22, 85, 18, 0);
    mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 398, y + 19, 50, 22, IDC_TAU_B, WS_EX_CLIENTEDGE);

    mk(a, L"STATIC", L"Deadband (%):", SS_LEFT, X0 + 10, y + 52, 82, 18, 0);
    mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 95, y + 49, 55, 22, IDC_DEADBAND, WS_EX_CLIENTEDGE);
    mk(a, L"STATIC", L"Outdoor (%):", SS_LEFT, X0 + 165, y + 52, 78, 18, 0);
    mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 245, y + 49, 50, 22, IDC_OUTDOOR_FLOOR, WS_EX_CLIENTEDGE);
    mk(a, L"STATIC", L"Max Gamma/s:", SS_LEFT, X0 + 310, y + 52, 85, 18, 0);
    mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 398, y + 49, 50, 22, IDC_MAX_SLEW, WS_EX_CLIENTEDGE);
    y += 92;

    mk(a, L"BUTTON", L"Calibration (0-255 luma)", BS_GROUPBOX, X0, y, W2, 74, 0);
    mk(a, L"STATIC", L"Dark = 0 %:", SS_LEFT, X0 + 10, y + 22, 80, 18, 0);
    mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 95, y + 19, 50, 22, IDC_CAL_D, WS_EX_CLIENTEDGE);
    mk(a, L"BUTTON", L"Capture dark (3 s)", BS_PUSHBUTTON | WS_TABSTOP, X0 + 160, y + 18, 145, 24, IDC_CAP_D);
    mk(a, L"STATIC", L"Bright = 100 %:", SS_LEFT, X0 + 10, y + 48, 85, 18, 0);
    mk(a, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, X0 + 95, y + 45, 50, 22, IDC_CAL_B, WS_EX_CLIENTEDGE);
    mk(a, L"BUTTON", L"Capture bright (3 s)", BS_PUSHBUTTON | WS_TABSTOP, X0 + 160, y + 44, 145, 24, IDC_CAP_B);
    y += 82;

    mk(a, L"BUTTON", L"Start with Windows", BS_AUTOCHECKBOX | WS_TABSTOP, X0, y, 160, 20, IDC_AUTOSTART);
    mk(a, L"STATIC", L"Close (X) hides to the tray; use Exit to quit.", SS_LEFT, X0 + 170, y + 2, 340, 18, IDC_BG_NOTE);
    y += 26;
    mk(a, L"BUTTON", L"Apply", BS_DEFPUSHBUTTON | WS_TABSTOP, X0, y, 90, 26, IDC_APPLY);
    mk(a, L"BUTTON", L"Restore defaults", BS_PUSHBUTTON | WS_TABSTOP, X0 + 100, y, 125, 26, IDC_DEFAULTS);
    mk(a, L"BUTTON", L"Exit Resto Raider", BS_PUSHBUTTON | WS_TABSTOP, X0 + 386, y, 130, 26, IDC_EXIT);
    y += 32;
    mk(a, L"STATIC", a->vib.statusDescription().c_str(), SS_LEFT, X0, y, W2, 32, IDC_VIB_STATUS);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    App* a = g_app;
    switch (msg) {
    case WM_CREATE: return 0;
    case WM_COMMAND:
        if (!a) break;
        switch (LOWORD(wp)) {
        case IDC_ENABLE: setEnabled(a, IsDlgButtonChecked(h, IDC_ENABLE) == BST_CHECKED); break;
        case IDC_APPLY: applyFromUi(a); break;
        case IDC_DEFAULTS: {
            const bool en = a->s.enabled;
            a->s = rr::Settings{}; a->s.enabled = en;
            a->engine.setSettings(a->s);
            setAutostart(false);
            evaluateGamePresence(a);
            syncTimers(a);
            save(a);
            settingsToUi(a);
            setText(h, IDC_MSG, L"ARC Raiders defaults restored.");
            break; }
        case IDC_EXIT: case IDM_EXIT: quit(a); break;
        case IDM_OPEN: showWindow(a); break;
        case IDM_ENABLE: setEnabled(a, true); break;
        case IDM_DISABLE: setEnabled(a, false); break;
        case IDM_SETTINGS: showWindow(a); SetFocus(GetDlgItem(h, IDC_D_G)); break;
        case IDM_AUTOSTART: setStartWithWindows(a, !autostartRegistered()); break;
        case IDC_AUTOSTART: setStartWithWindows(a, IsDlgButtonChecked(h, IDC_AUTOSTART) == BST_CHECKED); break;
        case IDC_CAP_D: case IDC_CAP_B:
            a->calTarget = (LOWORD(wp) == IDC_CAP_D) ? 1 : 2;
            a->calCountdown = 3;
            setText(h, IDC_MSG, L"Switch to the scene... capturing in 3");
            SetTimer(h, TIMER_CAL, 1000, nullptr);
            break;
        }
        return 0;
    case WM_HSCROLL:
        if (a) for (int i = 0; i < 5; ++i)
            if (reinterpret_cast<HWND>(lp) == GetDlgItem(h, IDC_W0 + i))
                setText(h, IDC_WV0 + i, W(L"%d", static_cast<int>(SendDlgItemMessageW(h, IDC_W0 + i, TBM_GETPOS, 0, 0))));
        return 0;
    case WM_TIMER:
        if (!a) break;
        if (wp == TIMER_PROC) evaluateGamePresence(a);
        else if (wp == TIMER_TICK) tick(a);
        else if (wp == TIMER_TRAY_RETRY) {
            if (addTray(a)) KillTimer(h, TIMER_TRAY_RETRY);
            else if (++a->trayRetries >= 30) {
                KillTimer(h, TIMER_TRAY_RETRY);
                setText(h, IDC_MSG, L"Could not create the tray icon; closing the window will exit the app.");
                showWindow(a);
            }
        }
        else if (wp == TIMER_CAL) {
            if (--a->calCountdown > 0) setText(h, IDC_MSG, W(L"Switch to the scene... capturing in %d", a->calCountdown));
            else { KillTimer(h, TIMER_CAL); doCalibrationCapture(a); }
        }
        return 0;
    case WM_TRAY:
        if (!a) break;
        switch (LOWORD(lp)) {
        case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: showWindow(a); break;
        case WM_RBUTTONUP: trayMenu(a); break;
        }
        return 0;
    case WM_CLOSE:
        if (a && !a->quitting && rr::closeHidesToTray(a->trayAdded)) { ShowWindow(h, SW_HIDE); return 0; }
        if (a) { quit(a); return 0; }
        break;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wp && a) { a->vib.shutdown(); a->disp.shutdownClean(); removeTray(a); }
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default:
        if (a && msg == a->showMsg) { showWindow(a); return 0; }
        if (a && msg == a->taskbarCreated) {
            a->trayAdded = false;
            if (!addTray(a)) startTrayRetry(a);
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LONG WINAPI crashFilter(EXCEPTION_POINTERS*) {
    if (g_app) {
        g_app->vib.restore();
        g_app->disp.emergencyRestore();
        if (g_app->trayAdded) {
            NOTIFYICONDATAW n = {};
            n.cbSize = sizeof(n); n.hWnd = g_app->hwnd; n.uID = 1;
            Shell_NotifyIconW(NIM_DELETE, &n);
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int) {
    const std::wstring cmdLine = cmd ? cmd : L"";
    const UINT showMsg = RegisterWindowMessageW(L"RestoRaider.ShowWindow");
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\RestoRaiderSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!rr::hasArg(cmdLine, L"--minimized")) {
            if (HWND other = FindWindowW(kClass, nullptr)) PostMessageW(other, showMsg, 0, 0);
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_BAR_CLASSES};
    InitCommonControlsEx(&icc);

    App app;
    g_app = &app;
    app.inst = inst;
    app.dir = configDir();
    app.cfg = app.dir / L"settings.ini";
    QueryPerformanceFrequency(&app.qpcFreq);
    const rr::LoadStatus st = rr::loadSettings(app.cfg, app.s);
    app.engine.setSettings(app.s);
    SetUnhandledExceptionFilter(crashFilter);

    const bool displayOk = app.disp.init(app.dir);
    const bool captureOk = app.cap.init();
    app.vib.init();
    app.font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    app.showMsg = showMsg;
    app.backendOk = displayOk && captureOk;

    WNDCLASSEXW wc = {}; wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.hIcon = loadAppIcon(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    wc.hIconSm = loadAppIcon(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
    RegisterClassExW(&wc);

    RECT r = {0, 0, 540, 775};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    app.hwnd = CreateWindowExW(0, kClass, L"Resto Raider - ARC Raiders Edition", style, CW_USEDEFAULT, CW_USEDEFAULT,
                               r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    if (!app.hwnd) return 1;
    buildUi(&app);
    settingsToUi(&app);
    if (!addTray(&app)) startTrayRetry(&app);

    std::wstring msg;
    if (!displayOk) msg = L"Display gamma control is unavailable on this system; brightness cannot be applied.";
    else if (!captureOk) msg = L"Screen capture could not be initialised.";
    else if (app.disp.recoveredFromCrash()) msg = L"Previous session ended unexpectedly; display was restored.";
    else if (st == rr::LoadStatus::Corrupt) msg = L"Settings file was corrupt; defaults loaded (old file kept as .corrupt).";
    else if (st == rr::LoadStatus::NewerVersion) msg = L"Settings file is from a newer version; defaults loaded (kept as .newer).";
    else if (st == rr::LoadStatus::Repaired) msg = L"Some settings were invalid and were repaired.";
    if (!msg.empty()) setText(app.hwnd, IDC_MSG, msg);
    if (!displayOk || !captureOk) {
        EnableWindow(GetDlgItem(app.hwnd, IDC_ENABLE), FALSE);
        app.s.enabled = false;
    }

    evaluateGamePresence(&app);
    syncTimers(&app);
    updateTray(&app);
    if (!setAutostart(app.s.startWithWindows)) app.s.startWithWindows = autostartRegistered();
    CheckDlgButton(app.hwnd, IDC_AUTOSTART, app.s.startWithWindows ? BST_CHECKED : BST_UNCHECKED);

    const bool startMin = rr::hasArg(cmdLine, L"--minimized");
    ShowWindow(app.hwnd, startMin ? SW_HIDE : SW_SHOW);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(app.hwnd, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    app.vib.shutdown();
    app.disp.shutdownClean();
    app.cap.shutdown();
    g_app = nullptr;
    if (mutex) CloseHandle(mutex);
    return 0;
}
