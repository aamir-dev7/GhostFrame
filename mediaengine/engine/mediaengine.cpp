#include "mediaengine_internal.h"
#include "mediaengine_handles.h"
#include "submission_transaction.h"
#include "mediaengine/engine/av_log_open_capture.h"
#include "mediaengine/mux/recording_recovery.h"

#include <libavutil/log.h>
#include <cstring>

extern "C" {

static std::atomic<LogCallback> g_LogCallback{nullptr};

#if defined(__GNUC__) || defined(__clang__)
void DLL_Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#endif

void DLL_Log(const char* fmt, ...) {
    const MediaEngineLogRoute route = CurrentMediaEngineLogRoute();
    LogCallback processCallback = g_LogCallback.load(std::memory_order_acquire);
    if (!route.callback && !processCallback)
        return;
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    if (route.callback)
        route.callback(route.context, buffer);
    else
        processCallback(buffer);
}

}

namespace {

void GhostFrameAvLogCallback(void* avcl, int level, const char* fmt, va_list args) {
    if (level == AV_LOG_QUIET)
        return;
    const bool emitToLog = (level <= av_log_get_level());
    const bool captureOpenDebug =
        !emitToLog && level <= AV_LOG_DEBUG && ce::media::ScopedAvOpenDebugCapture::HasActiveCapture();
    if (!emitToLog && !captureOpenDebug)
        return;

    char line[1024];
    int printPrefix = 1;
    const int written = av_log_format_line2(avcl, level, fmt, args, line, static_cast<int>(sizeof(line)), &printPrefix);
    if (written <= 0)
        return;
    line[sizeof(line) - 1] = '\0';

    std::string message(line);
    while (!message.empty() && (message.back() == '\n' || message.back() == '\r'))
        message.pop_back();
    if (message.empty())
        return;

    if (captureOpenDebug) {
        ce::media::ScopedAvOpenDebugCapture::TryRecordForCurrentThread(
            ce::privacy::RedactStreamEndpointsForLog(message));
        return;
    }

    static std::atomic<uint32_t> s_count{0};
    const uint32_t seen = s_count.fetch_add(1, std::memory_order_relaxed) + 1;
    const bool boundedAacDiagnostic = fmt && std::strncmp(fmt, "AAC NMR ", 8) == 0;
    if (!boundedAacDiagnostic && seen > 200 && (seen % 500) != 0)
        return;

    DLL_Log("[ffmpeg] %s", ce::privacy::RedactStreamEndpointsForLog(message).c_str());
}

void InstallAvLogCallback() {
    av_log_set_callback(GhostFrameAvLogCallback);
    static std::once_flag once;
    std::call_once(once, [] { DLL_Log("[Media] libav diagnostics routed into the session log (endpoints redacted)"); });
}

}

extern "C" {

MEDIAENGINE_API void MediaEngine_SetLogCallback(LogCallback callback) {
    InstallAvLogCallback();
    g_LogCallback.store(callback, std::memory_order_release);
    DLL_Log("MediaEngine Logging Initialized");
}

MEDIAENGINE_API bool MediaEngine_GetBuildIdentity(ce::build_identity::Record* identity) {
    return ce::build_identity::Publish(identity);
}

MEDIAENGINE_API bool MediaEngine_Create(const MediaEngineCreateDesc* desc, MediaEngineHandle* out) {
    if (!out)
        return false;
    *out = 0;
    if (!desc || desc->structSize != sizeof(MediaEngineCreateDesc))
        return false;
    auto instance = std::make_unique<MediaEngineInstance>();
    instance->logRoute = MediaEngineLogRoute{desc->logCallback, desc->logContext};
    if (desc->roleHostPath)
        instance->roleHostPath = desc->roleHostPath;
    const MediaEngineHandle handle = RegisterMediaEngineInstance(std::move(instance));
    if (!handle)
        return false;
    *out = handle;
    return true;
}

MEDIAENGINE_API void MediaEngine_Destroy(MediaEngineHandle engine) {
    std::unique_ptr<MediaEngineInstance> instance = RetireMediaEngineInstance(engine);
    if (!instance) {
        DLL_Log("[MediaEngine] Destroy refused: handle 0x%llx is zero, unknown or already destroyed",
                static_cast<unsigned long long>(engine));
        return;
    }
    MediaEngineLogRouteScope route(instance->logRoute);
    std::lock_guard<std::recursive_mutex> apiLock(instance->apiMutex);
    if (instance->engine)
        instance->engine->StopRecording();
    instance->engine.reset();
    instance->ReleaseSharedDevice();
}

MEDIAENGINE_API bool MediaEngine_Init(MediaEngineHandle engine, const AppConfig* config) {
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    DLL_Log("[Media] MediaEngine_Init Called. Version: %s (Built: %s)", GetCaptureVersion(), GetBuildTimestamp());
    InstallAvLogCallback();
    if (!instance.engine) {
        instance.engine = std::make_unique<MediaEngine>(instance);
    }
    if (instance.pendingAudioOnly) {
        instance.engine->SetAudioOnly(true);
        instance.pendingAudioOnly = false;
        DLL_Log("[Media] MediaEngine_Init: audio-only mode enabled");
    }
    return instance.engine->Init(config);
}

MEDIAENGINE_API bool MediaEngine_StartRecording(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine)
        return instance.engine->StartRecording();
    return false;
}

