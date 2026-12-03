#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>

#include "common/config/config.h"
#include "common/overlay/hotkey_delivery_target.h"
#include "common/overlay/hotkey_matcher.h"

enum class HotkeyAction { Record, AudioOnly, Screenshot, Overlay, SideOverlay, SaveReplay, PauseResume, RegionScreenshot };

class HotkeySystem {
public:
    virtual ~HotkeySystem() = default;

    virtual bool RegisterHotkey(int id, const AppConfig::HotkeyConfig& hotkey, const char* name) = 0;
    virtual void UnregisterHotkey(int id) = 0;

    virtual void PublishBindings(const AppConfig& config, const HotkeyOwnership& ownership) = 0;
    virtual bool StartHook(HotkeyDeliveryTarget target) = 0;
    virtual void StopHook() = 0;
    virtual bool HookActive() const = 0;
    virtual uint64_t HookDeliveredCount() const = 0;
    virtual void SetCaptureSuspended(bool) {}
    virtual void ReportHookDiagnostics() = 0;
};

HotkeySystem& SystemHotkeys();

class GlobalHotkeys {
public:
    explicit GlobalHotkeys(HotkeySystem& system = SystemHotkeys()) : system_(system) {}
    ~GlobalHotkeys() {
        Stop();
    }
    GlobalHotkeys(const GlobalHotkeys&) = delete;
    GlobalHotkeys& operator=(const GlobalHotkeys&) = delete;

    bool Start(const AppConfig& config, HotkeyDeliveryTarget engineThread);

    void Apply(const AppConfig& previous, const AppConfig& current);

    void Stop();

    void SetCaptureSuspended(bool suspended, const AppConfig& config);
    bool CaptureSuspended() const {
        return captureSuspended_;
    }

    void ReportDiagnostics();

    std::optional<HotkeyAction> Dispatch(const MSG& message) const;

    const HotkeyOwnership& Ownership() const {
        return ownership_;
    }
    bool Started() const {
        return started_;
    }
    bool HookActive() const {
        return system_.HookActive();
    }

private:
    bool OnEngineThread(const char* what) const;

    HotkeySystem& system_;
    HotkeyOwnership ownership_;
    bool started_ = false;
    bool captureSuspended_ = false;
    DWORD thread_ = 0;
    UINT hookMessage_ = 0;
};
