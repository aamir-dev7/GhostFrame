#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "mediaengine/audio/audio_time_utils.h"
#include "packet_clamp_and_drift.h"

namespace ce::audio {

inline bool ShouldTreatInactiveStartedAppCaptureAsSilence(bool isCfrRecording, bool isAppAudioSource,
                                                          bool sourceHasStarted, bool captureActive) {
    return isCfrRecording && isAppAudioSource && sourceHasStarted && !captureActive;
}

inline bool ShouldBootstrapPacketlessSourceAsSilence(bool isCfrRecording, bool sourceTimelineValid,
                                                     size_t bufferedRealSamples, int64_t targetTimelineSamples,
                                                     size_t requiredRealSamples) {
    (void)isCfrRecording;
    return sourceTimelineValid && bufferedRealSamples == 0 && targetTimelineSamples > 0 &&
           static_cast<uint64_t>(targetTimelineSamples) >= static_cast<uint64_t>(requiredRealSamples);
}

inline bool ShouldTreatStartedTimelineSourceShortfallAsSilence(bool sparseStartedSourceMaySilence,
                                                               size_t bufferedTimelineSamples,
                                                               int64_t requestedSamples = 0,
                                                               int64_t partialSilenceThresholdSamples = 0) {
    if (!sparseStartedSourceMaySilence) {
        return false;
    }
    if (bufferedTimelineSamples == 0) {
        return true;
    }
    if (requestedSamples <= 0 || partialSilenceThresholdSamples <= 0 ||
        requestedSamples <= partialSilenceThresholdSamples) {
        return false;
    }
    return bufferedTimelineSamples < static_cast<size_t>(requestedSamples);
}

inline bool ShouldHoldCfrAudioPullForLateLiveSource(bool isCfrRecording, bool forceDrain, bool sourceTimelineValid,
                                                    bool sourceBootstrapComplete, bool sourceCaptureActive,
                                                    bool sourceRecentlyDeliveredRealPackets, int64_t requestedSamples,
                                                    size_t bufferedTimelineSamples, int64_t reservoirExtraMs,
                                                    int64_t maxReservoirExtraMs = kAudioIngestMaxExtraReservoirMs) {
    (void)isCfrRecording;
    if (forceDrain || !sourceTimelineValid || !sourceBootstrapComplete || !sourceCaptureActive ||
        !sourceRecentlyDeliveredRealPackets || requestedSamples <= 0) {
        return false;
    }
    if (reservoirExtraMs >= std::max<int64_t>(0, maxReservoirExtraMs)) {
        return false;
    }

    return bufferedTimelineSamples < static_cast<size_t>(requestedSamples);
}

inline bool ShouldResyncStarvedLiveAudioSource(bool isCfrRecording, bool forceDrain, bool reservoirAtCap,
                                               bool sourceRecentlyDeliveredRealPackets, int64_t starvedElapsedMs,
                                               int64_t deficitSamples, int64_t minStarvedMs = 1500,
                                               int64_t minDeficitSamples = 480) {
    (void)isCfrRecording;
    return !forceDrain && reservoirAtCap && sourceRecentlyDeliveredRealPackets &&
           starvedElapsedMs >= std::max<int64_t>(0, minStarvedMs) &&
           deficitSamples >= std::max<int64_t>(1, minDeficitSamples);
}

struct FullyOverlappedPacketSplit {
    int64_t overrunSamples = 0;
    int64_t duplicateSamples = 0;
};

inline FullyOverlappedPacketSplit SplitFullyOverlappedPacket(int64_t packetStartSamples, int64_t packetSamples,
                                                             int64_t exportedCursorSamples) {
    FullyOverlappedPacketSplit split;
    if (packetSamples <= 0) {
        return split;
    }
    split.overrunSamples = std::clamp<int64_t>(exportedCursorSamples - packetStartSamples, 0, packetSamples);
    split.duplicateSamples = packetSamples - split.overrunSamples;
    return split;
}

inline PacketTimelineAdjustment ComputePacketTimelineAdjustment(int64_t packetStartSamples,
                                                                int64_t writtenTimelineSamples,
                                                                int64_t slopSamples = 0) {
    PacketTimelineAdjustment adjustment;
    const int64_t clampedPacketStartSamples = std::max<int64_t>(0, packetStartSamples);
    const int64_t clampedWrittenTimelineSamples = std::max<int64_t>(0, writtenTimelineSamples);
    const int64_t deltaSamples = clampedPacketStartSamples - clampedWrittenTimelineSamples;
    if (std::abs(deltaSamples) <= std::max<int64_t>(0, slopSamples)) {
        return adjustment;
    }

    if (deltaSamples > 0) {
        adjustment.gapSamples = deltaSamples;
    } else {
        adjustment.overlapSamples = -deltaSamples;
    }
    return adjustment;
}

inline int64_t ClampTimelineGapSamplesToCapacity(int64_t gapSamples, int64_t ringCapacitySamples) {
    if (gapSamples <= 0) {
        return 0;
    }
    if (ringCapacitySamples <= 0) {
        return gapSamples;
    }
    return std::min<int64_t>(gapSamples, ringCapacitySamples);
}

inline size_t TakeOwedTimelineSilence(uint64_t& owedSamples, size_t neededSamples) {
    const size_t taken = static_cast<size_t>(std::min<uint64_t>(owedSamples, neededSamples));
    owedSamples -= taken;
    return taken;
}

template <typename Buffer>
inline void AppendTimelineSilence(Buffer& buffer, size_t samples, int channels, size_t fadeOutSamples) {
    if (samples == 0 || channels <= 0) {
        return;
    }
    const size_t frameFloats = static_cast<size_t>(channels);
    const size_t start = buffer.size();
    std::vector<float> anchor(frameFloats, 0.0f);
    if (start >= frameFloats) {
        std::copy(buffer.end() - static_cast<std::ptrdiff_t>(frameFloats), buffer.end(), anchor.begin());
    }
    buffer.resize(start + samples * frameFloats, 0.0f);
    const size_t ramp = std::min(fadeOutSamples, samples);
    for (size_t frame = 0; frame < ramp; ++frame) {
        const float gain = static_cast<float>(ramp - frame) / static_cast<float>(ramp + 1);
        for (size_t ch = 0; ch < frameFloats; ++ch) {
            buffer[start + frame * frameFloats + ch] = anchor[ch] * gain;
        }
    }
}

inline bool ShouldClearRateCompensationForExpectedSilence(bool startupPadding, bool expectedTimelineSilence,
                                                          size_t padSamples, bool rateCompActive) {
    return !startupPadding && expectedTimelineSilence && padSamples > 0 && rateCompActive;
}

inline int64_t ComputeStartupFirstPacketRebaseOffset(int64_t packetStartSamples, bool sawSyncPendingPackets,
                                                     int64_t cappedStartupGapSamples, int64_t rebaseThresholdSamples) {
    (void)packetStartSamples;
    (void)sawSyncPendingPackets;
    (void)cappedStartupGapSamples;
    (void)rebaseThresholdSamples;
    // Startup QPC rebase back-shifts audio relative to FirstVideoCommit startQpc100ns and starves ingest headroom.
    return 0;
}

inline int64_t ComputeSharedStartupFirstPacketRebaseOffset(int64_t earliestPacketStartSamples,
                                                           int64_t cappedStartupGapSamples,
                                                           int64_t rebaseThresholdSamples) {
    return ComputeStartupFirstPacketRebaseOffset(earliestPacketStartSamples, true, cappedStartupGapSamples,
                                                 rebaseThresholdSamples);
}

inline int64_t ApplyStartupPacketTimelineRebaseOffset(int64_t packetStartSamples, int64_t startupRebasedGapSamples) {
    const int64_t clampedPacketStartSamples = std::max<int64_t>(0, packetStartSamples);
    const int64_t clampedRebasedGapSamples = std::max<int64_t>(0, startupRebasedGapSamples);
    if (clampedRebasedGapSamples <= 0) {
        return clampedPacketStartSamples;
    }

    return std::max<int64_t>(0, clampedPacketStartSamples - clampedRebasedGapSamples);
}

inline bool ShouldPreservePendingAudioPacketsForStartupSync(bool isWgcCfrRecording, int64_t wgcStartupExtraDelayQpc) {
    return isWgcCfrRecording && wgcStartupExtraDelayQpc > 0;
}

struct SteadyPlacementCorrectionStats {
    uint64_t gapEvents = 0;
    uint64_t gapSamples = 0;
    uint64_t overlapEvents = 0;
    uint64_t overlapSamples = 0;
};

inline void ObserveSteadyPlacementCorrection(SteadyPlacementCorrectionStats& stats, int64_t gapSamples,
                                             int64_t overlapSamples, bool steadyState) {
    if (!steadyState) {
        return;
    }
    if (gapSamples > 0) {
        ++stats.gapEvents;
        stats.gapSamples += static_cast<uint64_t>(gapSamples);
    } else if (overlapSamples > 0) {
        ++stats.overlapEvents;
        stats.overlapSamples += static_cast<uint64_t>(overlapSamples);
    }
}

inline double ComputePlacementClockMismatchPpm(const SteadyPlacementCorrectionStats& stats,
                                               uint64_t timelineSamples) {
    if (timelineSamples == 0) {
        return 0.0;
    }
    const double net = static_cast<double>(stats.gapSamples) - static_cast<double>(stats.overlapSamples);
    return net * 1000000.0 / static_cast<double>(timelineSamples);
}

inline PacketTimelineAdjustment ComputeStartupAwarePacketTimelineAdjustment(
    int64_t packetStartSamples, int64_t writtenTimelineSamples, int64_t steadyStateSlopSamples,
    int64_t startupWindowSamples, int64_t startupSlopSamples, int64_t startupOverlapTrimThresholdSamples,
    bool firstTimelinePacket = false) {
    const int64_t startupBoundarySamples =
        std::max(std::max<int64_t>(0, packetStartSamples), std::max<int64_t>(0, writtenTimelineSamples));
    const bool startupSettling = startupBoundarySamples < std::max<int64_t>(0, startupWindowSamples);

    PacketTimelineAdjustment adjustment = ComputePacketTimelineAdjustment(
        packetStartSamples, writtenTimelineSamples, startupSettling ? startupSlopSamples : steadyStateSlopSamples);
    if (startupSettling && adjustment.overlapSamples > 0 &&
        adjustment.overlapSamples < std::max<int64_t>(0, startupOverlapTrimThresholdSamples)) {
        adjustment.overlapSamples = 0;
    }
    if (startupSettling && firstTimelinePacket && adjustment.gapSamples == 0) {
        adjustment.gapSamples =
            ComputePacketTimelineAdjustment(packetStartSamples, writtenTimelineSamples, steadyStateSlopSamples)
                .gapSamples;
    }

    return adjustment;
}

struct PreStartHeadTrim {
    int64_t trimSamples = 0;
    bool wholePacket = false;
};

inline PreStartHeadTrim ComputePreStartHeadTrim(uint64_t packetQpc100ns, int64_t startQpc100ns, int sampleRate,
                                                int64_t packetSamples) {
    PreStartHeadTrim trim;
    if (startQpc100ns <= 0 || sampleRate <= 0 || packetSamples <= 0 ||
        packetQpc100ns >= static_cast<uint64_t>(startQpc100ns)) {
        return trim;
    }
    const int64_t leadSamples = static_cast<int64_t>(
        HundredNanosecondsToSamples(static_cast<uint64_t>(startQpc100ns) - packetQpc100ns, sampleRate));
    trim.trimSamples = std::min(leadSamples, packetSamples);
    trim.wholePacket = leadSamples >= packetSamples;
    return trim;
}

inline bool ShouldLatchSourceTimelineOnFirstPacket(const PreStartHeadTrim& headTrim) {
    return !headTrim.wholePacket;
}

inline std::optional<int64_t> ResolveFirstPacketStartupPlacement(uint64_t packetQpc100ns,
                                                                int64_t startQpc100ns, int sourceRate,
                                                                int64_t sourceFrames, int64_t equalizationSamples) {
    if (!packetQpc100ns || startQpc100ns <= 0 || sourceRate <= 0 || sourceFrames <= 0)
        return std::nullopt;
    if (ComputePreStartHeadTrim(packetQpc100ns, startQpc100ns, sourceRate, sourceFrames).wholePacket)
        return std::nullopt;
    const uint64_t delta = packetQpc100ns > static_cast<uint64_t>(startQpc100ns)
        ? packetQpc100ns - static_cast<uint64_t>(startQpc100ns) : 0;
    return static_cast<int64_t>(HundredNanosecondsToSamples(delta, 48000)) + equalizationSamples;
}

inline std::string AppAudioTrackIdentity(const std::string& processName, unsigned long processId, int track) {
    std::string id;
    if (!processName.empty()) {
        id = processName;
        std::transform(id.begin(), id.end(), id.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    } else {
        id = "pid:" + std::to_string(processId);
    }
    return id + "#" + std::to_string(track);
}

inline void ApplyTrackFadeIn(float* interleaved, size_t frames, int channels, int64_t& remaining,
                                   int64_t fadeSamples) {
    if (!interleaved || channels <= 0 || fadeSamples <= 0 || remaining <= 0) {
        remaining = std::max<int64_t>(0, remaining);
        return;
    }
    remaining = std::min(remaining, fadeSamples);
    const int64_t faded = std::min<int64_t>(remaining, static_cast<int64_t>(frames));
    const int64_t startPosition = fadeSamples - remaining;
    for (int64_t s = 0; s < faded; ++s) {
        const float gain = static_cast<float>(startPosition + s) / static_cast<float>(fadeSamples);
        float* frame = interleaved + static_cast<size_t>(s) * static_cast<size_t>(channels);
        for (int ch = 0; ch < channels; ++ch) {
            frame[ch] *= gain;
        }
    }
    remaining -= faded;
}

template <typename InterleavedContainer>
inline void ApplyAnchoredCrossfadeIn(InterleavedContainer& interleaved, const std::vector<float>& anchor,
                                     size_t channels, size_t fadeFrames) {
    if (channels == 0 || fadeFrames == 0) {
        return;
    }
    const size_t frames = std::min(fadeFrames, interleaved.size() / channels);
    for (size_t s = 0; s < frames; ++s) {
        const float alpha = static_cast<float>(s + 1) / static_cast<float>(fadeFrames);
        for (size_t ch = 0; ch < channels; ++ch) {
            const float start = ch < anchor.size() ? anchor[ch] : 0.0f;
            float& sample = interleaved[s * channels + ch];
            sample = start + (sample - start) * alpha;
        }
    }
}

inline void ApplySoftKneeLimiter(float* buffer, size_t count, float knee = 0.9f) {
    if (!buffer || count == 0) {
        return;
    }
    const float range = 1.0f - knee;
    if (range <= 0.0f) {
        return;
    }
    const float scale = 1.0f / range;
    for (size_t i = 0; i < count; ++i) {
        float s = buffer[i];
        if (s > knee) {
            const float excess = (s - knee) * scale;
            buffer[i] = knee + range * (excess / (1.0f + excess));
        } else if (s < -knee) {
            const float excess = (-s - knee) * scale;
            buffer[i] = -(knee + range * (excess / (1.0f + excess)));
        }
    }
}

}
