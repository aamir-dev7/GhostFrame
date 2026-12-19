#include "media_main_internal.h"

#include <numeric>

#include "common/capture/detached_live_state.h"
#include "common/capture/encoder_capacity_cache.h"
#include "common/capture/encoder_capacity_policy.h"

void StampAvSyncStatus(AppConfig& config, const char* confidence, const char* reason, float resolvedMs,
                              bool usedAudioProbe) {
    config.avSyncConfidence = confidence ? confidence : "low";
    config.avSyncReason = reason ? reason : "unknown";
    config.avSyncResolvedRenderLatencyMs = resolvedMs;
    config.avSyncUsedAudioProbe = usedAudioProbe;
}

void ApplyAutoDetectedRenderLatencyToConfig(AppConfig& config) {
    int renderDomainSources = 0;
    int micDomainSources = 0;
    for (const auto& s : config.audioSources) {
        const bool renderDomain = s.sourceType == AudioConfig::SystemAudio || s.sourceType == AudioConfig::AppAudio;
        if (renderDomain) {
            ++renderDomainSources;
        } else if (s.sourceType == AudioConfig::Microphone) {
            ++micDomainSources;
        }
    }

    if (config.audioCaptureLatencyMs > 0.0f) {
        StampAvSyncStatus(config, "medium", "manual_config_override", config.audioCaptureLatencyMs, false);
        LogInfo(
            "[AVSyncAuto] passiveInputs renderSources=%d micSources=%d generalRenderLatencyMs=%.3f "
            "autodetect=%d probe=skipped chosenDelayMs=%.3f confidence=medium reason=manual_config_override",
            renderDomainSources, micDomainSources, static_cast<double>(config.audioCaptureLatencyMs),
            config.audioLatencyAutodetect ? 1 : 0, static_cast<double>(config.audioCaptureLatencyMs));
        return;
    }

    if (!config.audioLatencyAutodetect) {
        StampAvSyncStatus(config, "low", "autodetect_disabled", 0.0f, false);
        LogWarn(
            "[AVSyncAuto] passiveInputs renderSources=%d micSources=%d generalRenderLatencyMs=0.000 "
            "autodetect=0 probe=disabled chosenDelayMs=0.000 confidence=low reason=autodetect_disabled",
            renderDomainSources, micDomainSources);
        return;
    }

    if (MediaState().autoDetectedRenderLatencyMs <= 0.0) {
        StampAvSyncStatus(config, MediaState().avSyncConfidence.c_str(), MediaState().avSyncReason.c_str(), 0.0f, MediaState().avSyncUsedAudioProbe);
        LogWarn(
            "[AVSyncAuto] passiveInputs renderSources=%d micSources=%d generalRenderLatencyMs=0.000 "
            "autodetect=1 probe=%s chosenDelayMs=0.000 confidence=%s reason=%s",
            renderDomainSources, micDomainSources, MediaState().renderLatencyMeasureAttempted ? "unavailable" : "not_attempted",
            config.avSyncConfidence.c_str(), config.avSyncReason.c_str());
        return;
    }
    const float ms = static_cast<float>(MediaState().autoDetectedRenderLatencyMs);
    config.audioCaptureLatencyMs = ms;
    int applied = 0;
    for (auto& s : config.audioSources) {
        const bool renderDomain = s.sourceType == AudioConfig::SystemAudio || s.sourceType == AudioConfig::AppAudio;
        if (renderDomain && s.captureLatencyMs == 0.0f) {
            s.captureLatencyMs = ms;
            ++applied;
        }
    }
    StampAvSyncStatus(config, MediaState().avSyncConfidence.c_str(), MediaState().avSyncReason.c_str(), ms, MediaState().avSyncUsedAudioProbe);
    LogInfo(
        "[AVSyncAuto] passiveInputs renderSources=%d micSources=%d generalRenderLatencyMs=0.000 autodetect=1 "
        "probe=%s chosenDelayMs=%.3f appliedSources=%d confidence=%s reason=%s domain=render_endpoint",
        renderDomainSources, micDomainSources,
        config.avSyncUsedAudioProbe ? "audio_render_loopback" : "memory_cache_or_manual", static_cast<double>(ms),
        applied, config.avSyncConfidence.c_str(), config.avSyncReason.c_str());
}

void DeleteLegacyAudioLatencyCacheFileOnce(const std::string& cacheDir) {
    if (cacheDir.empty()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(MediaState().legacyAudioLatencyCacheCleanupMutex);
        if (MediaState().legacyAudioLatencyCacheCleanupAttempted) {
            return;
        }
        MediaState().legacyAudioLatencyCacheCleanupAttempted = true;
    }

    std::string path = cacheDir;
    if (!path.empty() && path.back() != '\\' && path.back() != '/') {
        path += '\\';
    }
    path += "audio_latency_cache.ini";

    const DWORD attrs = GetFileAttributesA(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return;
    }

    if (DeleteFileA(path.c_str())) {
        LogInfo("[AVSyncProbe] legacyDiskCache=deleted cacheMode=memory file=audio_latency_cache.ini");
    } else {
        LogInfo("[AVSyncProbe] legacyDiskCache=delete_failed cacheMode=memory file=audio_latency_cache.ini error=%lu",
                static_cast<unsigned long>(GetLastError()));
    }
}

