#pragma once

#include <intrin.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>

#include "common/platform/build_identity.h"
#include "common/ipc/display_timing_shared.h"
#include "dlss_frame_generation_policy.h"
#include "session_namespace.h"

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

#pragma pack(push, 8)

static constexpr uint32_t SHARED_MEMORY_MAGIC = 0xCECAB001;

static constexpr uint32_t SHARED_MEMORY_VERSION = 77;

static constexpr const wchar_t* SHARED_MEM_BASE_NAME = CE_SESSION_NAMESPACE L"SM_77_";
#if !defined(CE_UNIT_TESTS) && !defined(CE_FLOW_TEST)
static constexpr const wchar_t* SHARED_MEM_DISCOVERY = L"Local\\CE_Disc_77";
#else
static constexpr const wchar_t* SHARED_MEM_DISCOVERY = CE_SESSION_NAMESPACE L"Disc_77";
#endif
static constexpr uint32_t IPC_BUFFER_SIZE = 4096;

static constexpr int FRAME_RING_SIZE = 32;
static constexpr int SHARED_TEXTURE_SLOT_COUNT = 16;
static constexpr int ENCODER_TEXTURE_SLOT_COUNT = SHARED_TEXTURE_SLOT_COUNT;
static constexpr std::size_t UE5_CVAR_OVERRIDE_CAPACITY = 64;

inline bool HasBackbufferCountOverride(int32_t backbufferCount) {
    return backbufferCount >= 2 && backbufferCount <= 6;
}

struct DiscoveryInfo {
    std::atomic<uint32_t> injectPid{0};
    std::atomic<uint32_t> magic{0};
    std::atomic<uint32_t> buildNumber{GetCurrentBuildNumber()};
    std::atomic<uint32_t> abiSignature{0};

    std::atomic<uint32_t> selectorPolicyGeneration{0};

    char logsPath[MAX_PATH]{};

    std::atomic<uint32_t> profileTargetPid{0};

    uint32_t GetMagic() const {
        return magic.load(std::memory_order_acquire);
    }
    void SetMagic(uint32_t val) {
        magic.store(val, std::memory_order_release);
    }
    uint32_t GetInjectPid() const {
        return injectPid.load(std::memory_order_acquire);
    }
    void SetInjectPid(uint32_t val) {
        injectPid.store(val, std::memory_order_release);
    }
    uint32_t GetBuildNumber() const {
        return buildNumber.load(std::memory_order_acquire);
    }
    void SetBuildNumber(uint32_t val) {
        buildNumber.store(val, std::memory_order_release);
    }
    uint32_t GetAbiSignature() const {
        return abiSignature.load(std::memory_order_acquire);
    }
    void SetAbiSignature(uint32_t val) {
        abiSignature.store(val, std::memory_order_release);
    }
    uint32_t GetProfileTargetPid() const {
        return profileTargetPid.load(std::memory_order_acquire);
    }
    void SetProfileTargetPid(uint32_t val) {
        profileTargetPid.store(val, std::memory_order_release);
    }
    bool ClearProfileTargetPid(uint32_t expectedPid) {
        return profileTargetPid.compare_exchange_strong(expectedPid, 0, std::memory_order_acq_rel,
                                                        std::memory_order_acquire);
    }
};
static const uint32_t DISCOVERY_MAGIC = 0xCE12CAFE;

static_assert(offsetof(DiscoveryInfo, injectPid) == 0, "DiscoveryInfo::injectPid must stay at offset 0");
static_assert(offsetof(DiscoveryInfo, magic) == 4, "DiscoveryInfo::magic must stay at offset 4");
static_assert(offsetof(DiscoveryInfo, buildNumber) == 8, "DiscoveryInfo::buildNumber must stay at offset 8");
static_assert(offsetof(DiscoveryInfo, abiSignature) == 12, "DiscoveryInfo::abiSignature must stay at offset 12");

inline void GenerateSharedMemName(wchar_t* outName, size_t maxLen, uint32_t pid) {
    swprintf(outName, maxLen, L"%ls%08X", SHARED_MEM_BASE_NAME, pid);
}

inline void GenerateShutdownEventName(wchar_t* outName, size_t maxLen, uint32_t controllerPid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"Shutdown_%08X", controllerPid);
}

inline void GenerateStatusOverlaySyncEventName(wchar_t* outName, size_t maxLen, uint32_t controllerPid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"StatusSync_%08X", controllerPid);
}

inline void GenerateStatusOverlayDarkAckEventName(wchar_t* outName, size_t maxLen, uint32_t controllerPid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"StatusDark_%08X", controllerPid);
}