MEDIAENGINE_API void MediaEngine_ReloadConfig(MediaEngineHandle engine, const AppConfig* config) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine)
        instance.engine->ReloadConfig(config);
}

MEDIAENGINE_API void MediaEngine_SetActiveScreenGrab(MediaEngineHandle engine, bool activeScreenGrab) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine)
        instance.engine->SetActiveScreenGrab(activeScreenGrab);
}

MEDIAENGINE_API void MediaEngine_SetWgcStartupExtraDelayQpc(MediaEngineHandle engine, int64_t delayQpc) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine)
        instance.engine->SetWgcStartupExtraDelayQpc(delayQpc);
}

MEDIAENGINE_API void MediaEngine_SetScreenGrabLatencyReductionQpc(MediaEngineHandle engine, int64_t reductionQpc) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine)
        instance.engine->SetScreenGrabLatencyReductionQpc(reductionQpc);
}

MEDIAENGINE_API void MediaEngine_SetAudioOnly(MediaEngineHandle engine, bool audioOnly) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    instance.pendingAudioOnly = audioOnly;
    if (instance.engine)
        instance.engine->SetAudioOnly(audioOnly);
}

MEDIAENGINE_API bool MediaEngine_StopRecording(MediaEngineHandle engine, bool cancelUncommittedVideo) {
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    return instance.engine ? instance.engine->StopRecording(cancelUncommittedVideo) : false;
}

MEDIAENGINE_API uint32_t MediaEngine_GetLastOutputDegradedFlags(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    if (!lease)
        return 0u;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    return instance.engine ? instance.engine->GetLastOutputDegradedFlags() : 0u;
}

MEDIAENGINE_API uint32_t MediaEngine_GetLastOutputPath(MediaEngineHandle engine, char* buffer, uint32_t capacity) {
    MediaEngineLease lease(engine);
    if (!lease)
        return 0u;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    return instance.engine ? instance.engine->CopyLastOutputPath(buffer, capacity) : 0u;
}

MEDIAENGINE_API void MediaEngine_ReleaseEncoderTextures(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    if (lease)
        lease->encoderTextures.Release("host request");
}

MEDIAENGINE_API bool MediaEngine_MeasureRenderEndpointLatency(const char* cacheDir, bool forceRemeasure,
                                                              void* latencyChannel, double* outLatencyMs) {
    const std::string dir = cacheDir ? cacheDir : "";
    const ce::audio::RenderLatencyProbeResult r = ce::audio::MeasureRenderEndpointLatency(
        dir, forceRemeasure, ce::audio::AcceptRenderLatencyChannel(latencyChannel));
    if (!r.ok) {
        return false;
    }
    if (outLatencyMs) {
        *outLatencyMs = r.latencyMs;
    }
    return true;
}