void MeasureRenderLatencyOnce(const AppConfig& config, const std::string& cacheDir,
                              ce::av_sync::LatencyChannelBlock* latencyChannel) {
    DeleteLegacyAudioLatencyCacheFileOnce(cacheDir);
    if (MediaState().renderLatencyMeasureAttempted) {
        return;
    }
    if (config.audioCaptureLatencyMs > 0.0f) {
        MediaState().renderLatencyMeasureAttempted = true;
        MediaState().autoDetectedRenderLatencyMs = -1.0;
        MediaState().avSyncConfidence = "medium";
        MediaState().avSyncReason = "manual_config_override";
        MediaState().avSyncUsedAudioProbe = false;
        LogInfo("[AVSyncAuto] probe=skipped confidence=medium reason=manual_config_override configuredDelayMs=%.3f",
                static_cast<double>(config.audioCaptureLatencyMs));
        return;
    }
    if (!config.audioLatencyAutodetect) {
        MediaState().renderLatencyMeasureAttempted = true;
        MediaState().autoDetectedRenderLatencyMs = -1.0;
        MediaState().avSyncConfidence = "low";
        MediaState().avSyncReason = "autodetect_disabled";
        MediaState().avSyncUsedAudioProbe = false;
        LogWarn("[AVSyncAuto] probe=disabled confidence=low reason=autodetect_disabled chosenDelayMs=0.000");
        return;
    }
    MediaState().renderLatencyMeasureAttempted = true;

    double ms = 0.0;
    if (ce::mediaengine_api::MediaEngine_MeasureRenderEndpointLatency &&
        ce::mediaengine_api::MediaEngine_MeasureRenderEndpointLatency(cacheDir.c_str(), false, latencyChannel, &ms) &&
            ms > 0.0) {
        MediaState().autoDetectedRenderLatencyMs = ms;
        MediaState().avSyncConfidence = "high";
        MediaState().avSyncReason = "audio_probe_render_loopback";
        MediaState().avSyncUsedAudioProbe = true;
        LogInfo("[AVSyncAuto] probe=audio_render_loopback chosenDelayMs=%.3f confidence=high domain=render_endpoint",
                ms);
    } else {
        MediaState().autoDetectedRenderLatencyMs = -1.0;
        MediaState().avSyncConfidence = "low";
        MediaState().avSyncReason = "probe_unavailable_passive_insufficient";
        MediaState().avSyncUsedAudioProbe = false;
        LogWarn(
            "[AVSyncAuto] probe=unavailable chosenDelayMs=0.000 confidence=low "
            "reason=probe_unavailable_passive_insufficient");
    }
}

bool MediaAudioConfigEquals(const AudioConfig& lhs, const AudioConfig& rhs) {
    return lhs.enabled == rhs.enabled && lhs.device == rhs.device && lhs.processName == rhs.processName &&
           lhs.processId == rhs.processId && lhs.sourceType == rhs.sourceType && lhs.tracks == rhs.tracks &&
           lhs.codec == rhs.codec && lhs.bitrate == rhs.bitrate && lhs.sampleRate == rhs.sampleRate &&
           lhs.bitDepth == rhs.bitDepth && lhs.downmix == rhs.downmix && lhs.outputChannels == rhs.outputChannels &&
           lhs.outputChannelMask == rhs.outputChannelMask && lhs.captureLatencyMs == rhs.captureLatencyMs &&
           lhs.processExclusions == rhs.processExclusions;
}

bool MediaScalingConfigEquals(const ScalingConfig& lhs, const ScalingConfig& rhs) {
    return lhs.enabled == rhs.enabled && lhs.outputResolution == rhs.outputResolution && lhs.quality == rhs.quality &&
           lhs.sharpness == rhs.sharpness && lhs.outputWidth == rhs.outputWidth && lhs.outputHeight == rhs.outputHeight;
}

bool MediaVideoConfigEquals(const VideoConfig& lhs, const VideoConfig& rhs) {
    return lhs.encoder == rhs.encoder && lhs.fps == rhs.fps && lhs.fpsNumerator == rhs.fpsNumerator &&
           lhs.fpsDenominator == rhs.fpsDenominator && lhs.originalFps == rhs.originalFps &&
           lhs.qualityPreset == rhs.qualityPreset && lhs.container == rhs.container &&
           lhs.fragmentedMp4 == rhs.fragmentedMp4 &&
           lhs.outputDir == rhs.outputDir && lhs.activeProfile == rhs.activeProfile &&
           lhs.rateControl == rhs.rateControl && lhs.bitrate == rhs.bitrate &&
           lhs.maxBitrate == rhs.maxBitrate && lhs.bufferSize == rhs.bufferSize &&
           lhs.keyframeInterval == rhs.keyframeInterval &&
           lhs.preset == rhs.preset && lhs.tuning == rhs.tuning && lhs.multipass == rhs.multipass &&
           lhs.splitEncode == rhs.splitEncode && lhs.profile == rhs.profile && lhs.lookahead == rhs.lookahead &&
           lhs.spatialAq == rhs.spatialAq && lhs.temporalAq == rhs.temporalAq &&
           lhs.aqStrength == rhs.aqStrength && lhs.bFrames == rhs.bFrames && lhs.bRefMode == rhs.bRefMode &&
           lhs.customOptions == rhs.customOptions && lhs.captureCursor == rhs.captureCursor &&
           lhs.qp == rhs.qp && lhs.amfUsage == rhs.amfUsage &&
           lhs.amfPreset == rhs.amfPreset && lhs.amfQp == rhs.amfQp && lhs.amfAsyncDepth == rhs.amfAsyncDepth &&
           lhs.amfPreencode == rhs.amfPreencode && lhs.amfPreanalysis == rhs.amfPreanalysis &&
           lhs.amfLookahead == rhs.amfLookahead && lhs.amfSpatialAq == rhs.amfSpatialAq &&
           lhs.amfTemporalAq == rhs.amfTemporalAq && lhs.amfAqStrength == rhs.amfAqStrength &&
           lhs.amfHighMotionQualityBoost == rhs.amfHighMotionQualityBoost &&
           lhs.amfBRefMode == rhs.amfBRefMode && lhs.amfEnforceHrd == rhs.amfEnforceHrd &&
           lhs.amfFillerData == rhs.amfFillerData && lhs.qsvPreset == rhs.qsvPreset && lhs.qsvQp == rhs.qsvQp &&
           lhs.qsvAsyncDepth == rhs.qsvAsyncDepth && lhs.qsvLowPower == rhs.qsvLowPower &&
           lhs.qsvLookahead == rhs.qsvLookahead && lhs.qsvMbbRc == rhs.qsvMbbRc && lhs.qsvExtBrc == rhs.qsvExtBrc &&
           lhs.qsvAdaptiveI == rhs.qsvAdaptiveI && lhs.qsvAdaptiveB == rhs.qsvAdaptiveB &&
           lhs.qsvLowDelayBrc == rhs.qsvLowDelayBrc && lhs.qsvScenario == rhs.qsvScenario &&
           lhs.mfRateControl == rhs.mfRateControl && lhs.mfQuality == rhs.mfQuality &&
           lhs.mfScenario == rhs.mfScenario && lhs.mfHwEncoding == rhs.mfHwEncoding &&
           lhs.mfQualityVsSpeed == rhs.mfQualityVsSpeed && lhs.mfLowLatency == rhs.mfLowLatency &&
           lhs.gpuPriority == rhs.gpuPriority && lhs.bitDepth == rhs.bitDepth && lhs.colorSpace == rhs.colorSpace &&
           lhs.colorRange == rhs.colorRange && lhs.chromaSubsampling == rhs.chromaSubsampling &&
           lhs.hdrNominalPeakNits == rhs.hdrNominalPeakNits &&
           lhs.useVFR == rhs.useVFR && lhs.useVFR_AudioSync == rhs.useVFR_AudioSync &&
           MediaScalingConfigEquals(lhs.scaling, rhs.scaling);

}

