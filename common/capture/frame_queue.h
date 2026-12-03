#pragma once

#include <d3d11.h>
#include <windows.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <limits>
#include <mutex>
#include <vector>
#include "cursor_capture_state.h"
#include "inject_frame_ring_lease.h"
#include "wgc_pool_lease.h"

struct QueuedFrame {
    QueuedFrame() = default;
    ~QueuedFrame() = default;
    QueuedFrame(const QueuedFrame&) = delete;
    QueuedFrame& operator=(const QueuedFrame&) = delete;
    QueuedFrame(QueuedFrame&& other) noexcept {
        *this = std::move(other);
    }
    QueuedFrame& operator=(QueuedFrame&& other) noexcept {
        if (this != &other) {
            sharedHandle = other.sharedHandle;
            other.sharedHandle = nullptr;
            fenceHandle = other.fenceHandle;
            other.fenceHandle = nullptr;
            fenceValue = other.fenceValue;
            other.fenceValue = 0;
            luidLow = other.luidLow;
            other.luidLow = 0;
            luidHigh = other.luidHigh;
            other.luidHigh = 0;
            sourcePid = other.sourcePid;
            other.sourcePid = 0;
            ringIndex = other.ringIndex;
            other.ringIndex = 0;
            frameIndex = other.frameIndex;
            other.frameIndex = 0;
            textureIndex = other.textureIndex;
            other.textureIndex = -1;
            displayTimingSequence = other.displayTimingSequence;
            other.displayTimingSequence = 0;
            displayTimingGeneration = other.displayTimingGeneration;
            other.displayTimingGeneration = 0;
            transportGeneration = other.transportGeneration;
            other.transportGeneration = 0;
            captureFlags = other.captureFlags;
            other.captureFlags = SHARED_FRAME_CAPTURE_NONE;
            injectRingLease = std::move(other.injectRingLease);
            wgcPoolSlot = other.wgcPoolSlot;
            other.wgcPoolSlot = std::numeric_limits<uint32_t>::max();
            wgcPoolGeneration = other.wgcPoolGeneration;
            other.wgcPoolGeneration = 0;
            wgcSourceEpoch = other.wgcSourceEpoch;
            other.wgcSourceEpoch = 0;
            wgcPoolLease = std::move(other.wgcPoolLease);
            enqueueQpc = other.enqueueQpc;
            other.enqueueQpc = 0;
            deferCount = other.deferCount;
            other.deferCount = 0;
            format = other.format;
            other.format = 0;
            texture = other.texture;
            other.texture = nullptr;
            timestamp = other.timestamp;
            other.timestamp = 0;
            rawTimestamp = other.rawTimestamp;
            other.rawTimestamp = 0;
            selectionTimestamp = other.selectionTimestamp;
            other.selectionTimestamp = 0;
            width = other.width;
            other.width = 0;
            height = other.height;
            other.height = 0;
            isInjectMode = other.isInjectMode;
            other.isInjectMode = false;
            isHDR = other.isHDR;
            other.isHDR = false;
            duplicateSourceTimestamp = other.duplicateSourceTimestamp;
            other.duplicateSourceTimestamp = false;
            sourceFrameSpan = other.sourceFrameSpan;
            other.sourceFrameSpan = 1;
            wgcCursorEmbedded = other.wgcCursorEmbedded;
            other.wgcCursorEmbedded = false;
            captureLeft = other.captureLeft;
            other.captureLeft = 0;
            captureTop = other.captureTop;
            other.captureTop = 0;
            cursorState = other.cursorState;
            other.cursorState = {};
            isShmem = other.isShmem;
            other.isShmem = false;
            shmemSlot = other.shmemSlot;
            other.shmemSlot = 0;
        }
        return *this;
    }
    HANDLE sharedHandle = nullptr;
    HANDLE fenceHandle = nullptr;
    uint64_t fenceValue = 0;
    int32_t luidLow = 0;
    int32_t luidHigh = 0;
    uint32_t sourcePid = 0;
    uint32_t ringIndex = 0;
    uint32_t frameIndex = 0;
    int32_t textureIndex = -1;
    uint64_t displayTimingSequence = 0;
    uint32_t displayTimingGeneration = 0;
    uint32_t transportGeneration = 0;
    uint32_t captureFlags = SHARED_FRAME_CAPTURE_NONE;
    ce::InjectFrameRingLease injectRingLease;
    uint32_t wgcPoolSlot = std::numeric_limits<uint32_t>::max();
    uint64_t wgcPoolGeneration = 0;
    uint64_t wgcSourceEpoch = 0;
    WgcPoolSlotLease wgcPoolLease;
    int64_t enqueueQpc = 0;
    uint32_t deferCount = 0;
    uint32_t format = 0;

    ID3D11Texture2D* texture = nullptr;

    int64_t timestamp = 0;
    int64_t rawTimestamp = 0;
    int64_t selectionTimestamp = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool isInjectMode = false;
    bool isHDR = false;
    bool duplicateSourceTimestamp = false;
    uint32_t sourceFrameSpan = 1;
    bool wgcCursorEmbedded = false;
    int32_t captureLeft = 0;
    int32_t captureTop = 0;
    ce::cursor::CaptureState cursorState;

