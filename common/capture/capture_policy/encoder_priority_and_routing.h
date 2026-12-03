#pragma once

#include <stddef.h>
#include <stdint.h>
#include <algorithm>
#include <cmath>

#include "cfr_startup.h"

namespace ce::capture_policy {

inline bool ShouldRaiseAdaptiveEncoderGpuPriority(double encodeMs, double frameIntervalMs,
                                                  double raiseBudgetRatio = kEncoderGpuPriorityRaiseBudgetRatio) {
    return encodeMs > 0.0 && frameIntervalMs > 0.0 && encodeMs >= frameIntervalMs * raiseBudgetRatio;
}

inline bool ShouldRestoreNeutralEncoderGpuPriority(double encodeMs, double frameIntervalMs,
                                                   double restoreBudgetRatio = kEncoderGpuPriorityRestoreBudgetRatio) {
    return frameIntervalMs > 0.0 && encodeMs >= 0.0 && encodeMs <= frameIntervalMs * restoreBudgetRatio;
}

inline bool IsAdaptiveEncoderGpuPriorityPressureActive(double encodeMs, double frameIntervalMs,
                                                       bool encoderPressureActive) {
    return encoderPressureActive || ShouldRaiseAdaptiveEncoderGpuPriority(encodeMs, frameIntervalMs);
}

inline bool ShouldResetAdaptiveEncoderGpuPriorityPressure(double encodeMs, double frameIntervalMs,
                                                          bool encoderPressureActive = false) {
    return !encoderPressureActive && ShouldRestoreNeutralEncoderGpuPriority(encodeMs, frameIntervalMs);
}

inline bool IsWgcCaptureLimitedForOverlay(uint32_t captureHealthFlags) {
    const uint32_t captureLimitedFlags = kWgcCaptureHealthFlagSourceStarved | kWgcCaptureHealthFlagSchedulerLimited;
    return (captureHealthFlags & captureLimitedFlags) != 0;
}

inline uint32_t SelectWgcOverlayWarningKind(uint32_t overloadFlags, uint32_t captureHealthFlags,
                                            uint32_t recordingHealthFlags = 0) {
    if ((recordingHealthFlags & kRecordingHealthFlagRecovering) != 0) {
        return kOverlayWarningRecordingRecovering;
    }

    if ((recordingHealthFlags & kRecordingHealthFlagVideoDegraded) != 0) {
        return kOverlayWarningRecordingDegraded;
    }

    const bool encoderCauseObserved =
        (recordingHealthFlags & kRecordingHealthFlagEncoderPressureObserved) != 0;
    if (IsWgcCaptureLimitedForOverlay(captureHealthFlags) && !encoderCauseObserved) {
        return kOverlayWarningNone;
    }

    if ((overloadFlags & kEncoderOverloadFlagEncoder) != 0) {
        return kOverlayWarningEncoderOverload;
    }

    return kOverlayWarningNone;
}

inline uint32_t GetEncoderBudgetUtilizationPermille(double encodeMs, double frameIntervalMs) {
    if (encodeMs <= 0.0 || frameIntervalMs <= 0.0) {
        return 0u;
    }

    const double utilizationPermille = (encodeMs * 1000.0) / frameIntervalMs;
    const double clampedPermille = std::clamp(utilizationPermille, 0.0, 1000000.0);
    return static_cast<uint32_t>(std::lround(clampedPermille));
}

inline bool IsEncoderTooSlowForTargetFps(double encodeMs, double frameIntervalMs, uint32_t targetFps,
                                         double toleranceFps = 0.5) {
    if (frameIntervalMs <= 0.0 || targetFps == 0u) {
        return false;
    }

    const double sustainableFps = GetEncoderSustainableOutputFps(encodeMs);
    return sustainableFps > 0.0 && sustainableFps + toleranceFps < static_cast<double>(targetFps);
}

struct WgcAdaptiveTelemetry {
    uint32_t outputFps = 0;
    uint32_t recentDeliveredFps = 0;
    uint32_t recentDeliveredMin250Fps = 0;
    uint32_t recentDeliveredMin500Fps = 0;
    uint32_t recentInputMin250Fps = 0;
    uint32_t recentInputMin500Fps = 0;
    uint32_t averageJitterUs = 0;
    uint32_t emptyTickPermille = 0;
    uint32_t bufferedWgcFrames = 0;
    uint32_t encoderQueueDepth = 0;
    double duplicateRatio = 0.0;
};

inline bool IsWgcActiveDelayRecoverableJitter(const WgcAdaptiveTelemetry& telemetry) {
    const uint32_t frameIntervalUs = GetWgcFrameIntervalUs(telemetry.outputFps);
    if (frameIntervalUs == 0 || telemetry.averageJitterUs == 0) {
        return false;
    }

    return static_cast<uint64_t>(telemetry.averageJitterUs) * 1000ull >=
           static_cast<uint64_t>(frameIntervalUs) * kWgcActiveDelayRecoverableJitterPermille;
}

inline bool IsWgcActiveDelaySourceLimitedJitter(const WgcAdaptiveTelemetry& telemetry) {
    const uint32_t frameIntervalUs = GetWgcFrameIntervalUs(telemetry.outputFps);
    if (frameIntervalUs == 0 || telemetry.averageJitterUs == 0) {
        return false;
    }

    if (static_cast<uint64_t>(telemetry.averageJitterUs) * 1000ull <
        static_cast<uint64_t>(frameIntervalUs) * kWgcActiveDelaySourceLimitedJitterPermille) {
        return false;
    }

    return telemetry.emptyTickPermille >= kWgcLowSourceExitEmptyTickPermille ||
           telemetry.recentDeliveredMin250Fps < telemetry.outputFps ||
           telemetry.recentInputMin250Fps < telemetry.outputFps;
}

inline bool ShouldUseNativeWgcCursorCapture(bool ) {
    return false;
}

inline bool ShouldPreferForegroundFullscreenWindowForAutoWgc(bool autoCaptureConfig, bool explicitInjectConfig,
                                                             bool injectWhitelisted, bool hasSourcePid,
                                                             bool hasMatchedConfiguredWgcWindow, bool foregroundUsable,
                                                             bool foregroundFullscreenLike) {
    return autoCaptureConfig && !explicitInjectConfig && !injectWhitelisted && !hasSourcePid &&
           !hasMatchedConfiguredWgcWindow && foregroundUsable && foregroundFullscreenLike;
}

inline bool ShouldPreferDxgiDuplicationForMonitorCapture(bool explicitDxgiDupConfig, bool explicitWgcConfig,
                                                         bool autoCaptureConfig) {
    if (explicitDxgiDupConfig) {
        return true;
    }
    if (explicitWgcConfig) {
        return false;
    }
    return autoCaptureConfig;
}

inline uint32_t GetDxgiDuplicationSourceContentBits(uint32_t dxgiFormat) {
    constexpr uint32_t kFormatR16G16B16A16Float = 10;
    constexpr uint32_t kFormatR10G10B10A2Unorm = 24;
    constexpr uint32_t kFormatB8G8R8A8Unorm = 87;
    if (dxgiFormat == kFormatR16G16B16A16Float) {
        return 16;
    }
    if (dxgiFormat == kFormatR10G10B10A2Unorm) {
        return 10;
    }
    if (dxgiFormat == kFormatB8G8R8A8Unorm) {
        return 8;
    }
    return 0;
}

inline bool IsAcceptableDxgiDuplicationFrameFormat(uint32_t dxgiFormat, bool requireHighPrecision, bool outputIsHdr) {
    constexpr uint32_t kFormatR16G16B16A16Float = 10;
    constexpr uint32_t kFormatR10G10B10A2Unorm = 24;
    constexpr uint32_t kFormatB8G8R8A8Unorm = 87;
    if (outputIsHdr) {
        return dxgiFormat == kFormatR16G16B16A16Float;
    }
    if (requireHighPrecision) {
        return dxgiFormat == kFormatR10G10B10A2Unorm || dxgiFormat == kFormatR16G16B16A16Float;
    }
    return dxgiFormat == kFormatB8G8R8A8Unorm || dxgiFormat == kFormatR10G10B10A2Unorm ||
           dxgiFormat == kFormatR16G16B16A16Float;
}

inline bool ShouldAllowWgcFallbackAfterDxgiFailure(bool explicitDxgiConfig, bool explicitTenBit) {
    return !(explicitDxgiConfig && explicitTenBit);
}

inline bool ShouldPreferDxgiDuplicationForFullscreenAutoTarget(bool autoCaptureConfig, bool explicitInjectConfig,
                                                               bool injectWhitelisted, bool targetFullscreenLike,
                                                               bool fullscreenPrefersDuplication) {
    return autoCaptureConfig && !explicitInjectConfig && !injectWhitelisted && targetFullscreenLike &&
           fullscreenPrefersDuplication;
}

}