namespace {

constexpr int kOriginalFpsFallback = 60;
constexpr int kOriginalFpsHardCap = 480;

// Reads the active display mode's refresh rate for one monitor. The rational is kept
// exact so NTSC rates (e.g. 60000/1001) never collapse to 60/120.
bool QueryMonitorRefreshRate(HMONITOR monitor, int* fps, int* numerator, int* denominator) {
    if (!monitor || !fps || !numerator || !denominator) {
        return false;
    }

    MONITORINFOEXW monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        return false;
    }

    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT32 pathCount = 0;
        UINT32 modeCount = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS ||
            pathCount == 0) {
            break;
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        const LONG queryResult =
            QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
        if (queryResult == ERROR_INSUFFICIENT_BUFFER) {
            continue;
        }
        if (queryResult != ERROR_SUCCESS || pathCount == 0) {
            break;
        }
        paths.resize(pathCount);
        modes.resize(modeCount);

        for (const DISPLAYCONFIG_PATH_INFO& path : paths) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME sourceName{};
            sourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            sourceName.header.size = sizeof(sourceName);
            sourceName.header.adapterId = path.sourceInfo.adapterId;
            sourceName.header.id = path.sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&sourceName.header) != ERROR_SUCCESS ||
                !ce::monitor_selection::GdiDeviceNamesMatch(sourceName.viewGdiDeviceName, monitorInfo.szDevice)) {
                continue;
            }

            uint32_t rateNumerator = path.targetInfo.refreshRate.Numerator;
            uint32_t rateDenominator = path.targetInfo.refreshRate.Denominator;
            const UINT32 modeIndex = path.targetInfo.modeInfoIdx;
            if ((rateNumerator == 0 || rateDenominator == 0) && modeIndex != DISPLAYCONFIG_PATH_MODE_IDX_INVALID &&
                modeIndex < modes.size() && modes[modeIndex].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_TARGET) {
                rateNumerator = modes[modeIndex].targetMode.targetVideoSignalInfo.vSyncFreq.Numerator;
                rateDenominator = modes[modeIndex].targetMode.targetVideoSignalInfo.vSyncFreq.Denominator;
            }
            if (rateNumerator == 0 || rateDenominator == 0) {
                continue;
            }

            const double refreshHz = static_cast<double>(rateNumerator) / static_cast<double>(rateDenominator);
            if (!(refreshHz >= 1.0)) {
                continue;
            }
            *fps = std::clamp(
                static_cast<int>(std::lround(std::min(refreshHz, static_cast<double>(kOriginalFpsHardCap)))), 1,
                kOriginalFpsHardCap);
            *numerator = static_cast<int>(rateNumerator);
            *denominator = static_cast<int>(rateDenominator);
            return true;
        }
        break;
    }

    DEVMODEW devMode{};
    devMode.dmSize = sizeof(devMode);
    if (EnumDisplaySettingsW(monitorInfo.szDevice, ENUM_CURRENT_SETTINGS, &devMode) &&
        devMode.dmDisplayFrequency > 1 && devMode.dmDisplayFrequency <= static_cast<DWORD>(kOriginalFpsHardCap)) {
        *fps = static_cast<int>(devMode.dmDisplayFrequency);
        *numerator = *fps;
        *denominator = 1;
        return true;
    }

    return false;
}

HMONITOR ResolveCaptureDisplayMonitor(const AppConfig& config) {
    // Prefer the active screen-grab target when primed; otherwise honor config.captureMonitor
    // (before fallback to foreground/primary) so pre-start init and inject capture match the
    // selected display.
    if (IsActiveScreenGrab()) {
        if (auto capture = MediaState().wgcCap.Read()) {
            HWND window = nullptr;
            HMONITOR monitor = nullptr;
            capture->GetTargetIdentity(&window, &monitor);
            if (monitor) {
                return monitor;
            }
            if (window) {
                return MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
            }
        }
    }
    const HWND foreground = GetForegroundWindow();
    ce::monitor_selection::Selector selector;
    if (ce::monitor_selection::TryParseSelector(config.captureMonitor, selector)) {
        ce::monitor_selection::ResolveRequest request{};
        request.selector = selector;
        request.foregroundWindow = foreground;
        const auto resolved = ce::monitor_selection::Resolve(request);
        if (resolved.monitor) {
            return resolved.monitor;
        }
    }
    if (foreground) {
        if (const HMONITOR monitor = MonitorFromWindow(foreground, MONITOR_DEFAULTTOPRIMARY)) {
            return monitor;
        }
    }
    POINT origin{0, 0};
    return MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
}

}  // namespace