    bool isShmem = false;
    uint32_t shmemSlot = 0;
};

class FrameQueue {
public:
    explicit FrameQueue(size_t capacity = 3) : maxCapacity(capacity) {}

    void StartRecording() {
        std::lock_guard<std::mutex> lock(mtx);
        recordingStartTime = std::chrono::steady_clock::now();
        droppedFrames.store(0, std::memory_order_relaxed);
    }

    ~FrameQueue() {
        try {
        std::vector<ID3D11Texture2D*> texturesToRelease;
        {
                std::lock_guard<std::mutex> lock(mtx);
                texturesToRelease.reserve(buffer.size());
                for (auto& frame : buffer) {
                    if (!frame.isInjectMode && frame.texture) {
                        texturesToRelease.push_back(frame.texture);
                    }
                }
                buffer.clear();
            }
            for (auto* texture : texturesToRelease) {
                texture->Release();
            }
        } catch (...) {
            std::lock_guard<std::mutex> lock(mtx);
            for (auto& frame : buffer) {
                if (!frame.isInjectMode && frame.texture) {
                    frame.texture->Release();
                }
            }
            buffer.clear();
        }
    }

    void Push(QueuedFrame&& frame, bool countAsDrop = true) {
        ID3D11Texture2D* textureToRelease = nullptr;
        {
            std::lock_guard<std::mutex> lock(mtx);

            if (buffer.size() >= maxCapacity) {
                auto& oldest = buffer.front();
                if (!oldest.isInjectMode && oldest.texture) {
                    textureToRelease = oldest.texture;
                    oldest.texture = nullptr;
                }
                buffer.pop_front();

                if (countAsDrop) {
                    auto elapsed = std::chrono::steady_clock::now() - recordingStartTime;
                    if (elapsed > GRACE_PERIOD) {
                        droppedFrames.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }

            buffer.push_back(std::move(frame));
            cv.notify_one();
        }
        if (textureToRelease) {
            textureToRelease->Release();
        }
    }

    bool WaitForFrame(int timeoutMs) {
        std::unique_lock<std::mutex> lock(mtx);
        if (!buffer.empty() || !running)
            return !buffer.empty();
        return cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return !buffer.empty() || !running; }) &&
               !buffer.empty();
    }

    bool Pop(QueuedFrame& frame, int timeoutMs) {
        std::unique_lock<std::mutex> lock(mtx);

        if (buffer.empty()) {
            auto result =
                cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return !buffer.empty() || !running; });
            if (!result || buffer.empty()) {
                return false;
            }
        }

        frame = std::move(buffer.front());
        buffer.pop_front();
        return true;
    }

    bool PeekTimestamp(int64_t& timestamp) const {
        std::lock_guard<std::mutex> lock(mtx);
        if (buffer.empty())
            return false;
        timestamp = buffer.front().timestamp;
        return true;
    }

    size_t Size() const {
        std::lock_guard<std::mutex> lock(mtx);
        return buffer.size();
    }

    bool IsFull() const {
        std::lock_guard<std::mutex> lock(mtx);
        return buffer.size() >= maxCapacity;
    }

    bool IsEmpty() const {
        std::lock_guard<std::mutex> lock(mtx);
        return buffer.empty();
    }

    size_t Capacity() const {
        return maxCapacity;
    }

    uint64_t GetDroppedCount() const {
        return droppedFrames.load(std::memory_order_relaxed);
    }
    void ResetDroppedCount() {
        droppedFrames.store(0, std::memory_order_relaxed);
    }

    void Clear() {
        std::vector<ID3D11Texture2D*> texturesToRelease;
        {
            std::lock_guard<std::mutex> lock(mtx);
            texturesToRelease.reserve(buffer.size());
            for (auto& frame : buffer) {
                if (!frame.isInjectMode && frame.texture) {
                    texturesToRelease.push_back(frame.texture);
                }
            }
            buffer.clear();
            droppedFrames.store(0, std::memory_order_relaxed);
        }
        for (auto* texture : texturesToRelease) {
            texture->Release();
        }
    }

    size_t DiscardWgcEpochNotEqual(uint64_t activeEpoch) {
        std::vector<ID3D11Texture2D*> texturesToRelease;
        size_t discarded = 0;
        {
            std::lock_guard<std::mutex> lock(mtx);
            for (auto it = buffer.begin(); it != buffer.end();) {
                if (!it->isInjectMode && it->wgcSourceEpoch != activeEpoch) {
                    if (it->texture) {
                        texturesToRelease.push_back(it->texture);
                    }
                    it = buffer.erase(it);
                    ++discarded;
                } else {
                    ++it;
                }
            }
        }
        for (auto* texture : texturesToRelease) {
            texture->Release();
        }
        return discarded;
    }

    void Shutdown() {
        std::lock_guard<std::mutex> lock(mtx);
        running = false;
        cv.notify_all();
    }

private:
    static constexpr std::chrono::seconds GRACE_PERIOD{2};

    std::deque<QueuedFrame> buffer;
    mutable std::mutex mtx;
    std::condition_variable cv;
    size_t maxCapacity;
    bool running = true;
    std::atomic<uint64_t> droppedFrames{0};
    std::chrono::steady_clock::time_point recordingStartTime{};
};
