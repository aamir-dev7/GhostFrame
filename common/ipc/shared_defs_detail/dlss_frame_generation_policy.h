#pragma once

#include <cstdint>

inline int NormalizeDLSSFGFactor(int32_t dlssFGFactor) {
    return (dlssFGFactor >= 2 && dlssFGFactor <= 4) ? dlssFGFactor : 0;
}

inline uint32_t NormalizeDLSSFGPreset(uint32_t dlssFGPreset) {
    return (dlssFGPreset >= 1 && dlssFGPreset <= 26) ? dlssFGPreset : 0u;
}

inline uint32_t DLSSFGMultiplierToGeneratedFrames(int32_t dlssFGFactor) {
    const int normalized = NormalizeDLSSFGFactor(dlssFGFactor);
    return normalized > 0 ? static_cast<uint32_t>(normalized - 1) : 0u;
}

inline int StreamlineGeneratedFramesToDLSSFGMultiplier(uint32_t generatedFrames) {
    return (generatedFrames >= 1 && generatedFrames <= 3) ? static_cast<int>(generatedFrames + 1) : 0;
}

inline constexpr uint8_t kDlssFGModeDefault = 0;
inline constexpr uint8_t kDlssFGModeOff = 1;
inline constexpr uint8_t kDlssFGModeFixed = 2;
inline constexpr uint8_t kDlssFGModeAuto = 3;
inline constexpr uint8_t kDlssFGModeDynamic = 4;

inline constexpr bool IsDlssFGMode(uint8_t mode) {
    return mode <= kDlssFGModeDynamic;
}

inline constexpr bool IsDlssFGModeCadenceChosenByRuntime(uint8_t mode) {
    return mode == kDlssFGModeAuto || mode == kDlssFGModeDynamic;
}

inline constexpr const char* DlssFGModeName(uint8_t mode) {
    return mode == kDlssFGModeOff       ? "off"
           : mode == kDlssFGModeFixed   ? "fixed"
           : mode == kDlssFGModeAuto    ? "auto"
           : mode == kDlssFGModeDynamic ? "dynamic"
                                        : "default";
}

inline constexpr uint8_t kDlssFGCountMinMultiplier = 2;
inline constexpr uint8_t kDlssFGCountMaxMultiplier = 6;

inline constexpr uint8_t NormalizeDlssFGCount(uint8_t multiplier) {
    return (multiplier >= kDlssFGCountMinMultiplier && multiplier <= kDlssFGCountMaxMultiplier) ? multiplier : 0u;
}

inline constexpr uint16_t kDlssFGTargetFpsDefault = 0;
inline constexpr uint16_t kDlssFGTargetFpsMaxRefresh = 0xFFFFu;
inline constexpr uint16_t kDlssFGTargetFpsMin = 1;
inline constexpr uint16_t kDlssFGTargetFpsMax = 1000;

inline constexpr bool IsDlssFGTargetFpsExplicit(uint16_t targetFps) {
    return targetFps >= kDlssFGTargetFpsMin && targetFps <= kDlssFGTargetFpsMax;
}

inline constexpr uint16_t NormalizeDlssFGTargetFps(uint16_t targetFps) {
    return (targetFps == kDlssFGTargetFpsMaxRefresh || IsDlssFGTargetFpsExplicit(targetFps))
               ? targetFps
               : kDlssFGTargetFpsDefault;
}

inline int ResolveEffectiveDLSSFGFactor(int32_t dlssFGFactor, uint8_t dlssFGMode) {
    return dlssFGMode == kDlssFGModeDynamic ? 0 : NormalizeDLSSFGFactor(dlssFGFactor);
}

inline constexpr bool HasDlssFGDriverOverride(uint8_t mode, uint8_t fixedCount, uint8_t dynamicMax,
                                              uint16_t targetFps) {
    return mode != kDlssFGModeDefault || fixedCount != 0 || dynamicMax != 0 ||
           targetFps != kDlssFGTargetFpsDefault;
}
