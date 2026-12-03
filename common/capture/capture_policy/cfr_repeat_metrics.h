#pragma once

#include <stddef.h>
#include <stdint.h>
#include <algorithm>

#include "ingress_and_active_delay.h"

namespace ce::capture_policy {

struct WgcCfrRepeatLowerBound {
    uint32_t unavoidableRepeats = 0;
    uint32_t excessRepeats = 0;
    uint32_t excessPermille = 0;
};

inline WgcCfrRepeatLowerBound EstimateWgcCfrSourceRepeatLowerBound(uint32_t outputTicks, uint32_t uniqueSourceFrames,
                                                                   uint32_t actualRepeats) {
    WgcCfrRepeatLowerBound result{};
    if (outputTicks == 0) {
        return result;
    }

    const uint32_t usableSourceFrames = std::min(outputTicks, uniqueSourceFrames);
    result.unavoidableRepeats = outputTicks - usableSourceFrames;
    result.excessRepeats = actualRepeats > result.unavoidableRepeats ? (actualRepeats - result.unavoidableRepeats) : 0;
    result.excessPermille =
        static_cast<uint32_t>((static_cast<uint64_t>(result.excessRepeats) * 1000ull) / outputTicks);
    return result;
}

inline bool IsWgcCfrSmoothnessNotMaximal(uint32_t totalOutputTicks, uint32_t excessRepeats, uint32_t policyAddedRepeats,
                                         uint32_t excessRepeatClusterMaxTicks, uint32_t postSelectionRejectedSync,
                                         uint32_t startupReserveIngressDrops = 0) {
    if (postSelectionRejectedSync > 0 || startupReserveIngressDrops > 0) {
        return true;
    }
    if (excessRepeatClusterMaxTicks >= kWgcCfrSmoothnessExcessRepeatClusterFaultTicks) {
        return true;
    }
    if (policyAddedRepeats >= kWgcCfrSmoothnessExcessRepeatFaultMinCount) {
        return true;
    }
    if (totalOutputTicks > 0 && policyAddedRepeats >= kWgcCfrSmoothnessPolicyRepeatNoticeMinCount) {
        const uint64_t policyPermille =
            (static_cast<uint64_t>(policyAddedRepeats) * 1000ull) / static_cast<uint64_t>(totalOutputTicks);
        if (policyPermille >= kWgcCfrSmoothnessPolicyRepeatNoticePermille) {
            return true;
        }
    }
    if (totalOutputTicks == 0 || excessRepeats < kWgcCfrSmoothnessExcessRepeatFaultMinCount) {
        return false;
    }
    const uint64_t excessPermille =
        (static_cast<uint64_t>(excessRepeats) * 1000ull) / static_cast<uint64_t>(totalOutputTicks);
    return excessPermille >= kWgcCfrSmoothnessExcessRepeatFaultPermille;
}

inline bool IsWgcDelayReservoirBelowLowWater(size_t bufferedFrames, int64_t contentDelayQpc,
                                             int64_t targetIntervalTicks) {
    const uint32_t lowWaterFrames = GetWgcDelayReservoirLowWaterFrames(contentDelayQpc, targetIntervalTicks);
    return lowWaterFrames > 0 && bufferedFrames < lowWaterFrames;
}

inline bool IsWgcDelayReservoirRecovered(size_t bufferedFrames, int64_t contentDelayQpc, int64_t targetIntervalTicks) {
    const uint32_t targetFrames = GetWgcDelayReservoirTargetFrames(contentDelayQpc, targetIntervalTicks);
    return targetFrames == 0 || bufferedFrames >= targetFrames;
}

inline bool ShouldPreserveWgcStartupPartialReserve(size_t candidateCount, int64_t reserveSpanQpc,
                                                   bool contentDelayActive, bool waitTimedOut) {
    return contentDelayActive && waitTimedOut && candidateCount > 1 && reserveSpanQpc > 0;
}

inline bool IsWgcFrameWithinLiveVisualDebtWindow(int64_t frameSelectionQpc, int64_t liveNowQpc,
                                                 int64_t targetIntervalTicks, int64_t qpcTicksPerSecond,
                                                 bool encoderLimitedSmoothnessMode = false,
                                                 int64_t intentionalContentDelayQpc = 0) {
    if (frameSelectionQpc <= 0) {
        return true;
    }

    const int64_t visualDebtFloorQpc = GetWgcLiveVisualDebtFloorQpcForMode(
        liveNowQpc, targetIntervalTicks, qpcTicksPerSecond, encoderLimitedSmoothnessMode, intentionalContentDelayQpc);
    return visualDebtFloorQpc <= 0 || frameSelectionQpc >= visualDebtFloorQpc;
}

inline bool ShouldUseFreshWgcCatchupFrame(int64_t frameSelectionQpc, int64_t rawFrameSelectionQpc,
                                          int64_t sourceFrameQpc, int64_t selectionTargetQpc,
                                          int64_t lastEmittedSelectionQpc, int64_t lastEmittedSourceQpc,
                                          int64_t targetIntervalTicks) {
    if (frameSelectionQpc <= 0 || sourceFrameQpc <= 0 || selectionTargetQpc <= 0 || targetIntervalTicks <= 0) {
        return false;
    }
    if ((lastEmittedSelectionQpc > 0 && frameSelectionQpc <= lastEmittedSelectionQpc) ||
        (lastEmittedSourceQpc > 0 && sourceFrameQpc <= lastEmittedSourceQpc)) {
        return false;
    }

    const uint64_t selectionDistance = frameSelectionQpc >= selectionTargetQpc
                                           ? static_cast<uint64_t>(frameSelectionQpc - selectionTargetQpc)
                                           : static_cast<uint64_t>(selectionTargetQpc - frameSelectionQpc);
    const uint64_t nearestTolerance = static_cast<uint64_t>(std::max<int64_t>(1, targetIntervalTicks / 2));
    if (selectionDistance > nearestTolerance) {
        return false;
    }
    if (rawFrameSelectionQpc > 0) {
        const uint64_t rawDistance = rawFrameSelectionQpc >= selectionTargetQpc
                                         ? static_cast<uint64_t>(rawFrameSelectionQpc - selectionTargetQpc)
                                         : static_cast<uint64_t>(selectionTargetQpc - rawFrameSelectionQpc);
        if (rawDistance > static_cast<uint64_t>(targetIntervalTicks)) {
            return false;
        }
    }
    return true;
}

inline bool ShouldKeepWgcFrameForStopDrain(int64_t sourceFrameQpc, int64_t stopQpc) {
    if (sourceFrameQpc <= 0 || stopQpc <= 0) {
        return true;
    }

    return sourceFrameQpc <= stopQpc;
}

inline int64_t GetWgcMinimumFreshTimestampQpc(int64_t lastEmittedSourceQpc, int64_t scheduledSampleQpc,
                                              int64_t targetIntervalTicks, bool lowSourceMode) {
    int64_t minFreshTimestampQpc = lastEmittedSourceQpc > 0 ? (lastEmittedSourceQpc + 1) : 0;
    const int64_t maxSelectionLagQpc = GetWgcMaxSelectionLagQpc(targetIntervalTicks, lowSourceMode);
    if (scheduledSampleQpc > 0 && maxSelectionLagQpc > 0) {
        minFreshTimestampQpc = std::max(minFreshTimestampQpc, scheduledSampleQpc - maxSelectionLagQpc);
    }
    return minFreshTimestampQpc;
}

inline int64_t GetWgcStaleUniqueFallbackMinTimestampQpc(int64_t lastEmittedSourceQpc, int64_t selectionTargetQpc,
                                                        int64_t targetIntervalTicks, bool lowSourceMode,
                                                        bool deepUnderfeed) {
    int64_t minTimestampQpc = lastEmittedSourceQpc > 0 ? (lastEmittedSourceQpc + 1) : 0;
    const int64_t maxSelectionLagQpc = GetWgcMaxSelectionLagQpc(targetIntervalTicks, lowSourceMode);
    if (selectionTargetQpc > 0 && maxSelectionLagQpc > 0 && targetIntervalTicks > 0) {
        const int64_t extraLagTicks = deepUnderfeed ? static_cast<int64_t>(kWgcDeepUnderfeedStaleFallbackLagTicks) : 1;
        minTimestampQpc =
            std::max(minTimestampQpc, selectionTargetQpc - maxSelectionLagQpc - (targetIntervalTicks * extraLagTicks));
    }
    return minTimestampQpc;
}

inline bool IsWgcTimestampFreshEnough(int64_t frameTimestampQpc, int64_t minFreshTimestampQpc) {
    return frameTimestampQpc > 0 && (minFreshTimestampQpc <= 0 || frameTimestampQpc >= minFreshTimestampQpc);
}

inline bool ShouldPreferEarlierFreshWgcFrameToPreserveReserve(int64_t earlierFrameTimestampQpc,
                                                              int64_t selectedFrameTimestampQpc,
                                                              int64_t selectionTargetQpc, int64_t targetIntervalTicks,
                                                              bool reservePressureActive, bool lowSourceMode,
                                                              bool deepUnderfeed, bool liveRecoveryMode = false) {
    if (earlierFrameTimestampQpc <= 0 || selectedFrameTimestampQpc <= 0 || selectionTargetQpc <= 0 ||
        targetIntervalTicks <= 0) {
        return false;
    }

    if (liveRecoveryMode) {
        return false;
    }

    if (reservePressureActive || lowSourceMode) {
        return false;
    }

    const int64_t earlierDistance = earlierFrameTimestampQpc >= selectionTargetQpc
                                        ? (earlierFrameTimestampQpc - selectionTargetQpc)
                                        : (selectionTargetQpc - earlierFrameTimestampQpc);
    const int64_t selectedDistance = selectedFrameTimestampQpc >= selectionTargetQpc
                                         ? (selectedFrameTimestampQpc - selectionTargetQpc)
                                         : (selectionTargetQpc - selectedFrameTimestampQpc);
    const uint32_t biasPermille = deepUnderfeed                              ? kWgcDeepUnderfeedReserveBiasPermille
                                  : (reservePressureActive || lowSourceMode) ? kWgcReserveFragileBiasPermille
                                                                             : kWgcReserveBiasPermille;
    const int64_t reserveBiasQpc =
        std::max<int64_t>((targetIntervalTicks * static_cast<int64_t>(biasPermille)) / 1000, 1);
    return earlierDistance <= (selectedDistance + reserveBiasQpc);
}

inline bool IsWgcActiveDelayUniformCadenceMode(bool selectionDelayApplied, bool uniformCadenceConfigEnabled) {
    return selectionDelayApplied && uniformCadenceConfigEnabled;
}

struct WgcActiveDelayPaceResult {
    bool advance = false;
    uint32_t dropBeforeAdvance = 0;
    uint32_t capDrops = 0;
    double creditConsumed = 0.0;
};

inline size_t GetWgcActiveDelayPaceMaxDepthFrames(int64_t contentDelayQpc, int64_t targetIntervalTicks) {
    const uint32_t targetFrames = GetWgcDelayReservoirTargetFrames(contentDelayQpc, targetIntervalTicks);
    const size_t target = targetFrames > 0 ? static_cast<size_t>(targetFrames) : 1u;
    return target + static_cast<size_t>(kWgcActiveDelayPaceMaxExcessFrames);
}

inline WgcActiveDelayPaceResult DecideWgcActiveDelayPace(double creditAfterIncrement, size_t bufferedFrames,
                                                         size_t floorFrames, size_t maxDepthFrames) {
    WgcActiveDelayPaceResult result;
    size_t available = bufferedFrames;
    const size_t depthCap = std::max(maxDepthFrames, floorFrames + 1);
    while (available > depthCap) {
        ++result.dropBeforeAdvance;
        ++result.capDrops;
        --available;
    }
    while ((creditAfterIncrement - result.creditConsumed) >= 2.0 && available > floorFrames + 1) {
        ++result.dropBeforeAdvance;
        --available;
        result.creditConsumed += 1.0;
    }
    if ((creditAfterIncrement - result.creditConsumed) >= 1.0 && available > floorFrames) {
        result.advance = true;
        result.creditConsumed += 1.0;
    }
    return result;
}

inline size_t GetWgcActiveDelayPaceFloorFrames(int64_t contentDelayQpc, int64_t targetIntervalTicks) {
    const uint32_t delayFrames = GetWgcDelayReservoirDelayFrames(contentDelayQpc, targetIntervalTicks);
    return delayFrames > 0 ? static_cast<size_t>(delayFrames) : 1u;
}

inline bool ShouldPreferEarlierFreshWgcFrameForReserveDefense(int64_t earlierFrameTimestampQpc,
                                                              int64_t selectedFrameTimestampQpc,
                                                              int64_t selectionTargetQpc, int64_t targetIntervalTicks,
                                                              bool reservePressureActive, bool lowSourceMode,
                                                              bool deepUnderfeed, bool liveRecoveryMode,
                                                              bool uniformCadenceMode) {
    if (uniformCadenceMode) {
        return false;
    }
    return ShouldPreferEarlierFreshWgcFrameToPreserveReserve(
        earlierFrameTimestampQpc, selectedFrameTimestampQpc, selectionTargetQpc, targetIntervalTicks,
        reservePressureActive, lowSourceMode, deepUnderfeed, liveRecoveryMode);
}

}
