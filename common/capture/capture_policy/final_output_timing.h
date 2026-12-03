#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>

#include "common/ipc/display_timing_shared.h"

namespace ce::capture_policy {

struct FinalOutputTimelineState {
    std::atomic<int64_t> lastTimestampQpc{0};
    std::atomic<int64_t> estimatedIntervalQpc{0};
    std::atomic<int64_t> lastSourcePresentQpc{0};
    std::atomic<int64_t> sourceGroupAuthorityQpc{0};
    std::atomic<uint32_t> callbacksSinceSourcePresent{0};
    std::atomic<bool> sourceGroupIntervalValid{false};
    std::atomic<bool> captureEpochActive{false};
    std::atomic<uint64_t> sourceGroupExpiryCount{0};
    std::atomic<uint64_t> virtualLeadClampCount{0};
    std::atomic<uint64_t> causalAnchorCount{0};
    std::atomic<int64_t> maxCausalAnchorQpc{0};
};

struct FinalOutputCadenceState {
    std::atomic<int64_t> lastCaptureUs{0};
    std::atomic<uint64_t> pacedCaptureSkipCount{0};

    void Reset() {
        lastCaptureUs.store(0, std::memory_order_release);
        pacedCaptureSkipCount.store(0, std::memory_order_release);
    }
};

inline void ResetFinalOutputTimelineClock(FinalOutputTimelineState& state) {
    state.lastTimestampQpc.store(0, std::memory_order_release);
    state.estimatedIntervalQpc.store(0, std::memory_order_release);
    state.lastSourcePresentQpc.store(0, std::memory_order_release);
    state.sourceGroupAuthorityQpc.store(0, std::memory_order_release);
    state.callbacksSinceSourcePresent.store(0, std::memory_order_release);
    state.sourceGroupIntervalValid.store(false, std::memory_order_release);
    state.sourceGroupExpiryCount.store(0, std::memory_order_release);
    state.virtualLeadClampCount.store(0, std::memory_order_release);
    state.causalAnchorCount.store(0, std::memory_order_release);
    state.maxCausalAnchorQpc.store(0, std::memory_order_release);
}

inline void ResetFinalOutputTimeline(FinalOutputTimelineState& state) {
    ResetFinalOutputTimelineClock(state);
    state.captureEpochActive.store(false, std::memory_order_release);
}

inline bool UpdateFinalOutputCaptureEpoch(FinalOutputTimelineState& state, bool captureActive) {
    const bool wasActive = state.captureEpochActive.exchange(captureActive, std::memory_order_acq_rel);
    if (!captureActive || wasActive)
        return false;

    ResetFinalOutputTimelineClock(state);
    state.captureEpochActive.store(true, std::memory_order_release);
    return true;
}

inline bool ConsumeFinalOutputMeteredBatchPresent(std::atomic<uint32_t>& remainingPresents,
                                                  uint32_t newBatchSize) {
    if (newBatchSize >= 2)
        remainingPresents.store(newBatchSize, std::memory_order_release);

    uint32_t remaining = remainingPresents.load(std::memory_order_acquire);
    while (remaining != 0) {
        if (remainingPresents.compare_exchange_weak(remaining, remaining - 1,
                                                    std::memory_order_acq_rel,
                                                    std::memory_order_acquire)) {
            return true;
        }
    }
    return false;
}

inline int64_t FinalOutputIntervalFromFps(int64_t qpcFrequency, float outputFps) {
    if (qpcFrequency <= 0 || outputFps < 10.0f || outputFps > 1000.0f)
        return 0;
    return std::max<int64_t>(1, std::llround(static_cast<double>(qpcFrequency) /
                                             static_cast<double>(outputFps)));
}

inline void RefineFinalOutputInterval(FinalOutputTimelineState& state, int64_t sampleIntervalQpc,
                                      int64_t qpcFrequency, uint32_t oldWeight) {
    if (sampleIntervalQpc <= 0 || qpcFrequency <= 0 || sampleIntervalQpc < qpcFrequency / 1000 ||
        sampleIntervalQpc > qpcFrequency / 10) {
        return;
    }

    int64_t previous = state.estimatedIntervalQpc.load(std::memory_order_acquire);
    for (;;) {
        int64_t refined = sampleIntervalQpc;
        if (previous > 0 && sampleIntervalQpc >= previous / 2 && sampleIntervalQpc <= previous * 2) {
            refined = (previous * static_cast<int64_t>(oldWeight) + sampleIntervalQpc) /
                      static_cast<int64_t>(oldWeight + 1);
        }
        if (state.estimatedIntervalQpc.compare_exchange_weak(previous, refined, std::memory_order_acq_rel,
                                                             std::memory_order_acquire)) {
            return;
        }
    }
}

inline int64_t NextFinalOutputTimestampQpc(FinalOutputTimelineState& state, int64_t callbackQpc,
                                           int64_t qpcFrequency, float observedOutputFps,
                                           bool countForSourceGroup = true) {
    if (countForSourceGroup)
        state.callbacksSinceSourcePresent.fetch_add(1, std::memory_order_relaxed);

    const int64_t observedInterval = FinalOutputIntervalFromFps(qpcFrequency, observedOutputFps);
    bool sourceGroupExpired = false;
    if (qpcFrequency > 0 && state.sourceGroupIntervalValid.load(std::memory_order_acquire)) {
        const int64_t authorityQpc = state.sourceGroupAuthorityQpc.load(std::memory_order_acquire);
        const int64_t currentEstimate = state.estimatedIntervalQpc.load(std::memory_order_acquire);
        const int64_t authorityTimeout =
            std::max<int64_t>(qpcFrequency / 4, std::max<int64_t>(1, currentEstimate) * 8);
        if (authorityQpc > 0 && callbackQpc > authorityQpc &&
            callbackQpc - authorityQpc > authorityTimeout) {
            bool expected = true;
            if (state.sourceGroupIntervalValid.compare_exchange_strong(
                    expected, false, std::memory_order_acq_rel, std::memory_order_acquire)) {
                state.sourceGroupExpiryCount.fetch_add(1, std::memory_order_relaxed);
                sourceGroupExpired = true;
            }
        }
    }
    if (observedInterval > 0 && !state.sourceGroupIntervalValid.load(std::memory_order_acquire))
        RefineFinalOutputInterval(state, observedInterval, qpcFrequency, sourceGroupExpired ? 0 : 7);

    int64_t interval = state.estimatedIntervalQpc.load(std::memory_order_acquire);
    if (interval <= 0)
        interval = qpcFrequency > 0 ? std::max<int64_t>(1, qpcFrequency / 120) : 1;

    int64_t previous = state.lastTimestampQpc.load(std::memory_order_acquire);
    for (;;) {
        int64_t next = callbackQpc;
        bool clampedVirtualLead = false;
        int64_t causalAnchorQpc = 0;
        if (previous > 0) {
            next = previous + interval;
            if (callbackQpc > next) {
                causalAnchorQpc = callbackQpc - next;
                next = callbackQpc;
            } else if (callbackQpc > 0) {
                const int64_t maximumVirtualLead = std::max<int64_t>(1, interval * 4);
                const int64_t latestAllowedTimestamp = callbackQpc + maximumVirtualLead;
                if (next > latestAllowedTimestamp) {
                    next = std::max(previous + 1, latestAllowedTimestamp);
                    clampedVirtualLead = true;
                }
            }
        }
        if (state.lastTimestampQpc.compare_exchange_weak(previous, next, std::memory_order_acq_rel,
                                                         std::memory_order_acquire)) {
            if (clampedVirtualLead)
                state.virtualLeadClampCount.fetch_add(1, std::memory_order_relaxed);
            if (causalAnchorQpc > 0) {
                state.causalAnchorCount.fetch_add(1, std::memory_order_relaxed);
                int64_t maximum = state.maxCausalAnchorQpc.load(std::memory_order_relaxed);
                while (causalAnchorQpc > maximum &&
                       !state.maxCausalAnchorQpc.compare_exchange_weak(maximum, causalAnchorQpc,
                                                                       std::memory_order_relaxed)) {
                }
            }
            return next;
        }
    }
}

inline void AdvanceFinalOutputTimelineForSkippedOutput(FinalOutputTimelineState& state, int64_t qpcFrequency,
                                                       float observedOutputFps) {
    NextFinalOutputTimestampQpc(state, 0, qpcFrequency, observedOutputFps, false);
}

inline void ObserveFinalOutputSourcePresent(FinalOutputTimelineState& state, int64_t sourcePresentQpc,
                                            int64_t qpcFrequency) {
    const uint32_t outputsInCompletedGroup =
        state.callbacksSinceSourcePresent.exchange(0, std::memory_order_acq_rel);
    const int64_t previousSourceQpc =
        state.lastSourcePresentQpc.exchange(sourcePresentQpc, std::memory_order_acq_rel);
    if (previousSourceQpc <= 0 || sourcePresentQpc <= previousSourceQpc || outputsInCompletedGroup == 0)
        return;

    const int64_t groupInterval = sourcePresentQpc - previousSourceQpc;
    const int64_t outputInterval = groupInterval / static_cast<int64_t>(outputsInCompletedGroup);
    if (outputInterval <= 0 || qpcFrequency <= 0 || outputInterval < qpcFrequency / 1000 ||
        outputInterval > qpcFrequency / 10) {
        return;
    }
    RefineFinalOutputInterval(state, outputInterval, qpcFrequency, 0);
    state.sourceGroupAuthorityQpc.store(sourcePresentQpc, std::memory_order_release);
    state.sourceGroupIntervalValid.store(true, std::memory_order_release);
}

struct DisplayTimingPublicationWatermark {
    uint64_t sequence = 0;
    uint32_t generation = 0;
    bool valid = false;