MEDIAENGINE_API int MediaEngine_RecoverRecording(const wchar_t* stagingPath, wchar_t* outputPath,
                                                 uint32_t outputCapacity, int64_t* endUs, const volatile long* cancel) {
    if (outputPath && outputCapacity > 0)
        outputPath[0] = L'\0';
    if (!stagingPath || !*stagingPath)
        return static_cast<int>(ce::media::RecoveryOutcome::kMissing);
    const ce::media::RecoveryReport report = ce::media::RecoverInterruptedRecording(stagingPath, cancel);
    const std::wstring output = report.output.wstring();
    if (outputPath && outputCapacity > output.size()) {
        output.copy(outputPath, output.size());
        outputPath[output.size()] = L'\0';
    }
    if (endUs)
        *endUs = report.endUs;
    return static_cast<int>(report.outcome);
}

MEDIAENGINE_API bool MediaEngine_CanRepeatLastFrame(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine) {
        return instance.engine->CanRepeatLastFrame();
    }
    return false;
}

MEDIAENGINE_API void MediaEngine_ResetRepeatFrameCache(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine) {
        instance.engine->ResetRepeatFrameCache();
    }
}

MEDIAENGINE_API bool MediaEngine_PrepareFrameD3D11(MediaEngineHandle engine, void* texture, uint32_t width,
                                                   uint32_t height, bool isHDR) {
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine) {
        return instance.engine->PrepareFrameD3D11(texture, width, height, isHDR);
    }
    return false;
}

MEDIAENGINE_API bool MediaEngine_PrepareInjectVideo(MediaEngineHandle engine, int32_t luidLow, int32_t luidHigh,
                                                    uint32_t width, uint32_t height, uint32_t format, bool isHDR) {
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine) {
        return instance.engine->PrepareInjectVideo(luidLow, luidHigh, width, height, format, isHDR);
    }
    return false;
}

MEDIAENGINE_API bool MediaEngine_SubmitFrameWithResultV1(MediaEngineHandle engine, const VideoFrameSubmissionDesc* desc,
                                                         ce::media::FrameSubmissionResultV1* result) {
    if (!desc)
        return false;
    return ce::media::detail::PublishSubmissionResult(result, [&] {
        MediaEngineLease lease(engine);
        if (!lease)
            return ce::media::UnacceptedSubmission(false);
        MediaEngineInstance& instance = *lease;
        std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
        return instance.engine ? instance.engine->SubmitInjectFrame(*desc) : ce::media::UnacceptedSubmission(false);
    });
}

MEDIAENGINE_API bool MediaEngine_SubmitFrameD3D11WithResultV1(MediaEngineHandle engine,
                                                              const D3D11FrameSubmissionDesc* desc,
                                                              ce::media::FrameSubmissionResultV1* result) {
    if (!desc)
        return false;
    return ce::media::detail::PublishSubmissionResult(result, [&] {
        MediaEngineLease lease(engine);
        if (!lease)
            return ce::media::UnacceptedSubmission(false);
        MediaEngineInstance& instance = *lease;
        std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
        return instance.engine ? instance.engine->SubmitD3D11Frame(*desc) : ce::media::UnacceptedSubmission(false);
    });
}

MEDIAENGINE_API bool MediaEngine_RepeatLastFrameWithResultV1(MediaEngineHandle engine, int64_t timestamp,
    int64_t timelineElapsedUs, const ce::cursor::CaptureState* cursorState,
    ce::media::FrameSubmissionResultV1* result) {
    return ce::media::detail::PublishSubmissionResult(result, [&] {
        MediaEngineLease lease(engine);
        if (!lease)
            return ce::media::UnacceptedSubmission(false, false);
        MediaEngineInstance& instance = *lease;
        std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
        return instance.engine ? instance.engine->SubmitRepeat(timestamp, timelineElapsedUs, cursorState)
                               : ce::media::UnacceptedSubmission(false, false);
    });
}

MEDIAENGINE_API bool MediaEngine_CreateSharedCaptureTextures(MediaEngineHandle engine, uint32_t width, uint32_t height,
                                                             uint32_t format, SharedMemoryLayout* sharedMem) {
    MediaEngineLease lease(engine);
    if (!lease || !sharedMem)
        return false;
    const ce::media::EncoderTextureRequest request{width, height, format, sharedMem->GetLuidLowPart(),
                                                   sharedMem->GetLuidHighPart()};
    return lease->encoderTextures.Ensure(request, sharedMem);
}

MEDIAENGINE_API int64_t MediaEngine_GetLastFrameEncodeTimeUs(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    return lease ? lease->lastVideoEncodeUs.load(std::memory_order_relaxed) : 0;
}

