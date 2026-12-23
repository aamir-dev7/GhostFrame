#pragma once

#include <windows.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "application_profile.h"
#include "config_diagnostics.h"
#include "config_ini_reader.h"
#include "pseudo_overlay_config.h"
#include "common/ipc/shared_defs.h"

static constexpr int kMaxAudioSections = 8;

struct AudioConfig {
    enum SourceType { SystemAudio, Microphone, AppAudio };

    bool enabled;
    std::string device;
    std::string processName;
    DWORD processId = 0;
    SourceType sourceType = SystemAudio;
    std::vector<int> tracks;
    std::string codec;
    int bitrate = 0;
    std::string sampleRate;
    std::string bitDepth;
    bool downmix = false;
    // Software gain applied before the track limiter: 100 = unity, 0 = silent.
    int volume = 100;
    bool muted = false;
    // Microphone-only: SpeexDSP noise suppression before the mix.
    bool noiseSuppression = false;
    int outputChannels = 0;
    uint32_t outputChannelMask = 0;
    float captureLatencyMs = 0.0f;
    std::vector<WhitelistEntry> processExclusions;
};

struct ScalingConfig {
    bool enabled = false;
    std::string outputResolution = "native";
    std::string quality = "normal";
    int sharpness = 0;

    int outputWidth = 0;
    int outputHeight = 0;
};

struct VideoConfig {
    std::string encoder;
    int fps = 0;
    // Exact nominal rate carried alongside the integer fps (0/0 means fps:1).
    // Populated only when the captured display reports a fractional rate.
    int fpsNumerator = 0;
    int fpsDenominator = 0;
    bool originalFps = false;
    std::string qualityPreset = "original";
    std::string container;
    bool fragmentedMp4 = false;
    std::string outputDir;
    std::string activeProfile;
    std::string rateControl;
    std::string bitrate;
    std::string maxBitrate;
    std::string bufferSize;
    int keyframeInterval;
    std::string preset;
    std::string tuning;
    std::string multipass = "auto";
    std::string splitEncode = "0";
    std::string profile;
    std::string lookahead = "off";
    bool spatialAq = false;
    bool temporalAq = false;
    int aqStrength = 0;
    int bFrames;
    std::string bRefMode = "auto";
    std::string customOptions;
    bool captureCursor = true;

    int qp = 23;

    std::string amfUsage = "transcoding";
    std::string amfPreset = "speed";
    int amfQp = 23;
    int amfAsyncDepth = 0;
    bool amfPreencode = false;
    std::string amfPreanalysis = "auto";
    std::string amfLookahead = "off";
    bool amfSpatialAq = false;
    bool amfTemporalAq = false;
    int amfAqStrength = 1;
    bool amfHighMotionQualityBoost = false;
    std::string amfBRefMode = "auto";
    bool amfEnforceHrd = false;
    bool amfFillerData = false;

    std::string qsvPreset = "veryfast";
    int qsvQp = 23;
    int qsvAsyncDepth = 0;
    std::string qsvLowPower = "auto";
    std::string qsvLookahead = "off";
    std::string qsvMbbRc = "auto";
    std::string qsvExtBrc = "auto";
    std::string qsvAdaptiveI = "auto";
    std::string qsvAdaptiveB = "auto";
    std::string qsvLowDelayBrc = "auto";
    std::string qsvScenario = "unknown";

    std::string mfRateControl = "quality";
    int mfQuality = 80;
    std::string mfScenario = "camera_record";
    bool mfHwEncoding = true;
    int mfQualityVsSpeed = -1;
    bool mfLowLatency = false;
    int gpuPriority = 0;

    std::string bitDepth = "auto";
    std::string colorSpace = "auto";
    std::string colorRange = "auto";
    std::string chromaSubsampling = "auto";
    int hdrNominalPeakNits = 1000;

    bool useVFR = false;
    bool useVFR_AudioSync = false;

    ScalingConfig scaling;
};

enum class HelperIsolation : uint8_t {
    kAuto = 0,
    kOn = 1,
    kOff = 2,
};

enum class LimiterMode : uint32_t {
    kBasic = 0,
    kNative = 2,
    kAuto = 3,
};

LimiterMode ParseLimiterMode(const std::string& val, const char* key = "limiter_mode");

struct FpsLimiterConfig {
    bool captureSyncEnabled = false;
    int captureSyncMultiplier = 1;
    LimiterMode captureSyncLimiterMode = LimiterMode::kAuto;

    bool generalEnabled = false;
    int generalFps = 120;
    LimiterMode generalLimiterMode = LimiterMode::kAuto;
};