    explicit operator bool() const {
        return valid;
    }
};

inline DisplayTimingPublicationWatermark CaptureDisplayTimingPublicationWatermark(
    const SharedDisplayTiming& timing) {
    const uint64_t generationBefore = timing.publicationGeneration.load(std::memory_order_acquire);
    if ((generationBefore & 1u) != 0)
        return {};
    const DisplayTimingStatus status = timing.GetStatus();
    if (status != DisplayTimingStatus::Starting && status != DisplayTimingStatus::Active)
        return {};
    const uint64_t writeSequence = timing.writeSequence.load(std::memory_order_acquire);
    const uint64_t generationAfter = timing.publicationGeneration.load(std::memory_order_acquire);
    if (generationBefore != generationAfter)
        return {};

    DisplayTimingPublicationWatermark result;
    result.sequence = writeSequence;
    result.generation = static_cast<uint32_t>(generationBefore);
    result.valid = true;
    return result;
}

enum class DisplayTimingResolution {
    kPending,
    kResolved,
    kPhaseMismatch,
    kInvalid,
    kClaimed,
};

constexpr uint32_t kFinalOutputDisplayPhaseReacquireMismatches = 4;

inline bool ShouldReacquireFinalOutputDisplayPhase(uint32_t consecutivePhaseMismatches) {
    return consecutivePhaseMismatches >= kFinalOutputDisplayPhaseReacquireMismatches;
}

struct FinalOutputTimestampOrderState {
    int64_t previousQpc = 0;
    int64_t accumulatedShiftQpc = 0;
};

inline int64_t GetCapturePathContinuityOffsetQpc(int64_t previousAdjustedQpc,
                                                int64_t firstRawQpc) {
    if (previousAdjustedQpc <= 0 || firstRawQpc <= 0 || previousAdjustedQpc < firstRawQpc) {
        return 0;
    }
    return previousAdjustedQpc - firstRawQpc + 1;
}

inline int64_t PreserveFinalOutputTimestampOrder(FinalOutputTimestampOrderState& state,
                                                 int64_t candidateQpc) {
    int64_t shiftedQpc = candidateQpc + state.accumulatedShiftQpc;
    if (state.previousQpc > 0 && shiftedQpc <= state.previousQpc) {
        const int64_t adjustmentQpc = state.previousQpc - shiftedQpc + 1;
        state.accumulatedShiftQpc += adjustmentQpc;
        shiftedQpc += adjustmentQpc;
    }
    state.previousQpc = shiftedQpc;
    return shiftedQpc;
}

inline int64_t NormalizeFinalOutputDisplayTimestampQpc(int64_t virtualTimestampQpc,
                                                       int64_t displayTimestampQpc,
                                                       int64_t smoothedCorrelationPhaseQpc) {
    if (virtualTimestampQpc <= 0 || displayTimestampQpc <= 0)
        return virtualTimestampQpc;

    const int64_t measuredPhaseQpc = displayTimestampQpc - virtualTimestampQpc;
    const int64_t cadenceCorrectionQpc = measuredPhaseQpc - smoothedCorrelationPhaseQpc;
    if (cadenceCorrectionQpc > 0 &&
        virtualTimestampQpc > std::numeric_limits<int64_t>::max() - cadenceCorrectionQpc) {
        return std::numeric_limits<int64_t>::max();
    }
    if (cadenceCorrectionQpc < 0 &&
        virtualTimestampQpc < std::numeric_limits<int64_t>::min() - cadenceCorrectionQpc) {
        return std::numeric_limits<int64_t>::min();
    }
    return virtualTimestampQpc + cadenceCorrectionQpc;
}

inline DisplayTimingResolution ResolveDisplayTimingAfterWatermark(
    const SharedDisplayTiming& timing, uint64_t publicationWatermark, uint32_t generation,
    uint64_t minimumSequence, int64_t targetTimestampQpc, int64_t qpcFrequency,
    int64_t maximumDistanceQpc, uint64_t* matchedSequence, int64_t* timestampQpc,
    bool* screenTimeResolved = nullptr) {
    if (screenTimeResolved)
        *screenTimeResolved = true;
    if (targetTimestampQpc <= 0 || qpcFrequency <= 0 || maximumDistanceQpc <= 0 ||
        !matchedSequence || !timestampQpc)
        return DisplayTimingResolution::kInvalid;
    if (publicationWatermark == UINT64_MAX)
        return DisplayTimingResolution::kInvalid;

    const uint64_t generationBefore = timing.publicationGeneration.load(std::memory_order_acquire);
    if ((generationBefore & 1u) != 0 || static_cast<uint32_t>(generationBefore) != generation)
        return DisplayTimingResolution::kInvalid;

    const uint64_t writeSequence = timing.writeSequence.load(std::memory_order_acquire);
    const uint64_t firstAllowedSequence =
        std::max(publicationWatermark + 1, std::max<uint64_t>(1, minimumSequence));
    if (firstAllowedSequence > writeSequence) {
        const DisplayTimingStatus status = timing.GetStatus();
        return status == DisplayTimingStatus::Starting || status == DisplayTimingStatus::Active
                   ? DisplayTimingResolution::kPending
                   : DisplayTimingResolution::kInvalid;
    }

    const uint64_t earliestAvailable =
        writeSequence >= DISPLAY_TIMING_RING_SIZE ? writeSequence - DISPLAY_TIMING_RING_SIZE + 1 : 1;
    if (firstAllowedSequence < earliestAvailable)
        return DisplayTimingResolution::kInvalid;

    uint64_t previousSequence = 0;
    int64_t previousTimestampQpc = 0;
    bool previousScreenTime = true;
    uint64_t selectedSequence = 0;
    int64_t selectedTimestampQpc = 0;
    bool selectedScreenTime = true;
    for (uint64_t sequence = firstAllowedSequence;; ++sequence) {
        int64_t screenTimeUs = 0;
        int64_t presentStartTimeUs = 0;
        bool candidateScreenTime = false;
        if (!timing.Read(sequence, screenTimeUs, presentStartTimeUs, candidateScreenTime))
            return DisplayTimingResolution::kInvalid;
        const int64_t candidateTimestampQpc = DisplayTimingUsToQpc(screenTimeUs, qpcFrequency);
        if (candidateTimestampQpc <= 0)
            return DisplayTimingResolution::kInvalid;
        if (candidateTimestampQpc < targetTimestampQpc) {
            previousSequence = sequence;
            previousTimestampQpc = candidateTimestampQpc;
            previousScreenTime = candidateScreenTime;
        } else {
            selectedSequence = sequence;
            selectedTimestampQpc = candidateTimestampQpc;
            selectedScreenTime = candidateScreenTime;
            if (previousSequence != 0 &&
                targetTimestampQpc - previousTimestampQpc <= candidateTimestampQpc - targetTimestampQpc) {
                selectedSequence = previousSequence;
                selectedTimestampQpc = previousTimestampQpc;
                selectedScreenTime = previousScreenTime;
            }
            break;
        }

        if (sequence == writeSequence)
            break;
    }

    const uint64_t generationAfter = timing.publicationGeneration.load(std::memory_order_acquire);
    if (generationBefore != generationAfter)
        return DisplayTimingResolution::kInvalid;
    if (selectedSequence == 0) {
        const DisplayTimingStatus status = timing.GetStatus();
        return status == DisplayTimingStatus::Starting || status == DisplayTimingStatus::Active
                   ? DisplayTimingResolution::kPending
                   : DisplayTimingResolution::kInvalid;
    }

    const int64_t distanceQpc = selectedTimestampQpc >= targetTimestampQpc
                                    ? selectedTimestampQpc - targetTimestampQpc
                                    : targetTimestampQpc - selectedTimestampQpc;

    if (minimumSequence > publicationWatermark + 1 && minimumSequence - 1 >= earliestAvailable) {
        int64_t claimedScreenTimeUs = 0;
        int64_t claimedPresentStartUs = 0;
        bool claimedScreenTime = false;
        if (timing.Read(minimumSequence - 1, claimedScreenTimeUs, claimedPresentStartUs, claimedScreenTime)) {
            const int64_t claimedTimestampQpc = DisplayTimingUsToQpc(claimedScreenTimeUs, qpcFrequency);
            const int64_t claimedDistanceQpc = claimedTimestampQpc >= targetTimestampQpc
                                                   ? claimedTimestampQpc - targetTimestampQpc
                                                   : targetTimestampQpc - claimedTimestampQpc;
            if (claimedTimestampQpc > 0 && claimedDistanceQpc < distanceQpc)
                return DisplayTimingResolution::kClaimed;
        }
    }

    if (distanceQpc > maximumDistanceQpc)
        return DisplayTimingResolution::kPhaseMismatch;

    *matchedSequence = selectedSequence;
    *timestampQpc = selectedTimestampQpc;
    if (screenTimeResolved)
        *screenTimeResolved = selectedScreenTime;
    return DisplayTimingResolution::kResolved;
}

}