MEDIAENGINE_API void MediaEngine_SetSharedMem(MediaEngineHandle engine, void* pSharedMem, void* pShmem) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    const uint64_t generation = instance.recordingMemory.Retarget(
        static_cast<SharedMemoryLayout*>(pSharedMem), static_cast<ShmemBuffer*>(pShmem));
    if (generation != 0)
        DLL_Log("[RecordingMemory] Shared-state route committed generation=%llu bound=%d",
                static_cast<unsigned long long>(generation), pSharedMem ? 1 : 0);
    if (pSharedMem) {
        std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
        if (instance.engine && instance.engine->videoEnc) {
            instance.engine->videoEnc->PublishEncoderSelectionState();
        }
    }
}

MEDIAENGINE_API bool MediaEngine_DetachSharedMem(MediaEngineHandle engine, const void* live, void* detached) {
    MediaEngineLease lease(engine);
    if (!lease || !live || !detached || live == detached)
        return false;
    const uint64_t generation = lease->recordingMemory.Detach(
        *static_cast<const SharedMemoryLayout*>(live), *static_cast<SharedMemoryLayout*>(detached));
    if (generation != 0)
        DLL_Log("[RecordingMemory] Detached snapshot committed generation=%llu",
                static_cast<unsigned long long>(generation));
    return true;
}

MEDIAENGINE_API int64_t MediaEngine_GetLastFrameFenceWaitUs(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    return lease ? lease->lastVideoFenceWaitUs.load(std::memory_order_relaxed) : 0;
}

MEDIAENGINE_API bool MediaEngine_GetMuxFlowSnapshotV1(MediaEngineHandle engine,
                                                      ce::media::MuxFlowSnapshotV1* snapshot) {
    if (!snapshot || snapshot->size != sizeof(ce::media::MuxFlowSnapshotV1)) {
        return false;
    }
    MediaEngineLease lease(engine);
    if (!lease) {
        *snapshot = ce::media::MuxFlowSnapshotV1{};
        return true;
    }
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    *snapshot = instance.engine ? instance.engine->GetMuxFlowSnapshot() : ce::media::MuxFlowSnapshotV1{};
    return true;
}

MEDIAENGINE_API bool MediaEngine_TakeInjectSourceReadToken(MediaEngineHandle engine, uint64_t* sequence) {
    if (!sequence)
        return false;
    *sequence = 0;
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    return instance.engine && instance.engine->TakeInjectSourceReadToken(sequence);
}

MEDIAENGINE_API bool MediaEngine_IsInjectSourceReadComplete(MediaEngineHandle engine, uint64_t sequence) {
    MediaEngineLease lease(engine);
    return lease && lease->injectSourceReads.IsComplete(sequence);
}

MEDIAENGINE_API void MediaEngine_SetInjectSourceReadWakeEvent(MediaEngineHandle engine, HANDLE event) {
    MediaEngineLease lease(engine);
    if (lease)
        lease->injectSourceReads.SetWakeEvent(event);
}

MEDIAENGINE_API bool MediaEngine_FinishInjectSourceReads(MediaEngineHandle engine, uint32_t timeoutMs) {
    MediaEngineLease lease(engine);
    if (!lease)
        return true;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    return !instance.engine || instance.engine->FinishInjectSourceReads(timeoutMs);
}

MEDIAENGINE_API int32_t MediaEngine_QueryInjectFrameCopyCompletion(MediaEngineHandle engine, uint64_t fenceHandle,
                                                                   uint64_t fenceValue, uint32_t sourcePid,
                                                                   uint32_t transportGeneration) {
    MediaEngineLease lease(engine);
    if (!lease)
        return -1;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine) {
        return instance.engine->QueryInjectFrameCopyCompletion(reinterpret_cast<HANDLE>(fenceHandle), fenceValue,
                                                               sourcePid, transportGeneration);
    }
    return -1;
}

MEDIAENGINE_API void MediaEngine_SetInjectTransportGeneration(MediaEngineHandle engine,
                                                              uint32_t transportGeneration) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine) {
        instance.engine->SetInjectTransportGeneration(transportGeneration);
    }
}

