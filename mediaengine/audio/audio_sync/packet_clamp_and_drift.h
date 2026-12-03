#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

#include "timeline_constants.h"

namespace ce::audio {

inline PacketEndClamp ClampPacketDurationToTargetSamples(int64_t packetPtsSamples, int64_t packetDurationSamples,
                                                         int64_t targetSamples) {
    PacketEndClamp result{};
    result.durationSamples = packetDurationSamples;

    if (targetSamples <= 0 || packetPtsSamples < 0) {
        return result;
    }

    if (packetPtsSamples >= targetSamples) {
        result.keep = false;
        result.durationSamples = 0;
        return result;
    }

    if (packetDurationSamples > 0 && packetDurationSamples > targetSamples - packetPtsSamples) {
        result.clamped = true;
        result.durationSamples = std::max<int64_t>(1, targetSamples - packetPtsSamples);
    }

    return result;
}

inline int64_t ComputeLeadTrimExcessSamples(int64_t bufferedSamples, int64_t targetLatencySamples,
                                            int64_t allowedLeadSamples,
                                            int64_t hysteresisSamples = kDefaultAudioPullQuantumSamples) {
    const int64_t thresholdSamples = std::max<int64_t>(0, targetLatencySamples) +
                                     std::max<int64_t>(0, allowedLeadSamples) + std::max<int64_t>(0, hysteresisSamples);
    return std::max<int64_t>(0, bufferedSamples - thresholdSamples);
}

inline double ComputeSamplesPerMinute(uint64_t sampleCount, int64_t durationUs) {
    if (durationUs <= 0) {
        return 0.0;
    }

    const double durationMinutes = static_cast<double>(durationUs) / 60000000.0;
    if (durationMinutes <= 0.0) {
        return 0.0;
    }

    return static_cast<double>(sampleCount) / durationMinutes;
}

inline double ComputeClockMismatchPpm(int32_t compensationDelta, int sampleRate, int compensationWindowSeconds = 10) {
    if (sampleRate <= 0 || compensationWindowSeconds <= 0) {
        return 0.0;
    }

    const double baseSamples = static_cast<double>(sampleRate) * static_cast<double>(compensationWindowSeconds);
    if (baseSamples <= 0.0) {
        return 0.0;
    }

    return static_cast<double>(compensationDelta) * 1000000.0 / baseSamples;
}

inline bool ShouldAllowWgcSteadyStateDriftCompensation(bool trackStartupSettled, int64_t videoPipelineLagMs,
                                                       int64_t bufferedSamples, int64_t targetLatencySamples,
                                                       int64_t leadWarningSamples) {
    if (!trackStartupSettled || bufferedSamples <= 0) {
        return false;
    }

    const int64_t boundedTargetSamples = std::max<int64_t>(0, targetLatencySamples);
    const int64_t leadSamples = bufferedSamples - boundedTargetSamples;
    return leadSamples >= std::max<int64_t>(1, leadWarningSamples);
}

inline int64_t ComputeWgcPositiveCompensationHysteresisSamples(
    int64_t targetLatencySamples, int64_t leadWarningSamples,
    int64_t quantumSamples = kDefaultAudioPullQuantumSamples) {
    const int64_t boundedQuantumSamples = std::max<int64_t>(1, quantumSamples);
    const int64_t baseHysteresisSamples =
        std::max<int64_t>(boundedQuantumSamples * 2, std::max<int64_t>(0, targetLatencySamples) / 3);
    const int64_t maxHysteresisSamples = std::max<int64_t>(baseHysteresisSamples, leadWarningSamples / 4);
    return std::clamp<int64_t>(baseHysteresisSamples, boundedQuantumSamples, maxHysteresisSamples);
}

inline bool ShouldClearWgcPositiveDriftCompensation(bool allowSteadyStateDriftCompensation, int64_t bufferedSamples,
                                                    int64_t expectedLeadSamples, int64_t hysteresisSamples) {
    if (!allowSteadyStateDriftCompensation) {
        return true;
    }

    return bufferedSamples <= expectedLeadSamples + std::max<int64_t>(0, hysteresisSamples);
}

inline int64_t ClampWgcPositiveDriftCorrection(int64_t targetCorrection, int64_t hysteresisSamples) {
    if (targetCorrection <= 0) {
        return targetCorrection;
    }

    return std::max<int64_t>(0, targetCorrection - std::max<int64_t>(0, hysteresisSamples));
}

inline int32_t ComputeTier1CompensationDelta(int64_t trueDriftSamples, int64_t compensationWindowSamples,
                                             double maxPitchPercent = 0.5) {
    const int32_t maxDelta =
        static_cast<int32_t>(std::lround(compensationWindowSamples * maxPitchPercent / 100.0));
    if (maxDelta <= 0) {
        return 0;
    }
    return static_cast<int32_t>(
        std::clamp(trueDriftSamples, static_cast<int64_t>(-maxDelta), static_cast<int64_t>(maxDelta)));
}

inline int32_t ComputeTier1CompensationDeltaWithDeadband(int64_t trueDriftSamples, int64_t compensationWindowSamples,
                                                         double maxPitchPercent = 0.5,
                                                         int64_t deadbandSamples = kDefaultAudioPullQuantumSamples) {
    const int64_t boundedDeadband = std::max<int64_t>(0, deadbandSamples);
    if (std::abs(trueDriftSamples) <= boundedDeadband) {
        return 0;
    }

    const int64_t adjustedDrift =
        trueDriftSamples > 0 ? trueDriftSamples - boundedDeadband : trueDriftSamples + boundedDeadband;
    return ComputeTier1CompensationDelta(adjustedDrift, compensationWindowSamples, maxPitchPercent);
}

inline int64_t ResolveAudioSourceClockDriftLagMs(bool isCfrRecording, bool isScreenGrabCfrRecording,
                                                 int64_t screenGrabDriftLagMs, int64_t videoPipelineLagMs,
                                                 int64_t timelineShortfallMs) {
    if (!isCfrRecording) {
        return std::max<int64_t>(0, videoPipelineLagMs) + std::max<int64_t>(0, timelineShortfallMs);
    }

    return isScreenGrabCfrRecording ? std::max<int64_t>(0, screenGrabDriftLagMs) : 0;
}

inline int64_t ResolveAudioTargetBufferLagMs(bool isCfrRecording, bool isScreenGrabCfrRecording,
                                              int64_t screenGrabTargetLagMs, int64_t videoPipelineLagMs) {
    if (!isCfrRecording) {
        return std::max<int64_t>(0, videoPipelineLagMs);
    }

    return isScreenGrabCfrRecording ? std::max<int64_t>(0, screenGrabTargetLagMs) : 0;
}

inline int64_t ResolveAppAudioLatencyTargetSamples(bool isCfrRecording, int64_t liveTargetSamples,
                                                   int64_t drainTargetSamples) {
    return std::max<int64_t>(std::max<int64_t>(0, liveTargetSamples), isCfrRecording ? drainTargetSamples : 0);
}

inline bool ShouldWarnAppAudioLatency(int64_t bufferedSamples, int64_t targetSamples,
                                       int64_t warningExcessSamples) {
    return warningExcessSamples > 0 && bufferedSamples > std::max<int64_t>(0, targetSamples) &&
           bufferedSamples - std::max<int64_t>(0, targetSamples) >= warningExcessSamples;
}

enum class CfrAppAudioBacklogDrainReason : uint8_t {
    Active = 0,
    NotCfr,
    NotAppAudio,
    ForceDrain,
    StartupNotSettled,
    StartupTimelineProtected,
    TimelineRecoveryActive,
    BufferBelowMinimum,
    WithinSlack,
    SourceBootstrapPending,
    EpochRejoinPending,
};

struct CfrAppAudioBacklogDrainDecision {
    bool active = false;
    int64_t targetLeadSamples = 0;
    int64_t backlogSamples = 0;
    int64_t excessSamples = 0;
    int32_t compensationDelta = 0;
    CfrAppAudioBacklogDrainReason reason = CfrAppAudioBacklogDrainReason::WithinSlack;
};

inline const char* CfrAppAudioBacklogDrainReasonName(CfrAppAudioBacklogDrainReason reason) {
    switch (reason) {
        case CfrAppAudioBacklogDrainReason::Active:
            return "active";
        case CfrAppAudioBacklogDrainReason::NotCfr:
            return "not_cfr";
        case CfrAppAudioBacklogDrainReason::NotAppAudio:
            return "not_app_audio";
        case CfrAppAudioBacklogDrainReason::ForceDrain:
            return "force_drain";
        case CfrAppAudioBacklogDrainReason::StartupNotSettled:
            return "startup_not_settled";
        case CfrAppAudioBacklogDrainReason::StartupTimelineProtected:
            return "startup_timeline_protected";
        case CfrAppAudioBacklogDrainReason::TimelineRecoveryActive:
            return "timeline_recovery";
        case CfrAppAudioBacklogDrainReason::BufferBelowMinimum:
            return "buffer_below_minimum";
        case CfrAppAudioBacklogDrainReason::WithinSlack:
            return "within_slack";
        case CfrAppAudioBacklogDrainReason::SourceBootstrapPending:
            return "source_bootstrap_pending";
        case CfrAppAudioBacklogDrainReason::EpochRejoinPending:
            return "epoch_rejoin_pending";
    }
    return "unknown";
}

inline CfrAppAudioBacklogDrainDecision ComputeCfrAppAudioBacklogDrainDecision(
    bool isCfrRecording, bool isAppAudioSource, bool forceDrain, bool trackStartupSettled,
    bool startupTimelineProtected, bool timelineRecoveryActive, int64_t rbAvailableSamples, int64_t targetLeadSamples,
    int64_t minCompensationBufferSamples, int64_t compensationWindowSamples, double maxPitchPercent,
    int64_t activationSlackSamples, int64_t compensationDeadbandSamples) {
    CfrAppAudioBacklogDrainDecision decision;
    decision.targetLeadSamples = std::max<int64_t>(0, targetLeadSamples);
    decision.backlogSamples = std::max<int64_t>(0, rbAvailableSamples);
    decision.excessSamples = std::max<int64_t>(0, decision.backlogSamples - decision.targetLeadSamples);

    if (!isCfrRecording) {
        decision.reason = CfrAppAudioBacklogDrainReason::NotCfr;
        return decision;
    }
    if (!isAppAudioSource) {
        decision.reason = CfrAppAudioBacklogDrainReason::NotAppAudio;
        return decision;
    }
    if (forceDrain) {
        decision.reason = CfrAppAudioBacklogDrainReason::ForceDrain;
        return decision;
    }
    if (!trackStartupSettled) {
        decision.reason = CfrAppAudioBacklogDrainReason::StartupNotSettled;
        return decision;
    }
    if (startupTimelineProtected) {
        decision.reason = CfrAppAudioBacklogDrainReason::StartupTimelineProtected;
        return decision;
    }
    if (timelineRecoveryActive) {
        decision.reason = CfrAppAudioBacklogDrainReason::TimelineRecoveryActive;
        return decision;
    }
    if (decision.backlogSamples < std::max<int64_t>(0, minCompensationBufferSamples)) {
        decision.reason = CfrAppAudioBacklogDrainReason::BufferBelowMinimum;
        return decision;
    }
    if (decision.excessSamples <= std::max<int64_t>(0, activationSlackSamples)) {
        decision.reason = CfrAppAudioBacklogDrainReason::WithinSlack;
        return decision;
    }

    decision.compensationDelta = ComputeTier1CompensationDeltaWithDeadband(
        decision.excessSamples, compensationWindowSamples, maxPitchPercent, compensationDeadbandSamples);
    decision.active = decision.compensationDelta > 0;
    decision.reason =
        decision.active ? CfrAppAudioBacklogDrainReason::Active : CfrAppAudioBacklogDrainReason::WithinSlack;
    return decision;
}

class TrailingPeakHold {
public:
    void Reset() { initialized_ = false; }

