#pragma once

#include "common/ipc/shared_defs.h"

#include <atomic>
#include <cstdint>

namespace ce::media_end {

enum class Reason : uint8_t {
    None = 0,
    OutputFailed = 1,
    SourceContractChanged = 2,
    VideoOutputFailed = 3,
    OutputSpoolExhausted = 4,
};

inline const char* ReasonName(Reason reason) {
    switch (reason) {
        case Reason::None:
            return "none";
        case Reason::OutputFailed:
            return "output_failed";
        case Reason::SourceContractChanged:
            return "source_contract_changed";
        case Reason::VideoOutputFailed:
            return "video_output_failed";
        case Reason::OutputSpoolExhausted:
            return "output_spool_exhausted";
    }
    return "unknown";
}

struct Notice {
    Reason reason = Reason::None;
    uint64_t liveSinceMs = 0;
};

inline constexpr uint64_t kLiveStampMask = (uint64_t{1} << 56) - 1;

inline constexpr uint64_t Encode(Reason reason, uint64_t liveSinceMs) {
    return ((liveSinceMs & kLiveStampMask) << 8) | static_cast<uint8_t>(reason);
}

inline constexpr Notice Decode(uint64_t value) {
    return Notice{static_cast<Reason>(value & 0xFF), value >> 8};
}

inline constexpr bool EndsRequest(const Notice& notice, uint64_t requestStartedMs) {
    return notice.reason != Reason::None && notice.liveSinceMs != 0 && notice.liveSinceMs >= requestStartedMs;
}

inline void RequestStop(CaptureState& state, Reason reason, uint64_t nowMs) {
    const int64_t liveSince = state.recordingStartTime.load(std::memory_order_acquire);
    if (liveSince > 0) {
        const uint64_t notice = Encode(reason, static_cast<uint64_t>(liveSince));
        uint64_t current = state.mediaEndedRecording.load(std::memory_order_acquire);
        while (Decode(current).liveSinceMs != Decode(notice).liveSinceMs &&
               !state.mediaEndedRecording.compare_exchange_weak(current, notice, std::memory_order_acq_rel,
                                                                std::memory_order_acquire)) {
        }
        state.notificationType.store(static_cast<uint32_t>(OverlayNotificationType::RecordingFinalizing),
                                     std::memory_order_release);
        state.notificationExpiry.store(nowMs + 60000ULL, std::memory_order_release);
    }
    state.cmdStopRecording.store(true, std::memory_order_release);
}

}
