#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <thread>
#include "common/ipc/shared_defs.h"

static constexpr int CAPTURE_TEXTURE_COUNT = SHARED_TEXTURE_SLOT_COUNT;
static constexpr int CAPTURE_RING_SIZE = 8;

inline bool IsCaptureTextureSlotOutstanding(const SharedMemoryLayout* sharedMem, int32_t textureIndex) {
    if (!sharedMem || textureIndex < 0)
        return false;

    const FrameRingBuffer& ring = sharedMem->frameRing;
    const uint32_t readIndex = ring.readIndex.load(std::memory_order_acquire);
    const uint32_t writeIndex = ring.writeIndex.load(std::memory_order_acquire);
    uint32_t depth = writeIndex - readIndex;
    uint32_t scanBegin = readIndex;
    if (depth > FRAME_RING_SIZE) {
        depth = FRAME_RING_SIZE;
        scanBegin = writeIndex - FRAME_RING_SIZE;
    }

    for (uint32_t offset = 0; offset < depth; ++offset) {
        const FrameSlot& slot = ring.slots[(scanBegin + offset) % FRAME_RING_SIZE];
        if (slot.valid.load(std::memory_order_acquire) != 0 && slot.textureIndex == textureIndex)
            return true;
    }
    return false;
}

inline bool HasOutstandingCaptureFrameLeases(const SharedMemoryLayout* sharedMem) {
    if (!sharedMem)
        return false;

    const FrameRingBuffer& ring = sharedMem->frameRing;
    const uint32_t readIndex = ring.readIndex.load(std::memory_order_acquire);
    const uint32_t writeIndex = ring.writeIndex.load(std::memory_order_acquire);
    uint32_t depth = writeIndex - readIndex;
    uint32_t scanBegin = readIndex;
    if (depth > FRAME_RING_SIZE) {
        depth = FRAME_RING_SIZE;
        scanBegin = writeIndex - FRAME_RING_SIZE;
    }

    for (uint32_t offset = 0; offset < depth; ++offset) {
        if (ring.slots[(scanBegin + offset) % FRAME_RING_SIZE].valid.load(std::memory_order_acquire) != 0)
            return true;
    }
    return false;
}

inline uint32_t CountOutstandingCaptureFrameLeases(const SharedMemoryLayout* sharedMem) {
    if (!sharedMem)
        return 0;
    const FrameRingBuffer& ring = sharedMem->frameRing;
    const uint32_t readIndex = ring.readIndex.load(std::memory_order_acquire);
    const uint32_t writeIndex = ring.writeIndex.load(std::memory_order_acquire);
    uint32_t depth = writeIndex - readIndex;
    uint32_t scanBegin = readIndex;
    if (depth > FRAME_RING_SIZE) {
        depth = FRAME_RING_SIZE;
        scanBegin = writeIndex - FRAME_RING_SIZE;
    }
    uint32_t leased = 0;
    for (uint32_t offset = 0; offset < depth; ++offset) {
        if (ring.slots[(scanBegin + offset) % FRAME_RING_SIZE].valid.load(std::memory_order_acquire) != 0)
            ++leased;
    }
    return leased;
}

class CaptureLeaseDeferralEpisode {
public:
    static constexpr uint64_t kReminderDeferrals = 256;

    struct Ended {
        uint64_t deferrals = 0;
        uint64_t waitedMs = 0;
    };

    bool NoteDeferral(uint64_t nowMs) {
        if (deferrals_++ == 0)
            firstMs_ = nowMs;
        return deferrals_ == 1 || (deferrals_ % kReminderDeferrals) == 0;
    }
    bool Open() const { return deferrals_ != 0; }
    uint64_t Deferrals() const { return deferrals_; }
    uint64_t WaitedMs(uint64_t nowMs) const { return deferrals_ != 0 && nowMs > firstMs_ ? nowMs - firstMs_ : 0; }
    Ended End(uint64_t nowMs) {
        const Ended ended{deferrals_, WaitedMs(nowMs)};
        deferrals_ = 0;
        firstMs_ = 0;
        return ended;
    }

private:
    uint64_t deferrals_ = 0;
    uint64_t firstMs_ = 0;
};

