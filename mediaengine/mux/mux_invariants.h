#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

namespace ce::mux {

enum class HeaderValidationIssue : uint8_t {
    kNone = 0,
    kMissingStream,
    kMissingCodecParams,
    kInvalidTimeBase,
};

enum class VideoOutputDisposition : uint8_t {
    kPublish = 0,
    kDiscardCancelled,
    kDiscardNoVideo,
    kPublishAfterFinalizeFailure,
    kPublishAfterCancel,
};

inline VideoOutputDisposition SelectVideoOutputDisposition(bool cancellationRequested, int trailerResult,
                                                           int closeResult, int64_t finalDurationUs,
                                                           uint64_t writtenVideoPackets) {
    if (writtenVideoPackets == 0) {
        return cancellationRequested ? VideoOutputDisposition::kDiscardCancelled
                                     : VideoOutputDisposition::kDiscardNoVideo;
    }
    if (cancellationRequested) {
        return VideoOutputDisposition::kPublishAfterCancel;
    }
    if (trailerResult < 0 || closeResult < 0 || finalDurationUs <= 0) {
        return VideoOutputDisposition::kPublishAfterFinalizeFailure;
    }
    return VideoOutputDisposition::kPublish;
}

inline bool IsOutputIoDeadlineExpired(uint64_t deadlineMs, uint64_t nowMs) {
    return deadlineMs != 0 && nowMs >= deadlineMs;
}

inline constexpr uint64_t kLiveOutputIoTimeoutMs = 5000;
inline constexpr uint64_t kLocalOutputIoTimeoutMs = 30000;

inline constexpr uint64_t kWriterFinalizeStallTimeoutMs = kLocalOutputIoTimeoutMs + 15000;

class WriterFinalizeProgressWatch {
public:
    void Begin(uint64_t progress, uint64_t nowMs) {
        lastProgress_ = progress;
        lastProgressTickMs_ = nowMs;
    }