struct GraphicsConfig {
    std::string vsyncMode;
    std::string anisotropicFiltering;
    std::string samplerOverrideMode =
        "safe";
    std::string mipMapping;
    std::string mipBias;
    std::string mipBiasMode = "strict";
    std::string mipBiasMin = "default";
    std::string mipBiasMax = "default";
    bool forceMipBiasClamp = false;
    bool legacyD3DNativeOverlay = true;
    bool nvLodSpreadFix = false;
    std::string msaaSamples;
    std::string sharpenMode = "off";
    std::string sharpenColorSpace = "auto";
    float sharpenStrength = 0.5f;
    float sharpenIntensity = 1.0f;
    std::string postProcessDisplayGamma = "default";
    std::string postProcessGammaSource = "2.2";
    float cpuPrerenderLimit = -1.0f;
    int backbufferCount = -1;
    int frameLatency = 0;
    bool sgssaa = false;
    bool disableAutoMipBias = false;
    std::string dlssAutoExposure;
    std::string dlssExposureNormalization;
    bool forceRayReconstruction = false;
    uint8_t rayReconstructionOptimalSettings = 0;
    bool disablePostProcessingEffects = false;
    float tonemapperSharpen = -1.0f;
    float internalFpsLimit = -1.0f;
    int internalAnisotropicFiltering = 0;
    float internalTextureMipBias = 1000.0f;
    float displayGamma = -1.0f;
    int depthOfField = -1;
    int dlssSuperResolution = -1;
    float dlssScreenPercentage = 0.0f;
    int hdrOutput = -1;
    int hdrPeakLuminance = 0;
    float hdrPaperWhite = 0.0f;
    float hdrUiLuminance = 0.0f;
    float hdrMinLuminance = 0.0f;
    int hdrColorGamut = -1;
    uint64_t ue5CustomCVarOverrideMask = 0;
    std::array<uint32_t, UE5_CVAR_OVERRIDE_CAPACITY> ue5CustomCVarOverrideValues{};

    std::string dlssPresetDLAA;
    std::string dlssPresetQuality;
    std::string dlssPresetBalanced;
    std::string dlssPresetPerformance;
    std::string dlssPresetUltraPerformance;
    std::string dlssPresetUltraQuality;

    std::string dlssSRPreset;
    std::string dlssRRPreset;

    std::string dlssRRPresetDLAA;
    std::string dlssRRPresetQuality;
    std::string dlssRRPresetBalanced;
    std::string dlssRRPresetPerformance;

    std::string dlssRRPresetUltraPerformance;
    std::string dlssRRPresetUltraQuality;

    std::string dlssSharpening;
    std::string dlssFgFactor;
    std::string dlssFgPreset;

    std::string dlssFgMode;
    std::string dlssFgFixedCount;
    std::string dlssFgDynamicMax;
    std::string dlssFgTargetFps;

    struct {
        uint32_t presetDLAA = 0;
        uint32_t presetQuality = 0;
        uint32_t presetBalanced = 0;
        uint32_t presetPerformance = 0;
        uint32_t presetUltraPerformance = 0;
        uint32_t presetUltraQuality = 0;

        uint32_t srPreset = 0;
        uint32_t rrPreset = 0;

        uint32_t rrPresetDLAA = 0;
        uint32_t rrPresetQuality = 0;
        uint32_t rrPresetBalanced = 0;
        uint32_t rrPresetPerformance = 0;
        uint32_t rrPresetUltraPerformance = 0;
        uint32_t rrPresetUltraQuality = 0;

        float dlssSharpening = -2.0f;
        int dlssFGFactor = 0;
        uint32_t fgPreset = 0;

        uint8_t fgMode = 0;
        uint8_t fgFixedCount = 0;
        uint8_t fgDynamicMax = 0;
        uint16_t fgTargetFps = 0;

    } parsed;

    std::string dlssSrDllPath;
    std::string dlssRrDllPath;
    std::string dlssFgDllPath;
    std::string streamlineDllPath;
    bool streamlineDllPathConfigured = false;
    bool streamlineUpgrade = false;

    std::string ngxOta;
    std::string ngxLog;

    std::string dlssDebugOverlay;
};

struct ThirdPartyConfig {
    std::string reshadeDllPath;
    std::string optiscalerDllPath;
    std::string specialkDllPath;
    std::vector<std::string> customDllPaths;
};

struct PseudoOverlayApplicationConfig {
    std::string section;
    std::string processName;
    PseudoOverlayConfig settings;
    bool warningTarget = false;
    bool captureUsesInjection = false;
};

struct HardwareSensorsConfig {
    std::string enabled = "auto";
    uint32_t pollIntervalMs = 1000;
    std::string backend = "auto";

    std::string cpuTemperature = "auto";
    std::string gpuTemperature = "auto";
    std::string cpuPackagePower = "auto";
    std::string gpuPackagePower = "auto";
    std::string gpuFan = "auto";
    std::string cpuCoreClock = "auto";
    std::string gpuCoreClock = "auto";
    std::string gpuMemoryClock = "auto";
    std::string gpuVoltage = "auto";
};

