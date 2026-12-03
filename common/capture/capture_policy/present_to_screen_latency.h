#pragma once

#include <stddef.h>
#include <stdint.h>
#include <algorithm>
#include <vector>

#include "common/ipc/display_timing_shared.h"

namespace ce::capture_policy {

struct PresentToScreenLatency {
    bool valid = false;
    int64_t medianUs = 0;
    int64_t minUs = 0;
    int64_t maxUs = 0;
    uint32_t samples = 0;
};

constexpr uint32_t kPresentToScreenMinSamples = 24;
constexpr uint32_t kPresentToScreenDefaultWindow = 240;
constexpr int64_t kPresentToScreenPlausibleMaxUs = 250000;

inline PresentToScreenLatency EstimatePresentToScreenLatency(
    const SharedDisplayTiming& timing, uint32_t captureTargetPid, uint32_t window = kPresentToScreenDefaultWindow,
    int64_t plausibleMaxUs = kPresentToScreenPlausibleMaxUs) {
    PresentToScreenLatency result;
    const uint64_t generation = timing.publicationGeneration.load(std::memory_order_acquire);
    if ((generation & 1u) != 0 || captureTargetPid == 0 ||
        (timing.sourcePid.load(std::memory_order_relaxed) != captureTargetPid &&
         timing.rendererPid.load(std::memory_order_relaxed) != captureTargetPid) ||
        timing.GetStatus() != DisplayTimingStatus::Active || window == 0)
        return result;
    const uint64_t writeSequence = timing.writeSequence.load(std::memory_order_acquire);
    if (writeSequence == 0)
        return result;
    const uint64_t span = std::min<uint64_t>({static_cast<uint64_t>(window), writeSequence,
                                              static_cast<uint64_t>(DISPLAY_TIMING_RING_SIZE) - 1});
    std::vector<int64_t> gapsUs;
    gapsUs.reserve(static_cast<size_t>(span));
    for (uint64_t sequence = writeSequence - span + 1; sequence <= writeSequence; ++sequence) {
        int64_t screenTimeUs = 0;
        int64_t presentStartTimeUs = 0;
        bool screenTimeResolved = false;
        if (!timing.Read(sequence, screenTimeUs, presentStartTimeUs, screenTimeResolved))
            continue;
        if (!screenTimeResolved || presentStartTimeUs <= 0 || screenTimeUs <= presentStartTimeUs)
            continue;
        const int64_t gapUs = screenTimeUs - presentStartTimeUs;
        if (gapUs > plausibleMaxUs)
            continue;
        gapsUs.push_back(gapUs);
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    if (timing.publicationGeneration.load(std::memory_order_acquire) != generation ||
        timing.GetStatus() != DisplayTimingStatus::Active || gapsUs.size() < kPresentToScreenMinSamples)
        return result;
    std::sort(gapsUs.begin(), gapsUs.end());
    result.valid = true;
    result.samples = static_cast<uint32_t>(gapsUs.size());
    result.minUs = gapsUs.front();
    result.maxUs = gapsUs.back();
    result.medianUs = gapsUs[gapsUs.size() / 2];
    return result;
}

inline double ComputeScreenGrabContentDelayMs(double probeLatencyMs, const PresentToScreenLatency& presentToScreen) {
    if (probeLatencyMs <= 0.0)
        return 0.0;
    if (!presentToScreen.valid)
        return probeLatencyMs;
    return std::max(0.0, probeLatencyMs - static_cast<double>(presentToScreen.medianUs) / 1000.0);
}

inline double ComputeScreenGrabLatencyReductionMs(double probeLatencyMs, const PresentToScreenLatency& presentToScreen) {
    return std::max(0.0, probeLatencyMs - ComputeScreenGrabContentDelayMs(probeLatencyMs, presentToScreen));
}

}
