// Resto Raider - modular GPU Vibrance / Saturation controller (Win32).
// Uses documented user-mode vendor APIs dynamically (NVIDIA NVAPI DVC / AMD ADL Saturation).
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../core/rr_vibrance.h"

namespace rr_win {

struct PrimaryAdapterInfo {
    std::wstring name;
    std::wstring deviceId;
    enum class Vendor { Unknown, Nvidia, Amd, Intel } vendor = Vendor::Unknown;
};

inline PrimaryAdapterInfo detectPrimaryDisplayAdapter() {
    PrimaryAdapterInfo info;
    DISPLAY_DEVICEW dd = {};
    dd.cb = sizeof(dd);
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); ++i) {
        if ((dd.StateFlags & DISPLAY_DEVICE_ACTIVE) != 0) {
            info.name = dd.DeviceString;
            info.deviceId = dd.DeviceID;
            if ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0) break;
        }
        dd = {};
        dd.cb = sizeof(dd);
    }
    if (info.deviceId.find(L"VEN_10DE") != std::wstring::npos ||
        info.name.find(L"NVIDIA") != std::wstring::npos) {
        info.vendor = PrimaryAdapterInfo::Vendor::Nvidia;
    } else if (info.deviceId.find(L"VEN_1002") != std::wstring::npos ||
               info.name.find(L"AMD") != std::wstring::npos ||
               info.name.find(L"Radeon") != std::wstring::npos) {
        info.vendor = PrimaryAdapterInfo::Vendor::Amd;
    } else if (info.deviceId.find(L"VEN_8086") != std::wstring::npos ||
               info.name.find(L"Intel") != std::wstring::npos) {
        info.vendor = PrimaryAdapterInfo::Vendor::Intel;
    }
    return info;
}

class IVibranceBackend {
public:
    virtual ~IVibranceBackend() = default;
    virtual bool init() = 0;
    virtual bool isSupported() const = 0;
    virtual std::wstring backendName() const = 0;
    virtual bool apply(double userVibrance0to100) = 0;
    virtual void restore() = 0;
    virtual void shutdown() = 0;
};

class NvidiaNvapiBackend final : public IVibranceBackend {
public:
    ~NvidiaNvapiBackend() override { shutdown(); }

    bool init() override {
#if defined(_WIN64)
        const wchar_t* dllName = L"nvapi64.dll";
#else
        const wchar_t* dllName = L"nvapi.dll";
#endif
        mod_ = LoadLibraryW(dllName);
        if (!mod_) return false;

        using QueryInterfaceFn = void* (__cdecl*)(uint32_t);
        auto query = reinterpret_cast<QueryInterfaceFn>(GetProcAddress(mod_, "nvapi_QueryInterface"));
        if (!query) { shutdown(); return false; }

        fnInit_ = reinterpret_cast<NvInitFn>(query(0x0150E828u));
        fnUnload_ = reinterpret_cast<NvUnloadFn>(query(0xD22BDD7Eu));
        fnEnumDisp_ = reinterpret_cast<NvEnumDispFn>(query(0x9ABDD40Du));
        fnGetDvcEx_ = reinterpret_cast<NvGetDvcExFn>(query(0x2EC50D2Bu));
        fnSetDvcEx_ = reinterpret_cast<NvSetDvcExFn>(query(0x172409B4u));

        if (!fnInit_ || !fnEnumDisp_ || !fnGetDvcEx_ || !fnSetDvcEx_) { shutdown(); return false; }
        if (fnInit_() != 0) { shutdown(); return false; }
        initialized_ = true;

        for (int i = 0; i < 16; ++i) {
            void* disp = nullptr;
            if (fnEnumDisp_(i, &disp) != 0 || !disp) break;

            NvDisplayDvcInfoEx info = {};
            info.version = static_cast<uint32_t>(sizeof(NvDisplayDvcInfoEx)) | (1u << 16);
            if (fnGetDvcEx_(disp, 0, &info) == 0 && info.maxLevel > info.minLevel) {
                DisplayTarget t;
                t.handle = disp;
                t.caps.minLevel = info.minLevel;
                t.caps.maxLevel = info.maxLevel;
                t.caps.defaultLevel = info.defaultLevel;
                t.caps.baselineLevel = info.currentLevel;
                t.lastApplied = info.currentLevel;
                targets_.push_back(t);
            }
        }

        if (targets_.empty()) { shutdown(); return false; }
        return true;
    }

