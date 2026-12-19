#include "audio_resampler.h"
#include <cmath>
#include <cstring>
#include "mediaengine/engine/mediaengine.h"

extern "C" {
#include <libavutil/opt.h>
}

AudioResampler::AudioResampler() : swrCtx(nullptr) {
    inFmt = {};
    outFmt = {};
}

AudioResampler::~AudioResampler() {
    if (swrCtx) {
        swr_free(&swrCtx);
        swrCtx = nullptr;
    }
}

AVSampleFormat AudioResampler::DetermineInputFormat() const {
    if (inFmt.isFloat) {
        return AV_SAMPLE_FMT_FLT;
    }

    const int containerBits = inFmt.bitsPerSample > 0 ? inFmt.bitsPerSample : inFmt.validBitsPerSample;

    switch (containerBits) {
        case 16:
            return AV_SAMPLE_FMT_S16;
        case 24:
        case 32:
            return AV_SAMPLE_FMT_S32;
        default:
            DLL_Log("[AudioResampler] Unknown bit depth %d, defaulting to S16", containerBits);
            return AV_SAMPLE_FMT_S16;
    }
}

bool AudioResampler::Unpack24BitTo32Bit(const uint8_t* input, int inputBytes, uint8_t** output, int* outputBytes) {
    int bytesPerSample = 3;
    int numSamples = inputBytes / bytesPerSample;
    int needed = numSamples * 4;

    if (static_cast<int>(unpackBuffer.size()) < needed) {
        unpackBuffer.resize(needed + 1024);
    }

    int32_t* out32 = reinterpret_cast<int32_t*>(unpackBuffer.data());
    for (int i = 0; i < numSamples; i++) {
        int idx = i * 3;
        const uint32_t packed = (static_cast<uint32_t>(input[idx + 2]) << 24) |
                                (static_cast<uint32_t>(input[idx + 1]) << 16) |
                                (static_cast<uint32_t>(input[idx]) << 8);
        out32[i] = static_cast<int32_t>(packed);
    }

    *output = unpackBuffer.data();
    *outputBytes = needed;
    return true;
}

bool AudioResampler::Init(const InputFormat& input, const OutputFormat& output) {
    if (swrCtx) {
        swr_free(&swrCtx);
        swrCtx = nullptr;
    }

    inFmt = input;
    outFmt = output;

    if (input.channels <= 0 || output.channels <= 0) {
        DLL_Log("[AudioResampler] Invalid channel count (in=%d out=%d)", input.channels, output.channels);
        return false;
    }

    AVSampleFormat inputSampleFmt = DetermineInputFormat();

    // A mask whose channel count disagrees with the reported channel count
    // makes swr read/write a different number of channels than the buffers
    // sized from `channels` (heap overflow). The mask is only a hint, so
    // reconcile it to the count here as the last line of defence.
    auto BuildLayout = [](AVChannelLayout* layout, uint32_t mask, int channels, const char* label) {
        if (mask != 0) {
            if (av_channel_layout_from_mask(layout, mask) < 0) {
                DLL_Log("[AudioResampler] Unknown %s channel mask 0x%x for %d channels; using default layout",
                        label, mask, channels);
            } else if (layout->nb_channels == static_cast<uint32_t>(channels)) {
                return;
            } else {
                DLL_Log("[AudioResampler] %s channel mask 0x%x resolves to %u channels, but %d were reported; "
                        "using the default layout for %d channels",
                        label, mask, layout->nb_channels, channels, channels);
                av_channel_layout_uninit(layout);
            }
        }
        av_channel_layout_default(layout, channels);
    };
    AVChannelLayout inLayout{};
    AVChannelLayout outLayout{};
    BuildLayout(&inLayout, input.channelMask, input.channels, "input");
    BuildLayout(&outLayout, output.channelMask, output.channels, "output");

    int ret = swr_alloc_set_opts2(&swrCtx, &outLayout, output.sampleFmt, output.sampleRate, &inLayout, inputSampleFmt,
                                  input.sampleRate, 0, nullptr);
    av_channel_layout_uninit(&inLayout);
    av_channel_layout_uninit(&outLayout);

    if (ret < 0 || !swrCtx) {
        char errbuf[256];
        av_strerror(ret, errbuf, sizeof(errbuf));
        DLL_Log("[AudioResampler] Failed to allocate context: %s", errbuf);
        return false;
    }

    av_opt_set_int(swrCtx, "filter_size", 32, 0);

    if (av_get_bytes_per_sample(output.sampleFmt) < av_get_bytes_per_sample(inputSampleFmt)) {
        av_opt_set_int(swrCtx, "dither_method", SWR_DITHER_TRIANGULAR_HIGHPASS, 0);
    }

    ret = swr_init(swrCtx);
    if (ret < 0) {
        char errbuf[256];
        av_strerror(ret, errbuf, sizeof(errbuf));
        DLL_Log("[AudioResampler] Failed to init context: %s", errbuf);
        swr_free(&swrCtx);
        swrCtx = nullptr;
        return false;
    }

    DLL_Log("[AudioResampler] Initialized: %dHz %dch mask=0x%x %s -> %dHz %dch mask=0x%x fmt=%d", input.sampleRate,
            input.channels, input.channelMask, input.isFloat ? "float" : "int", output.sampleRate, output.channels,
            output.channelMask, (int)output.sampleFmt);

    return true;
}

