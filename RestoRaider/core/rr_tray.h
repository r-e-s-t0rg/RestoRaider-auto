// Resto Raider - pure (OS-independent) logic behind the system-tray feature, so it can be unit-tested.
#pragma once
#include <cwctype>
#include <string>
#include <vector>

namespace rr {

// What the tray context menu must look like for the app's *actual* current state.
struct TrayMenuModel {
    bool enableClickable;      // "Enable Auto-Brightness": only when it is off AND the display/capture backend works
    bool disableClickable;     // "Disable Auto-Brightness": only when it is on
    bool startWithWindowsChecked;
};

inline TrayMenuModel trayMenuModel(bool autoBrightnessOn, bool backendAvailable, bool startWithWindowsOn) {
    return {backendAvailable && !autoBrightnessOn, autoBrightnessOn, startWithWindowsOn};
}

// Tooltip text; Windows limits it to 127 characters + NUL.
inline std::wstring trayTooltip(bool autoBrightnessOn, bool backendAvailable) {
    if (!backendAvailable) return L"Resto Raider - display control unavailable";
    return autoBrightnessOn ? L"Resto Raider - Auto-Brightness ON" : L"Resto Raider - Auto-Brightness OFF";
}

// Value written to HKCU\...\Run. Quoted path (spaces-safe) + --minimized so login start goes to the tray.
inline std::wstring autostartCommandLine(const std::wstring& exePath) {
    return L"\"" + exePath + L"\" --minimized";
}

// Splits a command line into tokens, honoring double quotes.
inline std::vector<std::wstring> splitArgs(const std::wstring& cmd) {
    std::vector<std::wstring> out;
    std::wstring cur;
    bool inQ = false, have = false;
    for (wchar_t c : cmd) {
        if (c == L'"') { inQ = !inQ; have = true; }
        else if (!inQ && (c == L' ' || c == L'\t')) { if (have) { out.push_back(cur); cur.clear(); have = false; } }
        else { cur += c; have = true; }
    }
    if (have) out.push_back(cur);
    return out;
}

// Whole-token, case-insensitive match (so "--minimizedX" does not match "--minimized").
inline bool hasArg(const std::wstring& cmd, const std::wstring& arg) {
    auto lower = [](std::wstring s) { for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c)); return s; };
    const std::wstring want = lower(arg);
    for (const auto& t : splitArgs(cmd)) if (lower(t) == want) return true;
    return false;
}

// Closing the window hides it to the tray only if a tray icon really exists; otherwise the process
// would be running with no way to reach it, so closing exits instead.
inline bool closeHidesToTray(bool trayIconPresent) { return trayIconPresent; }

}  // namespace rr