struct AppConfig {
    bool debugLogging = true;
    LogLevel logLevel = LogLevel::Info;
    std::string captureMethod;
    std::string captureMode = "desktop";
    std::string captureTargetProcess;
    // Desktop-mode window-only recording: when set, Desktop mode records only
    // this process's window (WGC window capture), never the full monitor.
    // Game mode uses captureTargetProcess instead; the two never mix.
    std::string captureWindowTargetProcess;
    // Webcam overlay ([Camera]).
    bool webcamEnabled = false;
    std::string webcamDevice;
    int webcamSizePercent = 25;
    int webcamCorner = 0;  // 0 bottom-right, 1 bottom-left, 2 top-right, 3 top-left
    bool webcamMirror = true;
    // HDR capture contract: auto follows the output, sdr forces the SDR
    // tonemap, hdr forces high precision even when detection fails.
    std::string hdrMode = "auto";
    std::string captureMonitor = "auto";
    bool blackWhenNoFullscreenFocus = false;
    bool autoFullscreenPrefersDxgiDup = true;
    bool wgcSkipSplitDeviceFlush = false;
    bool displayStallTrace = false;
    bool wgcSameDeviceCapture = false;
    bool wgcActiveDelayUniformCadence = true;
    bool wgcSmoothnessBufferEnabled = true;
    uint32_t wgcSmoothnessBufferMaxMs = 300;
    uint32_t wgcSmoothnessBufferVramBudgetMb = 3000;
    bool wgcRetainedYuv = true;
    bool wgcRetainedPackedP010 = true;
    std::string wgcVideoMemoryReservation = "off";
    bool wgcSmoothnessFloorAuto = true;
    uint32_t wgcSmoothnessFloorMs = 0;
    bool wgcAllowLossyBgra8Pool = false;
    std::string logFilePath;

    std::string crashDumpDir;

    HelperIsolation helperIsolation = HelperIsolation::kAuto;

    std::string processPriority;
    std::string gpuSchedulingPriority;
    std::string copyQueuePriority;
    int fenceWaitMode = 1;
    bool useGameQueue = false;
    std::string startupCreatorHosts = "auto";
    std::vector<WhitelistEntry> manualWhitelist;
    std::vector<WhitelistEntry> gameWhitelist;
    std::vector<WhitelistEntry> overlayWhitelist;
    std::vector<WhitelistEntry> wgcWindowTitles;
    std::vector<WhitelistEntry> profileWgcTargets;
    std::vector<WhitelistEntry> profileDxgiDupTargets;
    bool hasProcessPathSelectors = false;
    std::vector<ApplicationProfile> applicationProfiles;
    std::string activeProfile;

    GraphicsConfig graphics{};

    OverlayConfig overlay{};

    HardwareSensorsConfig hardwareSensors{};

    PseudoOverlayConfig pseudoOverlay{};

    struct HotkeyConfig {
        int vkey = 0;
        bool ctrl = false;
        bool shift = false;
        bool alt = false;
        bool win = false;

        UINT GetModifiers() const {
            UINT mods = MOD_NOREPEAT;
            if (ctrl)
                mods |= MOD_CONTROL;
            if (shift)
                mods |= MOD_SHIFT;
            if (alt)
                mods |= MOD_ALT;
            if (win)
                mods |= MOD_WIN;
            return mods;
        }
    };

    HotkeyConfig hotkeyStartStop;
    HotkeyConfig hotkeyToggleOverlay;
    HotkeyConfig hotkeyScreenshot;
    HotkeyConfig hotkeyAudioOnly;
    HotkeyConfig hotkeySideOverlay;
    HotkeyConfig hotkeySaveReplay;
    HotkeyConfig hotkeyPauseResume;
    HotkeyConfig hotkeyRegionScreenshot;

    struct ReplayConfig {
        bool enabled = true;
        int durationSeconds = 30;
        int maxMemoryMb = 512;
        // Keep the replay ring filled while not recording (hidden session).
        bool standby = false;
    } replay;

    std::string screenshotDir;
    std::string screenshotColorSpace = "both";

    FpsLimiterConfig fpsLimiter;

    VideoConfig video;

    std::vector<AudioConfig> audioSources;

    float audioCaptureLatencyMs = 0.0f;

    float micCaptureLatencyMs = 0.0f;

    bool audioLatencyAutodetect = true;

    bool screenGrabQueueCompensation = true;

    float avSyncResolvedRenderLatencyMs = 0.0f;
    std::string avSyncConfidence = "low";
    std::string avSyncReason = "unresolved";
    bool avSyncUsedAudioProbe = false;
};

inline bool IsOverlayObserverOnly(const OverlayConfig& cfg) {
    return cfg.observerOnly;
}