bool AudioResampler::Process(const uint8_t* inputData, int inputBytes, uint8_t*** outputData, int* outputSamples) {
    if (!swrCtx) {
        DLL_Log("[AudioResampler] Not initialized");
        return false;
    }

    const uint8_t* srcData = inputData;
    int srcBytes = inputBytes;

    bool isPacked24Bit = !inFmt.isFloat && inFmt.bitsPerSample == 24;

    if (isPacked24Bit) {
        uint8_t* unpacked = nullptr;
        int unpackedBytes = 0;
        if (!Unpack24BitTo32Bit(inputData, inputBytes, &unpacked, &unpackedBytes)) {
            return false;
        }
        srcData = unpacked;
        srcBytes = unpackedBytes;
    }

    int bytesPerInputFrame;
    if (isPacked24Bit || inFmt.isFloat) {
        bytesPerInputFrame = 4 * inFmt.channels;
    } else {
        bytesPerInputFrame = (inFmt.bitsPerSample / 8) * inFmt.channels;
    }

    int inputSamplesCount = srcBytes / bytesPerInputFrame;
    if (inputSamplesCount <= 0) {
        return false;
    }

    int64_t delay = swr_get_delay(swrCtx, inFmt.sampleRate);
    int64_t maxOutputSamples64 =
        av_rescale_rnd(delay + inputSamplesCount, outFmt.sampleRate, inFmt.sampleRate, AV_ROUND_UP);
    int maxOutputSamples = static_cast<int>(std::min<int64_t>(maxOutputSamples64, INT_MAX / 2));

    uint8_t** outBuf = nullptr;
    int ret =
        av_samples_alloc_array_and_samples(&outBuf, nullptr, outFmt.channels, maxOutputSamples, outFmt.sampleFmt, 0);

    if (ret < 0) {
        DLL_Log("[AudioResampler] Failed to allocate output buffer");
        return false;
    }

    int convertedSamples = swr_convert(swrCtx, outBuf, maxOutputSamples, &srcData, inputSamplesCount);

    if (convertedSamples < 0) {
        char errbuf[256];
        av_strerror(convertedSamples, errbuf, sizeof(errbuf));
        DLL_Log("[AudioResampler] Conversion failed: %s", errbuf);
        av_freep(reinterpret_cast<void*>(&outBuf[0]));
        av_freep(reinterpret_cast<void*>(&outBuf));
        return false;
    }

    *outputData = outBuf;
    *outputSamples = convertedSamples;
    return true;
}

AudioResampler::FlushResult AudioResampler::Flush(uint8_t*** outputData, int* outputSamples) {
    if (!outputData || !outputSamples) {
        return FlushResult::Error;
    }
    *outputData = nullptr;
    *outputSamples = 0;

    if (!swrCtx) {
        return FlushResult::Error;
    }

    int64_t delay = swr_get_delay(swrCtx, outFmt.sampleRate);
    if (delay <= 0) {
        return FlushResult::Complete;
    }

    uint8_t** outBuf = nullptr;
    int ret = av_samples_alloc_array_and_samples(&outBuf, nullptr, outFmt.channels, (int)delay, outFmt.sampleFmt, 0);

    if (ret < 0) {
        DLL_Log("[AudioResampler] Failed to allocate flush output buffer");
        return FlushResult::Error;
    }

    int convertedSamples = swr_convert(swrCtx, outBuf, (int)delay, nullptr, 0);

    if (convertedSamples < 0) {
        char errbuf[256];
        av_strerror(convertedSamples, errbuf, sizeof(errbuf));
        DLL_Log("[AudioResampler] Flush conversion failed: %s", errbuf);
        av_freep(reinterpret_cast<void*>(&outBuf[0]));
        av_freep(reinterpret_cast<void*>(&outBuf));
        return FlushResult::Error;
    }
    if (convertedSamples == 0) {
        av_freep(reinterpret_cast<void*>(&outBuf[0]));
        av_freep(reinterpret_cast<void*>(&outBuf));
        return FlushResult::Complete;
    }

    *outputData = outBuf;
    *outputSamples = convertedSamples;
    return FlushResult::Output;
}

int64_t AudioResampler::GetDelay() const {
    if (!swrCtx) {
        return 0;
    }
    return swr_get_delay(swrCtx, outFmt.sampleRate);
}

void AudioResampler::FreeOutputBuffer(uint8_t** data) {
    if (data) {
        av_freep(reinterpret_cast<void*>(&data[0]));
        av_freep(reinterpret_cast<void*>(&data));
    }
}

bool AudioResampler::Reset() {
    if (!swrCtx)
        return false;

    swr_convert(swrCtx, nullptr, 0, nullptr, 0);
    int ret = swr_init(swrCtx);
    ResetClockTracking();
    return (ret >= 0);
}

void AudioResampler::ResetClockTracking() {
    lastDriftSamples = 0;
    compensationActive = false;
    smoothedDrift = 0.0;
    currentDelta = 0;
    integralError = 0.0;
    lastCompensationTimeMs = 0;
    fastModeActive = true;
    targetSaturated_ = false;
}
