// Resto Raider - pure (OS-independent) logic behind the system-tray feature, so it can be unit-tested.
#pragma once
#include <cwctype>
#include <string>
#include <vector>

namespace rr {

struct TrayMenuModel {
    bool enableClickable;
    bool disableClickable;
    bool startWithWindowsChecked;
};

inline TrayMenuModel trayMenuModel(bool autoBrightnessOn, bool backendAvailable, bool startWithWindowsOn) {
    return {backendAvailable && !autoBrightnessOn, autoBrightnessOn, startWithWindowsOn};
}

inline std::wstring trayTooltip(bool autoBrightnessArmed, bool backendAvailable, bool gameRunning = false) {
    if (!backendAvailable) return L"Resto Raider - display control unavailable";
    if (!autoBrightnessArmed) return L"Resto Raider - Auto-Brightness OFF";
    return gameRunning ? L"Resto Raider - Active (ARC Raiders)"
                       : L"Resto Raider - Armed (waiting for PioneerGame.exe)";
}

inline std::wstring autostartCommandLine(const std::wstring& exePath) {
    return L"\"" + exePath + L"\" --minimized";
}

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

inline bool hasArg(const std::wstring& cmd, const std::wstring& arg) {
    auto lower = [](std::wstring s) { for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c)); return s; };
    const std::wstring want = lower(arg);
    for (const auto& t : splitArgs(cmd)) if (lower(t) == want) return true;
    return false;
}

inline bool closeHidesToTray(bool trayIconPresent) { return trayIconPresent; }

}  // namespace rr
