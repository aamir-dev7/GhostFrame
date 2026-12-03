#pragma once

#include <cstdint>

namespace ce::audio {

struct StreamRecoveryConfig {
    uint64_t firstPacketEventFallbackMs = 1000;
    uint64_t silentStallReactivateMs = 10000;
    uint64_t baseBackoffMs = 1000;
    uint64_t maxBackoffMs = 30000;
};

inline bool ShouldFallbackUnqualifiedEventCapture(bool eventDriven, bool activationQualified,
                                                  uint64_t activationElapsedMs, const StreamRecoveryConfig& cfg) {
    return eventDriven && !activationQualified && activationElapsedMs >= cfg.firstPacketEventFallbackMs;
}

inline bool IsFatalWasapiStreamError(long hr) {
    if (hr >= 0) {
        return false;
    }
    switch (static_cast<uint32_t>(hr)) {
        case 0x88890001u:
        case 0x88890004u:
        case 0x8889000fu:
        case 0x88890010u:
        case 0x88890026u:
            return true;
        default:
            return false;
    }
}

inline uint64_t NextRecoveryBackoffMs(uint64_t currentBackoffMs, const StreamRecoveryConfig& cfg) {
    if (currentBackoffMs == 0) {
        return cfg.baseBackoffMs;
    }
    const uint64_t doubled = currentBackoffMs * 2;
    return doubled > cfg.maxBackoffMs ? cfg.maxBackoffMs : doubled;
}

inline bool RecoveryBackoffElapsed(uint64_t nowMs, uint64_t lastReactivateTickMs, uint64_t currentBackoffMs) {
    if (lastReactivateTickMs == 0) {
        return true;
    }
    if (nowMs < lastReactivateTickMs) {
        return false;
    }
    return (nowMs - lastReactivateTickMs) >= currentBackoffMs;
}

inline bool ShouldReactivateForSilentStall(bool activationQualified, uint64_t nowMs, uint64_t lastPacketTickMs,
                                           uint64_t lastReactivateTickMs, uint64_t currentBackoffMs,
                                           const StreamRecoveryConfig& cfg) {
    if (!activationQualified) {
        return false;
    }
    if (nowMs < lastPacketTickMs) {
        return false;
    }
    if ((nowMs - lastPacketTickMs) < cfg.silentStallReactivateMs) {
        return false;
    }
    return RecoveryBackoffElapsed(nowMs, lastReactivateTickMs, currentBackoffMs);
}

inline bool IsFollowedDefaultDeviceChange(bool followsDefault, bool isLoopback, int flow, int role) {
    constexpr int kRender = 0;
    constexpr int kCapture = 1;
    constexpr int kConsole = 0;
    return followsDefault && role == kConsole && flow == (isLoopback ? kRender : kCapture);
}

enum class EndpointSelection {
    UseDefaultDevice,
    UseRequestedDevice,
    WaitForRequestedDevice,
};

inline EndpointSelection SelectCaptureEndpoint(bool explicitDeviceRequested, bool requestedDeviceActive) {
    if (!explicitDeviceRequested) {
        return EndpointSelection::UseDefaultDevice;
    }
    return requestedDeviceActive ? EndpointSelection::UseRequestedDevice : EndpointSelection::WaitForRequestedDevice;
}

inline bool ShouldSwitchToNewDefaultEndpoint(bool haveLiveClient, const wchar_t* activeEndpointId,
                                             const wchar_t* defaultEndpointId) {
    if (!defaultEndpointId || defaultEndpointId[0] == L'\0') {
        return false;
    }
    if (!haveLiveClient || !activeEndpointId) {
        return true;
    }
    for (size_t i = 0;; ++i) {
        if (activeEndpointId[i] != defaultEndpointId[i]) {
            return true;
        }
        if (activeEndpointId[i] == L'\0') {
            return false;
        }
    }
}

}
