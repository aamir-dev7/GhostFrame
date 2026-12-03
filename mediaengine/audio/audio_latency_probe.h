#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "audio_time_utils.h"

namespace ce::av_sync {
struct LatencyChannelBlock;
}

namespace ce::audio {

inline constexpr double kMinPlausibleLatencyMs = 0.0;
inline constexpr double kMaxPlausibleLatencyMs = 2000.0;

inline constexpr double kProbePi = 3.14159265358979323846;

struct ProbeMarkerSpec {
    double sampleRate = 48000.0;
    double markerFreqHz = 0.0;
    double amplitude = 0.0;
    int leadInFrames = 0;
    int markerFrames = 0;
    int tailFrames = 0;
    bool valid = false;

    int totalFrames() const {
        return leadInFrames + markerFrames + tailFrames;
    }
};

inline ProbeMarkerSpec ResolveProbeMarkerSpec(int sampleRate) {
    ProbeMarkerSpec spec;
    if (sampleRate < 44100) {
        return spec;
    }
    spec.sampleRate = static_cast<double>(sampleRate);
    const double nyquist = spec.sampleRate * 0.5;
    double freq = std::min(nyquist * 0.92, std::max(20000.0, spec.sampleRate * 0.46));
    if (freq >= nyquist) {
        freq = nyquist * 0.92;
    }
    spec.markerFreqHz = freq;
    spec.amplitude = 0.015;
    spec.leadInFrames = static_cast<int>(spec.sampleRate * 0.060);
    spec.markerFrames = static_cast<int>(spec.sampleRate * 0.040);
    spec.tailFrames = static_cast<int>(spec.sampleRate * 0.020);
    spec.valid = spec.markerFrames > 0;
    return spec;
}

inline void GenerateProbeMarkerMono(const ProbeMarkerSpec& spec, std::vector<float>& out) {
    out.clear();
    if (!spec.valid) {
        return;
    }
    out.assign(static_cast<size_t>(spec.totalFrames()), 0.0f);
    const double w = 2.0 * kProbePi * spec.markerFreqHz / spec.sampleRate;
    for (int i = 0; i < spec.markerFrames; ++i) {
        const double hann = 0.5 - 0.5 * std::cos(2.0 * kProbePi * i / std::max(1, spec.markerFrames - 1));
        const double s = spec.amplitude * hann * std::sin(w * i);
        out[static_cast<size_t>(spec.leadInFrames) + static_cast<size_t>(i)] = static_cast<float>(s);
    }
}

inline double GoertzelPower(const float* x, int n, double sampleRate, double freqHz) {
    if (!x || n <= 0 || sampleRate <= 0.0) {
        return 0.0;
    }
    const double w = 2.0 * kProbePi * freqHz / sampleRate;
    const double coeff = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < n; ++i) {
        const double s0 = static_cast<double>(x[i]) + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
    return power / static_cast<double>(n);
}

inline int DetectMarkerCenterFrame(const float* captured, size_t frames, int sampleRate, double markerFreqHz,
                                   int windowFrames = 0, int hopFrames = 0, double peakOverFloorMin = 8.0) {
    if (!captured || sampleRate <= 0 || markerFreqHz <= 0.0) {
        return -1;
    }
    if (windowFrames <= 0) {
        windowFrames = std::max(64, sampleRate / 200);
    }
    if (hopFrames <= 0) {
        hopFrames = std::max(1, windowFrames / 2);
    }
    if (frames < static_cast<size_t>(windowFrames)) {
        return -1;
    }

    const size_t lastStart = frames - static_cast<size_t>(windowFrames);
    std::vector<double> powers;
    std::vector<size_t> starts;
    powers.reserve(lastStart / static_cast<size_t>(hopFrames) + 1);
    starts.reserve(powers.capacity());
    double peak = 0.0;
    size_t peakIdx = 0;
    for (size_t start = 0; start <= lastStart; start += static_cast<size_t>(hopFrames)) {
        const double p = GoertzelPower(captured + start, windowFrames, static_cast<double>(sampleRate), markerFreqHz);
        if (p > peak) {
            peak = p;
            peakIdx = powers.size();
        }
        powers.push_back(p);
        starts.push_back(start);
    }
    if (peak <= 0.0 || powers.empty()) {
        return -1;
    }

    std::vector<double> sorted = powers;
    std::sort(sorted.begin(), sorted.end());
    const double medianFloor = sorted[sorted.size() / 2];
    const double effectiveFloor = std::max(medianFloor, peak * 1e-12);
    if (peak < effectiveFloor * peakOverFloorMin) {
        return -1;
    }

    const double runThreshold = peak * 0.5;
    int runLen = 1;
    for (size_t i = peakIdx; i > 0 && powers[i - 1] >= runThreshold; --i) {
        ++runLen;
    }
    for (size_t i = peakIdx + 1; i < powers.size() && powers[i] >= runThreshold; ++i) {
        ++runLen;
    }
    if (runLen < 4) {
        return -1;
    }

    return static_cast<int>(starts[peakIdx]) + windowFrames / 2;
}

inline constexpr double kProbeEarlyStopGuardSeconds = 0.040;
inline constexpr double kProbeEarlyStopDecayRatio = 8.0;

inline int DetectCompletedMarkerCenterFrame(const float* captured, size_t frames, const ProbeMarkerSpec& spec) {
    if (!captured || !spec.valid || spec.markerFrames <= 0 || spec.sampleRate <= 0.0) {
        return -1;
    }
    const int sampleRate = static_cast<int>(spec.sampleRate);
    const size_t guardFrames = static_cast<size_t>(spec.sampleRate * kProbeEarlyStopGuardSeconds);
    const size_t halfMarkerFrames = static_cast<size_t>(spec.markerFrames / 2);
    const size_t minFrames =
        static_cast<size_t>(std::max(0, spec.leadInFrames)) + static_cast<size_t>(spec.markerFrames) + guardFrames;
    if (frames < minFrames) {
        return -1;
    }
    const int center = DetectMarkerCenterFrame(captured, frames, sampleRate, spec.markerFreqHz);
    if (center < 0) {
        return -1;
    }
    if (frames < static_cast<size_t>(center) + halfMarkerFrames + guardFrames) {
        return -1;
    }
    const int windowFrames = std::max(64, sampleRate / 200);
    if (center < windowFrames / 2 || frames < static_cast<size_t>(windowFrames)) {
        return -1;
    }
    const double centerPower =
        GoertzelPower(captured + (center - windowFrames / 2), windowFrames, spec.sampleRate, spec.markerFreqHz);
    const double tailPower = GoertzelPower(captured + (frames - static_cast<size_t>(windowFrames)), windowFrames,
                                           spec.sampleRate, spec.markerFreqHz);
    if (!(centerPower > 0.0) || tailPower * kProbeEarlyStopDecayRatio > centerPower) {
        return -1;
    }
    return center;
}

inline double ComputeRenderLatencyMs(uint64_t loopbackMarkerQpc100ns, uint64_t renderMarkerQpc100ns) {
    const double diff100ns =
        static_cast<double>(static_cast<int64_t>(loopbackMarkerQpc100ns) - static_cast<int64_t>(renderMarkerQpc100ns));
    return diff100ns / static_cast<double>(kHundredNanosecondsPerMillisecond);
}

inline bool IsPlausibleLatencyMs(double latencyMs) {
    return latencyMs >= kMinPlausibleLatencyMs && latencyMs <= kMaxPlausibleLatencyMs;
}

struct MedianLatencyResult {
    bool ok = false;
    double latencyMs = 0.0;
    int agreeingCount = 0;
};

inline MedianLatencyResult MedianWithConsistency(std::vector<double> values, int minCount, double maxSpreadMs) {
    MedianLatencyResult r;
    if (static_cast<int>(values.size()) < minCount) {
        return r;
    }
    std::sort(values.begin(), values.end());
    const double median = values[values.size() / 2];
    std::vector<double> agree;
    for (double v : values) {
        if (std::fabs(v - median) <= maxSpreadMs) {
            agree.push_back(v);
        }
    }
    if (static_cast<int>(agree.size()) < minCount) {
        return r;
    }
    std::sort(agree.begin(), agree.end());
    r.latencyMs = agree[agree.size() / 2];
    r.agreeingCount = static_cast<int>(agree.size());
    r.ok = true;
    return r;
}

struct LatencyCacheEntry {
    std::string key;
    double latencyMs = 0.0;
};

inline std::string SanitizeCacheToken(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c == '=' || c == '\r' || c == '\n') {
            c = '_';
        }
    }
    return out;
}

