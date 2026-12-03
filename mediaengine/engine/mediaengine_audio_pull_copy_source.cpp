#include "mediaengine_internal.h"

bool MediaEngine::CopySourcePostResampleSamples(AudioPullState& s, int track, size_t srcIdx) {
    auto& CHANNELS = s.CHANNELS;
    auto& totalFloats = s.totalFloats;
    auto& activeSources = s.activeSources;
    auto& srcData = s.srcData;
    auto& available = s.available;
    auto& toCopy = s.toCopy;
    auto& syntheticCopiedSamples = s.syntheticCopiedSamples;
    auto& realCopiedSamples = s.realCopiedSamples;
    constexpr int SAMPLE_RATE = AudioPullState::SAMPLE_RATE;
        auto& src = audioSources[srcIdx];
        auto& trackCursorSamples = trackTimelineSamples[track];
                srcData =std::vector<float> (totalFloats, 0.0f);
                available = src.postResampleBuffer.size();
                toCopy = std::min(available, totalFloats);
                syntheticCopiedSamples =
                    std::min<uint64_t>(src.startupSyntheticPostSamples, toCopy / CHANNELS);
                realCopiedSamples = (toCopy / CHANNELS) - syntheticCopiedSamples;

                if (toCopy > 0) {
                    std::copy(src.postResampleBuffer.begin(), src.postResampleBuffer.begin() + toCopy, srcData.begin());
                    src.postResampleBuffer.erase(src.postResampleBuffer.begin(),
                                                 src.postResampleBuffer.begin() + toCopy);
                    ce::audio::ConsumeSyntheticBufferedSamples(src.startupSyntheticPostSamples, toCopy / CHANNELS);
                    if (realCopiedSamples > 0 && src.pendingStartupJoinFade) {
                        ApplyPacketBoundaryFadeIn(srcData.data() + syntheticCopiedSamples * CHANNELS, realCopiedSamples,
                                                  CHANNELS,
                                                  static_cast<size_t>(std::max<int64_t>(1, SAMPLE_RATE / 200)));
                        src.pendingStartupJoinFade = false;
                        src.fadeInAppliedThisPull = true;
                    }
                    if (realCopiedSamples > 0) {
                        activeSources++;
                        src.startupRealAudioSeen = true;
                    }
                }
                src.lastEmittedFrame.assign(static_cast<size_t>(CHANNELS), 0.0f);
                if (toCopy == totalFloats && toCopy >= static_cast<size_t>(CHANNELS)) {
                    const size_t lastFrame = toCopy - static_cast<size_t>(CHANNELS);
                    for (int ch = 0; ch < CHANNELS; ++ch) {
                        src.lastEmittedFrame[static_cast<size_t>(ch)] = srcData[lastFrame + static_cast<size_t>(ch)];
                    }
                }
    return true;
}