inline void GenerateInjectFrameReadyEventName(wchar_t* outName, size_t maxLen, uint32_t controllerPid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"InjectFrame_%08X", controllerPid);
}

inline void GenerateInjectHostStoppingEventName(wchar_t* outName, size_t maxLen) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"InjectHostStopping_%u", SHARED_MEMORY_VERSION);
}

inline void GenerateInjectReactivateEventName(wchar_t* outName, size_t maxLen, uint32_t targetPid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"InjectReactivate_%u_%08X", SHARED_MEMORY_VERSION, targetPid);
}

inline void GenerateVulkanReactivateEventName(wchar_t* outName, size_t maxLen, uint32_t targetPid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"VulkanReactivate_%u_%08X", SHARED_MEMORY_VERSION, targetPid);
}

inline void GenerateInjectDormantEventName(wchar_t* outName, size_t maxLen, uint32_t targetPid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"InjectDormant_%u_%08X", SHARED_MEMORY_VERSION, targetPid);
}

inline void GenerateVulkanDormantEventName(wchar_t* outName, size_t maxLen, uint32_t targetPid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"VulkanDormant_%u_%08X", SHARED_MEMORY_VERSION, targetPid);
}

inline bool IsValidTextureIndex(int32_t idx) {
    return idx >= 0 && idx < SHARED_TEXTURE_SLOT_COUNT;
}

inline bool IsValidFrameRingIndex(uint32_t idx) {
    return idx < (uint32_t)FRAME_RING_SIZE;
}

inline int64_t QPCTicksToMicroseconds(int64_t qpcTicks, int64_t qpcFreq) {
    return (qpcTicks * 1000000) / qpcFreq;
}

inline int64_t QPCTicksToMilliseconds(int64_t qpcTicks, int64_t qpcFreq) {
    return (qpcTicks * 1000) / qpcFreq;
}

inline double QPCTicksToSeconds(int64_t qpcTicks, int64_t qpcFreq) {
    return static_cast<double>(qpcTicks) / static_cast<double>(qpcFreq);
}

template <typename T>
inline T LoadAcquire(const std::atomic<T>& atomic) {
    return atomic.load(std::memory_order_acquire);
}

template <typename T>
inline void StoreRelease(std::atomic<T>& atomic, T value) {
    atomic.store(value, std::memory_order_release);
}

template <typename T>
inline T LoadRelaxed(const std::atomic<T>& atomic) {
    return atomic.load(std::memory_order_relaxed);
}

template <typename T>
inline void StoreRelaxed(std::atomic<T>& atomic, T value) {
    atomic.store(value, std::memory_order_relaxed);
}

template <typename T>
inline T LoadSeqCst(const std::atomic<T>& atomic) {
    return atomic.load(std::memory_order_seq_cst);
}

template <typename T>
inline void StoreSeqCst(std::atomic<T>& atomic, T value) {
    atomic.store(value, std::memory_order_seq_cst);
}

enum class OverlayPosition : int { TopLeft = 0, TopRight = 1, BottomLeft = 2, BottomRight = 3 };
enum class OverlayLayout : int { Hero = 0, List = 1, Meters = 2, Strip = 3 };

enum class LogLevel : int { Off = 0, Error = 1, Warn = 2, Info = 3, Debug = 4, Trace = 5 };

enum class RecordingFailureCode : uint32_t {
    None = 0,
    ProcessLoopbackTransportIntegrity = 1,
    SharedMemoryProtocolIntegrity = 2,
    RecordingStartFailed = 3,
    LiveStreamOutputFailed = 4,
};

enum class ScreenshotRequestStatus : uint32_t {
    Idle = 0,
    Pending = 1,
    Writing = 2,
    Succeeded = 3,
    Busy = 4,
    Failed = 5,
};

enum class ScreenshotPayloadKind : uint32_t {
    None = 0,
    RawV2 = 1,
};

enum class OverlayNotificationType : uint32_t {
    None = 0,
    ScreenshotSaved = 1,
    ScreenshotFailed = 2,
    RecordingFinalizing = 3,
    RecordingSaved = 4,
    RecordingSavedDegraded = 5,
    RecordingCanceled = 6,
    RecordingFailed = 7,
    StreamingEnded = 8,
    StreamingEndedDegraded = 9,
    StreamingFailed = 10,
    RecordingSavedAudioDegraded = 11,
    RecordingSavedAudioVideoDegraded = 12,
    StreamingEndedAudioDegraded = 13,
    StreamingEndedAudioVideoDegraded = 14,
};

enum class ScreenshotPixelFormat : uint32_t {
    BGRA8 = 1,
    RGBA8 = 2,
    R10G10B10A2 = 3,
    RGBA16F = 4,
};

