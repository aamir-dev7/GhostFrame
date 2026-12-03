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

#include "shared_memory_layout.h"

#pragma pack(push, 8)

constexpr uint32_t MixSharedMemoryAbiValue(uint32_t hash, uint64_t value) {
    for (unsigned byte = 0; byte < sizeof(value); ++byte) {
        hash ^= static_cast<uint8_t>(value >> (byte * 8));
        hash *= 16777619u;
    }
    return hash;
}

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winvalid-offsetof"
#endif
constexpr uint32_t ComputeSharedMemoryAbiSignature() {
    uint32_t hash = 2166136261u;
    hash = MixSharedMemoryAbiValue(hash, SHARED_MEMORY_VERSION);
    hash = MixSharedMemoryAbiValue(hash, sizeof(SharedMemoryLayout));
    hash = MixSharedMemoryAbiValue(hash, alignof(SharedMemoryLayout));
    hash = MixSharedMemoryAbiValue(hash, sizeof(ShmemBuffer));
    hash = MixSharedMemoryAbiValue(hash, offsetof(ShmemBuffer, geometry));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, overlayConfig));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, graphicsConfig));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, logFilePath));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, runtimeState));
    hash = MixSharedMemoryAbiValue(hash, sizeof(CaptureState));
    hash = MixSharedMemoryAbiValue(hash, offsetof(CaptureState, recordingHealthFlags));
    hash = MixSharedMemoryAbiValue(hash, offsetof(CaptureState, mediaEndedRecording));
    hash = MixSharedMemoryAbiValue(hash, offsetof(CaptureState, screenGrabTargetSequence));
    hash = MixSharedMemoryAbiValue(hash, offsetof(CaptureState, inheritedRendererClaim));
    hash = MixSharedMemoryAbiValue(hash, offsetof(CaptureState, vulkanLayerClaim));
    hash = MixSharedMemoryAbiValue(hash, offsetof(CaptureState, vulkanOverlayClaim));
    hash = MixSharedMemoryAbiValue(hash, offsetof(CaptureState, vulkanPresentPublication));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, systemMetrics));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, displayTiming));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, dlssState));
    hash = MixSharedMemoryAbiValue(hash, sizeof(SharedMemoryLayout::DLSSState));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::DLSSState, fgPublication));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, runtimeOverrideStatus));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, ngxOtaMode));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, ngxLogLevel));
    hash = MixSharedMemoryAbiValue(hash, sizeof(SharedGraphicsConfig));
    hash = MixSharedMemoryAbiValue(hash, sizeof(OverlayConfig));
    hash = MixSharedMemoryAbiValue(hash, offsetof(OverlayConfig, warnNotRecording));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, dlssFGMode));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, dlssFGFixedCount));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, dlssFGDynamicMax));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, dlssFGTargetFps));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, sharpenMode));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, sharpenColorSpace));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, postProcessDisplayGamma));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, postProcessGammaSource));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, sharpenStrength));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, sharpenIntensity));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, mipBiasMin));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedGraphicsConfig, mipBiasMax));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, encoderTextures));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, frameRing));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, logs));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, configVersion));
    hash = MixSharedMemoryAbiValue(hash, sizeof(SharedMemoryLayout::SharedSystemMetrics));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, publicationSequence));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, vramTotal));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, maxCoreLoad));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, cpuTemperatureC));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, gpuTemperatureC));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, cpuPackagePowerW));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, gpuPackagePowerW));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, gpuFanRpm));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::SharedSystemMetrics, cpuMaxCoreClockMhz));
    hash = MixSharedMemoryAbiValue(hash, sizeof(SharedDisplayTiming));
    hash = MixSharedMemoryAbiValue(hash, sizeof(DisplayTimingSample));
    hash = MixSharedMemoryAbiValue(hash, offsetof(DisplayTimingSample, presentStartTimeUs));
    hash = MixSharedMemoryAbiValue(hash, offsetof(DisplayTimingSample, graphTimeUs));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedDisplayTiming, writeSequence));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedDisplayTiming, publicationGeneration));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedDisplayTiming, sourcePid));
    hash = MixSharedMemoryAbiValue(hash, sizeof(DisplayInputRetrievalSample));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedDisplayTiming, inputSamples));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedDisplayTiming, inputWriteSequence));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedDisplayTiming, refreshPeriodUs));
    hash = MixSharedMemoryAbiValue(hash, sizeof(DisplayTimingMilestones));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedDisplayTiming, milestones));
    hash = MixSharedMemoryAbiValue(hash, sizeof(FrameRingBuffer));
    hash = MixSharedMemoryAbiValue(hash, sizeof(FrameSlot));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameSlot, timestamp));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameSlot, displayTimingSequence));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameSlot, captureFlags));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameSlot, displayTimingGeneration));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameSlot, transportGeneration));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameSlot, valid));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameRingBuffer, writeIndex));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameRingBuffer, readIndex));
    hash = MixSharedMemoryAbiValue(hash, offsetof(FrameRingBuffer, ingestIndex));
    hash = MixSharedMemoryAbiValue(hash, sizeof(SharedMemoryLayout::LogBuffer));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::LogBuffer, writeIndex));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout::LogBuffer, readIndex));
    hash = MixSharedMemoryAbiValue(hash, sizeof(DiscoveryInfo));
    hash = MixSharedMemoryAbiValue(hash, offsetof(DiscoveryInfo, selectorPolicyGeneration));
    hash = MixSharedMemoryAbiValue(hash, offsetof(DiscoveryInfo, logsPath));
    hash = MixSharedMemoryAbiValue(hash, offsetof(DiscoveryInfo, profileTargetPid));
    hash = MixSharedMemoryAbiValue(hash, sizeof(SharedMemoryLayout::SharedBenchmarkState));
    hash = MixSharedMemoryAbiValue(hash, offsetof(SharedMemoryLayout, benchmark));
    return hash;
}
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