bool ApplyOriginalFpsFromCaptureDisplay(AppConfig& config) {
    if (!config.video.originalFps) {
        return false;
    }

    int fps = kOriginalFpsFallback;
    int numerator = 0;
    int denominator = 0;
    const HMONITOR monitor = ResolveCaptureDisplayMonitor(config);
    if (!QueryMonitorRefreshRate(monitor, &fps, &numerator, &denominator)) {
        LogInfo("[Media] Original FPS: capture display refresh unavailable; using %d fps", kOriginalFpsFallback);
        fps = kOriginalFpsFallback;
        numerator = 0;
        denominator = 0;
    } else {
        const double refreshHz = static_cast<double>(numerator) / static_cast<double>(denominator);
        if (numerator > 0 && denominator > 0) {
            const int divisor = std::gcd(numerator, denominator);
            numerator /= divisor;
            denominator /= divisor;
        }
        if (refreshHz > static_cast<double>(kOriginalFpsHardCap)) {
            fps = kOriginalFpsHardCap;
            numerator = 0;
            denominator = 0;
        } else if (denominator == 1) {
            numerator = 0;
            denominator = 0;
        }
        LogInfo("[Media] Original FPS: capture display refresh %.3f Hz -> %d fps (nominal %d/%d)", refreshHz, fps,
                numerator, denominator);
    }

    // Publish every time: the hook side may re-apply the config-file fallback after attach.
    if (MediaState().pSharedMem) {
        MediaState().pSharedMem->fpsLimiter.SetCaptureFps(fps);
    }

    if (config.video.fps == fps && config.video.fpsNumerator == numerator &&
        config.video.fpsDenominator == denominator) {
        return false;
    }

    config.video.fps = fps;
    config.video.fpsNumerator = numerator;
    config.video.fpsDenominator = denominator;
    return true;
}

void ApplyEncoderCapacityFpsGuard(AppConfig& config) {
    // Last-resort output-rate guard: when a previous recording at this
    // resolution and rate measured even the cheapest preset of its ladder
    // running past the frame budget, no preset choice can save the configured
    // rate - so start at the next standard rate down rather than repeat the
    // overload. The user's config.ini is never rewritten; the guard applies
    // the same way on every config reload, so it cannot oscillate.
    if (config.video.fps <= 60 || config.video.useVFR) {
        return;
    }
    std::vector<ce::capture::EncoderCapacityEntry> cache;
    if (!ce::capture::LoadCapacityCache(cache) || cache.empty()) {
        return;
    }
    const HMONITOR monitor = ResolveCaptureDisplayMonitor(config);
    MONITORINFOEXW monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!monitor || !GetMonitorInfoW(monitor, &monitorInfo)) {
        return;
    }
    const uint32_t width = static_cast<uint32_t>(monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left);
    const uint32_t height = static_cast<uint32_t>(monitorInfo.rcMonitor.bottom - monitorInfo.rcMonitor.top);
    const uint32_t fps = static_cast<uint32_t>(config.video.fps);
    for (const ce::capture::EncoderCapacityEntry& entry : cache) {
        if (entry.width != width || entry.height != height || entry.fps != fps ||
            !ce::capture::EncodeOverrunsBudget(entry.encodeMsX100, fps)) {
            continue;
        }
        if (!ce::capture::NextFasterPreset(entry.encoder, entry.preset).empty()) {
            // A cheaper preset exists; the encoder-open preset guard handles
            // that case without touching the frame rate.
            continue;
        }
        // Halve the rate (floor 60) rather than jumping straight to the
        // floor: a 240 fps request that only just overruns should record at
        // 120, not 60. At 100 fps this still lands on 60.
        const int reducedFps = std::max(60, static_cast<int>(fps) / 2);
        LogWarn(
            "[Media] CAPACITY GUARD: even the cheapest encoder preset (%s %s) overran its %.1fms budget at "
            "%ux%u@%ufps in an earlier recording (mean %.2fms/frame); recording at %d fps instead "
            "(config.ini is unchanged)",
            entry.encoder.c_str(), entry.preset.c_str(), ce::capture::EncodeBudgetMs(fps), width, height, fps,
            static_cast<double>(entry.encodeMsX100) / 100.0, reducedFps);
        config.video.fps = reducedFps;
        config.video.fpsNumerator = 0;
        config.video.fpsDenominator = 0;
        if (MediaState().pSharedMem) {
            MediaState().pSharedMem->fpsLimiter.SetCaptureFps(config.video.fps);
        }
        return;
    }
}

bool MediaEngineConfigEquals(const AppConfig& lhs, const AppConfig& rhs) {
    if (lhs.logLevel != rhs.logLevel || lhs.captureMethod != rhs.captureMethod ||
        lhs.captureMonitor != rhs.captureMonitor ||
        lhs.autoFullscreenPrefersDxgiDup != rhs.autoFullscreenPrefersDxgiDup ||
        lhs.wgcSkipSplitDeviceFlush != rhs.wgcSkipSplitDeviceFlush ||
        lhs.wgcSameDeviceCapture != rhs.wgcSameDeviceCapture ||
        lhs.wgcSmoothnessBufferEnabled != rhs.wgcSmoothnessBufferEnabled ||
        lhs.wgcSmoothnessBufferMaxMs != rhs.wgcSmoothnessBufferMaxMs ||
        lhs.wgcSmoothnessBufferVramBudgetMb != rhs.wgcSmoothnessBufferVramBudgetMb ||
        lhs.wgcRetainedYuv != rhs.wgcRetainedYuv || lhs.wgcRetainedPackedP010 != rhs.wgcRetainedPackedP010 ||
        lhs.wgcVideoMemoryReservation != rhs.wgcVideoMemoryReservation ||
        lhs.wgcAllowLossyBgra8Pool != rhs.wgcAllowLossyBgra8Pool || !MediaVideoConfigEquals(lhs.video, rhs.video) ||
        lhs.audioSources.size() != rhs.audioSources.size()) {
        return false;
    }

    for (size_t i = 0; i < lhs.audioSources.size(); ++i) {
        if (!MediaAudioConfigEquals(lhs.audioSources[i], rhs.audioSources[i])) {
            return false;
        }
    }

    return true;
}

bool IsExplicitTenBitVideo(const VideoConfig& video) {
    return _stricmp(video.bitDepth.c_str(), "10") == 0;
}

uint32_t GetInitialWgcCfrTargetFps(const VideoConfig& video) {
    if (video.useVFR || video.fps <= 0) {
        return 0;
    }

    return ce::capture_policy::GetWgcCfrProducerTargetFps(static_cast<uint32_t>(video.fps));
}

uint32_t SaturatingToUint32(uint64_t value) {
    return value > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(value);
}

void SetCapturePipelinePhase(CapturePipelinePhase phase) {
    if (auto publication = MediaState().pSharedMem.Publish(); publication) {
        publication->runtimeState.capturePhase.store(static_cast<uint32_t>(phase), std::memory_order_release);
    }
}

