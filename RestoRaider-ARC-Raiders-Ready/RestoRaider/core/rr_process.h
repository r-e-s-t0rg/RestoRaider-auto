// Resto Raider - ARC Raiders process matching and session gate (OS-independent).
#pragma once
#include <cwctype>
#include <string>
#include <string_view>

namespace rr {

constexpr std::wstring_view kTargetGameExe = L"PioneerGame.exe";

inline std::wstring_view extractFileName(std::wstring_view path) {
    const size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring_view::npos) ? path : path.substr(pos + 1);
}

// Strict case-insensitive match against "PioneerGame.exe" (basename only).
inline bool isTargetGameExecutable(std::wstring_view exeOrPath) {
    const std::wstring_view name = extractFileName(exeOrPath);
    if (name.size() != kTargetGameExe.size()) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        if (std::towlower(name[i]) != std::towlower(kTargetGameExe[i])) return false;
    }
    return true;
}

enum class SessionAction {
    None,
    ActivateEngine,
    DeactivateRestore
};

class GameSessionGate {
public:
    void setArmed(bool armed) { armed_ = armed; }
    bool isArmed() const { return armed_; }
    bool isGameRunning() const { return gameRunning_; }
    bool isEngineActive() const { return active_; }

    SessionAction update(bool pioneerRunning) {
        gameRunning_ = pioneerRunning;
        const bool shouldBeActive = armed_ && pioneerRunning;
        if (shouldBeActive && !active_) {
            active_ = true;
            return SessionAction::ActivateEngine;
        }
        if (!shouldBeActive && active_) {
            active_ = false;
            return SessionAction::DeactivateRestore;
        }
        return SessionAction::None;
    }

    void reset() {
        gameRunning_ = false;
        active_ = false;
    }

private:
    bool armed_ = false;
    bool gameRunning_ = false;
    bool active_ = false;
};

}  // namespace rr