template <typename GpuReadyPredicate>
inline int32_t FindAvailableCaptureTextureSlotIf(const SharedMemoryLayout* sharedMem, int32_t firstTextureIndex,
                                                 uint32_t textureCount, GpuReadyPredicate&& gpuReady,
                                                 uint32_t* cpuBusyCount = nullptr, uint32_t* gpuBusyCount = nullptr) {
    if (textureCount == 0 || textureCount > static_cast<uint32_t>(SHARED_TEXTURE_SLOT_COUNT))
        return -1;
    uint32_t cpuBusy = 0;
    uint32_t gpuBusy = 0;
    const uint32_t first = static_cast<uint32_t>(firstTextureIndex < 0 ? 0 : firstTextureIndex) % textureCount;
    for (uint32_t offset = 0; offset < textureCount; ++offset) {
        const int32_t candidate = static_cast<int32_t>((first + offset) % textureCount);
        if (IsCaptureTextureSlotOutstanding(sharedMem, candidate)) {
            ++cpuBusy;
            continue;
        }
        if (!gpuReady(candidate)) {
            ++gpuBusy;
            continue;
        }
        if (cpuBusyCount)
            *cpuBusyCount = cpuBusy;
        if (gpuBusyCount)
            *gpuBusyCount = gpuBusy;
        return candidate;
    }
    if (cpuBusyCount)
        *cpuBusyCount = cpuBusy;
    if (gpuBusyCount)
        *gpuBusyCount = gpuBusy;
    return -1;
}

inline int32_t FindAvailableCaptureTextureSlot(const SharedMemoryLayout* sharedMem, int32_t firstTextureIndex,
                                               uint32_t textureCount = CAPTURE_TEXTURE_COUNT) {
    return FindAvailableCaptureTextureSlotIf(sharedMem, firstTextureIndex, textureCount, [](int32_t) { return true; });
}

enum class CaptureCopyQuerySlotState {
    Ready,
    GpuBusy,
    QueryUnusable,
};

inline CaptureCopyQuerySlotState ClassifyCaptureCopyQuerySlot(bool queryPresent, bool queryIssued, HRESULT getDataHr) {
    if (!queryPresent || !queryIssued)
        return CaptureCopyQuerySlotState::Ready;
    if (getDataHr == S_OK)
        return CaptureCopyQuerySlotState::Ready;
    if (getDataHr == S_FALSE)
        return CaptureCopyQuerySlotState::GpuBusy;
    return CaptureCopyQuerySlotState::QueryUnusable;
}

struct PendingCaptureFrame {
    int64_t timestampQPC = 0;
    uint64_t fenceValue = 0;
    uint32_t backBufferIndex = 0;
    uint64_t completionFenceValue = 0;
    void* apiData = nullptr;
    uint64_t syncObject = 0;
};

class CaptureBase {
public:
    std::atomic<HANDLE> sharedTextureHandles[CAPTURE_TEXTURE_COUNT]{};
    std::atomic<bool> sharedTextureHandleOwned[CAPTURE_TEXTURE_COUNT]{};
    std::atomic<HANDLE> sharedFenceHandle{NULL};
    std::atomic<bool> sharedFenceHandleOwned{false};

    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t format = 0;
    int32_t luidLow = 0;
    int32_t luidHigh = 0;

    std::atomic<int> writeIndex{0};
    uint64_t fenceValue = 0;
    std::atomic<uint32_t> publishedTransportGeneration{0};

    bool initialized = false;

    PendingCaptureFrame pendingRing[CAPTURE_RING_SIZE]{};
    std::atomic<uint32_t> pendingWriteIdx{0};
    std::atomic<uint32_t> pendingReadIdx{0};

