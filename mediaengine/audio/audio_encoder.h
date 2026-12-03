#pragma once

#include <algorithm>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <vector>
#include "common/config/config.h"
#include "audio_resampler.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
}

class AudioEncoder {
public:
    enum class FinalFramePolicy {
        ExactShortFrame,
        PadAndSignalDiscard,
        BlockAlignedPcm,
    };

    struct AudioCodecRuntimeContract {
        std::string encoderName;
        AVCodecID codecId = AV_CODEC_ID_NONE;
        AVSampleFormat sampleFormat = AV_SAMPLE_FMT_NONE;
        int sampleRate = 0;
        int channels = 0;
        uint32_t channelMask = 0;
        int rawBitDepth = 0;
        int frameSize = 0;
        int capabilities = 0;
        int initialPadding = 0;
        FinalFramePolicy finalFramePolicy = FinalFramePolicy::ExactShortFrame;
        bool requiresMatroskaCodecDelay = false;
        bool requiresMatroskaDiscardPadding = false;
        bool nativeAacNmr = false;
        int nativeAacNmrSpeed = -1;
        bool valid = false;
    };

    struct AudioFinalizationReport {
        int64_t timelineTargetSamples = 0;
        int64_t inputTimelineSamples = 0;
        int64_t expectedSourceSilenceSamples = 0;
        int64_t codecSubmittedSamples = 0;
        int64_t primingSamples = 0;
        int64_t terminalPaddingSamples = 0;
        int64_t packetEndpointSamples = 0;
        int64_t expectedDecodedSamples = 0;
        uint64_t packetCount = 0;
        uint64_t packetBytes = 0;
        uint64_t controlPacketCount = 0;
        uint64_t durationlessPacketCount = 0;
        int64_t contentHoleSamples = 0;
        bool drainReachedEof = false;
        bool protocolError = false;
    };

    struct EncodeResult {
        int64_t acceptedSamples = 0;
        int64_t submittedSamples = 0;
        int64_t trimmedSamples = 0;
        bool failed = false;
    };

    AudioEncoder();
    ~AudioEncoder();

    bool Init(const AudioConfig& config, std::function<void(AVPacket*)> packetCallback);

    AVCodecContext* GetCodecContext() const {
        return codecCtx;
    }
    bool IsReady() const {
        return initDone && codecCtx != nullptr;
    }
    const AudioCodecRuntimeContract& GetRuntimeContract() const {
        return runtimeContract;
    }
    const AudioFinalizationReport& GetFinalizationReport() const {
        return finalizationReport;
    }
    void SetExpectedSourceSilenceSamples(int64_t samples) {
        finalizationReport.expectedSourceSilenceSamples = std::max<int64_t>(0, samples);
    }
    void AccountContentHole(int64_t samples) {
        if (samples > 0) {
            finalizationReport.contentHoleSamples += samples;
        }
    }

    bool Reinit() {
        if (!savedConfig.codec.empty() && onPacket) {
            return Init(savedConfig, onPacket);
        }
        return false;
    }

    EncodeResult EncodeSamples(const uint8_t* data, int sizeBytes, int channels, int sampleRate, int bitsPerSample,
                               int validBitsPerSample, int blockAlign, bool isFloat, uint32_t channelMask,
                               int64_t timestamp);
    EncodeResult EncodeSamples(const uint8_t* data, int sizeBytes, int channels, int sampleRate, int bitsPerSample,
                               int validBitsPerSample, int blockAlign, bool isFloat, int64_t timestamp);

    void SetStreamIndex(int index);

    bool ResetForRecordingStart(int64_t startUs, uint64_t generation);
    void SetRecordingEndUs(int64_t endUs) {
        recordingEndUs = endUs;
    }

    using VideoTimeGetter = std::function<int64_t()>;
    void SetVideoTimeGetter(VideoTimeGetter getter) {
        videoTimeGetter = std::move(getter);
    }

    int64_t GetSamplesCount() const {
        return samplesCount;
    }
    int GetStreamIndex() const {
        return streamIndex;
    }
    void Stop();
    void Cancel();

private:
    void Finish(bool flush);
    std::function<void(AVPacket*)> onPacket;
    AVCodecContext* codecCtx;
    std::unique_ptr<AudioResampler> resampler;

    AudioResampler::InputFormat currentInputFormat;

    AVAudioFifo* audioFifo;

    AVFrame* frame;
    int64_t samplesCount;
    int streamIndex;

    bool initDone;
    AVCodecID savedCodecId;
    std::string savedCodecName;
    AudioConfig savedConfig;
    int64_t firstTimestamp;
    int64_t recordingStartUs;
    int64_t recordingEndUs;
    int64_t lastPacketTimestampMs;
    uint64_t recordingResetGeneration = 0;
    int fifoCapacity = 32768;
    int64_t resampledSamplesTotal = 0;

    VideoTimeGetter videoTimeGetter;

    int64_t lastInputTimestamp = -1;

    std::deque<AVPacket*> pendingPackets;

    bool warnedOnce = false;
    bool warnedMax = false;

    int fifoLogCounter = 0;
    int frameLogCounter = 0;
    int noPacketCount = 0;
    int endDropLogCount = 0;
    int residualHoleLogCount = 0;
    bool allowShortFinalFrame = true;
    int outputChannels = 2;
    uint32_t outputChannelMask = 0;

    int64_t totalAcceptedSamples = 0;
    AudioCodecRuntimeContract runtimeContract;
    AudioFinalizationReport finalizationReport;

    void ApplyPacketDuration(AVPacket* pkt);
    int ReceivePackets();
    void AppendSilenceHole(int64_t holeSamples);
    int64_t SamplesAllowedBeforeRecordingEnd() const;
    void PlaceRefusedChunkHole(int64_t chunkSamplesAtCodecRate, EncodeResult& result);
    void Flush();
    void DrainIntakeResamplerTail();
    void ReleaseCodecResources();
};
