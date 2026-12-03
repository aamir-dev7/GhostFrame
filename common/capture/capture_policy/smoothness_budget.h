#pragma once

#include <stddef.h>
#include <stdint.h>
#include <algorithm>

#include "live_debt.h"

namespace ce::capture_policy {

inline uint32_t GetWgcSmoothnessBudgetFps(uint32_t outputFps,
                                          uint32_t sourceRatePermille = kWgcSmoothnessBufferSourceRatePermille) {
    if (outputFps == 0) {
        return 0;
    }
    if (sourceRatePermille <= 1000u) {
        return outputFps;
    }
    const uint64_t scaled =
        (static_cast<uint64_t>(outputFps) * static_cast<uint64_t>(sourceRatePermille) + 999ull) / 1000ull;
    return scaled > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(scaled);
}

inline uint32_t GetWgcSmoothnessDesiredFrames(uint32_t outputFps, uint32_t maxSmoothnessMs) {
    if (outputFps == 0 || maxSmoothnessMs == 0) {
        return 0;
    }
    const uint32_t budgetFps = GetWgcSmoothnessBudgetFps(outputFps);
    return GetWgcFrameCountForDurationMs(budgetFps, maxSmoothnessMs);
}

inline bool ShouldUseWgcSmoothnessBuffer(bool enabled, bool useVfr, bool avContentDelayActive,
                                         int64_t targetIntervalTicks) {
    return enabled && !useVfr && avContentDelayActive && targetIntervalTicks > 0;
}

struct WgcSmoothnessFloorJitter {
    uint32_t deliveryGapAvgUs = 0;
    uint32_t deliveryGapMaxUs = 0;
    uint32_t sourceJitterAvgUs = 0;
    uint32_t sourceJitterMaxUs = 0;
};

inline bool WgcSmoothnessDelayDesired(bool avContentDelayActive, bool smoothnessFloorConfigured) {
    return avContentDelayActive || smoothnessFloorConfigured;
}

inline int64_t GetWgcSmoothnessFloorCapQpc(int64_t targetIntervalTicks, int64_t qpcTicksPerSecond,
                                           uint32_t maxSmoothnessMs, uint32_t maxReservoirFrames) {
    if (targetIntervalTicks <= 0 || maxReservoirFrames == 0) {
        return 0;
    }
    int64_t capQpc = targetIntervalTicks * static_cast<int64_t>(maxReservoirFrames);
    if (maxSmoothnessMs > 0 && qpcTicksPerSecond > 0) {
        const int64_t maxMsQpc = (qpcTicksPerSecond * static_cast<int64_t>(maxSmoothnessMs)) / 1000;
        if (maxMsQpc > 0) {
            capQpc = std::min(capQpc, maxMsQpc);
        }
    }
    return capQpc > 0 ? capQpc : 0;
}

inline int64_t ClampWgcSmoothnessFloorDelayQpc(int64_t requestedFloorQpc, int64_t targetIntervalTicks,
                                               int64_t qpcTicksPerSecond, uint32_t maxSmoothnessMs,
                                               uint32_t maxReservoirFrames,
                                               uint32_t minFloorFrames = kWgcSmoothnessFloorMinFrames) {
    const int64_t capQpc =
        GetWgcSmoothnessFloorCapQpc(targetIntervalTicks, qpcTicksPerSecond, maxSmoothnessMs, maxReservoirFrames);
    if (capQpc <= 0 || targetIntervalTicks <= 0) {
        return 0;
    }
    const int64_t minFloorQpc =
        std::min(capQpc, targetIntervalTicks * static_cast<int64_t>(std::max<uint32_t>(1u, minFloorFrames)));
    return std::clamp(requestedFloorQpc, minFloorQpc, capQpc);
}

inline int64_t GetWgcSmoothnessRequestedDelayQpc(int64_t reservoirTargetQpc, bool floorConfigured,
                                                 bool avContentDelayActive, int64_t floorDelayQpc) {
    if (!floorConfigured || avContentDelayActive) {
        return reservoirTargetQpc;
    }
    return std::min(reservoirTargetQpc, std::max<int64_t>(0, floorDelayQpc));
}

inline int64_t DeriveWgcSmoothnessFloorDelayQpc(const WgcSmoothnessFloorJitter& jitter, int64_t targetIntervalTicks,
                                                int64_t qpcTicksPerSecond, uint32_t maxSmoothnessMs,
                                                uint32_t maxReservoirFrames,
                                                uint32_t minFloorFrames = kWgcSmoothnessFloorMinFrames) {
    if (targetIntervalTicks <= 0 || qpcTicksPerSecond <= 0) {
        return 0;
    }
    const int64_t frameIntervalUs = (targetIntervalTicks * 1000000) / qpcTicksPerSecond;
    const int64_t deliveryExcessUs = static_cast<int64_t>(jitter.deliveryGapMaxUs) > frameIntervalUs
                                         ? (static_cast<int64_t>(jitter.deliveryGapMaxUs) - frameIntervalUs)
                                         : 0;
    const int64_t jitterUs = std::max<int64_t>(deliveryExcessUs, static_cast<int64_t>(jitter.sourceJitterMaxUs));
    const int64_t requestedFloorQpc = jitterUs > 0 ? (qpcTicksPerSecond * jitterUs) / 1000000 : 0;
    return ClampWgcSmoothnessFloorDelayQpc(requestedFloorQpc, targetIntervalTicks, qpcTicksPerSecond, maxSmoothnessMs,
                                           maxReservoirFrames, minFloorFrames);
}

inline bool ShouldArmWgcSmoothnessBufferForSourceRate(uint32_t outputFps, uint32_t recentInputMin250Fps,
                                                      uint32_t recentInputMin500Fps,
                                                      uint32_t fpsMargin = kWgcRecoverySourceMarginFps) {
    if (outputFps == 0) {
        return false;
    }

    if (recentInputMin250Fps == 0 || recentInputMin500Fps == 0) {
        return false;
    }

    const bool sustainedBelowTarget =
        recentInputMin250Fps + fpsMargin < outputFps && recentInputMin500Fps + fpsMargin < outputFps;
    return !sustainedBelowTarget;
}

inline uint64_t EstimateWgcSurfaceBytes(uint32_t width, uint32_t height, uint32_t bytesPerPixel) {
    if (width == 0 || height == 0 || bytesPerPixel == 0) {
        return 0;
    }
    return static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * static_cast<uint64_t>(bytesPerPixel);
}

inline uint64_t EstimateWgcSurfaceBytesForBits(uint32_t width, uint32_t height, uint32_t bitsPerPixel) {
    if (width == 0 || height == 0 || bitsPerPixel == 0) {
        return 0;
    }
    return (static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * static_cast<uint64_t>(bitsPerPixel) + 7ull) /
           8ull;
}

inline uint64_t EstimateWgcSmoothnessBytesPerRetainedFrame(uint32_t width, uint32_t height, uint32_t bytesPerPixel,
                                                           uint32_t bufferedCopies = 2) {
    return EstimateWgcSurfaceBytes(width, height, bytesPerPixel) * static_cast<uint64_t>(bufferedCopies);
}

inline uint32_t GetWgcEstimatedSyncDelayFramesForBudget(uint32_t outputFps,
                                                        uint32_t syncDelayMs = kWgcSmoothnessEstimatedSyncDelayMs) {
    return GetWgcSmoothnessDesiredFrames(outputFps, syncDelayMs);
}

inline uint32_t GetWgcSmoothnessBudgetedSurfaceCountForBits(uint32_t width, uint32_t height, uint32_t bitsPerPixel,
                                                            uint32_t budgetMb) {
    const uint64_t bytesPerSurface = EstimateWgcSurfaceBytesForBits(width, height, bitsPerPixel);
    if (budgetMb == 0 || bytesPerSurface == 0) {
        return 0;
    }
    const uint64_t budgetBytes = static_cast<uint64_t>(budgetMb) * 1024ull * 1024ull;
    const uint64_t surfaces = budgetBytes / bytesPerSurface;
    return surfaces > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(surfaces);
}

inline uint32_t GetWgcSmoothnessBudgetedSurfaceCount(uint32_t width, uint32_t height, uint32_t bytesPerPixel,
                                                     uint32_t budgetMb) {
    return GetWgcSmoothnessBudgetedSurfaceCountForBits(width, height, bytesPerPixel * 8u, budgetMb);
}

struct WgcSmoothnessSurfaceBudget {
    uint32_t desiredExtraFrames = 0;
    uint32_t retainedExtraFrames = 0;
    uint32_t retainedFrameCap = 0;
    uint32_t sourceFramePoolBuffers = 0;
    uint32_t copyPoolSlots = 0;
    uint32_t syncDelayFrames = 0;
    uint32_t safetySlots = kWgcSmoothnessBufferPoolSafetyFrames;
    uint32_t inFlightEncodeSlots = kWgcSmoothnessBufferPoolInFlightFrames;
    uint32_t selectedFrameSlackSlots = kWgcSmoothnessBufferPoolSelectedSlackFrames;
    uint32_t reservedFreeCopySlots = kWgcSmoothnessBufferPoolSafetyFrames + kWgcSmoothnessBufferPoolInFlightFrames +
                                     kWgcSmoothnessBufferPoolSelectedSlackFrames;
    uint32_t budgetSurfaceCount = 0;
    uint32_t budgetCopySurfaceCount = 0;
    uint64_t sourceBytesPerSurface = 0;
    uint64_t copyBytesPerSurface = 0;
    uint64_t sourceEstimatedBytes = 0;
    uint64_t copyEstimatedBytes = 0;
    uint64_t estimatedBytes = 0;
    bool splitByteBudget = false;
    bool capLimited = false;
    bool budgetExhausted = false;
};

inline uint32_t GetWgcSmoothnessReservedFreeCopySlots(
    uint32_t safetySlots = kWgcSmoothnessBufferPoolSafetyFrames,
    uint32_t inFlightEncodeSlots = kWgcSmoothnessBufferPoolInFlightFrames,
    uint32_t selectedFrameSlackSlots = kWgcSmoothnessBufferPoolSelectedSlackFrames) {
    return safetySlots + inFlightEncodeSlots + selectedFrameSlackSlots;
}

inline uint32_t GetWgcSmoothnessRetainedFrameCap(uint32_t copyPoolSlots, uint32_t reservedFreeCopySlots) {
    return copyPoolSlots > reservedFreeCopySlots ? (copyPoolSlots - reservedFreeCopySlots) : 0u;
}

inline uint32_t GetWgcSmoothnessExtraFramesForRetainedCap(uint32_t retainedFrameCap, uint32_t syncDelayFrames) {
    const uint32_t requiredDelayFrames = syncDelayFrames + kWgcDelayReservoirTargetExtraFrames;
    return retainedFrameCap > requiredDelayFrames ? (retainedFrameCap - requiredDelayFrames) : 0u;
}

inline uint32_t GetWgcSmoothnessPreferredSourceFramePoolBuffers(uint32_t outputFps, bool compactCopySurfaces) {
    if (!compactCopySurfaces || outputFps < 100) {
        return kWgcSmoothnessSourceFramePoolDefaultBuffers;
    }

    const uint32_t fpsScaled = std::max<uint32_t>(kWgcSmoothnessSourceFramePoolDefaultBuffers, (outputFps + 14u) / 15u);
    return std::min<uint32_t>(fpsScaled, kWgcSmoothnessSourceFramePoolCompactHighFpsMaxBuffers);
}

inline WgcSmoothnessSurfaceBudget ComputeWgcSmoothnessSurfaceBudgetForBits(
    uint32_t outputFps, uint32_t maxSmoothnessMs, uint32_t width, uint32_t height, uint32_t sourceBitsPerPixel,
    uint32_t copyBitsPerPixel, uint32_t budgetMb, uint32_t syncDelayFrames, bool requiresSourceFramePool = true) {
    WgcSmoothnessSurfaceBudget result{};
    result.desiredExtraFrames = GetWgcSmoothnessDesiredFrames(outputFps, maxSmoothnessMs);
    result.syncDelayFrames = syncDelayFrames;
    result.reservedFreeCopySlots = GetWgcSmoothnessReservedFreeCopySlots(result.safetySlots, result.inFlightEncodeSlots,
                                                                         result.selectedFrameSlackSlots);
    result.splitByteBudget = sourceBitsPerPixel != copyBitsPerPixel;

    const uint64_t sourceBytesPerSurface = EstimateWgcSurfaceBytesForBits(width, height, sourceBitsPerPixel);
    const uint64_t copyBytesPerSurface = EstimateWgcSurfaceBytesForBits(width, height, copyBitsPerPixel);
    result.sourceBytesPerSurface = sourceBytesPerSurface;
    result.copyBytesPerSurface = copyBytesPerSurface;
    result.budgetSurfaceCount = GetWgcSmoothnessBudgetedSurfaceCountForBits(width, height, sourceBitsPerPixel, budgetMb);
    result.budgetCopySurfaceCount = GetWgcSmoothnessBudgetedSurfaceCountForBits(width, height, copyBitsPerPixel, budgetMb);
    if (sourceBytesPerSurface == 0 || copyBytesPerSurface == 0 || result.budgetSurfaceCount == 0 ||
        result.budgetCopySurfaceCount == 0) {
        result.sourceFramePoolBuffers = requiresSourceFramePool ? kWgcSmoothnessSourceFramePoolMinBuffers : 0u;
        result.copyPoolSlots = kWgcSmoothnessBufferMinPoolFrames;
        result.retainedFrameCap = GetWgcSmoothnessRetainedFrameCap(result.copyPoolSlots, result.reservedFreeCopySlots);
        result.budgetExhausted = true;
        result.capLimited = result.desiredExtraFrames > 0;
        result.sourceEstimatedBytes = sourceBytesPerSurface * static_cast<uint64_t>(result.sourceFramePoolBuffers);
        result.copyEstimatedBytes = copyBytesPerSurface * static_cast<uint64_t>(result.copyPoolSlots);
        result.estimatedBytes = result.sourceEstimatedBytes + result.copyEstimatedBytes;
        return result;
    }

    uint32_t maxBudgetedCopySlots = 0;
    if (!requiresSourceFramePool) {
        result.sourceFramePoolBuffers = 0;
        const uint64_t budgetBytes = static_cast<uint64_t>(budgetMb) * 1024ull * 1024ull;
        const uint64_t rawCopySlots = budgetBytes / copyBytesPerSurface;
        maxBudgetedCopySlots = static_cast<uint32_t>(
            std::min<uint64_t>(rawCopySlots, static_cast<uint64_t>(kWgcSmoothnessBufferMaxPoolFrames)));
    } else if (!result.splitByteBudget) {
        uint32_t remainingSurfaces = result.budgetSurfaceCount;
        if (remainingSurfaces >= kWgcSmoothnessSourceFramePoolDefaultBuffers + kWgcSmoothnessBufferMinPoolFrames) {
            result.sourceFramePoolBuffers = kWgcSmoothnessSourceFramePoolDefaultBuffers;
        } else if (remainingSurfaces > kWgcSmoothnessBufferMinPoolFrames) {
            result.sourceFramePoolBuffers = std::max<uint32_t>(kWgcSmoothnessSourceFramePoolMinBuffers,
                                                               remainingSurfaces - kWgcSmoothnessBufferMinPoolFrames);
        } else {
            result.sourceFramePoolBuffers = std::max<uint32_t>(
                1u, std::min<uint32_t>(kWgcSmoothnessSourceFramePoolMinBuffers, remainingSurfaces / 2u));
        }
        result.sourceFramePoolBuffers = std::min(result.sourceFramePoolBuffers, remainingSurfaces);
        remainingSurfaces -= result.sourceFramePoolBuffers;
        maxBudgetedCopySlots = std::min<uint32_t>(remainingSurfaces, kWgcSmoothnessBufferMaxPoolFrames);
    } else {
        const uint64_t budgetBytes = static_cast<uint64_t>(budgetMb) * 1024ull * 1024ull;
        const uint32_t preferredSourceBuffers =
            GetWgcSmoothnessPreferredSourceFramePoolBuffers(outputFps, copyBitsPerPixel < sourceBitsPerPixel);
        const auto copySlotsForSourceBuffers = [&](uint32_t sourceBuffers) -> uint32_t {
            const uint64_t sourceBytes = sourceBytesPerSurface * static_cast<uint64_t>(sourceBuffers);
            if (sourceBytes >= budgetBytes) {
                return 0;
            }
            const uint64_t copySlots = (budgetBytes - sourceBytes) / copyBytesPerSurface;
            return copySlots > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(copySlots);
        };

        uint32_t selectedSourceBuffers = 0;
        uint32_t firstValidSourceBuffers = 0;
        uint32_t bestRetainedFrames = 0;
        for (uint32_t candidate = preferredSourceBuffers; candidate >= kWgcSmoothnessSourceFramePoolMinBuffers;
             --candidate) {
            const uint32_t rawCopySlots = copySlotsForSourceBuffers(candidate);
            if (rawCopySlots >= kWgcSmoothnessBufferMinPoolFrames) {
                if (firstValidSourceBuffers == 0) {
                    firstValidSourceBuffers = candidate;
                }
                const uint32_t cappedCopySlots = std::min<uint32_t>(rawCopySlots, kWgcSmoothnessBufferMaxPoolFrames);
                const uint32_t retainedCap =
                    GetWgcSmoothnessRetainedFrameCap(cappedCopySlots, result.reservedFreeCopySlots);
                const uint32_t extraCapacity = GetWgcSmoothnessExtraFramesForRetainedCap(retainedCap, syncDelayFrames);
                const uint32_t retainedForCandidate = std::min(result.desiredExtraFrames, extraCapacity);
                if (retainedForCandidate > bestRetainedFrames) {
                    bestRetainedFrames = retainedForCandidate;
                    selectedSourceBuffers = candidate;
                }
            }
            if (candidate == kWgcSmoothnessSourceFramePoolMinBuffers) {
                break;
            }
        }
        if (selectedSourceBuffers == 0) {
            selectedSourceBuffers = firstValidSourceBuffers;
        }
        if (selectedSourceBuffers == 0) {
            const uint32_t maxSourceByBudget =
                static_cast<uint32_t>(std::min<uint64_t>(preferredSourceBuffers, budgetBytes / sourceBytesPerSurface));
            selectedSourceBuffers =
                std::max<uint32_t>(1u, std::min<uint32_t>(maxSourceByBudget, preferredSourceBuffers));
        }

        result.sourceFramePoolBuffers = selectedSourceBuffers;
        maxBudgetedCopySlots = std::min<uint32_t>(copySlotsForSourceBuffers(result.sourceFramePoolBuffers),
                                                  kWgcSmoothnessBufferMaxPoolFrames);
    }

    uint32_t copySlots = maxBudgetedCopySlots;
    if (result.desiredExtraFrames > 0) {
        result.retainedFrameCap = GetWgcSmoothnessRetainedFrameCap(copySlots, result.reservedFreeCopySlots);
        const uint32_t extraFrameCapacity =
            GetWgcSmoothnessExtraFramesForRetainedCap(result.retainedFrameCap, result.syncDelayFrames);
        result.retainedExtraFrames = std::min<uint32_t>(result.desiredExtraFrames, extraFrameCapacity);
        const uint32_t desiredCopySlots = std::max<uint32_t>(
            kWgcSmoothnessBufferMinPoolFrames, result.reservedFreeCopySlots + result.syncDelayFrames +
                                                   kWgcDelayReservoirTargetExtraFrames + result.retainedExtraFrames);
        copySlots = std::min<uint32_t>(copySlots, desiredCopySlots + kWgcSmoothnessBufferPoolHeadroomSlots);
        result.retainedFrameCap = GetWgcSmoothnessRetainedFrameCap(copySlots, result.reservedFreeCopySlots);
    } else {
        result.retainedExtraFrames = 0;
        const uint32_t requiredDelayCopySlots =
            result.reservedFreeCopySlots + result.syncDelayFrames + kWgcDelayReservoirTargetExtraFrames;
        copySlots = std::min<uint32_t>(copySlots,
                                       std::max<uint32_t>(kWgcSmoothnessBufferMinPoolFrames, requiredDelayCopySlots));
        result.retainedFrameCap = GetWgcSmoothnessRetainedFrameCap(copySlots, result.reservedFreeCopySlots);
    }
    result.copyPoolSlots = std::max<uint32_t>(1u, copySlots);
    result.capLimited = result.retainedExtraFrames < result.desiredExtraFrames;
    const uint32_t minimumProtectedCopySlots =
        result.reservedFreeCopySlots + result.syncDelayFrames + kWgcDelayReservoirTargetExtraFrames;
    result.budgetExhausted = result.desiredExtraFrames > 0 && result.copyPoolSlots < minimumProtectedCopySlots;
    result.sourceEstimatedBytes = sourceBytesPerSurface * static_cast<uint64_t>(result.sourceFramePoolBuffers);
    result.copyEstimatedBytes = copyBytesPerSurface * static_cast<uint64_t>(result.copyPoolSlots);
    result.estimatedBytes = result.sourceEstimatedBytes + result.copyEstimatedBytes;
    return result;
}

inline WgcSmoothnessSurfaceBudget ComputeWgcSmoothnessSurfaceBudget(
    uint32_t outputFps, uint32_t maxSmoothnessMs, uint32_t width, uint32_t height, uint32_t sourceBytesPerPixel,
    uint32_t copyBytesPerPixel, uint32_t budgetMb, uint32_t syncDelayFrames, bool requiresSourceFramePool = true) {
    return ComputeWgcSmoothnessSurfaceBudgetForBits(outputFps, maxSmoothnessMs, width, height, sourceBytesPerPixel * 8u,
                                                    copyBytesPerPixel * 8u, budgetMb, syncDelayFrames,
                                                    requiresSourceFramePool);
}

inline WgcSmoothnessSurfaceBudget ComputeWgcSmoothnessSurfaceBudget(uint32_t outputFps, uint32_t maxSmoothnessMs,
                                                                    uint32_t width, uint32_t height,
                                                                    uint32_t bytesPerPixel, uint32_t budgetMb,
                                                                    uint32_t syncDelayFrames) {
    return ComputeWgcSmoothnessSurfaceBudget(outputFps, maxSmoothnessMs, width, height, bytesPerPixel, bytesPerPixel,
                                             budgetMb, syncDelayFrames);
}

inline uint32_t GetWgcSmoothnessRetainedFrames(uint32_t outputFps, uint32_t maxSmoothnessMs, uint32_t width,
                                               uint32_t height, uint32_t bytesPerPixel, uint32_t budgetMb,
                                               uint32_t syncDelayFrames = 0) {
    const uint32_t desiredFrames = GetWgcSmoothnessDesiredFrames(outputFps, maxSmoothnessMs);
    if (desiredFrames == 0) {
        return 0;
    }
    return ComputeWgcSmoothnessSurfaceBudget(outputFps, maxSmoothnessMs, width, height, bytesPerPixel, budgetMb,
                                             syncDelayFrames)
        .retainedExtraFrames;
}

inline uint32_t GetWgcSmoothnessPoolFrameCount(uint32_t retainedFrames) {
    const uint32_t desiredPool = retainedFrames + kWgcSmoothnessBufferPoolSafetyFrames;
    return std::clamp(desiredPool, kWgcSmoothnessBufferMinPoolFrames, kWgcSmoothnessBufferMaxPoolFrames);
}

inline uint32_t GetWgcPoolPressureRetainedTrimTarget(uint32_t currentFreeCopySlots, uint32_t reservedFreeCopySlots,
                                                     uint32_t delayReservoirTargetFrames, uint32_t retainedFrameCap) {
    if (reservedFreeCopySlots == 0 || currentFreeCopySlots > reservedFreeCopySlots || retainedFrameCap == 0 ||
        delayReservoirTargetFrames == 0) {
        return retainedFrameCap;
    }

    return std::min(retainedFrameCap, std::max<uint32_t>(1u, delayReservoirTargetFrames));
}

}