inline std::string MakeRenderEndpointCacheKey(const std::string& deviceId, int sampleRate, int channels,
                                              int bitsPerSample, int blockAlign, uint32_t channelMask,
                                              uint64_t defaultPeriod100ns, uint64_t minPeriod100ns) {
    return SanitizeCacheToken(deviceId) + "|sr" + std::to_string(sampleRate) + "|ch" + std::to_string(channels) +
           "|bits" + std::to_string(bitsPerSample) + "|align" + std::to_string(blockAlign) + "|mask" +
           std::to_string(channelMask) + "|period" + std::to_string(defaultPeriod100ns) + "|min" +
           std::to_string(minPeriod100ns);
}

inline bool LookupLatencyCache(const std::vector<LatencyCacheEntry>& entries, const std::string& key, double* outMs) {
    for (const auto& e : entries) {
        if (e.key == key) {
            if (outMs) {
                *outMs = e.latencyMs;
            }
            return true;
        }
    }
    return false;
}

inline void UpsertLatencyCache(std::vector<LatencyCacheEntry>& entries, const std::string& key, double latencyMs) {
    for (auto& e : entries) {
        if (e.key == key) {
            e.latencyMs = latencyMs;
            return;
        }
    }
    entries.push_back(LatencyCacheEntry{key, latencyMs});
}

struct RenderLatencyProbeResult {
    bool ok = false;
    bool measured = false;
    bool fromCache = false;
    double latencyMs = 0.0;
    std::string deviceKey;
    int sampleRate = 0;
    int channels = 0;
};

RenderLatencyProbeResult MeasureRenderEndpointLatency(const std::string& cacheDir, bool forceRemeasure,
                                                      ce::av_sync::LatencyChannelBlock* sessionChannel);

ce::av_sync::LatencyChannelBlock* AcceptRenderLatencyChannel(void* channelBlock);

}