    std::thread captureThread;
    std::atomic<bool> captureThreadRunning{false};
    std::atomic<bool> captureThreadShutdown{false};
    HANDLE captureEvent = NULL;

    std::atomic<uint64_t> completionFenceValue{0};
    std::atomic<uint64_t> pendingCaptureWaitValue{0};

    std::atomic<int> recordingSessionID{0};

    std::atomic<uint32_t> droppedFrames{0};

    virtual ~CaptureBase() {
        StopCaptureThread();
    }

    bool HasPendingSpace() const {
        const uint32_t wIdx = pendingWriteIdx.load(std::memory_order_relaxed);
        return (wIdx - pendingReadIdx.load(std::memory_order_acquire)) < CAPTURE_RING_SIZE;
    }

    bool EnqueueFrame(int64_t timestampQPC, uint64_t gpuFenceValue, uint32_t backBufferIndex, void* apiData,
                      uint64_t syncObject = 0) {
        const uint32_t wIdx = pendingWriteIdx.load(std::memory_order_relaxed);
        if (wIdx - pendingReadIdx.load(std::memory_order_acquire) >= CAPTURE_RING_SIZE) {
            droppedFrames.fetch_add(1, std::memory_order_relaxed);
            return false;
        }

        PendingCaptureFrame& f = pendingRing[wIdx % CAPTURE_RING_SIZE];
        f.timestampQPC = timestampQPC;
        f.fenceValue = gpuFenceValue;
        f.backBufferIndex = backBufferIndex;
        f.apiData = apiData;
        f.syncObject = syncObject;

        uint64_t val = completionFenceValue.fetch_add(1, std::memory_order_acq_rel) + 1;
        f.completionFenceValue = val;
        pendingCaptureWaitValue.store(val, std::memory_order_release);

        pendingWriteIdx.store(wIdx + 1, std::memory_order_release);
        if (captureEvent)
            SetEvent(captureEvent);

        return true;
    }

    void CleanupSharedHandles() {
        for (int i = 0; i < CAPTURE_TEXTURE_COUNT; i++) {
            HANDLE h = sharedTextureHandles[i].exchange(NULL, std::memory_order_acq_rel);
            const bool owned = sharedTextureHandleOwned[i].exchange(false, std::memory_order_acq_rel);
            if (h && owned) {
                CloseHandle(h);
            }
        }
        HANDLE h = sharedFenceHandle.exchange(NULL, std::memory_order_acq_rel);
        const bool fenceOwned = sharedFenceHandleOwned.exchange(false, std::memory_order_acq_rel);
        if (h && fenceOwned) {
            CloseHandle(h);
        }
    }

    void PublishToSharedMemory(SharedMemoryLayout* sharedMem) {
        if (!sharedMem)
            return;

        publishedTransportGeneration.store(static_cast<uint32_t>(sharedMem->BeginTransportGeneration()),
                                           std::memory_order_release);
        for (int i = 0; i < CAPTURE_TEXTURE_COUNT; i++) {
            sharedMem->SetSharedHandle(i, (uint64_t)sharedTextureHandles[i].load(std::memory_order_relaxed));
        }
        sharedMem->SetFenceShareHandle((uint64_t)sharedFenceHandle.load(std::memory_order_relaxed));
        sharedMem->SetWidth(width);
        sharedMem->SetHeight(height);
        sharedMem->SetFormat(format);
        sharedMem->SetLuidLowPart(luidLow);
        sharedMem->SetLuidHighPart(luidHigh);
        sharedMem->SetLuidSourcePid(GetCurrentProcessId());
        sharedMem->SetSourcePid(GetCurrentProcessId());
    }

