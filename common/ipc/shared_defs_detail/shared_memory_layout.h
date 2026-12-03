#pragma once

#include <intrin.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>

#include "common/platform/build_identity.h"

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

#include "frame_ring.h"

namespace ce::dlss_fg_publication {

struct Snapshot {
    uint32_t publisherPid = 0;
    bool belongsToProcessTree = false;
    bool active = false;
    int32_t multiplier = 0;
};

inline constexpr uint32_t MakePayload(bool active, int32_t multiplier) {
    return active ? 1u | ((static_cast<uint32_t>(multiplier) & 0xFFu) << 8) : 0u;
}

inline constexpr bool Active(uint32_t payload) {
    return (payload & 1u) != 0;
}

inline constexpr int32_t Multiplier(uint32_t payload) {
    return Active(payload) ? static_cast<int32_t>((payload >> 8) & 0xFFu) : 0;
}

}

#pragma pack(push, 8)

struct SharedMemoryLayout {
    std::atomic<uint32_t> magic{0};
    std::atomic<uint32_t> version{SHARED_MEMORY_VERSION};
    std::atomic<uint32_t> structSize{0};
    std::atomic<uint32_t> abiSignature{0};

    uint32_t GetMagic() const {
        return magic.load(std::memory_order_acquire);
    }
    void SetMagic(uint32_t val) {
        magic.store(val, std::memory_order_release);
    }
    uint32_t GetVersion() const {
        return version.load(std::memory_order_acquire);
    }
    void SetVersion(uint32_t val) {
        version.store(val, std::memory_order_release);
    }

    OverlayConfig overlayConfig;
    std::atomic<uint32_t> overlayConfigSeq{0};
    SharedGraphicsConfig graphicsConfig;

private:
    std::atomic<uint32_t> hostPID_{0};
    std::atomic<uint32_t> requestExit_{0};
    std::atomic<uint32_t> debugLogging_{0};
    std::atomic<uint32_t> logLevel_{0};
    std::atomic<int32_t> gpuPriority_{0};
    std::atomic<int32_t> copyQueuePriority_{0};
    std::atomic<int32_t> fenceWaitMode_{0};
    std::atomic<uint32_t> useGameQueue_{0};

public:
    char logFilePath[260];

    void BeginWriteOverlayConfig() {
        uint32_t seq = overlayConfigSeq.load(std::memory_order_relaxed);
        uint32_t desired;
        do {
            desired = seq + 1;
            if ((desired & 1u) == 0u) {
                desired++;
            }
        } while (!overlayConfigSeq.compare_exchange_weak(seq, desired, std::memory_order_acq_rel,
                                                         std::memory_order_relaxed));
    }
    void EndWriteOverlayConfig() {
        overlayConfigSeq.fetch_add(1, std::memory_order_release);
    }
    OverlayConfig ReadOverlayConfig() const {
        OverlayConfig result{};
        uint32_t seq1 = 0;
        uint32_t seq2 = 0;
        int spinCount = 0;
        do {
            seq1 = overlayConfigSeq.load(std::memory_order_acquire);
            if (seq1 & 1u) {
                _mm_pause();
                if (++spinCount > 10000)
                    return result;
                continue;
            }
            spinCount = 0;
            memcpy(&result, &overlayConfig, sizeof(OverlayConfig));
            seq2 = overlayConfigSeq.load(std::memory_order_acquire);
            if (seq1 != seq2) {
                _mm_pause();
            }
        } while (seq1 != seq2 || (seq2 & 1u));
        return result;
    }

    uint32_t GetHostPID() const {
        return hostPID_.load(std::memory_order_acquire);
    }
    void SetHostPID(uint32_t val) {
        hostPID_.store(val, std::memory_order_release);
    }

    bool GetRequestExit() const {
        return requestExit_.load(std::memory_order_acquire) != 0;
    }
    void SetRequestExit(bool val) {
        requestExit_.store(val ? 1u : 0u, std::memory_order_release);
    }

    bool GetDebugLogging() const {
        return debugLogging_.load(std::memory_order_acquire) != 0;
    }
    void SetDebugLogging(bool val) {
        debugLogging_.store(val ? 1u : 0u, std::memory_order_release);
    }

