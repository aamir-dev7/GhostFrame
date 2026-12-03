#include "global_hotkeys.h"

#include <iterator>

#include "common/logging/logging.h"

namespace {

struct HotkeySlot {
    int id;
    const char* name;
    AppConfig::HotkeyConfig AppConfig::*binding;
    bool HotkeyOwnership::*owned;
    HotkeyAction action;
};

constexpr HotkeySlot kSlots[] = {
    {HOTKEY_ID_RECORD, "recording", &AppConfig::hotkeyStartStop, &HotkeyOwnership::record, HotkeyAction::Record},
    {HOTKEY_ID_SCREENSHOT, "screenshot", &AppConfig::hotkeyScreenshot, &HotkeyOwnership::screenshot,
     HotkeyAction::Screenshot},
    {HOTKEY_ID_AUDIO_ONLY, "audio-only", &AppConfig::hotkeyAudioOnly, &HotkeyOwnership::audioOnly,
     HotkeyAction::AudioOnly},
    {HOTKEY_ID_TOGGLE_OVERLAY, "overlay toggle", &AppConfig::hotkeyToggleOverlay, &HotkeyOwnership::toggleOverlay,
     HotkeyAction::Overlay},
    {HOTKEY_ID_SIDE_OVERLAY, "side overlay", &AppConfig::hotkeySideOverlay, &HotkeyOwnership::sideOverlay,
     HotkeyAction::SideOverlay},
    {HOTKEY_ID_SAVE_REPLAY, "save replay", &AppConfig::hotkeySaveReplay, &HotkeyOwnership::saveReplay,
     HotkeyAction::SaveReplay},
    {HOTKEY_ID_PAUSE_RESUME, "pause/resume", &AppConfig::hotkeyPauseResume, &HotkeyOwnership::pauseResume,
     HotkeyAction::PauseResume},
    {HOTKEY_ID_REGION_SHOT, "region screenshot", &AppConfig::hotkeyRegionScreenshot, &HotkeyOwnership::regionScreenshot,
     HotkeyAction::RegionScreenshot},
};

bool SameBinding(const AppConfig::HotkeyConfig& a, const AppConfig::HotkeyConfig& b) {
    return a.vkey == b.vkey && a.ctrl == b.ctrl && a.shift == b.shift && a.alt == b.alt && a.win == b.win;
}

int OwnedCount(const HotkeyOwnership& ownership) {
    int owned = 0;
    for (const HotkeySlot& slot : kSlots)
        owned += ownership.*slot.owned ? 1 : 0;
    return owned;
}

}

bool GlobalHotkeys::OnEngineThread(const char* what) const {
    if (GetCurrentThreadId() == thread_)
        return true;
    LogError("[Hotkey] %s ignored: called on thread %lu, but the hotkeys belong to thread %lu", what,
             GetCurrentThreadId(), thread_);
    return false;
}

bool GlobalHotkeys::Start(const AppConfig& config, HotkeyDeliveryTarget engineThread) {
    if (started_) {
        LogWarn("[Hotkey] Start ignored: the global hotkeys are already running");
        return system_.HookActive();
    }
    if (!engineThread.IsValid() || engineThread.Thread() != GetCurrentThreadId()) {
        LogError("[Hotkey] Start refused: the delivery target must name the calling thread and a WM_APP message");
        return false;
    }

    for (const HotkeySlot& slot : kSlots)
        ownership_.*slot.owned = system_.RegisterHotkey(slot.id, config.*slot.binding, slot.name);

    system_.PublishBindings(config, ownership_);
    const bool hook = system_.StartHook(engineThread);

    started_ = true;
    thread_ = GetCurrentThreadId();
    hookMessage_ = engineThread.Message();
    LogInfo("[Hotkey] Global hotkeys started (owned=%d/%d record=%d screenshot=%d audio-only=%d overlay=%d hook=%d)",
            OwnedCount(ownership_), static_cast<int>(std::size(kSlots)), ownership_.record ? 1 : 0,
            ownership_.screenshot ? 1 : 0, ownership_.audioOnly ? 1 : 0, ownership_.toggleOverlay ? 1 : 0,
            hook ? 1 : 0);
    return hook;
}

