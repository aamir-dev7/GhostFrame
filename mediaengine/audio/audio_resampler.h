#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

class AudioResampler {
public:
    enum class FlushResult {
        Output,
        Complete,
        Error,
    };

    struct InputFormat {
        int channels;
        int sampleRate;
        int bitsPerSample;
        int validBitsPerSample;
        bool isFloat;
        int blockAlign;
        uint32_t channelMask = 0;
    };

    struct OutputFormat {
        int channels;
        int sampleRate;
        AVSampleFormat sampleFmt;
        uint32_t channelMask = 0;
    };

    AudioResampler();
    ~AudioResampler();

    AudioResampler(const AudioResampler&) = delete;
    AudioResampler& operator=(const AudioResampler&) = delete;

    bool Init(const InputFormat& input, const OutputFormat& output);

    bool Process(const uint8_t* inputData, int inputBytes, uint8_t*** outputData, int* outputSamples);

    FlushResult Flush(uint8_t*** outputData, int* outputSamples);

    int64_t GetDelay() const;

    bool IsReady() const {
        return swrCtx != nullptr;
    }

    const OutputFormat& GetOutputFormat() const {
        return outFmt;
    }

    const InputFormat& GetInputFormat() const {
        return inFmt;
    }

    static void FreeOutputBuffer(uint8_t** data);

    void SetMaxCompensationPercent(double percent) {
        maxCompensationPercent_ = std::clamp(percent, 0.0, 15.0);
    }

    int32_t GetMaxCompensationDelta() const {
        return outFmt.sampleRate > 0
                   ? static_cast<int32_t>(std::lround(
                         (outFmt.sampleRate * COMPENSATION_PERIOD_SEC * maxCompensationPercent_) / 100.0))
                   : 0;
    }

    SwrContext* GetSwrContext() const {
        return swrCtx;
    }

    bool Reset();

    void ResetClockTracking();

private:
    SwrContext* swrCtx;
    InputFormat inFmt;
    OutputFormat outFmt;

    std::vector<uint8_t> unpackBuffer;

    int64_t lastDriftSamples = 0;
    bool compensationActive = false;

    double smoothedDrift = 0.0;
    int32_t currentDelta = 0;

    double integralError = 0.0;
    static constexpr double kKpSteady = 0.12;
    static constexpr double kKiSteady = 0.025;
    static constexpr double kKpFast = 0.20;
    static constexpr double kKiFast = 0.04;
    static constexpr double kSmoothingAlpha = 0.95;
    static const int COMPENSATION_PERIOD_SEC = 10;

    bool fastModeActive = true;

    int64_t lastCompensationTimeMs = 0;
    double maxCompensationPercent_ = 1.0;

    int largeSkipCounter_ = 0;
    int limitLogCounter_ = 0;
    bool targetSaturated_ = false;

    AVSampleFormat DetermineInputFormat() const;

    bool Unpack24BitTo32Bit(const uint8_t* input, int inputBytes, uint8_t** output, int* outputBytes);
};