    LogLevel GetLogLevel() const {
        return static_cast<LogLevel>(logLevel_.load(std::memory_order_acquire));
    }
    void SetLogLevel(LogLevel val) {
        logLevel_.store(static_cast<uint32_t>(val), std::memory_order_release);
    }

    int32_t GetGpuPriority() const {
        return gpuPriority_.load(std::memory_order_acquire);
    }
    void SetGpuPriority(int32_t val) {
        gpuPriority_.store(val, std::memory_order_release);
    }

    int32_t GetCopyQueuePriority() const {
        return copyQueuePriority_.load(std::memory_order_acquire);
    }
    void SetCopyQueuePriority(int32_t val) {
        copyQueuePriority_.store(val, std::memory_order_release);
    }

    int32_t GetFenceWaitMode() const {
        return fenceWaitMode_.load(std::memory_order_acquire);
    }
    void SetFenceWaitMode(int32_t val) {
        fenceWaitMode_.store(val, std::memory_order_release);
    }

    bool GetUseGameQueue() const {
        return useGameQueue_.load(std::memory_order_acquire) != 0;
    }
    void SetUseGameQueue(bool val) {
        useGameQueue_.store(val ? 1u : 0u, std::memory_order_release);
    }

    struct FPSLimiterSettings {
    private:
        std::atomic<uint32_t> captureSyncEnabled_{0};
        std::atomic<int32_t> captureSyncMultiplier_{0};
        std::atomic<uint32_t> generalEnabled_{0};
        std::atomic<int32_t> generalFps_{0};
        std::atomic<int32_t> captureFps_{0};
        std::atomic<uint32_t> useVFR_{0};
        std::atomic<uint32_t> captureSyncLimiterMode_{3};
        std::atomic<uint32_t> generalLimiterMode_{3};

    public:
        bool GetCaptureSyncEnabled() const {
            return captureSyncEnabled_.load(std::memory_order_acquire) != 0;
        }
        void SetCaptureSyncEnabled(bool val) {
            captureSyncEnabled_.store(val ? 1u : 0u, std::memory_order_release);
        }

        int32_t GetCaptureSyncMultiplier() const {
            return captureSyncMultiplier_.load(std::memory_order_acquire);
        }
        void SetCaptureSyncMultiplier(int32_t val) {
            captureSyncMultiplier_.store(val, std::memory_order_release);
        }

        bool GetGeneralEnabled() const {
            return generalEnabled_.load(std::memory_order_acquire) != 0;
        }
        void SetGeneralEnabled(bool val) {
            generalEnabled_.store(val ? 1u : 0u, std::memory_order_release);
        }

        int32_t GetGeneralFps() const {
            return generalFps_.load(std::memory_order_acquire);
        }
        void SetGeneralFps(int32_t val) {
            generalFps_.store(val, std::memory_order_release);
        }

        int32_t GetCaptureFps() const {
            return captureFps_.load(std::memory_order_acquire);
        }
        void SetCaptureFps(int32_t val) {
            captureFps_.store(val, std::memory_order_release);
        }

        bool GetUseVFR() const {
            return useVFR_.load(std::memory_order_acquire) != 0;
        }
        void SetUseVFR(bool val) {
            useVFR_.store(val ? 1u : 0u, std::memory_order_release);
        }

        uint32_t GetCaptureSyncLimiterMode() const {
            return captureSyncLimiterMode_.load(std::memory_order_acquire);
        }
        void SetCaptureSyncLimiterMode(uint32_t val) {
            captureSyncLimiterMode_.store(val, std::memory_order_release);
        }