bool TryArmCapturePipelineWarmup() {
    auto publication = MediaState().pSharedMem.Publish();
    return !publication ||
           ce::recording_lifecycle::TryArmWarmup(publication->runtimeState.capturePhase, MediaState().recording);
}

bool TryCommitCapturePipelineLive() {
    auto publication = MediaState().pSharedMem.Publish();
    return !publication ||
           ce::recording_lifecycle::TryCommitLive(publication->runtimeState.capturePhase, MediaState().recording);
}

CapturePipelinePhase BeginCapturePipelineStop() {
    auto publication = MediaState().pSharedMem.Publish();
    if (!publication) {
        return CapturePipelinePhase::kCancelling;
    }
    const uint32_t liveFrames = publication->runtimeState.liveFramesEncoded.load(std::memory_order_acquire);
    return ce::recording_lifecycle::BeginStop(publication->runtimeState.capturePhase, liveFrames);
}

void ResetRuntimeDiagnostics(SharedMemoryLayout* sharedMem) {
    if (!sharedMem) {
        return;
    }

    auto& state = sharedMem->runtimeState;
    state.currentFPS.store(0.0, std::memory_order_relaxed);
    state.gameFPS.store(0.0, std::memory_order_relaxed);
    state.hostDroppedFrames.store(0, std::memory_order_relaxed);
    state.duplicateFrames.store(0, std::memory_order_relaxed);
    state.lateFrames.store(0, std::memory_order_relaxed);
    state.encoderOverloadFlags.store(0, std::memory_order_relaxed);
    state.encoderSustainFpsX100.store(0, std::memory_order_relaxed);
    state.muxQueueBytes.store(0, std::memory_order_relaxed);
    state.muxQueuePackets.store(0, std::memory_order_relaxed);
    state.muxQueuePeakBytes.store(0, std::memory_order_relaxed);
    state.muxQueuePeakPackets.store(0, std::memory_order_relaxed);
    state.muxBackpressureCount.store(0, std::memory_order_relaxed);
    state.muxBackpressureWaitUs.store(0, std::memory_order_relaxed);
    state.muxBackpressureMaxWaitUs.store(0, std::memory_order_relaxed);
    state.capturePhase.store(static_cast<uint32_t>(CapturePipelinePhase::kIdle), std::memory_order_release);
    state.sourceFramesReceived.store(0, std::memory_order_relaxed);
    state.framesQueued.store(0, std::memory_order_relaxed);
    state.framesEncoded.store(0, std::memory_order_relaxed);
    state.liveFramesEncoded.store(0, std::memory_order_relaxed);
    state.drainFramesEncoded.store(0, std::memory_order_relaxed);
    state.invalidFrameMetadata.store(0, std::memory_order_relaxed);
    state.invalidSharedHandles.store(0, std::memory_order_relaxed);
    state.injectPacingDrops.store(0, std::memory_order_relaxed);
    state.injectCadenceDrops.store(0, std::memory_order_relaxed);
    state.injectTrimmedFrames.store(0, std::memory_order_relaxed);
    state.injectProducerCaptureLockDrops.store(0, std::memory_order_relaxed);
    state.injectProducerCpuLeaseBusyDrops.store(0, std::memory_order_relaxed);
    state.injectProducerGpuBusyDrops.store(0, std::memory_order_relaxed);
    state.injectProducerMetadataFullDrops.store(0, std::memory_order_relaxed);
    state.injectFrameReadySignals.store(0, std::memory_order_relaxed);
    state.injectPublicationToIngestAvgUs.store(0, std::memory_order_relaxed);
    state.injectPublicationToIngestMaxUs.store(0, std::memory_order_relaxed);
    state.encoderTimerWakeLateAvgUs.store(0, std::memory_order_relaxed);
    state.encoderTimerWakeLateMaxUs.store(0, std::memory_order_relaxed);
    state.deferredFrames.store(0, std::memory_order_relaxed);
    state.repeatedDeferredFrames.store(0, std::memory_order_relaxed);
    state.consecutiveDeferredFrames.store(0, std::memory_order_relaxed);
    state.maxConsecutiveDeferredFrames.store(0, std::memory_order_relaxed);
    state.duplicateFramesNoSource.store(0, std::memory_order_relaxed);
    state.duplicateFramesDeferred.store(0, std::memory_order_relaxed);
    state.duplicateFramesTimerRebase.store(0, std::memory_order_relaxed);
    state.duplicateFramesDrain.store(0, std::memory_order_relaxed);
    state.consecutiveDuplicateFrames.store(0, std::memory_order_relaxed);
    state.maxConsecutiveDuplicateFrames.store(0, std::memory_order_relaxed);
    state.frameIndexRegressions.store(0, std::memory_order_relaxed);
    state.textureReuseAnomalies.store(0, std::memory_order_relaxed);
    state.sourceTimestampRegressions.store(0, std::memory_order_relaxed);
    state.sourceTimestampStalls.store(0, std::memory_order_relaxed);
    state.timerRebases.store(0, std::memory_order_relaxed);
    state.bufferedInjectDepthPeak.store(0, std::memory_order_relaxed);
    state.encoderQueuePeakDepth.store(0, std::memory_order_relaxed);
    state.packetDurationClamps.store(0, std::memory_order_relaxed);
    state.negativePtsCount.store(0, std::memory_order_relaxed);
    state.nonMonotonicPtsCount.store(0, std::memory_order_relaxed);
    state.frameAgeAvgUs.store(0, std::memory_order_relaxed);
    state.frameAgeMaxUs.store(0, std::memory_order_relaxed);
    state.selectionErrorAvgUs.store(0, std::memory_order_relaxed);
    state.selectionErrorMaxUs.store(0, std::memory_order_relaxed);
    state.selectionErrorSignedAvgUs.store(0, std::memory_order_relaxed);
    state.selectionEarlyMaxUs.store(0, std::memory_order_relaxed);
    state.selectionLateMaxUs.store(0, std::memory_order_relaxed);
    state.wgcSelectionErrorAvgUs.store(0, std::memory_order_relaxed);
    state.wgcSelectionErrorMaxUs.store(0, std::memory_order_relaxed);
    state.wgcSelectionErrorSignedAvgUs.store(0, std::memory_order_relaxed);
    state.wgcSelectionEarlyMaxUs.store(0, std::memory_order_relaxed);
    state.wgcSelectionLateMaxUs.store(0, std::memory_order_relaxed);
    state.oldestBufferedFrameAgeUs.store(0, std::memory_order_relaxed);
    state.wgcSourceFrameIntervalAvgUs.store(0, std::memory_order_relaxed);
    state.wgcSourceFrameJitterAvgUs.store(0, std::memory_order_relaxed);
    state.wgcSourceFrameJitterMaxUs.store(0, std::memory_order_relaxed);
    state.wgcSourceToCopyLatencyAvgUs.store(0, std::memory_order_relaxed);
    state.wgcSourceToCopyLatencyMaxUs.store(0, std::memory_order_relaxed);
    state.wgcTargetFps.store(0, std::memory_order_relaxed);
    state.wgcDeliveredFramesPerSec.store(0, std::memory_order_relaxed);
    state.wgcDeliveredMin250Fps.store(0, std::memory_order_relaxed);
    state.wgcDeliveredMin500Fps.store(0, std::memory_order_relaxed);
    state.wgcInputMin250Fps.store(0, std::memory_order_relaxed);
    state.wgcInputMin500Fps.store(0, std::memory_order_relaxed);
    state.wgcQueueEmptyTickPermille.store(0, std::memory_order_relaxed);
    state.wgcBufferedAtTickAvgPermille.store(0, std::memory_order_relaxed);
    state.wgcBufferedAtTickMin.store(0, std::memory_order_relaxed);
    state.wgcStarvedTickCount.store(0, std::memory_order_relaxed);
    state.wgcSingleFrameTickCount.store(0, std::memory_order_relaxed);
    state.wgcCaptureHealthFlags.store(0, std::memory_order_relaxed);
    state.wgcCaptureHealthFps.store(0, std::memory_order_relaxed);
    state.encoderBottlenecked.store(0, std::memory_order_relaxed);
    state.recordingTimelineDebtMs.store(0, std::memory_order_relaxed);
    state.recordingPeakTimelineDebtMs.store(0, std::memory_order_relaxed);
    state.recordingHealthFlags.store(0, std::memory_order_release);
}

