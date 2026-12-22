#pragma once

#include <d3d11.h>
#include <stdint.h>
#include <windows.h>
#include "mediaengine/engine/mediaengine_abi.h"
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "common/capture/cursor_capture_state.h"
#include "common/capture/wgc_pool_lease.h"
#include "thread_scope.h"

struct ID3D11Texture2D;
struct IGraphicsCaptureSession;

struct WGCCapturedFrame {
    ID3D11Texture2D* texture = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    int64_t timestamp = 0;
    int64_t rawTimestamp = 0;
    bool isHDR = false;
    bool cursorEmbedded = false;
    ce::cursor::SourcePointerObservation cursorObservation;
    int32_t captureLeft = 0;
    int32_t captureTop = 0;
    bool duplicateSourceTimestamp = false;
    uint32_t sourceFrameSpan = 1;
    uint64_t sourceEpoch = 0;
    uint32_t poolSlot = std::numeric_limits<uint32_t>::max();
    uint64_t poolGeneration = 0;
    WgcPoolSlotLease poolLease;
};

class WGCCapture {
public:
    WGCCapture();
    ~WGCCapture();

    static bool IsSupported();

    static bool IsHdrOutputColorSpace(int colorSpace);

    static bool QueryOutputDesc1ForMonitor(HMONITOR monitor, struct DXGI_OUTPUT_DESC1& desc1);

    bool Init(ID3D11Device* device);

    bool InitForWindow(ID3D11Device* device, void* hwnd);

    bool InitForMonitor(ID3D11Device* device, void* hmonitor);

    bool InitForMonitorDuplication(ID3D11Device* device, void* hmonitor);

    bool IsUsingDesktopDuplication() const;

    uint64_t GetDuplicationAcquireTimeoutCount() const;
    uint64_t GetDuplicationAccumulatedMissedFrameCount() const;
    uint64_t GetDuplicationPointerUpdateCount() const;
    uint64_t GetDuplicationForwardedPointerUpdateCount() const;

    bool IsDuplicationCursorEmbedded() const;
    bool IsDuplicationSeparatePointerVisible() const;
    uint64_t GetDuplicationPointerStateTransitionCount() const;

    bool StartCapture();
    void StopCapture();
    bool IsCapturing() const {
        return capturing_;
    }

    uint32_t GetWidth() const {
        return width_;
    }
    uint32_t GetHeight() const {
        return height_;
    }

    bool GetNextFrame(WGCCapturedFrame& frame);

    size_t DrainPendingFrames(std::vector<WGCCapturedFrame>& frames, size_t maxFrames = 0);

    void SetCaptureCursor(bool enabled);

    void SetMediaPipeline(MediaEngineHandle engine);

    bool GetCaptureOrigin(int32_t& left, int32_t& top) const;

    std::atomic<uint32_t> droppedFrames{0};

    void ResetStats();

    HANDLE GetFrameArrivedEvent() const;

    void SetSourceEpoch(uint64_t sourceEpoch);
    uint64_t GetSourceEpoch() const;

    void SetDirectFrameCallback(
        std::function<void(ID3D11Texture2D*, uint32_t, uint32_t, int64_t, int64_t, bool, bool, bool,
                           const ce::cursor::SourcePointerObservation&, int32_t, int32_t, uint64_t, WgcPoolSlotLease&&,
                           uint32_t)>
            callback);
    void SetDirectCursorCallback(
        std::function<void(const ce::cursor::SourcePointerObservation&, int32_t, int32_t, uint32_t, uint32_t,
                           uint64_t)>
            callback);

    void SetCallbackScope(ce::ThreadScope scope);

    uint32_t GetCallbackFrameCount() const;

    uint32_t GetInputFrameCount() const;

    int64_t GetLastCopyTimeUs() const;

    int64_t GetSourceIntervalAvgUs() const;
    int64_t GetSourceJitterAvgUs() const;
    int64_t GetSourceJitterMaxUs() const;
    int64_t GetSourceToCopyLatencyAvgUs() const;
    int64_t GetSourceToCopyLatencyMaxUs() const;
    uint32_t GetDeliveredRatePerSec() const;
    uint32_t GetDeliveredMin250Fps() const;
    uint32_t GetDeliveredMin500Fps() const;
    uint32_t GetInputMin250Fps() const;
    uint32_t GetInputMin500Fps() const;

