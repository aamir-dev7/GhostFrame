#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "common/capture/cursor_capture_state.h"
#include "common/capture/frame_queue.h"
#include "common/ipc/media_finalization.h"
#include "common/ipc/shared_defs.h"
#include "common/ipc/shared_memory_ref.h"
#include "common/logging/logging.h"
#include "common/platform/atomic_shared_owner.h"
#include "mediaengine/engine/mediaengine_abi.h"

#include "inject_source_read.h"
#include "thread_scope.h"
#include "wgc_capture.h"

struct WgcRuntimeLogSnapshot {
    std::atomic<bool> hasPoolEvidence{false};
    std::atomic<uint32_t> sourceFramePoolBuffers{0};
    std::atomic<uint32_t> copyPoolSlots{0};
    std::atomic<uint32_t> budgetSurfaces{0};
    std::atomic<uint32_t> syncFrames{0};
    std::atomic<uint32_t> extraFrames{0};
    std::atomic<uint32_t> retainedCap{0};
    std::atomic<uint32_t> reservedFreeSlots{0};
    std::atomic<uint32_t> safetySlots{0};
    std::atomic<uint32_t> sourceFormat{0};
    std::atomic<uint32_t> retainedFormat{0};
    std::atomic<uint32_t> compactRetained{0};
    std::atomic<uint64_t> estimatedVramBytes{0};
    std::atomic<uint64_t> sourceBudgetBytes{0};
    std::atomic<uint64_t> copyBudgetBytes{0};
    std::atomic<uint64_t> sourceSurfaceBytes{0};
    std::atomic<uint64_t> copySurfaceBytes{0};
    std::atomic<int64_t> lastConvertUs{0};
    std::atomic<uint32_t> poolLeasedMax{0};
    std::atomic<uint32_t> poolFreeMin{UINT32_MAX};
    std::atomic<uint32_t> poolSaturatedDrops{0};
    std::atomic<uint32_t> poolOverwritePrevented{0};
    std::atomic<uint32_t> poolLeaseMismatches{0};
    std::atomic<uint32_t> duplicateTimestampsSeen{0};
    std::atomic<uint32_t> duplicateTimestampsSkipped{0};

    void Reset() {
        hasPoolEvidence.store(false, std::memory_order_relaxed);
        sourceFramePoolBuffers.store(0, std::memory_order_relaxed);
        copyPoolSlots.store(0, std::memory_order_relaxed);
        budgetSurfaces.store(0, std::memory_order_relaxed);
        syncFrames.store(0, std::memory_order_relaxed);
        extraFrames.store(0, std::memory_order_relaxed);
        retainedCap.store(0, std::memory_order_relaxed);
        reservedFreeSlots.store(0, std::memory_order_relaxed);
        safetySlots.store(0, std::memory_order_relaxed);
        sourceFormat.store(0, std::memory_order_relaxed);
        retainedFormat.store(0, std::memory_order_relaxed);
        compactRetained.store(0, std::memory_order_relaxed);
        estimatedVramBytes.store(0, std::memory_order_relaxed);
        sourceBudgetBytes.store(0, std::memory_order_relaxed);
        copyBudgetBytes.store(0, std::memory_order_relaxed);
        sourceSurfaceBytes.store(0, std::memory_order_relaxed);
        copySurfaceBytes.store(0, std::memory_order_relaxed);
        lastConvertUs.store(0, std::memory_order_relaxed);
        poolLeasedMax.store(0, std::memory_order_relaxed);
        poolFreeMin.store(UINT32_MAX, std::memory_order_relaxed);
        poolSaturatedDrops.store(0, std::memory_order_relaxed);
        poolOverwritePrevented.store(0, std::memory_order_relaxed);
        poolLeaseMismatches.store(0, std::memory_order_relaxed);
        duplicateTimestampsSeen.store(0, std::memory_order_relaxed);
        duplicateTimestampsSkipped.store(0, std::memory_order_relaxed);
    }
};

struct MediaSessionState {
    std::atomic<bool> running{true};
    std::atomic<bool> recording{false};
    // A hidden encode session that keeps the instant-replay ring filled.
    std::atomic<bool> standby{false};
    std::atomic<bool> recordingEverStarted{false};
    std::atomic<bool> recordingUsesVfr{false};
    std::atomic<bool> drainOutstandingCfrTicks{false};
    std::atomic<bool> privacyFailClosedStopRequested{false};
    std::atomic<int64_t> cfrDrainStopQpc{0};
    std::atomic<bool> useScreenGrab{false};
    std::atomic<bool> preferScreenGrab{false};
    bool audioOnly = false;
    std::atomic<bool> autoWgcFallbackArmed{false};
    std::string recordingManifestLogPath;
    std::string recordingId;
    std::shared_ptr<ce::log::Sink> logSink;
    MediaEngineHandle engine{};
    std::atomic<bool> engineLogEnabled{false};

    bool ownsProcess = true;
    bool processTuning = true;
    DWORD priorityClassBeforeTuning = 0;
    std::atomic<bool> loggedPriorityLeftToClient{false};

    std::atomic<bool> encoderRunning{false};
    std::atomic<bool> isEncoderBottlenecked{false};
    std::thread encoderThread;
    QueuedFrame lastFrame;
    bool hasLastFrame = false;