    int64_t Observe(int64_t clockSamples, int64_t value, int64_t windowSamples) {
        const int64_t bucketSamples = std::max<int64_t>(1, windowSamples / 2);
        if (!initialized_ || clockSamples < bucketStart_) {
            initialized_ = true;
            bucketStart_ = clockSamples;
            current_ = value;
            previous_ = value;
            return value;
        }
        const int64_t elapsed = clockSamples - bucketStart_;
        if (elapsed >= bucketSamples) {
            previous_ = elapsed >= 2 * bucketSamples ? value : current_;
            current_ = value;
            bucketStart_ = clockSamples;
        } else if (value > current_) {
            current_ = value;
        }
        return std::max(previous_, current_);
    }

private:
    bool initialized_ = false;
    int64_t bucketStart_ = 0;
    int64_t current_ = 0;
    int64_t previous_ = 0;
};

inline bool ShouldActivateTier2Trim(int64_t trueDriftSamples, int sampleRate, int64_t thresholdMs = 20) {
    if (sampleRate <= 0) {
        return false;
    }
    const int64_t thresholdSamples = (static_cast<int64_t>(sampleRate) * thresholdMs) / 1000;
    return trueDriftSamples > thresholdSamples;
}

inline bool ShouldSuppressCfrPositiveDriftCorrectionDuringLiveShortfall(bool isCfrRecording, bool forceDrain,
                                                                        int64_t timelineShortfallMs,
                                                                        bool encoderBottlenecked,
                                                                        int64_t minShortfallMs = 100) {
    if (!isCfrRecording || forceDrain) {
        return false;
    }

    return encoderBottlenecked || timelineShortfallMs >= std::max<int64_t>(0, minShortfallMs);
}

inline bool ShouldSuppressWgcPositiveDriftCorrectionDuringLiveShortfall(bool isWgcCfrRecording, bool forceDrain,
                                                                        int64_t timelineShortfallMs,
                                                                        bool encoderBottlenecked,
                                                                        int64_t minShortfallMs = 100) {
    return ShouldSuppressCfrPositiveDriftCorrectionDuringLiveShortfall(
        isWgcCfrRecording, forceDrain, timelineShortfallMs, encoderBottlenecked, minShortfallMs);
}

inline bool ShouldAllowCfrSourceClockDriftCompensation(bool isCfrRecording, bool forceDrain, bool trackStartupSettled,
                                                       bool startupTimelineProtected, bool encoderBottlenecked,
                                                       int64_t timelineShortfallMs, bool coverageLossActive,
                                                       int64_t minShortfallMs = 100) {
    if (!isCfrRecording || forceDrain || !trackStartupSettled || startupTimelineProtected || coverageLossActive) {
        return false;
    }

    return !ShouldSuppressCfrPositiveDriftCorrectionDuringLiveShortfall(isCfrRecording, forceDrain, timelineShortfallMs,
                                                                        encoderBottlenecked, minShortfallMs);
}

inline int64_t ComputeRuntimeOverflowCapSamples(bool isCfrContinuityProtected, int64_t targetLatencySamples,
                                                int64_t ringCapacitySamples, int64_t defaultOverflowCapSamples,
                                                int64_t emergencyMarginSamples) {
    const int64_t defaultCap = std::max<int64_t>(0, defaultOverflowCapSamples);
    if (!isCfrContinuityProtected || ringCapacitySamples <= 0) {
        return defaultCap;
    }

    const int64_t emergencyCap =
        ringCapacitySamples - std::max<int64_t>(0, targetLatencySamples) - std::max<int64_t>(0, emergencyMarginSamples);
    return std::max<int64_t>(defaultCap, emergencyCap);
}

inline bool ShouldSuppressBufferDeferForCatchup(int64_t samplesToEncode, int64_t maxGapSamples,
                                                bool initialTrackCatchup) {
    return samplesToEncode > std::max<int64_t>(0, maxGapSamples) && !initialTrackCatchup;
}

inline int64_t ComputeAudioSamplesAllowedBeforeEnd(int64_t targetSamples, int64_t encodedSamples,
                                                   int64_t queuedSamples) {
    return std::max<int64_t>(0, std::max<int64_t>(0, targetSamples) - std::max<int64_t>(0, encodedSamples) -
                                    std::max<int64_t>(0, queuedSamples));
}

inline int64_t ComputeTier2TrimBudget(int64_t trueDriftSamples, int sampleRate, int64_t baseQuantumSamples,
                                      int64_t largeDriftThresholdMs = 100, int64_t maxTrimMs = 20) {
    if (sampleRate <= 0)
        return baseQuantumSamples;
    const int64_t absDriftSamples = std::abs(trueDriftSamples);
    const int64_t largeThresholdSamples = (sampleRate * largeDriftThresholdMs) / 1000;
    if (absDriftSamples <= largeThresholdSamples) {
        return baseQuantumSamples;
    }

    const int64_t severeThresholdSamples = static_cast<int64_t>(sampleRate) * 2;
    const int64_t extremeThresholdSamples = static_cast<int64_t>(sampleRate) * 10;

    int64_t proportionalTrim;
    int64_t budgetCap;

    if (absDriftSamples > extremeThresholdSamples) {
        proportionalTrim = absDriftSamples / 2;
        budgetCap = (sampleRate * 100) / 1000;
    } else if (absDriftSamples > severeThresholdSamples) {
        proportionalTrim = absDriftSamples / 5;
        budgetCap = (sampleRate * 50) / 1000;
    } else {
        proportionalTrim = absDriftSamples / 10;
        budgetCap = (sampleRate * maxTrimMs) / 1000;
    }

    return std::clamp<int64_t>(proportionalTrim, baseQuantumSamples, budgetCap);
}

inline bool IsTrackAudioStartupSettled(bool trackBootstrapComplete, bool allSourcesPrimed) {
    return trackBootstrapComplete || allSourcesPrimed;
}

struct AudioCaptureEpochReadinessReset {
    bool timelineValid = false;
    bool isPrimed = false;
    bool bootstrapComplete = false;
};

inline AudioCaptureEpochReadinessReset ComputeAudioCaptureEpochReadinessReset(bool sourceBootstrapComplete) {
    return {false, false, sourceBootstrapComplete};
}

inline bool ShouldRestoreSettledSourceBootstrap(bool trackBootstrapComplete, bool sourceTimelineValid,
                                                 bool sourceIsPrimed, bool sourceBootstrapComplete) {
    return trackBootstrapComplete && sourceTimelineValid && sourceIsPrimed && !sourceBootstrapComplete;
}

inline bool ShouldRememberPreStartPacketForAppBootstrap(bool isAppAudioSource, bool firstSourcePacket,
                                                        int64_t packetTimestampMs, int64_t recordingStartQpcMs,
                                                        int64_t preStartToleranceMs = 5) {
    if (!isAppAudioSource || !firstSourcePacket || recordingStartQpcMs == 0) {
        return false;
    }

    return packetTimestampMs < (recordingStartQpcMs - std::max<int64_t>(0, preStartToleranceMs));
}

inline bool IsOptionalUnstartedAppAudioSource(bool isAppAudioSource, bool sourceTimelineValid,
                                              bool sawPreStartPackets = false) {
    return isAppAudioSource && !sourceTimelineValid && !sawPreStartPackets;
}

inline bool IsExpectedSourceTimelineSilence(bool isAppAudioSource, bool appCaptureRouteEnded,
                                            bool isSystemLoopbackSource, bool hasAlignedStart) {
    return (isAppAudioSource && appCaptureRouteEnded) || (isSystemLoopbackSource && !hasAlignedStart);
}

inline bool IsSourceStartupPrimed(bool sourceIsPrimed, bool sourceTimelineValid, bool isAppAudioSource,
                                  bool sawPreStartPackets = false) {
    return sourceIsPrimed ||
           IsOptionalUnstartedAppAudioSource(isAppAudioSource, sourceTimelineValid, sawPreStartPackets);
}

inline bool IsSourceBootstrapReady(bool sourceBootstrapComplete, bool sourceTimelineValid, bool sourceIsPrimed,
                                   bool isAppAudioSource, size_t bufferedRealSamples, size_t requiredRealSamples,
                                   bool sawPreStartPackets = false) {
    if (sourceBootstrapComplete) {
        return true;
    }

    if (IsOptionalUnstartedAppAudioSource(isAppAudioSource, sourceTimelineValid, sawPreStartPackets)) {
        return true;
    }

    if (!sourceTimelineValid) {
        return false;
    }

    return sourceIsPrimed || bufferedRealSamples >= requiredRealSamples;
}

inline bool IsSourceBootstrapTimelineReady(bool sourceBootstrapComplete, bool optionalUnstartedSource, bool sourceReady,
                                           bool packetlessSilenceReady, size_t bufferedTimelineSamples,
                                           int64_t targetTimelineSamples) {
    if (!sourceReady && !packetlessSilenceReady) {
        return false;
    }

    if (sourceBootstrapComplete || optionalUnstartedSource || packetlessSilenceReady || targetTimelineSamples <= 0) {
        return true;
    }

    return bufferedTimelineSamples >= static_cast<size_t>(targetTimelineSamples);
}

inline size_t ComputeRequiredBootstrapRealSamples(int64_t targetTimelineSamples, size_t minimumRealSamples) {
    (void)targetTimelineSamples;
    return minimumRealSamples;
}

inline size_t ComputeBufferedRealAudioSamples(size_t bufferedSamples, uint64_t syntheticBufferedSamples) {
    if (syntheticBufferedSamples >= bufferedSamples) {
        return 0;
    }
    return bufferedSamples - static_cast<size_t>(syntheticBufferedSamples);
}

inline uint64_t ConsumeSyntheticBufferedSamples(uint64_t& syntheticBufferedSamples, uint64_t consumedSamples) {
    const uint64_t syntheticConsumed = std::min<uint64_t>(syntheticBufferedSamples, consumedSamples);
    syntheticBufferedSamples -= syntheticConsumed;
    return syntheticConsumed;
}

inline int64_t ResolveSourceTimelineWriteCursor(uint64_t qpcAlignedWrittenSamples, int64_t encodedCursorSamples) {
    return std::max<int64_t>(static_cast<int64_t>(qpcAlignedWrittenSamples),
                             std::max<int64_t>(0, encodedCursorSamples));
}

inline bool IsAudioCaptureEpochTransition(uint64_t previousEpoch, uint64_t packetEpoch) {
    return previousEpoch != 0 && packetEpoch != 0 && packetEpoch != previousEpoch;
}

inline bool IsAppAudioCaptureEpochTransition(bool isAppAudioSource, uint64_t previousEpoch, uint64_t packetEpoch) {
    return isAppAudioSource && IsAudioCaptureEpochTransition(previousEpoch, packetEpoch);
}

inline LateAppSourceJoin ComputeLateAppSourceJoin(bool isAppAudioSource, bool firstTimelinePacket,
                                                  bool sawPreStartPackets, int64_t packetStartSamples,
                                                  int64_t trackCursorSamples, int64_t sourceWriteCursorSamples,
                                                  int64_t lateJoinThresholdSamples) {
    LateAppSourceJoin result{};
    if (!isAppAudioSource || !firstTimelinePacket || sawPreStartPackets) {
        return result;
    }

    const int64_t packetStart = std::max<int64_t>(0, packetStartSamples);
    const int64_t trackCursor = std::max<int64_t>(0, trackCursorSamples);
    const int64_t threshold = std::max<int64_t>(0, lateJoinThresholdSamples);
    if (packetStart <= threshold || trackCursor <= threshold) {
        return result;
    }

    const int64_t sourceWriteCursor = std::max<int64_t>(0, sourceWriteCursorSamples);
    result.joinLive = true;
    result.joinCursorSamples = std::max<int64_t>(trackCursor, sourceWriteCursor);
    result.preservedGapSamples = std::max<int64_t>(0, packetStart - result.joinCursorSamples);
    result.suppressedGapSamples = std::max<int64_t>(0, result.joinCursorSamples - sourceWriteCursor);
    return result;
}

inline bool ShouldDrainStoppedCaptureQueuesBeforeFinalAudioPull(bool audioThreadRunning, bool audioOnlyRecording,
                                                                int64_t videoTargetDurationUs) {
    return audioThreadRunning && !audioOnlyRecording && videoTargetDurationUs > 0;
}

inline bool ShouldDeferCfrAudioPullForSourceBuffer(bool isCfrRecording, bool forceDrain, bool optionalUnstartedSource,
                                                   bool sparseStartedSourceMaySilence, int64_t requestedSamples,
                                                   size_t bufferedTimelineSamples) {
    if (!isCfrRecording || forceDrain || optionalUnstartedSource || sparseStartedSourceMaySilence ||
        requestedSamples <= 0) {
        return false;
    }

    return bufferedTimelineSamples < static_cast<size_t>(requestedSamples);
}

inline bool ShouldWaitForFinalCfrSourceCatchup(bool isCfrRecording, bool strictSource, bool optionalUnstartedSource,
                                               bool sparseStartedSourceMaySilence, int64_t requestedSamples,
                                               size_t bufferedTimelineSamples) {
    if (!isCfrRecording || !strictSource || optionalUnstartedSource || sparseStartedSourceMaySilence ||
        requestedSamples <= 0) {
        return false;
    }

    return bufferedTimelineSamples < static_cast<size_t>(requestedSamples);
}

inline bool ShouldTreatSparseStartedSourceAsSilence(bool isCfrRecording, bool sourceTimelineValid,
                                                    bool sourceBootstrapComplete, bool optionalUnstartedSource,
                                                    bool finalStopDrain = false) {
    (void)isCfrRecording;
    (void)finalStopDrain;
    return sourceTimelineValid && sourceBootstrapComplete && !optionalUnstartedSource;
}

}