    uint32_t GetPacingSkipCount() const;
    uint32_t GetThrottleSkipCount() const;
    uint32_t GetStaleSkipCount() const;
    uint32_t GetStaleDuplicateTimestampCount() const;
    uint32_t GetStaleOutOfOrderTimestampCount() const;
    uint32_t GetCursorOnlySkipCount() const;
    uint32_t GetPoolDropCount() const;
    uint32_t GetNormalizedDuplicateTimestampCount() const;
    uint32_t GetDuplicateTimestampSkipCount() const;
    uint32_t GetKeyedMutexAcquireFailCount() const;
    uint32_t GetKeyedMutexReleaseFailCount() const;
    uint32_t GetKeyedMutexAbandonedReclaimCount() const;
    uint32_t GetSplitDeviceFlushCount() const;
    uint32_t GetSplitDeviceFlushSkippedCount() const;
    uint32_t GetPoolSlotFastRewriteCount() const;
    int64_t GetLastPoolSlotRewriteUs() const;
    uint32_t GetPoolSlotFreeCurrentCount() const;
    uint32_t GetPoolSlotLeasedMaxCount() const;
    uint32_t GetPoolSlotFreeMinCount() const;
    uint32_t GetPoolSlotOverwritePreventedCount() const;
    uint32_t GetPoolSaturatedDropCount() const;
    uint32_t GetPoolLeaseMismatchCount() const;
    int64_t GetCallbackGapAvgUs() const;
    int64_t GetCallbackGapMaxUs() const;
    int64_t GetCallbackProcessAvgUs() const;
    int64_t GetCallbackProcessMaxUs() const;
    uint32_t GetCallbackDrainMaxCount() const;
    bool IsUsingDedicatedCaptureDevice() const;
    uint32_t GetTexturePoolSlotCount() const;
    uint32_t GetSourceFramePoolBufferCount() const;
    uint32_t GetSmoothnessBudgetSurfaceCount() const;
    uint32_t GetSmoothnessSyncFrameCount() const;
    uint32_t GetSmoothnessSafetySlotCount() const;
    uint32_t GetSmoothnessRetainedFrameCount() const;
    uint32_t GetSmoothnessRetainedFrameCap() const;
    uint32_t GetSmoothnessReservedFreeSlotCount() const;
    uint64_t GetSmoothnessEstimatedVramBytes() const;
    uint64_t GetSmoothnessSourceEstimatedVramBytes() const;
    uint64_t GetSmoothnessCopyEstimatedVramBytes() const;
    uint64_t GetSmoothnessSourceBytesPerSurface() const;
    uint64_t GetSmoothnessCopyBytesPerSurface() const;
    uint32_t GetSmoothnessSourceDxgiFormat() const;
    uint32_t GetSmoothnessCopyDxgiFormat() const;
    bool IsCompactRetainedCopyActive() const;
    int64_t GetLastPoolConvertTimeUs() const;
    uint32_t GetIngressAcceptedCount() const;
    uint32_t GetIngressDecimatedCount() const;
    uint32_t GetIngressAcceptedLowWaterCount() const;
    uint32_t GetIngressAcceptedRecoveryCount() const;
    uint32_t GetIngressAcceptedSourceBelowCount() const;
    uint32_t GetIngressAcceptedHealthyCount() const;
    uint32_t GetIngressAcceptedUniformPlayoutSoftReserveCount() const;
    uint32_t GetIngressAcceptedUniformPlayoutCreditCount() const;
    uint32_t GetIngressDecimatedSoftReserveCount() const;
    uint32_t GetIngressDecimatedHardReserveCount() const;
    uint32_t GetIngressDecimatedCreditCount() const;
    uint32_t GetIngressSoftReservePressureCount() const;
    uint32_t GetIngressHardReservePressureCount() const;
    uint32_t GetIngressRetainedFrameCount() const;
    uint32_t GetIngressRetainedFrameCap() const;
    uint32_t GetIngressLowWaterFrameCount() const;
    uint32_t GetIngressAdmissionReasonCode() const;

    void SetTargetFps(uint32_t fps);
    uint32_t GetTargetFps() const;

    void SetProducerTargetFps(uint32_t fps);
    uint32_t GetProducerTargetFps() const;

    uint32_t GetSkippedFrameCount() const;

    int32_t GetInflightCallbackCount() const;

    bool IsHighPrecisionSource() const;

    bool IsWindowTarget() const;
    bool IsTargetWindowValid() const;
    void GetTargetIdentity(HWND* hwnd, HMONITOR* hmonitor) const;
    bool NeedsReset() const;
    std::string ConsumeResetReason();

    void ForceReset();

    void SetThrottleFlag(const std::atomic<bool>* flag);

    void SetSkipSplitDeviceFlush(bool enabled);
    void SetSameDeviceCapture(bool enabled);
    void SetAllowLossyBgra8Pool(bool enabled);
    void SetRequireHighPrecisionCapture(bool enabled);
    void SetAllowDuplicationFallback(bool enabled);
    void SetSmoothnessBufferBudget(bool enabled, uint32_t outputFps, uint32_t maxMs, uint32_t vramBudgetMb,
                                   uint32_t syncDelayFrames = 0);
    void SetVideoMemoryReservationMode(const std::string& mode);
    // auto (default), sdr (force 8-bit SDR tonemap) or hdr (force high
    // precision even when the output probe cannot confirm HDR).
    void SetHdrMode(const std::string& mode);
    void SetRetainedYuvEnabled(bool enabled);
    void SetRetainedPackedP010Enabled(bool enabled);
    void SetReportsGpuMemory(bool enabled);
    void SetRetainedFramePressure(uint32_t retainedFrames, uint32_t retainedFrameCap, uint32_t lowWaterFrames,
                                  bool recovering, bool uniformPlayoutOwnsSurplus);

    void SetGpuPriority(int priority);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;

    ID3D11Device* device_ = nullptr;

    uint32_t width_ = 0;
    uint32_t height_ = 0;
    bool initialized_ = false;
    bool capturing_ = false;
    bool captureCursor_ = false;
    bool roInitialized_ = false;
};