inline bool IsOverlayObserverPolicyOnly(const OverlayConfig& cfg) {
    return cfg.observerOnly && cfg.observerPolicyOnly;
}

inline bool IsOverlayObserverStartupPresentOnly(const OverlayConfig& cfg) {
    return cfg.observerOnly && cfg.observerPolicyOnly && cfg.observerStartupPresentOnly;
}

inline bool IsOverlayDx12FocusAnalysis(const OverlayConfig& cfg) {
    return cfg.dx12FocusAnalysis;
}

inline bool IsDebugLoggingEnabled(LogLevel level) {
    return static_cast<int>(level) >= static_cast<int>(LogLevel::Debug);
}

inline bool IsTraceLoggingEnabled(LogLevel level) {
    return static_cast<int>(level) >= static_cast<int>(LogLevel::Trace);
}

inline bool IsAnyLoggingEnabled(LogLevel level) {
    return static_cast<int>(level) > static_cast<int>(LogLevel::Off);
}

inline const char* LogLevelToConfigString(LogLevel level) {
    switch (level) {
        case LogLevel::Off:
            return "off";
        case LogLevel::Error:
            return "error";
        case LogLevel::Warn:
            return "warn";
        case LogLevel::Info:
            return "info";
        case LogLevel::Debug:
            return "debug";
        case LogLevel::Trace:
            return "trace";
        default:
            return "debug";
    }
}

inline std::string NormalizeConfigToken(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

inline LogLevel ParseLogLevelString(const std::string& rawValue, LogLevel defaultLevel = LogLevel::Trace) {
    const std::string value = NormalizeConfigToken(rawValue);
    if (value.empty()) {
        return defaultLevel;
    }
    if (value == "off" || value == "none") {
        return LogLevel::Off;
    }
    if (value == "error") {
        return LogLevel::Error;
    }
    if (value == "warn" || value == "warning") {
        return LogLevel::Warn;
    }
    if (value == "info") {
        return LogLevel::Info;
    }
    if (value == "debug" || value == "on" || value == "true") {
        return LogLevel::Debug;
    }
    if (value == "trace" || value == "verbose") {
        return LogLevel::Trace;
    }
    if (value == "false") {
        return LogLevel::Off;
    }
    return defaultLevel;
}

void LoadConfig(const std::string& path, AppConfig& config, const std::string& overrideProcessName = "",
                ConfigDiagnostics* diagnostics = nullptr, const std::string& overrideProcessPath = "");

DWORD CreateDefaultConfig(const std::string& path);
DWORD CreateDefaultConfig(const std::string& path, bool openToUsers);
DWORD CreateDefaultConfigInFolder(const std::wstring& folder);

bool LoadDefaultConfigTemplate(AppConfig& config, const std::string& overrideProcessName = "",
                               ConfigDiagnostics* diagnostics = nullptr,
                               const std::string& overrideProcessPath = "");

void LoadConfigFromDocument(const ce::config_text::IniDocument& document, AppConfig& config,
                            const std::string& overrideProcessName = "", ConfigDiagnostics* diagnostics = nullptr,
                            const std::string& overrideProcessPath = "");

class ScopedQuietConfigLog {
public:
    ScopedQuietConfigLog();
    ~ScopedQuietConfigLog();
    ScopedQuietConfigLog(const ScopedQuietConfigLog&) = delete;
    ScopedQuietConfigLog& operator=(const ScopedQuietConfigLog&) = delete;
};

std::string NormalizeCaptureMethod(const std::string& val, const char* section = "Capture");
bool IsInjectCaptureMethod(const std::string& val);
bool IsWgcCaptureMethod(const std::string& val);
bool IsDxgiDupCaptureMethod(const std::string& val);
bool IsScreenGrabCaptureMethod(const std::string& val);
bool IsAutoCaptureMethod(const std::string& val);
bool IsVideoCaptureDisabledMethod(const std::string& val);

uint32_t ParseDlssPreset(const std::string& val);
uint32_t ParseDlssRRPreset(const std::string& val);
uint32_t ParseDlssFGPreset(const std::string& val);
float ParseDlssSharpening(const std::string& val);
uint8_t ParseNgxOtaMode(const std::string& val);
uint8_t ParseNgxLogLevel(const std::string& val);
int ParseDlssFGFactor(const std::string& val);
uint8_t ParseDlssFGMode(const std::string& val);
uint8_t ParseDlssFGCount(const std::string& val);
uint16_t ParseDlssFGTargetFps(const std::string& val);
std::vector<std::string> ParseThirdPartyCustomDllPaths(const std::string& val);
AppConfig::HotkeyConfig ParseHotkey(const std::string& val, const char* configKey = "hotkey",
                                    const char* fallbackName = "none");