    int AdvanceWriteIndex() {
        int idx = writeIndex.load(std::memory_order_acquire);
        for (;;) {
            int wrappedIdx = idx % CAPTURE_TEXTURE_COUNT;
            int next = wrappedIdx + 1;
            if (next >= CAPTURE_TEXTURE_COUNT) {
                next = 0;
            }
            if (writeIndex.compare_exchange_weak(idx, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
                return wrappedIdx;
            }
        }
    }

    bool SignalFrameReady(SharedMemoryLayout* sharedMem, int textureIndex, int64_t timestamp, uint64_t gpuFenceValue,
                          bool* transitionedFromEmpty = nullptr) {
        if (transitionedFromEmpty)
            *transitionedFromEmpty = false;
        if (!sharedMem)
            return false;

        auto& ring = sharedMem->frameRing;
        uint32_t wIdx = ring.writeIndex.load(std::memory_order_acquire);
        uint32_t rIdx = ring.readIndex.load(std::memory_order_acquire);
        if ((uint32_t)(wIdx - rIdx) >= (uint32_t)FRAME_RING_SIZE) {
            ring.droppedFrames.fetch_add(1, std::memory_order_relaxed);
            sharedMem->runtimeState.injectProducerMetadataFullDrops.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        const bool wasEmpty = wIdx == ring.ingestIndex.load(std::memory_order_acquire);
        auto& slot = ring.slots[wIdx % FRAME_RING_SIZE];

        slot.timestamp = timestamp;
        slot.displayTimingSequence = 0;
        slot.textureIndex = textureIndex;
        slot.fenceValue = gpuFenceValue;
        slot.frameIndex = wIdx;
        slot.sourcePid = GetCurrentProcessId();
        slot.captureFlags = SHARED_FRAME_CAPTURE_NONE;
        slot.displayTimingGeneration = 0;
        slot.transportGeneration = publishedTransportGeneration.load(std::memory_order_acquire);

        slot.valid.store(1, std::memory_order_release);

        ring.writeIndex.store(wIdx + 1, std::memory_order_release);
        if (transitionedFromEmpty)
            *transitionedFromEmpty = wasEmpty;
        return true;
    }

    template <typename ThreadFunc>
    void StartCaptureThread(ThreadFunc func) {
        bool expected = false;
        if (!captureThreadRunning.compare_exchange_strong(expected, true, std::memory_order_acq_rel,
                                                          std::memory_order_acquire)) {
            return;
        }

        if (captureThread.joinable()) {
            captureThreadRunning.store(false, std::memory_order_release);
            return;
        }

        captureEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (!captureEvent) {
            captureThreadRunning.store(false, std::memory_order_release);
            return;
        }

        captureThreadShutdown.store(false, std::memory_order_release);
        try {
            captureThread = std::thread(func);
        } catch (...) {
            CloseHandle(captureEvent);
            captureEvent = NULL;
            captureThreadRunning.store(false, std::memory_order_release);
            return;
        }
    }

    void StopCaptureThread() {
        captureThreadShutdown.store(true, std::memory_order_release);
        if (captureEvent)
            SetEvent(captureEvent);

        if (captureThread.joinable()) {
            captureThread.join();
        }

        if (captureEvent) {
            CloseHandle(captureEvent);
            captureEvent = NULL;
        }

        captureThreadRunning.store(false, std::memory_order_release);
    }

    void ResetForNewRecording() {
        droppedFrames.store(0, std::memory_order_relaxed);
        pendingWriteIdx.store(0, std::memory_order_relaxed);
        pendingReadIdx.store(0, std::memory_order_relaxed);
        writeIndex.store(0, std::memory_order_relaxed);
        completionFenceValue.store(0, std::memory_order_relaxed);
        pendingCaptureWaitValue.store(0, std::memory_order_relaxed);
        for (auto& pending : pendingRing) {
            pending = {};
        }
        recordingSessionID.fetch_add(1, std::memory_order_relaxed);
    }

    virtual void CreateSharedResources(uint32_t w, uint32_t h, uint32_t fmt) = 0;
    virtual void Cleanup() = 0;
};
