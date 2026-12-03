#pragma once

#include <windows.h>

#include <cstddef>

#include "common/config/config.h"

inline constexpr int HOTKEY_ID_RECORD = 1;
inline constexpr int HOTKEY_ID_SCREENSHOT = 2;
inline constexpr int HOTKEY_ID_AUDIO_ONLY = 3;
inline constexpr int HOTKEY_ID_TOGGLE_OVERLAY = 4;
inline constexpr int HOTKEY_ID_SIDE_OVERLAY = 5;
inline constexpr int HOTKEY_ID_SAVE_REPLAY = 6;
inline constexpr int HOTKEY_ID_PAUSE_RESUME = 7;
inline constexpr int HOTKEY_ID_REGION_SHOT = 8;

struct HotkeyBinding {
    int id = 0;
    int vkey = 0;
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    bool win = false;
};

struct HotkeyModifierState {
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    bool win = false;
};

enum class HotkeyKeyAction { KeyDown, KeyUp };

struct HotkeyMatchResult {
    int id = 0;
    bool swallow = false;
};

bool IsHotkeyModifierKey(int vkey);

constexpr size_t kMaxHotkeyBindings = 12;

struct HotkeyOwnership {
    bool record = false;
    bool screenshot = false;
    bool audioOnly = false;
    bool toggleOverlay = false;
    bool sideOverlay = false;
    bool saveReplay = false;
    bool pauseResume = false;
    bool regionScreenshot = false;
};

size_t BuildHotkeyBindings(const AppConfig& config, const HotkeyOwnership& ownership, HotkeyBinding* bindings,
                           size_t capacity);

class HotkeyMatcher {
public:
    HotkeyMatchResult Observe(const HotkeyBinding* bindings, size_t count, int vkey, HotkeyKeyAction action,
                              const HotkeyModifierState& modifiers);

    void ClearSwallow(int vkey);

    void Reset();

private:
    static constexpr size_t kVirtualKeyCount = 256;

    bool IsTracked(int vkey) const {
        return vkey >= 0 && static_cast<size_t>(vkey) < kVirtualKeyCount;
    }

    bool down_[kVirtualKeyCount] = {};
    bool swallowedDown_[kVirtualKeyCount] = {};
};