    bool isSupported() const override { return !targets_.empty(); }
    std::wstring backendName() const override { return L"NVIDIA Digital Vibrance (NVAPI)"; }

    bool apply(double userVibrance0to100) override {
        if (targets_.empty() || !fnSetDvcEx_) return false;
        bool anyOk = false;
        for (auto& t : targets_) {
            const int desired = rr::mapVibranceToDriver(userVibrance0to100, t.caps);
            if (modified_ && desired == t.lastApplied) { anyOk = true; continue; }
            NvDisplayDvcInfoEx info = {};
            info.version = static_cast<uint32_t>(sizeof(NvDisplayDvcInfoEx)) | (1u << 16);
            info.currentLevel = desired;
            info.minLevel = t.caps.minLevel;
            info.maxLevel = t.caps.maxLevel;
            info.defaultLevel = t.caps.defaultLevel;
            if (fnSetDvcEx_(t.handle, 0, &info) == 0) {
                t.lastApplied = desired;
                modified_ = true;
                anyOk = true;
            }
        }
        return anyOk;
    }

    void restore() override {
        if (!modified_ || !fnSetDvcEx_) return;
        for (auto& t : targets_) {
            NvDisplayDvcInfoEx info = {};
            info.version = static_cast<uint32_t>(sizeof(NvDisplayDvcInfoEx)) | (1u << 16);
            info.currentLevel = t.caps.baselineLevel;
            info.minLevel = t.caps.minLevel;
            info.maxLevel = t.caps.maxLevel;
            info.defaultLevel = t.caps.defaultLevel;
            fnSetDvcEx_(t.handle, 0, &info);
            t.lastApplied = t.caps.baselineLevel;
        }
        modified_ = false;
    }

    void shutdown() override {
        restore();
        targets_.clear();
        if (initialized_ && fnUnload_) fnUnload_();
        initialized_ = false;
        fnInit_ = nullptr; fnUnload_ = nullptr; fnEnumDisp_ = nullptr;
        fnGetDvcEx_ = nullptr; fnSetDvcEx_ = nullptr;
        if (mod_) { FreeLibrary(mod_); mod_ = nullptr; }
    }

private:
    struct NvDisplayDvcInfoEx {
        uint32_t version;
        int32_t currentLevel;
        int32_t minLevel;
        int32_t maxLevel;
        int32_t defaultLevel;
    };
    struct DisplayTarget {
        void* handle = nullptr;
        rr::DriverVibranceCaps caps{};
        int lastApplied = 50;
    };

    using NvInitFn = int (__cdecl*)();
    using NvUnloadFn = int (__cdecl*)();
    using NvEnumDispFn = int (__cdecl*)(int, void**);
    using NvGetDvcExFn = int (__cdecl*)(void*, uint32_t, NvDisplayDvcInfoEx*);
    using NvSetDvcExFn = int (__cdecl*)(void*, uint32_t, NvDisplayDvcInfoEx*);

    HMODULE mod_ = nullptr;
    NvInitFn fnInit_ = nullptr;
    NvUnloadFn fnUnload_ = nullptr;
    NvEnumDispFn fnEnumDisp_ = nullptr;
    NvGetDvcExFn fnGetDvcEx_ = nullptr;
    NvSetDvcExFn fnSetDvcEx_ = nullptr;
    std::vector<DisplayTarget> targets_;
    bool initialized_ = false;
    bool modified_ = false;
};

class AmdAdlBackend final : public IVibranceBackend {
public:
    ~AmdAdlBackend() override { shutdown(); }