void ResetRecordingHealthPublication() {
    MediaState().recordingTimelineDebtMs.store(0, std::memory_order_relaxed);
    MediaState().recordingPeakTimelineDebtMs.store(0, std::memory_order_relaxed);
    MediaState().recordingCapacityAttributedDebtMs.store(0, std::memory_order_relaxed);
    MediaState().recordingHealthFlags.store(0, std::memory_order_release);
    if (MediaState().pSharedMem) {
        MediaState().pSharedMem->runtimeState.recordingTimelineDebtMs.store(0, std::memory_order_relaxed);
        MediaState().pSharedMem->runtimeState.recordingPeakTimelineDebtMs.store(0, std::memory_order_relaxed);
        MediaState().pSharedMem->runtimeState.recordingHealthFlags.store(0, std::memory_order_release);
    }
}

void PublishRecordingHealth(const ce::capture_policy::RecordingHealthState& health) {
    MediaState().recordingTimelineDebtMs.store(health.currentDebtMs, std::memory_order_relaxed);
    MediaState().recordingPeakTimelineDebtMs.store(health.peakDebtMs, std::memory_order_relaxed);
    MediaState().recordingCapacityAttributedDebtMs.store(health.capacityAttributedDebtMs, std::memory_order_relaxed);
    MediaState().recordingHealthFlags.store(health.flags, std::memory_order_release);
    if (auto publication = MediaState().pSharedMem.Publish(); publication) {
        publication->runtimeState.recordingTimelineDebtMs.store(health.currentDebtMs, std::memory_order_relaxed);
        publication->runtimeState.recordingPeakTimelineDebtMs.store(health.peakDebtMs, std::memory_order_relaxed);
        publication->runtimeState.recordingHealthFlags.store(health.flags, std::memory_order_release);
    }
}

namespace {

std::string QueryPublishedOutputPath() {
    if (!ce::mediaengine_api::MediaEngine_GetLastOutputPath)
        return {};
    const uint32_t length = ce::mediaengine_api::MediaEngine_GetLastOutputPath(MediaState().engine, nullptr, 0);
    if (length == 0)
        return {};
    std::string path(length, '\0');
    if (ce::mediaengine_api::MediaEngine_GetLastOutputPath(MediaState().engine, path.data(), length + 1) != length)
        return {};
    return path;
}

ce::media_result::Result PublishFinalizationResult(const ce::media_result::FinalizationInputs& inputs) {
    ce::media_result::Result result =
        ce::media_result::BuildResult(inputs, MediaState().lastFinalization.finalizationCount);
    const char* slotState = "absent";
    if (MediaState().resultSlot) {
        slotState = ce::media_result::PublishResult(*MediaState().resultSlot, result) ? "published" : "path_omitted";
    }
    MediaState().lastFinalization = result;
    LogInfo("[MediaResult] finalization=%u result=%s flags=0x%X files=%zu slot=%s exitCode=0x%08X",
            result.finalizationCount, ce::media_result::StatusName(result.status), result.flags, result.paths.size(),
            slotState, ce::media_result::EncodeExitCode(result.status, result.flags));
    return result;
}

}

