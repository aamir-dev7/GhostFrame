#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/config/config.h"

namespace ce::video {

struct EncoderOption {
    std::string key;
    std::string value;
};

struct EncoderOptionPlan {
    std::vector<EncoderOption> generatedOptions;
    std::vector<EncoderOption> customOptions;
    std::vector<EncoderOption> requiredOptions;
    std::optional<int64_t> bitRate;
    std::optional<int64_t> maxBitRate;
    std::optional<int64_t> bufferSize;
    std::optional<int> globalQuality;
    std::optional<int> codecProfile;
    bool scaleGlobalQualityByQp2Lambda = false;
    std::optional<int> compressionLevel;
    bool useConstantQscale = false;
    bool useLowDelay = false;
    int maxBFrames = 0;
    int nvencSurfaces = 0;
    bool isHardwareEncoder = false;
    std::vector<std::string> warnings;
    std::vector<std::string> errors;
};

inline constexpr int kNvencPipelineLatencyBudgetMs = 100;
inline constexpr int kNvencMinSurfaces = 4;
inline constexpr int kNvencMaxSurfaces = 64;
int ResolveNvencSurfaceCount(int fps);

inline constexpr int kQsvMinAsyncDepth = 4;
inline constexpr int kQsvMaxAsyncDepth = 64;
int ResolveQsvAsyncDepth(int fps);

inline constexpr int kAmfDefaultAsyncDepth = 16;
inline constexpr int kAmfMaxAsyncDepth = 42;
int ResolveAmfAsyncDepth(int fps);

int ComputeSmartVideoBitrateMbps(int width, int height, int fps, bool isAv1,
                                 std::string_view qualityPreset = "high");
int64_t ComputeSmartVideoBitrateBps(int width, int height, int fps, bool isAv1, bool isMax,
                                     std::string_view qualityPreset = "high");

bool ParseBitrateString(const std::string& input, int64_t* bitsPerSecond, std::string* error);

bool ParseCustomOptions(const std::string& input, std::vector<EncoderOption>* options, std::string* error);

EncoderOptionPlan BuildEncoderOptionPlan(const VideoConfig& config, bool use10Bit, const std::string& resolvedChroma,
                                         bool outputIsHDR, int width = 1920, int height = 1080);

}
