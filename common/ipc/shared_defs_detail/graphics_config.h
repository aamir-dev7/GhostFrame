#pragma once

struct SharedGraphicsConfig {
    char vsyncMode[32];
    char anisotropicFiltering[32];
    char samplerOverrideMode[16];
    char mipMapping[32];
    char mipBias[32];
    char mipBiasMode[32];
    bool forceMipBiasClamp;
    char msaaSamples[32];
    bool nvLodSpreadFix;
    bool forceRayReconstruction;
    bool legacyD3DNativeOverlay;
    float prerenderLimit;
    int32_t backbufferCount;
    int32_t frameLatency;
    bool sgssaa;
    bool disableAutoMipBias;
    char dlssAutoExposure[32];
    char dlssExposureNormalization[32];

    uint32_t dlssPresetDLAA;
    uint32_t dlssPresetQuality;
    uint32_t dlssPresetBalanced;
    uint32_t dlssPresetPerformance;
    uint32_t dlssPresetUltraPerformance;
    uint32_t dlssPresetUltraQuality;

    uint32_t dlssRRPresetDLAA;
    uint32_t dlssRRPresetQuality;
    uint32_t dlssRRPresetBalanced;
    uint32_t dlssRRPresetPerformance;
    uint32_t dlssRRPresetUltraPerformance;
    uint32_t dlssRRPresetUltraQuality;

    uint32_t dlssSRPreset;
    uint32_t dlssRRPreset;

    float dlssSharpening;
    int32_t dlssFGFactor;

    uint32_t dlssFGPreset;

    char dlssSrDllPath[MAX_PATH];
    char dlssRrDllPath[MAX_PATH];
    char dlssFgDllPath[MAX_PATH];
    char streamlineDllPath[MAX_PATH];
    char dlssDebugOverlay[16];

    uint8_t rayReconstructionOptimalSettings;
    bool disablePostProcessingEffects;
    float tonemapperSharpen;
    float internalFpsLimit;
    int32_t internalAnisotropicFiltering;
    float internalTextureMipBias;
    float displayGamma;
    int32_t depthOfField;
    int32_t dlssSuperResolution;
    float dlssScreenPercentage;
    int32_t hdrOutput;
    int32_t hdrPeakLuminance;
    float hdrPaperWhite;
    float hdrUiLuminance;
    float hdrMinLuminance;
    int32_t hdrColorGamut;
    uint64_t ue5CustomCVarOverrideMask;
    uint32_t ue5CustomCVarOverrideValues[UE5_CVAR_OVERRIDE_CAPACITY];

    uint8_t ngxOtaMode;
    uint8_t ngxLogLevel;

    uint8_t dlssFGMode;
    uint8_t dlssFGFixedCount;
    uint8_t dlssFGDynamicMax;
    uint16_t dlssFGTargetFps;

    uint8_t sharpenMode;
    uint8_t sharpenColorSpace;
    uint8_t postProcessDisplayGamma;
    uint8_t postProcessGammaSource;
    float sharpenStrength;
    float sharpenIntensity;

    char mipBiasMin[16];
    char mipBiasMax[16];
};

inline constexpr float kUE5TextureMipBiasDisabled = 1000.0f;
inline constexpr float kUE5TextureMipBiasLimit = 15.0f;

constexpr bool IsUE5TextureMipBiasRequested(float bias) noexcept {
    return bias >= -kUE5TextureMipBiasLimit && bias <= kUE5TextureMipBiasLimit;
}

inline constexpr float kUE5DlssScreenPercentageMin = 25.0f;
inline constexpr float kUE5DlssScreenPercentageMax = 100.0f;

constexpr bool IsUE5DlssScreenPercentageRequested(float percentage) noexcept {
    return percentage >= kUE5DlssScreenPercentageMin && percentage <= kUE5DlssScreenPercentageMax;
}

inline constexpr int32_t kUE5HdrPeakLuminanceMin = 80;
inline constexpr int32_t kUE5HdrPeakLuminanceMax = 10000;
inline constexpr float kUE5HdrPaperWhiteMin = 20.0f;
inline constexpr float kUE5HdrPaperWhiteMax = 1000.0f;
inline constexpr float kUE5HdrUiLuminanceMin = 20.0f;
inline constexpr float kUE5HdrUiLuminanceMax = 1000.0f;
inline constexpr float kUE5HdrMinLuminanceMin = 0.0001f;
inline constexpr float kUE5HdrMinLuminanceMax = 10.0f;

static_assert(offsetof(SharedGraphicsConfig, nvLodSpreadFix) ==
                  offsetof(SharedGraphicsConfig, msaaSamples) + 32,
              "nvLodSpreadFix must remain in the existing SharedGraphicsConfig padding");
static_assert(offsetof(SharedGraphicsConfig, forceRayReconstruction) ==
                  offsetof(SharedGraphicsConfig, nvLodSpreadFix) + 1,
              "forceRayReconstruction must remain in the existing SharedGraphicsConfig padding");
static_assert(offsetof(SharedGraphicsConfig, legacyD3DNativeOverlay) ==
                  offsetof(SharedGraphicsConfig, forceRayReconstruction) + 1,
              "legacyD3DNativeOverlay must consume the last byte of the existing padding");
static_assert(offsetof(SharedGraphicsConfig, prerenderLimit) ==
                  offsetof(SharedGraphicsConfig, legacyD3DNativeOverlay) + 1,
              "policy flags must not move later SharedGraphicsConfig fields");
static_assert(offsetof(SharedGraphicsConfig, rayReconstructionOptimalSettings) ==
                  offsetof(SharedGraphicsConfig, dlssDebugOverlay) + 16,
              "UE5 policy fields must remain appended to SharedGraphicsConfig");