    uint64_t Observe(uint64_t progress, uint64_t nowMs) {
        if (progress != lastProgress_) {
            lastProgress_ = progress;
            lastProgressTickMs_ = nowMs;
        }
        return nowMs >= lastProgressTickMs_ ? nowMs - lastProgressTickMs_ : 0;
    }

private:
    uint64_t lastProgress_ = 0;
    uint64_t lastProgressTickMs_ = 0;
};

inline bool IsWriterFinalizeStalled(uint64_t idleMs) {
    return idleMs >= kWriterFinalizeStallTimeoutMs;
}

inline bool IsFinalizedOutputDegraded(uint32_t muxOutputErrors, uint32_t hdrMetadataDrops,
                                      bool cfrCoverageIncomplete, bool finalizeTimedOut) {
    return muxOutputErrors > 0 || hdrMetadataDrops > 0 || cfrCoverageIncomplete || finalizeTimedOut;
}

inline bool ShouldPublishVideoOutput(VideoOutputDisposition disposition) {
    return disposition == VideoOutputDisposition::kPublish ||
           disposition == VideoOutputDisposition::kPublishAfterFinalizeFailure ||
           disposition == VideoOutputDisposition::kPublishAfterCancel;
}

inline bool ShouldPublishAudioOnlyOutput(bool trailerSucceeded, bool closeSucceeded, uint64_t writtenPackets) {
    return writtenPackets > 0 || (trailerSucceeded && closeSucceeded);
}

inline const char* VideoOutputDispositionToString(VideoOutputDisposition disposition) {
    switch (disposition) {
        case VideoOutputDisposition::kPublish:
            return "publish";
        case VideoOutputDisposition::kDiscardCancelled:
            return "cancelled-before-live";
        case VideoOutputDisposition::kPublishAfterFinalizeFailure:
            return "publish-after-finalize-failure";
        case VideoOutputDisposition::kPublishAfterCancel:
            return "publish-after-cancel";
        case VideoOutputDisposition::kDiscardNoVideo:
            return "no-video-packets";
    }
    return "unknown";
}

inline HeaderValidationIssue ValidateStreamForHeader(bool hasStream, bool hasCodecParams, int timeBaseNum,
                                                     int timeBaseDen) {
    if (!hasStream) {
        return HeaderValidationIssue::kMissingStream;
    }
    if (!hasCodecParams) {
        return HeaderValidationIssue::kMissingCodecParams;
    }
    if (timeBaseNum <= 0 || timeBaseDen <= 0) {
        return HeaderValidationIssue::kInvalidTimeBase;
    }
    return HeaderValidationIssue::kNone;
}

inline const char* HeaderValidationIssueToString(HeaderValidationIssue issue) {
    switch (issue) {
        case HeaderValidationIssue::kNone:
            return "none";
        case HeaderValidationIssue::kMissingStream:
            return "missing stream";
        case HeaderValidationIssue::kMissingCodecParams:
            return "missing codec parameters";
        case HeaderValidationIssue::kInvalidTimeBase:
            return "invalid time base";
    }
    return "unknown";
}

inline int64_t ComputeDurationDeltaUs(int64_t lhsUs, int64_t rhsUs) {
    return lhsUs >= rhsUs ? (lhsUs - rhsUs) : (rhsUs - lhsUs);
}

inline bool IsDurationWithinToleranceUs(int64_t lhsUs, int64_t rhsUs, int64_t toleranceUs = 0) {
    if (toleranceUs < 0) {
        toleranceUs = 0;
    }
    return ComputeDurationDeltaUs(lhsUs, rhsUs) <= toleranceUs;
}

inline int64_t CeilDurationUnitUs(int64_t numerator, int64_t denominator) {
    if (numerator <= 0 || denominator <= 0) {
        return 0;
    }
    return (numerator * 1000000LL + denominator - 1) / denominator;
}

inline int64_t ComputeAudioMuxRoundingToleranceUs(int sampleRate, int timeBaseNum, int timeBaseDen) {
    int64_t toleranceUs = 1;
    if (sampleRate > 0) {
        toleranceUs = std::max<int64_t>(toleranceUs, CeilDurationUnitUs(1, sampleRate));
    }
    if (timeBaseNum > 0 && timeBaseDen > 0) {
        toleranceUs = std::max<int64_t>(toleranceUs, CeilDurationUnitUs(timeBaseNum, timeBaseDen));
    }
    return toleranceUs;
}

inline int64_t ComputeAudioPaddingDurationUs(uint64_t samples, int sampleRate) {
    if (samples == 0 || sampleRate <= 0) {
        return 0;
    }
    return static_cast<int64_t>((samples * 1000000ULL + static_cast<uint64_t>(sampleRate) / 2ULL) /
                                static_cast<uint64_t>(sampleRate));
}

inline int64_t ComputeDecodedAudioDurationUs(int64_t packetCoverageDurationUs, int sampleRate,
                                             uint64_t initialPaddingSamples, uint64_t terminalPaddingSamples) {
    if (packetCoverageDurationUs <= 0) {
        return 0;
    }
    const int64_t paddingUs = ComputeAudioPaddingDurationUs(initialPaddingSamples + terminalPaddingSamples, sampleRate);
    return std::max<int64_t>(0, packetCoverageDurationUs - paddingUs);
}

inline uint64_t ComputeResidualTerminalDiscardSamples(uint64_t endSkipSamples, int64_t terminalPacketDurationSamples,
                                                      int64_t frameSamples) {
    if (terminalPacketDurationSamples <= 0 || frameSamples <= terminalPacketDurationSamples) {
        return endSkipSamples;
    }
    const uint64_t impliedByDuration = static_cast<uint64_t>(frameSamples - terminalPacketDurationSamples);
    return endSkipSamples > impliedByDuration ? endSkipSamples - impliedByDuration : 0;
}

inline int64_t ComputeCfrAudioLatticeFrameQuantum(int fps, const std::vector<int>& sampleRates) {
    if (fps <= 0) {
        return 0;
    }
    int64_t quantum = 1;
    for (int sampleRate : sampleRates) {
        if (sampleRate <= 0) {
            continue;
        }
        const int64_t rateQuantum = fps / std::gcd(fps, sampleRate);
        const int64_t divisor = std::gcd(quantum, rateQuantum);
        if (quantum > std::numeric_limits<int64_t>::max() / (rateQuantum / divisor)) {
            return 0;
        }
        quantum *= rateQuantum / divisor;
    }
    return quantum;
}

inline int64_t ComputeCfrAudioLatticeExtensionFrames(int64_t frameCount, int64_t frameQuantum) {
    if (frameCount < 0 || frameQuantum <= 0) {
        return 0;
    }
    const int64_t remainder = frameCount % frameQuantum;
    return remainder == 0 ? 0 : frameQuantum - remainder;
}

inline int64_t ChoosePostMuxStreamStartUs(int64_t streamStartUs, bool hasStreamStart, int64_t firstPacketStartUs,
                                          bool hasFirstPacketStart) {
    if (hasStreamStart && hasFirstPacketStart) {
        return std::min(streamStartUs, firstPacketStartUs);
    }
    if (hasStreamStart) {
        return streamStartUs;
    }
    if (hasFirstPacketStart) {
        return firstPacketStartUs;
    }
    return 0;
}

struct PacketTimelineStats {
    bool seen = false;
    uint32_t packetCount = 0;
    int64_t firstStartUs = 0;
    int64_t lastStartUs = 0;
    int64_t lastEndUs = 0;
    int64_t lastDecodedEndUs = 0;
    int64_t maxForwardStartGapUs = 0;
    int64_t maxPacketDurationSamples = 0;
};

inline int64_t ComputePacketEndUs(int64_t packetStartUs, int64_t packetDurationUs) {
    return std::max<int64_t>(0, packetStartUs) + std::max<int64_t>(0, packetDurationUs);
}

inline void ObservePacketTimeline(PacketTimelineStats& stats, int64_t packetStartUs, int64_t packetDurationUs,
                                  int64_t terminalDiscardUs = 0) {
    const int64_t clampedStartUs = std::max<int64_t>(0, packetStartUs);
    const int64_t packetEndUs = ComputePacketEndUs(packetStartUs, packetDurationUs);
    if (!stats.seen) {
        stats.seen = true;
        stats.firstStartUs = clampedStartUs;
        stats.lastStartUs = clampedStartUs;
    } else if (clampedStartUs >= stats.lastStartUs) {
        stats.maxForwardStartGapUs = std::max(stats.maxForwardStartGapUs, clampedStartUs - stats.lastStartUs);
        stats.lastStartUs = clampedStartUs;
    }
    stats.packetCount++;
    stats.lastEndUs = std::max(stats.lastEndUs, packetEndUs);
    stats.lastDecodedEndUs =
        std::max(stats.lastDecodedEndUs, std::max<int64_t>(0, packetEndUs - std::max<int64_t>(0, terminalDiscardUs)));
}

inline bool PacketTimelineExceedsTarget(const PacketTimelineStats& stats, int64_t targetDurationUs,
                                        int64_t toleranceUs = 0) {
    if (!stats.seen) {
        return false;
    }
    return stats.lastEndUs > targetDurationUs + std::max<int64_t>(0, toleranceUs);
}

}