    bool init() override {
        mod_ = LoadLibraryW(L"atiadlxx.dll");
        if (!mod_) return false;

        fnCreate_ = reinterpret_cast<Adl2CreateFn>(GetProcAddress(mod_, "ADL2_Main_Control_Create"));
        fnDestroy_ = reinterpret_cast<Adl2DestroyFn>(GetProcAddress(mod_, "ADL2_Main_Control_Destroy"));
        fnNumAdapters_ = reinterpret_cast<Adl2NumAdaptersFn>(GetProcAddress(mod_, "ADL2_Adapter_NumberOfAdapters_Get"));
        fnAdapterActive_ = reinterpret_cast<Adl2AdapterActiveFn>(GetProcAddress(mod_, "ADL2_Adapter_Active_Get"));
        fnColorCaps_ = reinterpret_cast<Adl2ColorCapsFn>(GetProcAddress(mod_, "ADL2_Display_ColorCaps_Get"));
        fnColorGet_ = reinterpret_cast<Adl2ColorGetFn>(GetProcAddress(mod_, "ADL2_Display_Color_Get"));
        fnColorSet_ = reinterpret_cast<Adl2ColorSetFn>(GetProcAddress(mod_, "ADL2_Display_Color_Set"));

        if (!fnCreate_ || !fnDestroy_ || !fnNumAdapters_ || !fnAdapterActive_ ||
            !fnColorCaps_ || !fnColorGet_ || !fnColorSet_) {
            shutdown();
            return false;
        }
        if (fnCreate_(&AmdAdlBackend::adlMalloc, 1, &ctx_) != 0 || !ctx_) {
            shutdown();
            return false;
        }

        int numAdapters = 0;
        if (fnNumAdapters_(ctx_, &numAdapters) != 0 || numAdapters <= 0) {
            shutdown();
            return false;
        }

        constexpr int kAdlDisplayColorSaturation = (1 << 4);
        for (int a = 0; a < numAdapters && a < 16; ++a) {
            int active = 0;
            if (fnAdapterActive_(ctx_, a, &active) != 0 || active == 0) continue;
            for (int d = 0; d < 8; ++d) {
                int caps = 0, valid = 0;
                if (fnColorCaps_(ctx_, a, d, &caps, &valid) != 0) continue;
                if ((caps & kAdlDisplayColorSaturation) == 0) continue;
                int cur = 0, defVal = 0, minVal = 0, maxVal = 0, step = 1;
                if (fnColorGet_(ctx_, a, d, kAdlDisplayColorSaturation, &cur, &defVal, &minVal, &maxVal, &step) == 0 &&
                    maxVal > minVal) {
                    AmdDisplayTarget t;
                    t.adapterIndex = a;
                    t.displayIndex = d;
                    t.caps.minLevel = minVal;
                    t.caps.maxLevel = maxVal;
                    t.caps.defaultLevel = defVal;
                    t.caps.baselineLevel = cur;
                    t.lastApplied = cur;
                    targets_.push_back(t);
                }
            }
        }

        if (targets_.empty()) { shutdown(); return false; }
        return true;
    }

    bool isSupported() const override { return !targets_.empty(); }
    std::wstring backendName() const override { return L"AMD Display Saturation (ADL)"; }

    bool apply(double userVibrance0to100) override {
        if (targets_.empty() || !fnColorSet_) return false;
        constexpr int kAdlDisplayColorSaturation = (1 << 4);
        bool anyOk = false;
        for (auto& t : targets_) {
            const int desired = rr::mapVibranceToDriver(userVibrance0to100, t.caps);
            if (modified_ && desired == t.lastApplied) { anyOk = true; continue; }
            if (fnColorSet_(ctx_, t.adapterIndex, t.displayIndex, kAdlDisplayColorSaturation, desired) == 0) {
                t.lastApplied = desired;
                modified_ = true;
                anyOk = true;
            }
        }
        return anyOk;
    }

    void restore() override {
        if (!modified_ || !fnColorSet_) return;
        constexpr int kAdlDisplayColorSaturation = (1 << 4);
        for (auto& t : targets_) {
            fnColorSet_(ctx_, t.adapterIndex, t.displayIndex, kAdlDisplayColorSaturation, t.caps.baselineLevel);
            t.lastApplied = t.caps.baselineLevel;
        }
        modified_ = false;
    }