enum class ScreenshotColorEncoding : uint32_t {
    SRGB = 1,
    BT2020_PQ = 2,
    LinearScRGB = 3,
    BT709_G22 = 4,
    LinearScRGBSdr = 5,
};

#pragma pack(push, 1)
struct ScreenshotRawHeaderV2 {
    static constexpr uint32_t kMagic = 0x32525343;
    static constexpr uint16_t kVersion = 2;

    uint32_t magic = kMagic;
    uint16_t version = kVersion;
    uint16_t headerSize = 64;
    uint32_t pixelFormat = 0;
    uint32_t colorEncoding = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t rowPitch = 0;
    uint32_t reserved32 = 0;
    uint64_t payloadSize = 0;
    uint64_t totalSize = 0;
    uint64_t requestId = 0;
    uint64_t reserved64 = 0;
};
#pragma pack(pop)
static_assert(sizeof(ScreenshotRawHeaderV2) == 64, "ScreenshotRawHeaderV2 ABI must remain exactly 64 bytes");

struct OverlayConfig {
    bool showOverlay = false;
    bool observerOnly = false;
    bool observerPolicyOnly = false;
    bool observerStartupPresentOnly = false;
    bool captureIncludeOverlay = false;
    bool screenshotIncludeOverlay = false;
    bool showFPS = false;
    bool showFrameTime = false;
    FrameTimeSource frameTimeSource = FrameTimeSource::DisplayChange;
    bool showCPU = false;
    bool showGPU = false;
    bool showRAM = false;
    bool showVRAM = false;
    bool showRecording = false;
    bool warnNotRecording = false;
    bool showFG = false;
    bool showSystemLatency = false;

    OverlayPosition position = OverlayPosition::TopLeft;
    OverlayLayout layout = OverlayLayout::Hero;
    int padding = 0;
    float fontSize = 0.0f;
    float roundedCorners = 0.0f;
    int fontWeight = 0;
    char fontName[64] = "";

    uint32_t bgColor = 0;
    float bgAlpha = 0.0f;

    uint32_t fpsColor = 0;
    uint32_t cpuColor = 0;
    uint32_t gpuColor = 0;
    uint32_t ramColor = 0;
    uint32_t vramColor = 0;
    uint32_t frametimeColor = 0;
    uint32_t textColor = 0;

    bool textOutline = false;
    uint32_t textOutlineColor = 0;
    float textOutlineThickness = 0.0f;

    uint32_t loadColorLow = 0;
    uint32_t loadColorMed = 0;
    uint32_t loadColorHigh = 0;

    uint32_t textUpdateInterval = 500;

    float hdrPaperWhite = 0.0f;

    bool dx12FocusAnalysis = false;
};

#include "graphics_config.h"

enum CaptureRuntimeFlags : uint32_t {
    kCaptureRuntimeFlagVulkanOverlayActive = 1u << 0,
    kCaptureRuntimeFlagInjectOverlayActive = 1u << 1,
    kCaptureRuntimeFlagInjectOverlayPending = 1u << 2,
    kCaptureRuntimeFlagInjectVideoCaptureRequested = 1u << 3,
    kCaptureRuntimeFlagRecordingStartPending = 1u << 4,
    kCaptureRuntimeFlagRecordingStartAudioOnly = 1u << 5,
    kCaptureRuntimeFlagStatusOverlayDarkForCapture = 1u << 6,
    kCaptureRuntimeFlagEncoderKmtRequested = 1u << 7,
};

enum class RecordingStartIntent : uint8_t {
    Idle = 0,
    Video = 1,
    AudioOnly = 2,
};

enum class CapturePipelinePhase : uint32_t {
    kIdle = 0,
    kWarmup = 1,
    kLive = 2,
    kDrain = 3,
    kStopping = 4,
    kCancelling = 5,
};

struct ScreenGrabTargetSnapshot {
    uint32_t processId = 0;
    int32_t adapterLuidLow = 0;
    int32_t adapterLuidHigh = 0;
    bool active = false;
};

inline const char* CapturePipelinePhaseToString(CapturePipelinePhase phase) {
    switch (phase) {
        case CapturePipelinePhase::kIdle:
            return "idle";
        case CapturePipelinePhase::kWarmup:
            return "warmup";
        case CapturePipelinePhase::kLive:
            return "live";
        case CapturePipelinePhase::kDrain:
            return "drain";
        case CapturePipelinePhase::kStopping:
            return "stopping";
        case CapturePipelinePhase::kCancelling:
            return "cancelling";
    }
    return "unknown";
}

inline const char* CapturePipelinePhaseToString(uint32_t phase) {
    return CapturePipelinePhaseToString(static_cast<CapturePipelinePhase>(phase));
}

#pragma pack(pop)