        uint32_t GetGeneralLimiterMode() const {
            return generalLimiterMode_.load(std::memory_order_acquire);
        }
        void SetGeneralLimiterMode(uint32_t val) {
            generalLimiterMode_.store(val, std::memory_order_release);
        }
    } fpsLimiter;

private:
    std::atomic<uint64_t> sharedHandles_[SHARED_TEXTURE_SLOT_COUNT]{};
    std::atomic<uint64_t> fenceShareHandle_{0};
    std::atomic<uint64_t> transportGeneration_{0};
    std::atomic<uint64_t> fenceValue_{0};
    std::atomic<int32_t> currentReadIndex_{0};
    std::atomic<int64_t> timestamp_{0};
    std::atomic<uint32_t> width_{0};
    std::atomic<uint32_t> height_{0};
    std::atomic<uint32_t> format_{0};
    std::atomic<uint32_t> isHDR_{0};
    std::atomic<int32_t> luidLowPart_{0};
    std::atomic<int32_t> luidHighPart_{0};
    std::atomic<uint32_t> luidSourcePid_{0};
    std::atomic<uint32_t> sourcePid_{0};

public:
    uint64_t GetSharedHandle(int index) const {
        if (index < 0 || index >= SHARED_TEXTURE_SLOT_COUNT)
            return 0;
        return sharedHandles_[index].load(std::memory_order_acquire);
    }
    void SetSharedHandle(int index, uint64_t val) {
        if (index < 0 || index >= SHARED_TEXTURE_SLOT_COUNT)
            return;
        sharedHandles_[index].store(val, std::memory_order_release);
    }

    uint64_t GetFenceShareHandle() const {
        return fenceShareHandle_.load(std::memory_order_acquire);
    }
    void SetFenceShareHandle(uint64_t val) {
        fenceShareHandle_.store(val, std::memory_order_release);
    }

    uint64_t GetTransportGeneration() const {
        return transportGeneration_.load(std::memory_order_acquire);
    }
    uint64_t BeginTransportGeneration() {
        return transportGeneration_.fetch_add(1, std::memory_order_acq_rel) + 1;
    }

    uint64_t GetFenceValue() const {
        return fenceValue_.load(std::memory_order_acquire);
    }
    void SetFenceValue(uint64_t val) {
        fenceValue_.store(val, std::memory_order_release);
    }

    int32_t GetCurrentReadIndex() const {
        return currentReadIndex_.load(std::memory_order_acquire);
    }
    void SetCurrentReadIndex(int32_t val) {
        currentReadIndex_.store(val, std::memory_order_release);
    }

    int64_t GetTimestamp() const {
        return timestamp_.load(std::memory_order_acquire);
    }
    void SetTimestamp(int64_t val) {
        timestamp_.store(val, std::memory_order_release);
    }

    uint32_t GetWidth() const {
        return width_.load(std::memory_order_acquire);
    }
    void SetWidth(uint32_t val) {
        width_.store(val, std::memory_order_release);
    }

    uint32_t GetHeight() const {
        return height_.load(std::memory_order_acquire);
    }
    void SetHeight(uint32_t val) {
        height_.store(val, std::memory_order_release);
    }

    uint32_t GetFormat() const {
        return format_.load(std::memory_order_acquire);
    }
    void SetFormat(uint32_t val) {
        format_.store(val, std::memory_order_release);
    }

    bool GetIsHDR() const {
        return isHDR_.load(std::memory_order_acquire) != 0;
    }
    void SetIsHDR(bool val) {
        isHDR_.store(val ? 1u : 0u, std::memory_order_release);
    }

    int32_t GetLuidLowPart() const {
        return luidLowPart_.load(std::memory_order_acquire);
    }
    void SetLuidLowPart(int32_t val) {
        luidLowPart_.store(val, std::memory_order_release);
    }

    int32_t GetLuidHighPart() const {
        return luidHighPart_.load(std::memory_order_acquire);
    }
    void SetLuidHighPart(int32_t val) {
        luidHighPart_.store(val, std::memory_order_release);
    }

    uint32_t GetLuidSourcePid() const {
        return luidSourcePid_.load(std::memory_order_acquire);
    }
    void SetLuidSourcePid(uint32_t val) {
        luidSourcePid_.store(val, std::memory_order_release);
    }

    uint32_t GetSourcePid() const {
        return sourcePid_.load(std::memory_order_acquire);
    }
    void SetSourcePid(uint32_t val) {
        sourcePid_.store(val, std::memory_order_release);
    }

    CaptureState runtimeState;