void CompleteRecordingFinalization(bool canceled, bool outputSaved) {
    uint32_t healthFlags = MediaState().recordingHealthFlags.load(std::memory_order_acquire);
    if (ce::mediaengine_api::MediaEngine_GetLastOutputDegradedFlags) {
        healthFlags |=
            ce::mediaengine_api::MediaEngine_GetLastOutputDegradedFlags(MediaState().engine) &
            ce::capture_policy::kRecordingHealthDegradedMask;
    }
    const uint32_t currentDebtMs = MediaState().recordingTimelineDebtMs.load(std::memory_order_relaxed);
    const uint32_t peakDebtMs = MediaState().recordingPeakTimelineDebtMs.load(std::memory_order_relaxed);
    const uint32_t capacityAttributedDebtMs =
        MediaState().recordingCapacityAttributedDebtMs.load(std::memory_order_relaxed);
    const char* healthStatus = ce::capture_policy::GetRecordingHealthStatus(healthFlags);
    const char* healthCause = ce::capture_policy::GetRecordingHealthCause(healthFlags);
    const char* degradedScope = ce::capture_policy::GetRecordingDegradedScope(healthFlags);
    const bool videoDegraded = ce::capture_policy::HasRecordingHealthFlag(
        healthFlags, ce::capture_policy::kRecordingHealthFlagVideoDegraded);
    const bool audioDegraded = ce::capture_policy::HasRecordingHealthFlag(
        healthFlags, ce::capture_policy::kRecordingHealthFlagAudioDegraded);
    ce::media_result::FinalizationInputs finalizationInputs;
    finalizationInputs.canceled = canceled;
    finalizationInputs.outputSaved = outputSaved;
    finalizationInputs.videoDegraded = videoDegraded;
    finalizationInputs.audioDegraded = audioDegraded;
    if (outputSaved)
        finalizationInputs.outputPath = QueryPublishedOutputPath();
    const ce::media_result::Result finalization = PublishFinalizationResult(finalizationInputs);
    LogInfo(
        "[RECORDING FINALIZATION] mode=%s status=%s health=%s cause=%s degraded=%s flags=0x%X currentDebtMs=%u "
        "peakDebtMs=%u capacityDebtMs=%u outputSaved=%d finalizationComplete=1 settingsChanged=0",
        "recording",
        canceled ? "canceled" : (outputSaved ? "media_finalized" : "failed"), healthStatus, healthCause,
        degradedScope, healthFlags, currentDebtMs, peakDebtMs, capacityAttributedDebtMs, outputSaved ? 1 : 0);
    FinalizeRecordingManifest(MediaState().recordingManifestLogPath, MediaState().recordingId, canceled, outputSaved,
                              healthStatus, healthCause, degradedScope, healthFlags, currentDebtMs, peakDebtMs,
                              capacityAttributedDebtMs, finalization);

    if (!MediaState().liveSharedMem) {
        return;
    }
    auto& state = MediaState().liveSharedMem->runtimeState;
    const bool newerRecordingActive = state.captureRequested.load(std::memory_order_acquire) ||
                                      state.isRecording.load(std::memory_order_acquire) ||
                                      state.GetRecordingStartIntent() != RecordingStartIntent::Idle;
    if (newerRecordingActive) {
        LogInfo("[RECORDING FINALIZATION] Completion notification suppressed because a newer recording is active");
        return;
    }

    const bool degraded = videoDegraded || audioDegraded;
    const OverlayNotificationType notification =
        canceled
            ? OverlayNotificationType::RecordingCanceled
            : (outputSaved ? (degraded ? OverlayNotificationType::RecordingSavedDegraded
                                       : OverlayNotificationType::RecordingSaved)
                           : OverlayNotificationType::RecordingFailed);
    state.notificationType.store(static_cast<uint32_t>(notification), std::memory_order_release);
    state.notificationExpiry.store(GetTickCount64() + ((degraded || !outputSaved) ? 7000ULL : 3000ULL),
                                   std::memory_order_release);
}

void CompleteAbortedRecordingStart(const char* reason) {
    if (MediaState().recordingEverStarted.load(std::memory_order_acquire)) {
        return;
    }
    LogWarn("[RecordingLifecycle] Stop accepted before the recording ever started (%s); nothing was captured",
            reason ? reason : "unspecified");
    CompleteRecordingFinalization(true , false );
}

void DetachFromSharedLiveState(const char* reason) {
    SharedMemoryLayout* const live = MediaState().liveSharedMem;
    if (!live || MediaState().detachedSharedMem) {
        return;
    }
    if (MediaState().injectCaptureThread.joinable()) {
        StopInjectCapturePipeline();
        ResetInjectFrameRingToLatest("detach from the shared live state");
    }
    const FrameRingBuffer& ring = live->frameRing;
    auto detached = std::make_unique<SharedMemoryLayout>();
    SharedMemoryLayout* const view = detached.get();
    MediaState().pSharedMem.Detach(*live, *view, [](const SharedMemoryLayout& source, SharedMemoryLayout& target) {
        const auto engine = MediaState().engine;
        if (ce::mediaengine_api::MediaEngine_DetachSharedMem && engine &&
            ce::mediaengine_api::MediaEngine_DetachSharedMem(engine, &source, &target)) {
            return;
        }
        ce::detached_live_state::CopyForDetachedSession(source, target);
        if (ce::mediaengine_api::MediaEngine_SetSharedMem && engine)
            ce::mediaengine_api::MediaEngine_SetSharedMem(engine, &target, MediaState().pShmem);
    });
    MediaState().detachedSharedMem = std::move(detached);

    live->runtimeState.isRecording.store(false, std::memory_order_release);
    live->runtimeState.recordingStartTime.store(0, std::memory_order_release);
    live->runtimeState.audioOnly.store(false, std::memory_order_release);
    SignalStatusOverlaySync();
    live->useEncoderTextures.store(false, std::memory_order_release);
    live->encoderTextures.ready.store(false, std::memory_order_release);
    live->encoderTextures.kmtReady.store(false, std::memory_order_release);
    LogInfo("[RecordingLifecycle] Detached from the shared live state (%s): phase=%s liveFrames=%u textures=%d "
            "ring(ingest=%u read=%u write=%u); later writes of this session stay private",
            reason ? reason : "unspecified",
            CapturePipelinePhaseToString(view->runtimeState.capturePhase.load(std::memory_order_acquire)),
            view->runtimeState.liveFramesEncoded.load(std::memory_order_acquire),
            view->encoderTextures.ready.load(std::memory_order_acquire) ? 1 : 0,
            ring.ingestIndex.load(std::memory_order_acquire), ring.readIndex.load(std::memory_order_acquire),
            ring.writeIndex.load(std::memory_order_acquire));
}

void ReleaseSharedLiveRecordingState(const char* reason) {
    SetInjectVideoCaptureRequestedState(false, reason);
    SetCaptureRequestedState(false);
    SetRecordingVisibleState(false);
    PublishMediaScreenGrabTarget(0, nullptr, false, reason);
}

