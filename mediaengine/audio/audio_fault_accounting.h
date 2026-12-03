#pragma once

#include <algorithm>
#include <cstdint>
#include <mutex>

#include "mediaengine/audio/audio_sync/timeline_constants.h"

namespace ce::audio {

inline int64_t ComputeConsumedChunkHoleSamples(int64_t consumedChunkSamples, int64_t acceptedSamples, bool failed,
                                               int64_t trimmedSamples = 0) {
    if (!failed || consumedChunkSamples <= 0) {
        return 0;
    }
    const int64_t accounted = std::max<int64_t>(0, acceptedSamples) + std::max<int64_t>(0, trimmedSamples);
    return consumedChunkSamples - std::min(accounted, consumedChunkSamples);
}

inline int64_t ComputeOutputRateChunkSamples(int64_t chunkSamples, int chunkRate, int outputRate) {
    if (chunkRate > 0 && chunkRate == outputRate) {
        return chunkSamples;
    }
    return ComputeDurationUsToSamples(ComputeSamplesToDurationUs(chunkSamples, chunkRate), outputRate);
}

struct RecordingAudioLossEvidence {
    uint64_t overrunLostSamples = 0;
    bool audioWorkerFailed = false;
};

inline bool IsRecordingAudioContentLost(const RecordingAudioLossEvidence& evidence) {
    return evidence.overrunLostSamples > 0 || evidence.audioWorkerFailed;
}

}