    void shutdown() override {
        restore();
        targets_.clear();
        if (ctx_ && fnDestroy_) fnDestroy_(ctx_);
        ctx_ = nullptr;
        fnCreate_ = nullptr; fnDestroy_ = nullptr; fnNumAdapters_ = nullptr;
        fnAdapterActive_ = nullptr; fnColorCaps_ = nullptr; fnColorGet_ = nullptr; fnColorSet_ = nullptr;
        if (mod_) { FreeLibrary(mod_); mod_ = nullptr; }
    }

private:
    static void* __stdcall adlMalloc(int size) {
        return size > 0 ? std::malloc(static_cast<size_t>(size)) : nullptr;
    }

    struct AmdDisplayTarget {
        int adapterIndex = 0;
        int displayIndex = 0;
        rr::DriverVibranceCaps caps{};
        int lastApplied = 0;
    };

    using AdlMallocCb = void* (__stdcall*)(int);
    using Adl2CreateFn = int (__cdecl*)(AdlMallocCb, int, void**);
    using Adl2DestroyFn = int (__cdecl*)(void*);
    using Adl2NumAdaptersFn = int (__cdecl*)(void*, int*);
    using Adl2AdapterActiveFn = int (__cdecl*)(void*, int, int*);
    using Adl2ColorCapsFn = int (__cdecl*)(void*, int, int, int*, int*);
    using Adl2ColorGetFn = int (__cdecl*)(void*, int, int, int, int*, int*, int*, int*, int*);
    using Adl2ColorSetFn = int (__cdecl*)(void*, int, int, int, int);

    HMODULE mod_ = nullptr;
    void* ctx_ = nullptr;
    Adl2CreateFn fnCreate_ = nullptr;
    Adl2DestroyFn fnDestroy_ = nullptr;
    Adl2NumAdaptersFn fnNumAdapters_ = nullptr;
    Adl2AdapterActiveFn fnAdapterActive_ = nullptr;
    Adl2ColorCapsFn fnColorCaps_ = nullptr;
    Adl2ColorGetFn fnColorGet_ = nullptr;
    Adl2ColorSetFn fnColorSet_ = nullptr;
    std::vector<AmdDisplayTarget> targets_;
    bool modified_ = false;
};

class VibranceController {
public:
    void init() {
        adapter_ = detectPrimaryDisplayAdapter();
        backend_.reset();

        auto nv = std::make_unique<NvidiaNvapiBackend>();
        if (nv->init()) { backend_ = std::move(nv); return; }

        auto amd = std::make_unique<AmdAdlBackend>();
        if (amd->init()) { backend_ = std::move(amd); return; }
    }

    bool isSupported() const { return backend_ && backend_->isSupported(); }

    std::wstring statusDescription() const {
        if (isSupported()) {
            return L"Vibrance backend: " + backend_->backendName() + L" (hardware active)";
        }
        const std::wstring gpu = adapter_.name.empty() ? L"Unknown GPU" : adapter_.name;
        if (adapter_.vendor == PrimaryAdapterInfo::Vendor::Intel) {
            return L"Vibrance unsupported on Intel display output (" + gpu + L"); requires NVIDIA NVAPI or AMD ADL.";
        }
        if (adapter_.vendor == PrimaryAdapterInfo::Vendor::Nvidia) {
            return L"Vibrance unavailable: " + gpu + L" has no active NVAPI display output (e.g., Optimus routed via iGPU).";
        }
        if (adapter_.vendor == PrimaryAdapterInfo::Vendor::Amd) {
            return L"Vibrance unavailable: " + gpu + L" driver/display did not expose ADL saturation.";
        }
        return L"Vibrance unsupported on current display adapter (" + gpu + L").";
    }

    bool apply(double userVibrance0to100) {
        return backend_ ? backend_->apply(userVibrance0to100) : false;
    }

    void restore() {
        if (backend_) backend_->restore();
    }

    void shutdown() {
        if (backend_) { backend_->shutdown(); backend_.reset(); }
    }

private:
    PrimaryAdapterInfo adapter_{};
    std::unique_ptr<IVibranceBackend> backend_;
};

}  // namespace rr_win