static constexpr uint32_t SHARED_MEMORY_ABI_SIGNATURE = ComputeSharedMemoryAbiSignature();

inline bool IsFrameRingWindowValid(uint32_t writeIndex, uint32_t readIndex) {
    return static_cast<uint32_t>(writeIndex - readIndex) <= static_cast<uint32_t>(FRAME_RING_SIZE);
}

inline void GenerateShmemName(wchar_t* outName, size_t maxLen, uint32_t pid) {
    swprintf(outName, maxLen, CE_SESSION_NAMESPACE L"SHM_%08X", pid);
}

static_assert(std::is_trivially_copyable_v<OverlayConfig>, "OverlayConfig must be trivially copyable for IPC");
static_assert(std::is_trivially_copyable_v<SharedGraphicsConfig>,
              "SharedGraphicsConfig must be trivially copyable for IPC");

static_assert(alignof(FrameRingBuffer) >= 8, "FrameRingBuffer must be 8-byte aligned for atomic operations");
static_assert(alignof(CaptureState) >= 8, "CaptureState must be 8-byte aligned for atomic operations");

static_assert((FRAME_RING_SIZE & (FRAME_RING_SIZE - 1)) == 0, "FRAME_RING_SIZE must be power of 2");

static_assert(sizeof(FrameSlot) == 56, "FrameSlot should be 56 bytes - update if struct changes");

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winvalid-offsetof"
#endif
static_assert(offsetof(SharedMemoryLayout, magic) == 0, "magic must be at offset 0 for version validation");
static_assert(offsetof(SharedMemoryLayout, version) == 4, "version must be at offset 4");
static_assert(offsetof(SharedMemoryLayout, structSize) == 8, "structSize must be at offset 8");
static_assert(offsetof(SharedMemoryLayout, abiSignature) == 12, "abiSignature must be at offset 12");
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

inline bool ValidateSharedMemory(const SharedMemoryLayout* shm) {
    if (!shm)
        return false;
    if (shm->GetMagic() != SHARED_MEMORY_MAGIC)
        return false;
    if (shm->GetVersion() != SHARED_MEMORY_VERSION)
        return false;
    if (shm->structSize.load(std::memory_order_acquire) != sizeof(SharedMemoryLayout)) {
        return false;
    }
    if (shm->abiSignature.load(std::memory_order_acquire) != SHARED_MEMORY_ABI_SIGNATURE) {
        return false;
    }
    return true;
}

inline bool ValidateDiscoveryInfo(const DiscoveryInfo* discovery) {
    return discovery && discovery->GetMagic() == DISCOVERY_MAGIC &&
           discovery->GetAbiSignature() == SHARED_MEMORY_ABI_SIGNATURE;
}

#pragma pack(pop)