    struct SharedSystemMetrics {
        std::atomic<uint32_t> publicationSequence{0};
        std::atomic<float> cpuUsage{0.0f};
        std::atomic<float> ramUsage{0.0f};
        std::atomic<float> gpuUsage{0.0f};
        std::atomic<float> vramUsage{0.0f};
        std::atomic<uint64_t> vramTotal{0};
        std::atomic<uint32_t> maxCoreLoad{0};
        std::atomic<float> cpuTemperatureC{0.0f};
        std::atomic<float> gpuTemperatureC{0.0f};
        std::atomic<float> cpuPackagePowerW{0.0f};
        std::atomic<float> gpuPackagePowerW{0.0f};
        std::atomic<float> gpuFanRpm{0.0f};
        std::atomic<float> cpuCoreClockMhz{0.0f};
        std::atomic<float> gpuCoreClockMhz{0.0f};
        std::atomic<float> gpuMemoryClockMhz{0.0f};
        std::atomic<float> gpuCoreVoltageV{0.0f};
        std::atomic<uint32_t> validityMask{0};
        std::atomic<uint32_t> sourcePid{0};
        std::atomic<int32_t> adapterLuidLow{0};
        std::atomic<int32_t> adapterLuidHigh{0};
        std::atomic<uint32_t> adapterSource{0};
        std::atomic<float> cpuMaxCoreClockMhz{0.0f};
    } systemMetrics;

    SharedDisplayTiming displayTiming;

    struct DLSSState {
        std::atomic<bool> srActive{false};
        std::atomic<bool> rrActive{false};
        std::atomic<char> srPreset{'?'};
        std::atomic<char> rrPreset{'?'};
        std::atomic<float> renderScale{0.0f};
        std::atomic<int32_t> versionMajor{0};
        std::atomic<int32_t> versionMinor{0};
        std::atomic<int32_t> versionPatch{0};
        std::atomic<int32_t> qualityMode{-1};
        std::atomic<uint64_t> fgPublication{0};

        void PublishFGState(uint32_t publisherPid, bool active, int32_t multiplier) {
            fgPublication.store(
                ce::owned_publication::Make(
                    publisherPid, ce::dlss_fg_publication::MakePayload(active, multiplier)),
                std::memory_order_release);
        }

        ce::dlss_fg_publication::Snapshot ReadFGStateForProcess(
            uint32_t processPid, uint64_t vulkanClaim) const {
            const uint64_t publication = fgPublication.load(std::memory_order_acquire);
            ce::dlss_fg_publication::Snapshot snapshot;
            snapshot.publisherPid = ce::owned_publication::OwnerPid(publication);
            const bool directPublisher = processPid != 0 && snapshot.publisherPid == processPid;
            const bool claimedTreePublisher =
                ce::vulkan_layer_claim::BelongsToProcess(vulkanClaim, processPid) &&
                (snapshot.publisherPid == ce::vulkan_layer_claim::RendererPid(vulkanClaim) ||
                 snapshot.publisherPid == ce::vulkan_layer_claim::ClientPid(vulkanClaim));
            snapshot.belongsToProcessTree = directPublisher || claimedTreePublisher;
            if (snapshot.belongsToProcessTree) {
                const uint32_t payload = ce::owned_publication::Payload(publication);
                snapshot.active = ce::dlss_fg_publication::Active(payload);
                snapshot.multiplier = ce::dlss_fg_publication::Multiplier(payload);
            }
            return snapshot;
        }
    } dlssState;

    struct RuntimeOverrideStatus {
        std::atomic<uint64_t> refusal{0};

        void PublishRefusal(uint32_t publisherPid, uint32_t reason) {
            uint64_t expected = 0;
            refusal.compare_exchange_strong(expected, ce::owned_publication::Make(publisherPid, reason),
                                            std::memory_order_release, std::memory_order_relaxed);
        }

        void Clear() {
            refusal.store(0, std::memory_order_release);
        }

        uint32_t ReadReasonForProcess(uint32_t processPid) const {
            const uint64_t published = refusal.load(std::memory_order_acquire);
            if (published == 0 || processPid == 0 || ce::owned_publication::OwnerPid(published) != processPid) {
                return kRuntimeOverrideRefusalNone;
            }
            return ce::owned_publication::Payload(published);
        }
    } runtimeOverrideStatus;

    std::atomic<bool> throttleCapture{false};
    std::atomic<uint32_t> encoderQueueDepth{0};