bool MediaEngine::PrewarmStartupEncoder() {
    std::lock_guard<std::recursive_mutex> lock(muxMutex);
    if (audioOnly || recording)
        return true;
    return videoEnc && videoEnc->PrewarmStartupAutoEncoder();
}

MEDIAENGINE_API ID3D11Device* MediaEngine_GetD3D11Device(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    if (!lease)
        return nullptr;
    ID3D11Device* device = lease->GetSharedDevice();
    if (device) {
        std::lock_guard<std::recursive_mutex> apiLock(lease->apiMutex);
        if (lease->engine) {
            lease->engine->PrewarmStartupEncoder();
        }
    }
    return device;
}

MEDIAENGINE_API bool MediaEngine_PrewarmStartupEncoder(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    return instance.engine ? instance.engine->PrewarmStartupEncoder() : false;
}

MEDIAENGINE_API void MediaEngine_ReleaseSharedD3D11Device(MediaEngineHandle engine) {
    MediaEngineLease lease(engine);
    if (lease)
        lease->ReleaseSharedDevice();
}

MEDIAENGINE_API void MediaEngine_LockD3D11(MediaEngineHandle engine) {
    if (MediaEngineInstance* instance = HoldPipeline(engine))
        instance->d3d11Mutex.lock();
}

MEDIAENGINE_API void MediaEngine_UnlockD3D11(MediaEngineHandle engine) {
    MediaEngineInstance* instance = HeldPipeline(engine);
    if (!instance)
        return;
    instance->d3d11Mutex.unlock();
    ReleasePipelineHold(engine);
}

MEDIAENGINE_API void MediaEngine_SetSourcePrefers10Bit(MediaEngineHandle engine, bool prefer10Bit) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine)
        instance.engine->SetSourcePrefers10BitHint(prefer10Bit);
}

MEDIAENGINE_API void MediaEngine_SetCursorCompositionSuppressed(MediaEngineHandle engine, bool suppressed) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine)
        instance.engine->SetCursorCompositionSuppressedHint(suppressed);
}

MEDIAENGINE_API bool MediaEngine_SaveReplay(MediaEngineHandle engine, const char* outputPath) {
    if (!outputPath || !*outputPath)
        return false;
    MediaEngineLease lease(engine);
    if (!lease)
        return false;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (!instance.engine || !instance.engine->videoEnc)
        return false;
    std::string error;
    if (!instance.engine->videoEnc->SaveInstantReplay(outputPath, &error)) {
        DLL_Log("[MediaEngine] SaveReplay failed: %s", error.c_str());
        return false;
    }
    DLL_Log("[MediaEngine] Saved Instant Replay -> %s", outputPath);
    return true;
}

void MediaEngine::SetPaused(bool paused, int64_t pausedUs) {
    if (paused) {
        audioPaused.store(true, std::memory_order_release);
        return;
    }

    std::lock_guard<std::recursive_mutex> lock(muxMutex);
    if (pausedUs > 0) {
        const int64_t pausedQpcTicks = (qpcFreq > 0) ? ((pausedUs * qpcFreq) / 1000000LL) : 0;
        if (pausedQpcTicks > 0) {
            submissionTiming.ShiftOnResume(ce::time::QpcTicks{pausedQpcTicks});
        }
        if (recordingStartTime.time_since_epoch().count() > 0) {
            recordingStartTime += std::chrono::microseconds(pausedUs);
        }
        recordingStartSystemQPCMs += (pausedUs / 1000);
        recordingStartSystemQpc100ns += (pausedUs * 10);
    }
    if (videoEnc) {
        videoEnc->RequestResumeKeyframe();
    }
    audioPaused.store(false, std::memory_order_release);
}

MEDIAENGINE_API void MediaEngine_SetPaused(MediaEngineHandle engine, bool paused, int64_t pausedUs) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine) {
        instance.engine->SetPaused(paused, pausedUs);
    }
}

MEDIAENGINE_API void MediaEngine_SetReplayOnly(MediaEngineHandle engine, bool enabled) {
    MediaEngineLease lease(engine);
    if (!lease)
        return;
    MediaEngineInstance& instance = *lease;
    std::lock_guard<std::recursive_mutex> apiLock(instance.apiMutex);
    if (instance.engine && instance.engine->videoEnc) {
        instance.engine->videoEnc->SetReplayOnly(enabled);
    }
}

}
