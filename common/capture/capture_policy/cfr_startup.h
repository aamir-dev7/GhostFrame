#pragma once

#include <stddef.h>
#include <stdint.h>
#include <algorithm>
#include <vector>

#include "common/capture/cfr_rational_grid.h"
#include "cfr_scheduling.h"

namespace ce::capture_policy {

inline double GetEncoderSustainableOutputFps(double encodeMs) {
    if (encodeMs <= 0.0) {
        return 0.0;
    }

    return 1000.0 / encodeMs;
}

inline double GetInjectCfrServiceMsPerOutputTick(double cycleMs, uint32_t outputTicks) {
    if (cycleMs <= 0.0 || outputTicks == 0) {
        return 0.0;
    }

    return cycleMs / static_cast<double>(outputTicks);
}

inline int64_t GetNextCfrOutputQpc(int64_t liveStartQpc, uint64_t liveTicksOutput, int64_t qpcFrequency, int fps,
                                   int64_t fallbackQpc) {
    if (liveStartQpc <= 0) {
        return fallbackQpc;
    }

    return ce::cfr_grid::GetSlotQpc(liveStartQpc, liveTicksOutput, qpcFrequency, fps, fallbackQpc);
}

inline int64_t GetNextInjectCfrOutputQpc(int64_t liveStartQpc, uint64_t liveTicksOutput, int64_t qpcFrequency,
                                         int fps, int64_t fallbackQpc) {
    return GetNextCfrOutputQpc(liveStartQpc, liveTicksOutput, qpcFrequency, fps, fallbackQpc);
}

inline bool ShouldAdvanceWakeDeadlineForCfrCatchupTick(bool useScreenGrab, bool injectRecoveryActive) {
    return !useScreenGrab && !injectRecoveryActive;
}

inline bool GetInjectCfrRecoveryActive(bool wasActive, bool recordingOutputLive, bool useVFR,
                                       uint32_t outputShortfallTicks) {
    if (!recordingOutputLive || useVFR) {
        return false;
    }

    if (wasActive) {
        return outputShortfallTicks > kInjectCfrRecoveryExitShortfallTicks;
    }

    return outputShortfallTicks >= kCfrShortfallForceCatchupThresholdTicks;
}

inline uint32_t GetInjectCfrCatchupTicksThisLoop(uint32_t outputShortfallTicks, bool recoveryActive,
                                                 bool encoderBottlenecked = false) {
    if (!recoveryActive || outputShortfallTicks <= kInjectCfrRecoveryExitShortfallTicks || encoderBottlenecked) {
        return 1u;
    }

    return 2u;
}

inline bool ShouldUseFreshInjectCatchup(bool useVFR, bool encoderBottlenecked, bool encoderActivelyTooSlow,
                                        size_t bufferedInjectFrames, size_t minBufferedInjectFrames,
                                        uint32_t outputShortfallTicks, bool recoveryActive) {
    if (useVFR || encoderBottlenecked || encoderActivelyTooSlow) {
        return false;
    }

    if (!recoveryActive || outputShortfallTicks <= kInjectCfrRecoveryExitShortfallTicks) {
        return false;
    }

    if (bufferedInjectFrames <= minBufferedInjectFrames) {
        return false;
    }

    return true;
}

inline bool IsInjectFrameFreshAfterLastEmission(int64_t frameTimestampQpc, int64_t lastEmittedSourceQpc) {
    return frameTimestampQpc > 0 && (lastEmittedSourceQpc <= 0 || frameTimestampQpc > lastEmittedSourceQpc);
}

inline bool ShouldAllowBgra8WgcFallback(bool explicitTenBitVideo, bool hdrCapture) {
    return !explicitTenBitVideo && !hdrCapture;
}

inline bool ShouldUseWgcCfrStartupSyncBarrier(bool useScreenGrab, bool useVfr, int64_t targetIntervalTicks) {
    return useScreenGrab && !useVfr && targetIntervalTicks > 0;
}

inline int64_t GetWgcCfrStartupPreLiveDelayTicks(int64_t targetIntervalTicks) {
    // Two frames is all the capture needs to have a steady cadence before the
    // first encoded frame; the barrier drops everything before it, so waiting
    // for 24 frames bought nothing but a ~2 s "Starting" delay at 100 Hz.
    return targetIntervalTicks > 0 ? (targetIntervalTicks * 2) : 0;
}

inline uint32_t GetWgcFrameCountForDurationMs(uint32_t fps, uint32_t durationMs) {
    if (fps == 0 || durationMs == 0) {
        return 0;
    }
    const uint64_t frames = (static_cast<uint64_t>(fps) * static_cast<uint64_t>(durationMs) + 999ull) / 1000ull;
    return frames > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(frames);
}

inline bool ShouldAttemptWgcStartupSmoothnessBuffer(bool enabled, bool useVfr, bool avContentDelayActive,
                                                    int64_t targetIntervalTicks, uint32_t retainedExtraFrames) {
    return enabled && !useVfr && avContentDelayActive && targetIntervalTicks > 0 && retainedExtraFrames > 0;
}

inline int64_t GetWgcStartupSmoothnessTargetDelayQpc(uint32_t retainedExtraFrames, int64_t targetIntervalTicks,
                                                     uint32_t outputFps = 0, uint32_t maxSmoothnessMs = 0) {
    if (retainedExtraFrames == 0 || targetIntervalTicks <= 0) {
        return 0;
    }
    uint32_t targetFrames = retainedExtraFrames;
    const uint32_t configuredDelayFrames = GetWgcFrameCountForDurationMs(outputFps, maxSmoothnessMs);
    if (configuredDelayFrames > 0) {
        targetFrames = std::min(targetFrames, configuredDelayFrames);
    }
    const uint64_t targetDelay = static_cast<uint64_t>(targetFrames) * static_cast<uint64_t>(targetIntervalTicks);
    return targetDelay > static_cast<uint64_t>(INT64_MAX) ? INT64_MAX : static_cast<int64_t>(targetDelay);
}

inline int64_t GetWgcStartupReserveWaitBudgetQpc(int64_t startupContentDelayTargetQpc, int64_t targetIntervalTicks,
                                                 int64_t smoothnessTargetDelayQpc, bool smoothnessStartupAttempted,
                                                 int64_t qpcTicksPerSecond = 0) {
    if (startupContentDelayTargetQpc <= 0 || targetIntervalTicks <= 0) {
        return 0;
    }

    const auto saturatingAdd = [](int64_t lhs, int64_t rhs) -> int64_t {
        return lhs > INT64_MAX - rhs ? INT64_MAX : lhs + rhs;
    };
    const auto saturatingMul = [](int64_t lhs, int64_t rhs) -> int64_t {
        return rhs > 0 && lhs > INT64_MAX / rhs ? INT64_MAX : lhs * rhs;
    };

    const int64_t baseBudget = saturatingAdd(startupContentDelayTargetQpc, saturatingMul(targetIntervalTicks, 2));
    if (!smoothnessStartupAttempted || smoothnessTargetDelayQpc <= 0) {
        return baseBudget;
    }

    const int64_t smoothnessSlack = saturatingAdd(smoothnessTargetDelayQpc, saturatingMul(targetIntervalTicks, 4));
    const int64_t smoothnessBudget = saturatingAdd(startupContentDelayTargetQpc, smoothnessSlack);
    const int64_t computedBudget = std::max(baseBudget, smoothnessBudget);
    return qpcTicksPerSecond > 0 ? qpcTicksPerSecond : computedBudget;
}

inline int64_t SelectWgcStartupSmoothnessExtraDelayQpc(int64_t actualStartupDelayQpc, int64_t avContentDelayQpc,
                                                       int64_t smoothnessTargetDelayQpc) {
    if (actualStartupDelayQpc <= avContentDelayQpc || smoothnessTargetDelayQpc <= 0) {
        return 0;
    }

    return std::clamp<int64_t>(actualStartupDelayQpc - avContentDelayQpc, 0, smoothnessTargetDelayQpc);
}

inline int64_t ResolveWgcStartupSmoothnessActiveDelayQpc(int64_t pileupExtraDelayQpc, int64_t jitterFloorDelayQpc,
                                                         bool startupUnderfed, bool sourceAtOrAboveCfrTarget) {
    if (!startupUnderfed || !sourceAtOrAboveCfrTarget || jitterFloorDelayQpc <= 0) {
        return pileupExtraDelayQpc;
    }
    return std::min(pileupExtraDelayQpc, jitterFloorDelayQpc);
}

inline bool IsWgcStartupCandidateCadenceAtOrAboveCfrTarget(size_t candidateCount, int64_t candidateSpanQpc,
                                                           int64_t targetIntervalQpc) {
    if (candidateCount < 3 || candidateSpanQpc <= 0 || targetIntervalQpc <= 0) {
        return false;
    }

    const int64_t intervalCount = static_cast<int64_t>(candidateCount - 1);
    const int64_t averageIntervalQpc = candidateSpanQpc / intervalCount;
    const int64_t remainder = candidateSpanQpc % intervalCount;
    const int64_t roundedUpAverageIntervalQpc = averageIntervalQpc + (remainder != 0 ? 1 : 0);
    return roundedUpAverageIntervalQpc <= targetIntervalQpc;
}

inline int64_t GetWgcStartupBarrierQpc(int64_t nowQpc, int64_t targetIntervalTicks) {
    if (nowQpc <= 0 || targetIntervalTicks <= 0) {
        return nowQpc;
    }

    return nowQpc + targetIntervalTicks;
}

inline int64_t GetWgcStartupAudioAnchorQpc(int64_t videoFrameQpc, int64_t contentDelayQpc) {
    if (videoFrameQpc <= 0 || contentDelayQpc <= 0) {
        return videoFrameQpc;
    }
    if (videoFrameQpc > INT64_MAX - contentDelayQpc) {
        return videoFrameQpc;
    }
    return videoFrameQpc + contentDelayQpc;
}

struct CfrTimelineStartContract {
    int64_t videoOriginQpc = 0;
    int64_t liveQpc = 0;
    int64_t renderLoopbackLatencyQpc = 0;
    int64_t contentDelayQpc = 0;
    int64_t smoothnessReserveQpc = 0;
    int64_t audioAnchorQpc = 0;
    bool valid = false;
};

inline CfrTimelineStartContract BuildCfrTimelineStartContract(int64_t videoOriginQpc, int64_t liveQpc,
                                                              int64_t renderLoopbackLatencyQpc) {
    CfrTimelineStartContract contract;
    contract.videoOriginQpc = videoOriginQpc;
    contract.liveQpc = liveQpc;
    contract.renderLoopbackLatencyQpc = renderLoopbackLatencyQpc;
    if (videoOriginQpc <= 0 || liveQpc < videoOriginQpc || renderLoopbackLatencyQpc < 0 ||
        videoOriginQpc > INT64_MAX - renderLoopbackLatencyQpc) {
        return contract;
    }

    contract.contentDelayQpc = liveQpc - videoOriginQpc;
    if (contract.contentDelayQpc < renderLoopbackLatencyQpc) {
        return contract;
    }
    contract.smoothnessReserveQpc = contract.contentDelayQpc - renderLoopbackLatencyQpc;
    contract.audioAnchorQpc = videoOriginQpc + renderLoopbackLatencyQpc;
    contract.valid = true;
    return contract;
}

inline CfrTimelineStartContract BuildWallAnchoredCfrTimelineStartContract(int64_t liveQpc, int64_t contentDelayQpc,
                                                                          int64_t renderLoopbackLatencyQpc) {
    if (liveQpc <= 0 || contentDelayQpc < 0 || contentDelayQpc < renderLoopbackLatencyQpc ||
        liveQpc <= contentDelayQpc) {
        return {};
    }
    return BuildCfrTimelineStartContract(liveQpc - contentDelayQpc, liveQpc, renderLoopbackLatencyQpc);
}

inline CfrTimelineStartContract RebaseCfrTimelineStartContract(const CfrTimelineStartContract& contract,
                                                               int64_t videoOriginQpc) {
    if (!contract.valid || videoOriginQpc <= 0 || contract.contentDelayQpc < 0 ||
        videoOriginQpc > INT64_MAX - contract.contentDelayQpc) {
        return {};
    }
    return BuildCfrTimelineStartContract(videoOriginQpc, videoOriginQpc + contract.contentDelayQpc,
                                         contract.renderLoopbackLatencyQpc);
}

inline size_t SelectNearestMonotonicTimestampIndex(const int64_t* timestamps, size_t count, int64_t targetQpc) {
    if (!timestamps || count == 0) {
        return 0;
    }
    size_t bestIndex = 0;
    uint64_t bestDistance = UINT64_MAX;
    bool found = false;
    const auto signedDistance = [](int64_t left, int64_t right) {
        const uint64_t biasedLeft = static_cast<uint64_t>(left) ^ (uint64_t{1} << 63);
        const uint64_t biasedRight = static_cast<uint64_t>(right) ^ (uint64_t{1} << 63);
        return biasedLeft >= biasedRight ? biasedLeft - biasedRight : biasedRight - biasedLeft;
    };
    for (size_t i = 0; i < count; ++i) {
        if (timestamps[i] <= 0) {
            continue;
        }
        const uint64_t distance = signedDistance(timestamps[i], targetQpc);
        if (!found || distance < bestDistance || (distance == bestDistance && timestamps[i] > timestamps[bestIndex])) {
            bestIndex = i;
            bestDistance = distance;
            found = true;
        }
    }
    return bestIndex;
}

struct InjectCfrStartFrameDecision {
    size_t index = 0;
    size_t discardBefore = 0;
    int64_t ageQpc = 0;
    bool hasCandidate = false;
    bool fresh = false;
    bool ready = false;
};

inline InjectCfrStartFrameDecision DecideInjectCfrStartFrame(const int64_t* timestamps, size_t eligibleCount,
                                                             int64_t targetQpc, int64_t leadToleranceQpc,
                                                             int64_t freshnessWindowQpc, bool waitBudgetSpent) {
    InjectCfrStartFrameDecision decision;
    if (!timestamps || eligibleCount == 0 || targetQpc <= 0) {
        return decision;
    }
    const int64_t toleranceQpc = std::max<int64_t>(0, leadToleranceQpc);
    const int64_t latestEligibleQpc = targetQpc <= INT64_MAX - toleranceQpc ? targetQpc + toleranceQpc : INT64_MAX;
    size_t best = 0;
    uint64_t bestDistance = UINT64_MAX;
    bool found = false;
    for (size_t i = 0; i < eligibleCount; ++i) {
        if (timestamps[i] <= 0 || timestamps[i] > latestEligibleQpc) {
            continue;
        }
        const uint64_t distance = timestamps[i] >= targetQpc ? static_cast<uint64_t>(timestamps[i] - targetQpc)
                                                             : static_cast<uint64_t>(targetQpc - timestamps[i]);
        if (!found || distance < bestDistance || (distance == bestDistance && timestamps[i] > timestamps[best])) {
            best = i;
            bestDistance = distance;
            found = true;
        }
    }
    decision.hasCandidate = true;
    decision.discardBefore = found ? best : 0;
    decision.ageQpc = targetQpc - timestamps[decision.discardBefore];
    decision.fresh = decision.ageQpc <= std::max<int64_t>(0, freshnessWindowQpc);
    decision.ready = decision.fresh || waitBudgetSpent;
    return decision;
}

struct InjectCfrLiveAnchor {
    int64_t anchorQpc = 0;
    int64_t commitLatenessQpc = 0;
    bool atSelection = false;
};

inline InjectCfrLiveAnchor ResolveInjectCfrLiveAnchor(int64_t selectionQpc, int64_t commitQpc, int64_t intervalQpc) {
    InjectCfrLiveAnchor anchor;
    anchor.anchorQpc = commitQpc;
    if (selectionQpc <= 0 || commitQpc <= 0 || intervalQpc <= 0 || selectionQpc > commitQpc) {
        return anchor;
    }
    anchor.commitLatenessQpc = commitQpc - selectionQpc;
    anchor.atSelection = anchor.commitLatenessQpc <= intervalQpc;
    anchor.anchorQpc = anchor.atSelection ? selectionQpc : commitQpc - intervalQpc;
    return anchor;
}

struct WgcStartupReserveSelection {
    size_t selectedIndex = 0;
    bool usedDelayReserve = false;
    int64_t targetSelectionQpc = 0;
    int64_t reserveSpanQpc = 0;
    int64_t selectedDelayQpc = 0;
};

inline WgcStartupReserveSelection SelectWgcStartupReserveCandidate(const int64_t* selectionQpcs, size_t count,
                                                                   int64_t contentDelayQpc,
                                                                   int64_t reserveToleranceQpc,
                                                                   uint32_t minimumNewerFrames = 0,
                                                                   int64_t maxExtraDelayQpc = INT64_MAX) {
    WgcStartupReserveSelection result{};
    if (!selectionQpcs || count == 0) {
        return result;
    }

    size_t earliestIndex = 0;
    size_t latestIndex = 0;
    for (size_t i = 1; i < count; ++i) {
        if (selectionQpcs[i] < selectionQpcs[earliestIndex]) {
            earliestIndex = i;
        }
        if (selectionQpcs[i] > selectionQpcs[latestIndex] ||
            (selectionQpcs[i] == selectionQpcs[latestIndex] && i > latestIndex)) {
            latestIndex = i;
        }
    }

    result.selectedIndex = latestIndex;
    const int64_t latestSelectionQpc = selectionQpcs[latestIndex];
    const int64_t earliestSelectionQpc = selectionQpcs[earliestIndex];
    result.reserveSpanQpc = latestSelectionQpc > earliestSelectionQpc ? (latestSelectionQpc - earliestSelectionQpc) : 0;
    if (contentDelayQpc <= 0 || count < 2 || latestSelectionQpc <= 0) {
        return result;
    }

    const int64_t toleranceQpc = std::max<int64_t>(0, reserveToleranceQpc);
    const int64_t requiredSpanQpc = contentDelayQpc > toleranceQpc ? (contentDelayQpc - toleranceQpc) : 0;
    if (result.reserveSpanQpc < requiredSpanQpc) {
        return result;
    }

    const int64_t targetSelectionQpc = latestSelectionQpc - contentDelayQpc;
    if (targetSelectionQpc <= 0) {
        return result;
    }
    result.targetSelectionQpc = targetSelectionQpc;

    const int64_t newestQualifyingQpc = targetSelectionQpc + toleranceQpc;
    size_t bestIndex = count;
    int64_t bestDistanceQpc = INT64_MAX;
    for (size_t i = 0; i < count; ++i) {
        if (i == latestIndex || selectionQpcs[i] <= 0 || selectionQpcs[i] > newestQualifyingQpc) {
            continue;
        }
        if (minimumNewerFrames > 0 && count - i - 1 < minimumNewerFrames) {
            continue;
        }
        const int64_t extraDelayQpc = latestSelectionQpc - selectionQpcs[i] - contentDelayQpc;
        if (extraDelayQpc > std::max<int64_t>(0, maxExtraDelayQpc)) {
            continue;
        }
        const int64_t distanceQpc = selectionQpcs[i] > targetSelectionQpc ? (selectionQpcs[i] - targetSelectionQpc)
                                                                          : (targetSelectionQpc - selectionQpcs[i]);
        if (distanceQpc < bestDistanceQpc ||
            (distanceQpc == bestDistanceQpc && selectionQpcs[i] > selectionQpcs[bestIndex])) {
            bestDistanceQpc = distanceQpc;
            bestIndex = i;
        }
    }

    if (bestIndex < count) {
        result.selectedIndex = bestIndex;
        result.selectedDelayQpc = latestSelectionQpc - selectionQpcs[bestIndex];
        result.usedDelayReserve = true;
    }
    return result;
}

inline uint32_t GetWgcStartupReserveLowWaterFrames(const int64_t* selectionQpcs, size_t count,
                                                   int64_t contentDelayQpc, uint32_t outputLowWaterFrames,
                                                   bool sourceAtOrAboveCfrTarget) {
    if (sourceAtOrAboveCfrTarget || !selectionQpcs || count < 3 || contentDelayQpc <= 0 || outputLowWaterFrames == 0) {
        return outputLowWaterFrames;
    }
    std::vector<int64_t> intervals;
    intervals.reserve(count - 1);
    for (size_t i = 1; i < count; ++i) {
        if (selectionQpcs[i - 1] > 0 && selectionQpcs[i] > selectionQpcs[i - 1]) {
            intervals.push_back(selectionQpcs[i] - selectionQpcs[i - 1]);
        }
    }
    if (intervals.size() < 2) {
        return outputLowWaterFrames;
    }
    const auto median = intervals.begin() + static_cast<std::ptrdiff_t>(intervals.size() / 2);
    std::nth_element(intervals.begin(), median, intervals.end());
    const int64_t sourceFrames = contentDelayQpc / *median;
    const int64_t deliverable = std::max<int64_t>(1, sourceFrames - 1);
    return static_cast<uint32_t>(std::min<int64_t>(outputLowWaterFrames, deliverable));
}

inline uint32_t GetWgcStartupWaitRetainedLimit(uint32_t retainedCap) {
    const uint32_t headroom = static_cast<uint32_t>(kWgcIngressBudgetCreditCapFrames) + 1u;
    return retainedCap - std::min(headroom, retainedCap / 4u);
}

inline bool IsWgcFramePastStartupBarrier(int64_t frameQpc, int64_t startupBarrierQpc) {
    return startupBarrierQpc <= 0 || (frameQpc > 0 && frameQpc >= startupBarrierQpc);
}

inline uint32_t GetWgcCfrProducerTargetFps(uint32_t ) {
    return 0;
}

inline uint32_t EstimateWgcMinUpdateIntervalDeliveryFps(uint32_t sourceFps, uint32_t producerTargetFps) {
    if (sourceFps == 0 || producerTargetFps == 0 || producerTargetFps >= sourceFps) {
        return sourceFps;
    }
    const uint32_t acceptedEvery =
        static_cast<uint32_t>((static_cast<uint64_t>(sourceFps) + static_cast<uint64_t>(producerTargetFps) - 1ull) /
                              static_cast<uint64_t>(producerTargetFps));
    return sourceFps / acceptedEvery;
}

}