bool IsActiveScreenGrab() {
    return MediaState().useScreenGrab.load(std::memory_order_acquire);
}

void SetActiveScreenGrab(bool enabled) {
    MediaState().useScreenGrab.store(enabled, std::memory_order_release);
    if (ce::mediaengine_api::MediaEngine_SetActiveScreenGrab) {
        ce::mediaengine_api::MediaEngine_SetActiveScreenGrab(MediaState().engine, enabled);
    }
}

bool IsPreferredScreenGrab() {
    return MediaState().preferScreenGrab.load(std::memory_order_acquire);
}

void SetPreferredScreenGrab(bool enabled) {
    MediaState().preferScreenGrab.store(enabled, std::memory_order_release);
}

void SetCaptureRequestedState(bool enabled) {
    if (!MediaState().pSharedMem) {
        return;
    }

    MediaState().pSharedMem->runtimeState.captureRequested.store(enabled, std::memory_order_release);
}

void SetInjectVideoCaptureRequestedState(bool enabled, const char* reason) {
    if (!MediaState().pSharedMem) {
        return;
    }

    const bool previous = MediaState().pSharedMem->runtimeState.HasRuntimeFlag(kCaptureRuntimeFlagInjectVideoCaptureRequested);
    MediaState().pSharedMem->runtimeState.SetRuntimeFlag(kCaptureRuntimeFlagInjectVideoCaptureRequested, enabled);
    if (previous != enabled) {
        LogInfo("[Media] Inject video publication %s (%s)", enabled ? "enabled" : "disabled",
                reason ? reason : "unspecified");
    }
}

void SignalStatusOverlaySync() {
    ce::status_overlay::SignalSync();
}

void RequestStatusOverlayDarkForCapture(const char* reason) {
    if (!MediaState().pSharedMem) {
        return;
    }
    ce::status_overlay::RequestDarkForCapture(MediaState().pSharedMem->runtimeState, reason);
}

void ReleaseStatusOverlayDarkForCapture(const char* reason) {
    if (!MediaState().pSharedMem) {
        return;
    }
    ce::status_overlay::ReleaseDarkForCapture(MediaState().pSharedMem->runtimeState, reason);
}

void SetRecordingVisibleState(bool enabled) {
    if (enabled) {
        if (auto publication = MediaState().pSharedMem.Publish(); publication) {
            const bool wasVisible = publication->runtimeState.isRecording.exchange(true, std::memory_order_acq_rel);
            if (!wasVisible) {
                publication->runtimeState.recordingStartTime.store(GetTickCount64(), std::memory_order_release);
            }
            publication->runtimeState.audioOnly.store(MediaState().audioOnly, std::memory_order_release);
            publication->runtimeState.SetRecordingStartIntent(RecordingStartIntent::Idle);
        }
        ReleaseStatusOverlayDarkForCapture("recording live");
    } else {
        if (auto publication = MediaState().pSharedMem.Publish(); publication) {
            publication->runtimeState.isRecording.store(false, std::memory_order_release);
            publication->runtimeState.recordingStartTime.store(0, std::memory_order_release);
            publication->runtimeState.audioOnly.store(false, std::memory_order_release);
        }
        ReleaseStatusOverlayDarkForCapture("recording not live");
    }
    SignalStatusOverlaySync();
}

void PublishRecordingStartFailure(RecordingFailureCode failureCode, const char* reason) {
    if (MediaState().pSharedMem) {
        ReleaseStatusOverlayDarkForCapture("recording start failure");
        MediaState().pSharedMem->runtimeState.SetRecordingStartIntent(RecordingStartIntent::Idle);
        MediaState().pSharedMem->runtimeState.isRecording.store(false, std::memory_order_release);
        MediaState().pSharedMem->runtimeState.recordingStartTime.store(0, std::memory_order_release);
        StoreRelease(MediaState().pSharedMem->runtimeState.recordingFailureCode, static_cast<uint32_t>(failureCode));
        MediaState().pSharedMem->runtimeState.notificationType.store(
            static_cast<uint32_t>(OverlayNotificationType::RecordingFailed),
            std::memory_order_release);
        MediaState().pSharedMem->runtimeState.notificationExpiry.store(GetTickCount64() + 7000ULL, std::memory_order_release);
        SignalStatusOverlaySync();
    }
    LogError("[Media] Recording start failed: %s (code=%u)",
             reason ? reason : "unspecified",
             static_cast<uint32_t>(failureCode));
}

bool JoinThreadWithTimeout(std::thread& thread, DWORD timeoutMs, const char* threadName) {
    if (!thread.joinable()) {
        return true;
    }

    HANDLE threadHandle = ce::Win32ThreadHandle(thread);
    DWORD waitResult = WaitForSingleObject(threadHandle, timeoutMs);
    if (waitResult == WAIT_OBJECT_0) {
        thread.join();
        return true;
    }

    if (waitResult == WAIT_TIMEOUT) {
        LogWarn(
            "[Media] Timeout waiting for %s thread (%lu ms); preserving ownership and continuing to wait because "
            "cleanup while the worker is live would race released capture/encoder resources",
            threadName, static_cast<unsigned long>(timeoutMs));
    } else {
        LogWarn(
            "[Media] WaitForSingleObject failed for %s thread (error=%lu); preserving ownership and joining "
            "synchronously",
            threadName, GetLastError());
    }

    thread.join();
    LogInfo("[Media] %s thread eventually joined after the bounded wait", threadName);
    return true;
}

void MediaLogCallback(const char* msg) {
    LogInfo("[Media] %s", msg);
}

void ApplyMediaEngineLogging(bool enabled) {
    MediaState().engineLogEnabled.store(enabled, std::memory_order_release);
    if (MediaState().ownsProcess)
        ce::mediaengine_api::MediaEngine_SetLogCallback(enabled ? MediaLogCallback : nullptr);
}

void MediaEngineSessionLog(void* context, const char* msg) {
    auto* session = static_cast<MediaSessionState*>(context);
    if (!session->engineLogEnabled.load(std::memory_order_acquire))
        return;
    ce::log::SinkScope sink(session->logSink);
    LogInfo("[Media] %s", msg);
}
