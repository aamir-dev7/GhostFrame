#pragma once

#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>

namespace ce::audio {

constexpr uint64_t kHundredNanosecondsPerSecond = 10000000ULL;
constexpr uint64_t kHundredNanosecondsPerMillisecond = 10000ULL;

inline uint64_t HundredNanosecondsToMilliseconds(uint64_t hundredNanoseconds) {
    return hundredNanoseconds / kHundredNanosecondsPerMillisecond;
}

inline double HundredNanosecondsToSeconds(uint64_t hundredNanoseconds) {
    return static_cast<double>(hundredNanoseconds) / static_cast<double>(kHundredNanosecondsPerSecond);
}

inline uint64_t HundredNanosecondsToSamples(uint64_t hundredNanoseconds, int sampleRate) {
    if (sampleRate <= 0 || hundredNanoseconds == 0) {
        return 0;
    }

    const uint64_t wholeSeconds = hundredNanoseconds / kHundredNanosecondsPerSecond;
    const uint64_t remainingHundredNanoseconds = hundredNanoseconds % kHundredNanosecondsPerSecond;
    return (wholeSeconds * static_cast<uint64_t>(sampleRate)) +
           ((remainingHundredNanoseconds * static_cast<uint64_t>(sampleRate)) + (kHundredNanosecondsPerSecond / 2)) /
               kHundredNanosecondsPerSecond;
}

inline uint64_t AudioFramesToHundredNanoseconds(uint64_t frames, int sampleRate) {
    if (sampleRate <= 0 || frames == 0) {
        return 0;
    }
    return ((frames * kHundredNanosecondsPerSecond) + (static_cast<uint64_t>(sampleRate) / 2)) /
           static_cast<uint64_t>(sampleRate);
}

inline uint64_t RawQpcToHundredNanoseconds(uint64_t rawQpc, uint64_t qpcFrequency) {
    if (qpcFrequency == 0) {
        return 0;
    }

    const uint64_t wholeSeconds = rawQpc / qpcFrequency;
    const uint64_t remainingTicks = rawQpc % qpcFrequency;
    return (wholeSeconds * kHundredNanosecondsPerSecond) +
           ((remainingTicks * kHundredNanosecondsPerSecond) / qpcFrequency);
}

inline uint64_t ApplyCaptureLatencyCompensation(uint64_t qpcPosition100ns, uint64_t streamLatency100ns,
                                                bool compensate) {
    if (!compensate || streamLatency100ns == 0) {
        return qpcPosition100ns;
    }
    if (qpcPosition100ns <= streamLatency100ns) {
        return 0;
    }
    return qpcPosition100ns - streamLatency100ns;
}

inline uint64_t ApplyProcessLoopbackPacketTimestampCompensation(uint64_t qpcPosition100ns, uint64_t frames,
                                                                int sampleRate) {
    const uint64_t packetBias100ns = AudioFramesToHundredNanoseconds(frames, sampleRate) / 2;
    if (qpcPosition100ns <= packetBias100ns) {
        return 0;
    }
    return qpcPosition100ns - packetBias100ns;
}

constexpr uint64_t kDefaultCaptureQpcFutureToleranceUnits = kHundredNanosecondsPerSecond;
constexpr uint64_t kDefaultCaptureQpcPastToleranceUnits = 5ULL * kHundredNanosecondsPerSecond;

inline uint64_t SanitizeCaptureQpcPosition(uint64_t reportedQpc100ns, uint64_t nowQpc100ns,
                                           uint64_t futureToleranceUnits = kDefaultCaptureQpcFutureToleranceUnits,
                                           uint64_t pastToleranceUnits = kDefaultCaptureQpcPastToleranceUnits) {
    if (nowQpc100ns == 0) {
        return reportedQpc100ns;
    }
    if (reportedQpc100ns > nowQpc100ns && reportedQpc100ns - nowQpc100ns > futureToleranceUnits) {
        return nowQpc100ns;
    }
    if (reportedQpc100ns < nowQpc100ns && nowQpc100ns - reportedQpc100ns > pastToleranceUnits) {
        return nowQpc100ns;
    }
    return reportedQpc100ns;
}

struct CaptureQpcSubstitution {
    bool active = false;
    uint64_t nextStartQpc100ns = 0;
    uint64_t nextDevicePosition = 0;

    void Reset() { active = false; }

    uint64_t Substitute(uint64_t nowQpc100ns, uint64_t devicePosition, uint32_t frames, uint32_t sampleRate,
                        uint64_t futureToleranceUnits = kDefaultCaptureQpcFutureToleranceUnits) {
        const uint64_t duration =
            sampleRate != 0 ? static_cast<uint64_t>(frames) * kHundredNanosecondsPerSecond / sampleRate : 0;
        uint64_t start = nowQpc100ns > duration ? nowQpc100ns - duration : 0;
        if (active && devicePosition == nextDevicePosition && nextStartQpc100ns > start) {
            const uint64_t latestStart = nowQpc100ns + futureToleranceUnits;
            start = nextStartQpc100ns < latestStart ? nextStartQpc100ns : latestStart;
        }
        active = true;
        nextStartQpc100ns = start + duration;
        nextDevicePosition = devicePosition + frames;
        return start;
    }
};

constexpr uint32_t kMaxWasapiCapturePacketDurationSeconds = 2;

inline uint32_t MaxWasapiCapturePacketFrames(uint32_t sampleRate) {
    if (sampleRate == 0) {
        return 0;
    }
    const uint64_t maxFrames =
        static_cast<uint64_t>(sampleRate) * static_cast<uint64_t>(kMaxWasapiCapturePacketDurationSeconds);
    return maxFrames > std::numeric_limits<uint32_t>::max() ? std::numeric_limits<uint32_t>::max()
                                                            : static_cast<uint32_t>(maxFrames);
}

inline bool IsWasapiCapturePacketFrameCountValid(uint32_t announcedFrames, uint32_t actualFrames,
                                                 uint32_t configuredBufferFrames, uint32_t sampleRate) {
    const uint32_t absoluteMaxFrames = MaxWasapiCapturePacketFrames(sampleRate);
    return announcedFrames != 0 && actualFrames == announcedFrames && absoluteMaxFrames != 0 &&
           actualFrames <= absoluteMaxFrames && (configuredBufferFrames == 0 || actualFrames <= configuredBufferFrames);
}

inline bool TryComputeAudioPacketByteSize(uint32_t frames, uint32_t blockAlign, size_t* byteSize) {
    if (!byteSize || frames == 0 || blockAlign == 0 ||
        static_cast<size_t>(frames) > std::numeric_limits<size_t>::max() / static_cast<size_t>(blockAlign)) {
        return false;
    }
    *byteSize = static_cast<size_t>(frames) * static_cast<size_t>(blockAlign);
    return true;
}

inline int ParseSampleRateOr(const std::string& value, int defaultRate = 48000) {
    if (value.empty() || value == "default") {
        return defaultRate;
    }
    errno = 0;
    char* end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str() || end == nullptr || *end != '\0' || errno == ERANGE || parsed <= 0 || parsed > INT_MAX) {
        return defaultRate;
    }
    return static_cast<int>(parsed);
}

}