static_assert(offsetof(SharedGraphicsConfig, tonemapperSharpen) ==
                  offsetof(SharedGraphicsConfig, rayReconstructionOptimalSettings) + 4,
              "UE5 sharpen must retain natural float alignment");
static_assert(offsetof(SharedGraphicsConfig, internalFpsLimit) ==
                  offsetof(SharedGraphicsConfig, tonemapperSharpen) + sizeof(float),
              "UE5 internal fps limit must follow the sharpen field");
static_assert(offsetof(SharedGraphicsConfig, internalAnisotropicFiltering) ==
                  offsetof(SharedGraphicsConfig, internalFpsLimit) + sizeof(float),
              "UE5 internal AF level must follow the fps limit field");
static_assert(offsetof(SharedGraphicsConfig, internalTextureMipBias) ==
                  offsetof(SharedGraphicsConfig, internalAnisotropicFiltering) + sizeof(int32_t),
              "UE5 texture mip bias must follow the internal AF level");
static_assert(offsetof(SharedGraphicsConfig, displayGamma) ==
                  offsetof(SharedGraphicsConfig, internalTextureMipBias) + sizeof(float),
              "UE5 display gamma must follow the texture mip bias");
static_assert(offsetof(SharedGraphicsConfig, depthOfField) ==
                  offsetof(SharedGraphicsConfig, displayGamma) + sizeof(float),
              "UE5 depth of field must follow the display gamma");
static_assert(offsetof(SharedGraphicsConfig, hdrColorGamut) ==
                  offsetof(SharedGraphicsConfig, depthOfField) + 8 * sizeof(int32_t),
              "the UE5 DLSS SR and HDR fields must stay contiguous after depth of field");
static_assert(offsetof(SharedGraphicsConfig, ue5CustomCVarOverrideValues) ==
                  offsetof(SharedGraphicsConfig, ue5CustomCVarOverrideMask) + sizeof(uint64_t),
              "UE5 custom CVar values must immediately follow their selection mask");
static_assert(offsetof(SharedGraphicsConfig, ngxOtaMode) ==
                  offsetof(SharedGraphicsConfig, ue5CustomCVarOverrideValues) +
                      sizeof(uint32_t) * UE5_CVAR_OVERRIDE_CAPACITY,
              "the NGX policy bytes must remain appended to SharedGraphicsConfig");
static_assert(offsetof(SharedGraphicsConfig, ngxLogLevel) == offsetof(SharedGraphicsConfig, ngxOtaMode) + 1,
              "the NGX log level must share the NGX policy byte pair");
static_assert(offsetof(SharedGraphicsConfig, dlssFGMode) == offsetof(SharedGraphicsConfig, ngxLogLevel) + 1,
              "the DLSS FG driver-settings bytes must follow the NGX policy byte pair");
static_assert(offsetof(SharedGraphicsConfig, dlssFGFixedCount) == offsetof(SharedGraphicsConfig, dlssFGMode) + 1,
              "the DLSS FG fixed cadence must follow the forced mode byte");
static_assert(offsetof(SharedGraphicsConfig, dlssFGDynamicMax) == offsetof(SharedGraphicsConfig, dlssFGFixedCount) + 1,
              "the DLSS FG dynamic maximum must follow the fixed cadence byte");
static_assert(offsetof(SharedGraphicsConfig, dlssFGTargetFps) == offsetof(SharedGraphicsConfig, dlssFGDynamicMax) + 2,
              "the DLSS FG target frame rate must keep its natural 16-bit alignment");
static_assert(offsetof(SharedGraphicsConfig, sharpenMode) == offsetof(SharedGraphicsConfig, dlssFGTargetFps) + 2,
              "the sharpen fields must follow the DLSS FG target frame rate");
static_assert(offsetof(SharedGraphicsConfig, sharpenColorSpace) == offsetof(SharedGraphicsConfig, sharpenMode) + 1,
              "the sharpen working space must share the sharpen byte pair");
static_assert(offsetof(SharedGraphicsConfig, postProcessDisplayGamma) ==
                  offsetof(SharedGraphicsConfig, sharpenMode) + 2,
              "display curve must occupy the first reserved sharpen byte");
static_assert(offsetof(SharedGraphicsConfig, postProcessGammaSource) ==
                  offsetof(SharedGraphicsConfig, postProcessDisplayGamma) + 1,
              "source curve must follow the display curve");
static_assert(offsetof(SharedGraphicsConfig, sharpenStrength) == offsetof(SharedGraphicsConfig, sharpenMode) + 4,
              "the sharpen strength must keep its natural 32-bit alignment behind the two policy bytes");
static_assert(offsetof(SharedGraphicsConfig, sharpenIntensity) ==
                  offsetof(SharedGraphicsConfig, sharpenStrength) + sizeof(float),
              "the sharpen intensity must follow the strength it is independent of");
static_assert(offsetof(SharedGraphicsConfig, mipBiasMin) ==
                  offsetof(SharedGraphicsConfig, sharpenIntensity) + sizeof(float),
              "the mip bias limits must be appended after the sharpen block");
static_assert(offsetof(SharedGraphicsConfig, mipBiasMax) == offsetof(SharedGraphicsConfig, mipBiasMin) + 16,
              "the mip bias maximum must follow the minimum");
static_assert(sizeof(SharedGraphicsConfig) == 1800,
              "SharedGraphicsConfig size change requires an IPC ABI version bump");
static_assert(offsetof(SharedGraphicsConfig, sharpenIntensity) + sizeof(float) <= sizeof(SharedGraphicsConfig),
              "the sharpen intensity must fit inside the mapping");