    struct EncoderTextures {
    private:
        std::atomic<uint64_t>
            textureHandles_[ENCODER_TEXTURE_SLOT_COUNT]{};
        std::atomic<uint64_t>
            kmtTextureHandles_[ENCODER_TEXTURE_SLOT_COUNT]{};
        std::atomic<uint64_t> fenceHandle_{0};
        std::atomic<uint64_t> kmtAdapterKey_{0};
        std::atomic<uint32_t> width_{0};
        std::atomic<uint32_t> height_{0};
        std::atomic<uint32_t> format_{0};

    public:
        uint64_t GetTextureHandle(int index) const {
            if (index < 0 || index >= ENCODER_TEXTURE_SLOT_COUNT)
                return 0;
            return textureHandles_[index].load(std::memory_order_acquire);
        }
        void SetTextureHandle(int index, uint64_t val) {
            if (index < 0 || index >= ENCODER_TEXTURE_SLOT_COUNT)
                return;
            textureHandles_[index].store(val, std::memory_order_release);
        }

        uint64_t GetKmtTextureHandle(int index) const {
            if (index < 0 || index >= ENCODER_TEXTURE_SLOT_COUNT)
                return 0;
            return kmtTextureHandles_[index].load(std::memory_order_acquire);
        }
        void SetKmtTextureHandle(int index, uint64_t val) {
            if (index < 0 || index >= ENCODER_TEXTURE_SLOT_COUNT)
                return;
            kmtTextureHandles_[index].store(val, std::memory_order_release);
        }

        uint64_t GetFenceHandle() const {
            return fenceHandle_.load(std::memory_order_acquire);
        }
        void SetFenceHandle(uint64_t val) {
            fenceHandle_.store(val, std::memory_order_release);
        }

        uint64_t GetKmtAdapterKey() const {
            return kmtAdapterKey_.load(std::memory_order_acquire);
        }
        void SetKmtAdapterKey(uint64_t key) {
            kmtAdapterKey_.store(key, std::memory_order_release);
        }

        uint32_t GetWidth() const {
            return width_.load(std::memory_order_acquire);
        }
        void SetWidth(uint32_t val) {
            width_.store(val, std::memory_order_release);
        }

        uint32_t GetHeight() const {
            return height_.load(std::memory_order_acquire);
        }
        void SetHeight(uint32_t val) {
            height_.store(val, std::memory_order_release);
        }

        uint32_t GetFormat() const {
            return format_.load(std::memory_order_acquire);
        }
        void SetFormat(uint32_t val) {
            format_.store(val, std::memory_order_release);
        }

        std::atomic<bool> ready{false};
        std::atomic<bool> kmtReady{false};
    } encoderTextures;

    std::atomic<bool> useEncoderTextures{false};

    FrameRingBuffer frameRing;

    struct LogBuffer {
        static constexpr uint32_t SLOT_COUNT = 128;
        static constexpr uint32_t SLOT_SIZE = 512;

        char buffer[SLOT_COUNT][SLOT_SIZE]{};
        std::atomic<uint8_t> committed[SLOT_COUNT]{};
        alignas(64) std::atomic<uint32_t> writeIndex{0};
        alignas(64) std::atomic<uint32_t> readIndex{0};
        std::atomic<uint32_t> overflowCount{0};
    } logs;

private:
    std::atomic<uint32_t> shmemMappingCreated_{0};
    std::atomic<uint32_t> shmemMappingSize_{0};

public:
    bool GetShmemMappingCreated() const {
        return shmemMappingCreated_.load(std::memory_order_acquire) != 0;
    }
    void SetShmemMappingCreated(bool val) {
        shmemMappingCreated_.store(val ? 1u : 0u, std::memory_order_release);
    }

    uint32_t GetShmemMappingSize() const {
        return shmemMappingSize_.load(std::memory_order_acquire);
    }
    void SetShmemMappingSize(uint32_t val) {
        shmemMappingSize_.store(val, std::memory_order_release);
    }

    struct SharedBenchmarkState {
        std::atomic<uint64_t> toggleSeq{0};
        std::atomic<uint32_t> startDelaySeconds{0};
        std::atomic<uint32_t> durationSeconds{0};
        char outputDir[MAX_PATH]{};
        char profileName[64]{};
    } benchmark;

    std::atomic<uint32_t> configVersion{0};
};

#pragma pack(pop)