void GlobalHotkeys::Apply(const AppConfig& previous, const AppConfig& current) {
    if (!started_ || !OnEngineThread("Hotkey reload"))
        return;
    if (captureSuspended_) {
        LogInfo("[Hotkey] Config reload deferred while shortcut capture is active");
        return;
    }
    int reregistered = 0;
    for (const HotkeySlot& slot : kSlots) {
        if (SameBinding(previous.*slot.binding, current.*slot.binding))
            continue;
        system_.UnregisterHotkey(slot.id);
        ownership_.*slot.owned = system_.RegisterHotkey(slot.id, current.*slot.binding, slot.name);
        ++reregistered;
    }
    system_.PublishBindings(current, ownership_);
    if (reregistered != 0) {
        LogInfo("[Hotkey] Config reload re-registered %d hotkey(s) (owned=%d/%d)", reregistered,
                OwnedCount(ownership_), static_cast<int>(std::size(kSlots)));
    }
}

void GlobalHotkeys::Stop() {
    if (!started_)
        return;
    system_.StopHook();
    if (GetCurrentThreadId() == thread_) {
        for (const HotkeySlot& slot : kSlots)
            system_.UnregisterHotkey(slot.id);
    } else {
        LogError("[Hotkey] Stop on thread %lu cannot unregister the hotkeys of thread %lu; the system releases "
                 "them when that thread ends",
                 GetCurrentThreadId(), thread_);
    }
    ownership_ = {};
    started_ = false;
    captureSuspended_ = false;
    system_.SetCaptureSuspended(false);
    hookMessage_ = 0;
    LogInfo("[Hotkey] Global hotkeys stopped");
}

void GlobalHotkeys::SetCaptureSuspended(bool suspended, const AppConfig& config) {
    if (!started_ || !OnEngineThread("Hotkey capture suspend"))
        return;
    if (captureSuspended_ == suspended)
        return;
    captureSuspended_ = suspended;
    if (suspended) {
        system_.SetCaptureSuspended(true);
        for (const HotkeySlot& slot : kSlots)
            system_.UnregisterHotkey(slot.id);
        ownership_ = {};
        system_.PublishBindings(config, ownership_);
        LogInfo("[Hotkey] Global hotkeys suspended for shortcut rebinding");
    } else {
        for (const HotkeySlot& slot : kSlots)
            ownership_.*slot.owned = system_.RegisterHotkey(slot.id, config.*slot.binding, slot.name);
        system_.PublishBindings(config, ownership_);
        system_.SetCaptureSuspended(false);
        LogInfo("[Hotkey] Global hotkeys restored after shortcut rebinding (owned=%d/%d)",
                OwnedCount(ownership_), static_cast<int>(std::size(kSlots)));
    }
}

void GlobalHotkeys::ReportDiagnostics() {
    system_.ReportHookDiagnostics();
}

std::optional<HotkeyAction> GlobalHotkeys::Dispatch(const MSG& message) const {
    if (!started_ || captureSuspended_ || message.hwnd != nullptr)
        return std::nullopt;
    const bool fromHook = hookMessage_ != 0 && message.message == hookMessage_;
    if (message.message != WM_HOTKEY && !fromHook)
        return std::nullopt;
    if (fromHook) {
        LogDebug("[Hotkey] Keyboard-hook delivery id=%d vk=0x%02X total=%llu", static_cast<int>(message.wParam),
                 static_cast<unsigned>(message.lParam), static_cast<unsigned long long>(system_.HookDeliveredCount()));
    }
    for (const HotkeySlot& slot : kSlots) {
        if (static_cast<int>(message.wParam) == slot.id)
            return slot.action;
    }
    return std::nullopt;
}
