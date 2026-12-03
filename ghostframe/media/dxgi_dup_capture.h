#pragma once

#include <d3d11.h>
#include <dxgi1_6.h>
#include <stdint.h>
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include "common/capture/cursor_capture_state.h"
#include "dxgi_dup_first_frame_gate.h"
#include "thread_scope.h"

struct DxgiDuplicationFrameSink {
    std::function<void(ID3D11Texture2D* texture, const D3D11_TEXTURE2D_DESC& desc, int64_t rawSourceQpc,
                       uint32_t accumulatedFrames)>
        onFrame;
    std::function<void(const ce::cursor::SourcePointerObservation& observation, bool cursorOnly)> onPointerUpdate;
    std::function<void(const char* reason)> onResetNeeded;
    ce::ThreadScope threadScope;
};

class DxgiDuplicationSource {
public:
    DxgiDuplicationSource() = default;
    ~DxgiDuplicationSource();

    DxgiDuplicationSource(const DxgiDuplicationSource&) = delete;
    DxgiDuplicationSource& operator=(const DxgiDuplicationSource&) = delete;

    bool Init(ID3D11Device* device, HMONITOR monitor, bool requireHighPrecision, bool outputIsHdr,
              std::string* failureReason);

    bool Start(DxgiDuplicationFrameSink sink);

    void OpenDelivery();

    std::string GetStartFailureReason() const;

    void Stop();

    bool IsRunning() const {
        return running_.load(std::memory_order_acquire);
    }

    uint32_t GetWidth() const {
        return width_;
    }
    uint32_t GetHeight() const {
        return height_;
    }
    DXGI_FORMAT GetFormat() const {
        return static_cast<DXGI_FORMAT>(format_.load(std::memory_order_acquire));
    }
    HMONITOR GetMonitor() const {
        return monitor_;
    }

    uint64_t GetAcquireTimeoutCount() const {
        return acquireTimeoutCount_.load(std::memory_order_relaxed);
    }
    uint64_t GetCursorOnlyUpdateCount() const {
        return cursorOnlyUpdateCount_.load(std::memory_order_relaxed);
    }
    uint64_t GetPointerUpdateCount() const {
        return pointerUpdateCount_.load(std::memory_order_relaxed);
    }
    uint64_t GetForwardedPointerUpdateCount() const {
        return forwardedPointerUpdateCount_.load(std::memory_order_relaxed);
    }
    uint64_t GetAccumulatedMissedFrameCount() const {
        return accumulatedMissedFrameCount_.load(std::memory_order_relaxed);
    }
    uint64_t GetProtectedContentMaskedFrameCount() const {
        return protectedContentMaskedFrameCount_.load(std::memory_order_relaxed);
    }
    uint32_t GetConsecutiveAcquireFailureCount() const {
        return consecutiveAcquireFailures_.load(std::memory_order_relaxed);
    }
    int32_t GetLastAcquireHr() const {
        return lastAcquireHr_.load(std::memory_order_relaxed);
    }

    bool IsSeparatePointerVisible() const {
        return separatePointerVisible_.load(std::memory_order_relaxed);
    }
    bool IsCursorEmbeddedInFrames() const {
        return cursorEmbeddedInFrames_.load(std::memory_order_relaxed);
    }
    uint64_t GetPointerStateTransitionCount() const {
        return pointerStateTransitions_.load(std::memory_order_relaxed);
    }
    bool GetPointerState(ce::cursor::SourcePointerObservation* state) const {
        if (!state) {
            return false;
        }
        std::lock_guard<std::mutex> lock(pointerStateMutex_);
        *state = pointerState_;
        return state->valid;
    }

private:
    void CaptureThreadFunc();
    void ReleaseDuplication();

    void UpdatePointerState(const DXGI_OUTDUPL_FRAME_INFO& frameInfo);

    ID3D11Device* device_ = nullptr;
    IDXGIOutputDuplication* duplication_ = nullptr;
    HMONITOR monitor_ = nullptr;
    RECT monitorRect_ = {};
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    std::atomic<uint32_t> format_{static_cast<uint32_t>(DXGI_FORMAT_UNKNOWN)};
    bool desktopImageInSystemMemory_ = false;
    bool requireHighPrecision_ = false;
    bool outputIsHdr_ = false;
    bool deliveredFormatLogged_ = false;

    DuplicationFirstFrameGate firstFrameGate_;

    std::thread captureThread_;
    std::atomic<bool> shutdown_{false};
    std::atomic<bool> running_{false};
    std::mutex shutdownMutex_;
    std::condition_variable shutdownCv_;
    DxgiDuplicationFrameSink sink_;

    std::atomic<uint64_t> acquireTimeoutCount_{0};
    std::atomic<uint64_t> cursorOnlyUpdateCount_{0};
    std::atomic<uint64_t> pointerUpdateCount_{0};
    std::atomic<uint64_t> forwardedPointerUpdateCount_{0};
    std::atomic<uint64_t> accumulatedMissedFrameCount_{0};
    std::atomic<uint64_t> protectedContentMaskedFrameCount_{0};
    std::atomic<uint32_t> consecutiveAcquireFailures_{0};
    std::atomic<int32_t> lastAcquireHr_{0};
    std::atomic<uint64_t> deliveredFrameCount_{0};
    std::atomic<int64_t> deliveryOpenQpc_{0};
    std::atomic<bool> separatePointerVisible_{true};
    std::atomic<bool> cursorEmbeddedInFrames_{false};
    std::atomic<uint64_t> pointerStateTransitions_{0};
    mutable std::mutex pointerStateMutex_;
    ce::cursor::SourcePointerObservation pointerState_;
};
