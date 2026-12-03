#pragma once

#include <cstddef>
#include <cstdint>

#include "common/ipc/display_timing_shared.h"
#include "display_timing_correlation.h"

inline bool ShouldCollectDisplayTiming(bool useScreenGrabTarget, FrameTimeSource configuredSource,
                                       bool injectVideoCaptureNeeded, bool systemLatencyRequested = false) {
    return !useScreenGrabTarget &&
           (configuredSource == FrameTimeSource::DisplayChange || injectVideoCaptureNeeded ||
            systemLatencyRequested);
}

inline bool ShouldStartOverlayDisplayTiming(bool showOverlay, bool showSystemLatency) {
    return showOverlay && showSystemLatency;
}

inline constexpr int64_t kMaxSubmitToCompletionUs = 1'000'000;
inline constexpr int64_t kInputRetrievalBurstGapUs = 500;

inline bool IsPlausibleSubmitCompletion(int64_t submitTimestamp, int64_t completionTimestamp, int64_t maxAge) {
    if (completionTimestamp < submitTimestamp)
        return false;
    return maxAge <= 0 || completionTimestamp - submitTimestamp <= maxAge;
}

inline constexpr std::size_t kNoPendingDisplayPresent = static_cast<std::size_t>(-1);

inline std::size_t SelectDisplaySubmissionPresent(const uint32_t* pendingThreadIds, std::size_t pendingCount,
                                                  uint32_t submittingThreadId) {
    if (pendingCount == 0 || !pendingThreadIds)
        return kNoPendingDisplayPresent;
    for (std::size_t i = 0; i < pendingCount; ++i) {
        if (pendingThreadIds[i] == submittingThreadId)
            return i;
    }
    return 0;
}