    FrameQueue frameQueue{32};
    std::mutex standbyWgcFrameMutex;
    QueuedFrame standbyWgcFrame;
    bool hasStandbyWgcFrame = false;
    std::atomic<bool> retainStandbyWgcFrameForHandoff{false};

    ce::AtomicSharedOwner<WGCCapture> wgcCap;
    std::atomic<uint64_t> wgcSourceEpoch{0};
    std::atomic<bool> injectCaptureRunning{false};
    std::atomic<bool> injectCaptureShutdown{false};
    std::atomic<bool> injectSessionReset{true};
    std::thread injectCaptureThread;
    HANDLE injectFrameReadyEvent = NULL;
    HANDLE injectCaptureShutdownEvent = NULL;
    std::atomic<bool> wgcCaptureRunning{false};
    std::atomic<bool> wgcCaptureShutdown{false};
    std::thread wgcCaptureThread;
    std::atomic<bool> injectDeliveredFirstFrame{false};
    std::atomic<bool> rejectInjectFrames{false};
    std::atomic<uint32_t> wgcProducerTargetFps{0};
    ce::cursor::Timeline wgcCursorTimeline{8192};
    ce::cursor::Timeline injectCursorTimeline{1024};
    std::atomic<uint64_t> dxgiCursorTimelinePublished{0};
    std::mutex wgcCursorPublicationMutex;
    std::atomic<bool> dupCursorSuppressionActive{false};
    InjectSourceReadReleaseQueue injectSourceReadReleases;
    std::atomic<uint32_t> sourceLossHealthFlags{0};

    HANDLE hMapFile = NULL;
    ce::SharedMemoryRef pSharedMem;
    SharedMemoryLayout* liveSharedMem = nullptr;
    std::unique_ptr<SharedMemoryLayout> detachedSharedMem;
    HANDLE hMapShmem = NULL;
    ShmemBuffer* pShmem = nullptr;

    std::atomic<uint32_t> recordingHealthFlags{0};
    std::atomic<uint32_t> recordingTimelineDebtMs{0};
    std::atomic<uint32_t> recordingPeakTimelineDebtMs{0};
    std::atomic<uint32_t> recordingCapacityAttributedDebtMs{0};
    std::atomic<uint64_t> injectDeferredFrames{0};
    std::atomic<uint32_t> injectBufferedTrimmedFrames{0};
    std::atomic<uint32_t> injectCadenceDroppedFrames{0};
    std::atomic<uint64_t> activePathMismatchFramesDiscarded{0};
    WgcRuntimeLogSnapshot wgcRuntimeLogSnapshot;
    std::string avSyncConfidence = "low";
    std::string avSyncReason = "not_measured";
    bool avSyncUsedAudioProbe = false;
    double autoDetectedRenderLatencyMs = -1.0;
    bool renderLatencyMeasureAttempted = false;
    bool legacyAudioLatencyCacheCleanupAttempted = false;
    std::mutex legacyAudioLatencyCacheCleanupMutex;

    ce::media_result::Slot* resultSlot = nullptr;
    ce::media_result::Result lastFinalization;

    bool lastUseEncoderTextures = false;
    uint32_t localReadIdx = 0;
    bool receivedFirstFrame = false;
    DWORD injectModeStartTime = 0;
    bool sessionInitialized = false;
    bool sharedTexturesCreated = false;
    uint64_t retiredPullFrameDrops = 0;
    int64_t lastWgcSrcQpc = 0;
    uint64_t freshEncodeRecoveryCount = 0;
    uint32_t wgcCapacityLimitedStreakSeconds = 0;
    int64_t lastInjectTimestamp = 0;
    uint64_t staleTransportDrops = 0;
    std::atomic<uint32_t> mismatchCount{0};
    DWORD cursorWindowPid = 0;
    HWND cursorWindow = NULL;
    std::atomic<int64_t> lastWgcTimestamp{0};
    std::atomic<uint64_t> staleEpochDrops{0};
    std::atomic<uint32_t> retainedWithRead{0};
    std::atomic<bool> firstDeferLogged{false};
    std::atomic<uint64_t> acceptedFreshOutputs{0};
    std::atomic<uint64_t> acceptedTotalOutputs{0};
};

MediaSessionState& MediaState();

class MediaSessionBinding {
public:
    explicit MediaSessionBinding(MediaSessionState& state);
    ~MediaSessionBinding();
    MediaSessionBinding(const MediaSessionBinding&) = delete;
    MediaSessionBinding& operator=(const MediaSessionBinding&) = delete;

private:
    MediaSessionState* previous_;
    ce::log::SinkScope sinkScope_;
};

class MediaProcessDefaultScope {
public:
    explicit MediaProcessDefaultScope(MediaSessionState& state);
    ~MediaProcessDefaultScope();
    MediaProcessDefaultScope(const MediaProcessDefaultScope&) = delete;
    MediaProcessDefaultScope& operator=(const MediaProcessDefaultScope&) = delete;

private:
    MediaSessionState* previous_;
};

ce::ThreadScope MediaSessionScope(MediaSessionState& state);

void NameMediaThread(const char* purpose);
