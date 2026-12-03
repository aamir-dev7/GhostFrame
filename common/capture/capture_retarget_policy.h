#pragma once

#include <atomic>
#include <cstdint>

#include "common/capture/capture_policy/constants.h"

namespace ce::capture_retarget {

enum class TargetOrigin : uint8_t {
    kAutoMonitor = 0,
    kWindowTarget,
    kExplicitMonitor,
};

constexpr const char* TargetOriginName(TargetOrigin origin) {
    switch (origin) {
        case TargetOrigin::kWindowTarget:
            return "window-target";
        case TargetOrigin::kExplicitMonitor:
            return "explicit-monitor";
        case TargetOrigin::kAutoMonitor:
            return "auto-monitor";
    }
    return "unknown";
}

enum class RetargetSelector : uint8_t {
    kStopRecording = 0,
    kPinnedMonitorId,
    kAutoMonitor,
};

constexpr RetargetSelector SelectSourceLossRetarget(TargetOrigin origin, bool pinnedMonitorIdAvailable) {
    if (pinnedMonitorIdAvailable) {
        return RetargetSelector::kPinnedMonitorId;
    }
    return origin == TargetOrigin::kAutoMonitor ? RetargetSelector::kAutoMonitor
                                                : RetargetSelector::kStopRecording;
}

constexpr bool ShouldRollBackFailedRetarget(bool recordingLive, bool requestedSourceLost) {
    return !(recordingLive && requestedSourceLost);
}

enum class SourceLossRecovery : uint8_t {
    kNone = 0,
    kContinue,
    kStopDegraded,
};

constexpr SourceLossRecovery SelectSourceLossRecovery(bool recordingLive, bool requestedSourceLost,
                                                      bool rollbackRestored) {
    if (!recordingLive) {
        return SourceLossRecovery::kNone;
    }
    if (requestedSourceLost || !rollbackRestored) {
        return SourceLossRecovery::kStopDegraded;
    }
    return SourceLossRecovery::kContinue;
}

constexpr uint32_t kSourceLossHealthFlags = ce::capture_policy::kRecordingHealthFlagVideoDegraded;

inline void ResetSourceLossHealth(std::atomic<uint32_t>& latch) {
    latch.store(0, std::memory_order_release);
}

inline uint32_t WithLatchedSourceLossHealth(const std::atomic<uint32_t>& latch, uint32_t flags) {
    return flags | (latch.load(std::memory_order_acquire) & ce::capture_policy::kRecordingHealthLatchedMask);
}

inline void RecordSourceLossHealth(std::atomic<uint32_t>& latch, std::atomic<uint32_t>& sessionHealthFlags,
                                   std::atomic<uint32_t>* sharedHealthFlags) {
    latch.fetch_or(kSourceLossHealthFlags, std::memory_order_release);
    sessionHealthFlags.fetch_or(kSourceLossHealthFlags, std::memory_order_release);
    if (sharedHealthFlags) {
        sharedHealthFlags->fetch_or(kSourceLossHealthFlags, std::memory_order_release);
    }
}

inline void PublishLatchedSourceLossHealth(const std::atomic<uint32_t>& latch,
                                           std::atomic<uint32_t>& sessionHealthFlags,
                                           std::atomic<uint32_t>* sharedHealthFlags) {
    const uint32_t latched = latch.load(std::memory_order_acquire) & ce::capture_policy::kRecordingHealthLatchedMask;
    if (latched == 0) {
        return;
    }
    sessionHealthFlags.fetch_or(latched, std::memory_order_release);
    if (sharedHealthFlags) {
        sharedHealthFlags->fetch_or(latched, std::memory_order_release);
    }
}

enum class SourceFormatFamily : uint8_t {
    kOther = 0,
    kEightBit,
    kTenBit,
    kFloat16,
};

constexpr bool SourceFormatFamilyContradictsHdrContract(SourceFormatFamily delivered, SourceFormatFamily expected,
                                                       bool captureIsHdr) {
    if (delivered == SourceFormatFamily::kOther || expected == SourceFormatFamily::kOther) {
        return false;
    }
    if (captureIsHdr) {
        return delivered != SourceFormatFamily::kFloat16;
    }
    return delivered == SourceFormatFamily::kFloat16 && expected != SourceFormatFamily::kFloat16;
}

}
