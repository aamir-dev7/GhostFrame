#pragma once

#include <windows.h>

#include <cstdint>

namespace ce::keyboard_hook {

inline constexpr DWORD kDefaultLowLevelHooksTimeoutMs = 300;

inline constexpr DWORD kMaxLowLevelHooksTimeoutMs = 1000;

inline DWORD ResolveLowLevelHooksTimeoutMs(bool configured, DWORD configuredMs) {
    if (!configured || configuredMs == 0)
        return kDefaultLowLevelHooksTimeoutMs;
    return configuredMs < kMaxLowLevelHooksTimeoutMs ? configuredMs : kMaxLowLevelHooksTimeoutMs;
}

inline DWORD CallbackAgeMs(DWORD eventTimeMs, DWORD nowMs) {
    const int32_t age = static_cast<int32_t>(nowMs - eventTimeMs);
    return age > 0 ? static_cast<DWORD>(age) : 0;
}

inline bool IsPastSystemTimeout(DWORD ageMs, DWORD timeoutMs) {
    return ageMs >= timeoutMs;
}

inline bool ShouldRearmAfterCallback(DWORD ageMs, DWORD timeoutMs, bool injected) {
    if (injected)
        return false;
    return static_cast<uint64_t>(ageMs) * 2u >= static_cast<uint64_t>(timeoutMs);
}

}
