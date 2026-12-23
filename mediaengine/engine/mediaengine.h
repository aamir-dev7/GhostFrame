#pragma once

#ifdef MEDIAENGINE_EXPORTS
#define MEDIAENGINE_API __declspec(dllexport)
#else
#define MEDIAENGINE_API __declspec(dllimport)
#endif

#include <d3d11.h>
#include <d3d12.h>
#include "common/config/config.h"
#include "common/capture/cursor_capture_state.h"
#include "common/platform/build_identity_check.h"
#include "mediaengine_abi.h"
#include "video_frame_submission_desc.h"
#include "d3d11_frame_submission_desc.h"
#include "frame_submission_result.h"
#include "mux_flow_snapshot.h"
#include "retained_frame_desc.h"

extern "C" {

MEDIAENGINE_API void MediaEngine_SetLogCallback(LogCallback cb);
void DLL_Log(const char* fmt, ...);

MEDIAENGINE_API bool MediaEngine_GetBuildIdentity(ce::build_identity::Record* identity);

MEDIAENGINE_API int MediaEngine_RunProcessLoopbackWorker(uint64_t mappingHandle, uint64_t packetEvent,
                                                         uint64_t stopEvent, uint64_t workerGeneration,
                                                         uint32_t targetPid, const wchar_t* targetProcessName,
                                                         int sampleRate, int channels, uint32_t channelMask);
MEDIAENGINE_API int MediaEngine_RunProcessLoopbackWorkerV2(uint64_t mappingHandle, uint64_t packetEvent,
                                                           uint64_t stopEvent, uint64_t workerGeneration,
                                                           uint32_t targetPid, const wchar_t* targetProcessName,
                                                           int sampleRate, int channels, uint32_t channelMask,
                                                           uint32_t exclusionCount, const wchar_t* const* exclusions);
MEDIAENGINE_API int MediaEngine_RunProcessLoopbackWorkerV3(uint64_t mappingHandle, uint64_t packetEvent,
                                                           uint64_t stopEvent, uint64_t workerGeneration,
                                                           uint32_t targetPid, const wchar_t* targetProcessName,
                                                           int sampleRate, int channels, uint32_t channelMask,
                                                           const void* policy, uint64_t policyBytes);

MEDIAENGINE_API bool MediaEngine_Create(const MediaEngineCreateDesc* desc, MediaEngineHandle* out);
MEDIAENGINE_API void MediaEngine_Destroy(MediaEngineHandle engine);

MEDIAENGINE_API bool MediaEngine_Init(MediaEngineHandle engine, const AppConfig* config);

MEDIAENGINE_API void MediaEngine_ReloadConfig(MediaEngineHandle engine, const AppConfig* config);

MEDIAENGINE_API void MediaEngine_SetActiveScreenGrab(MediaEngineHandle engine, bool activeScreenGrab);

MEDIAENGINE_API void MediaEngine_SetWgcStartupExtraDelayQpc(MediaEngineHandle engine, int64_t delayQpc);

MEDIAENGINE_API void MediaEngine_SetScreenGrabLatencyReductionQpc(MediaEngineHandle engine, int64_t reductionQpc);

MEDIAENGINE_API void MediaEngine_SetAudioOnly(MediaEngineHandle engine, bool audioOnly);

MEDIAENGINE_API bool MediaEngine_CanRepeatLastFrame(MediaEngineHandle engine);
MEDIAENGINE_API void MediaEngine_ResetRepeatFrameCache(MediaEngineHandle engine);

MEDIAENGINE_API bool MediaEngine_PrepareFrameD3D11(MediaEngineHandle engine, void* texture, uint32_t width,
                                                   uint32_t height, bool isHDR);

MEDIAENGINE_API bool MediaEngine_PrepareInjectVideo(MediaEngineHandle engine, int32_t luidLow, int32_t luidHigh,
                                                    uint32_t width, uint32_t height, uint32_t format, bool isHDR);

MEDIAENGINE_API bool MediaEngine_QueryRetainedFrameRoute(MediaEngineHandle engine,
                                                         const MediaEngineRetainedFrameQuery* query,
                                                         MediaEngineRetainedFrameRoute* route);
MEDIAENGINE_API bool MediaEngine_ConvertToRetainedFrame(MediaEngineHandle engine,
                                                        const MediaEngineRetainedFrameConversion* conversion);
MEDIAENGINE_API void MediaEngine_ReleaseRetainedFrameConverter(MediaEngineHandle engine);
MEDIAENGINE_API void MediaEngine_ReportCaptureGpuMemory(MediaEngineHandle engine, uint64_t reservoirBytes,
                                                        uint32_t reservoirSlots, uint64_t otherBytes,
                                                        bool sharedAcrossDevices);

MEDIAENGINE_API bool MediaEngine_SubmitFrameWithResultV1(MediaEngineHandle engine, const VideoFrameSubmissionDesc* desc,
                                                         ce::media::FrameSubmissionResultV1* result);
MEDIAENGINE_API bool MediaEngine_SubmitFrameD3D11WithResultV1(MediaEngineHandle engine,
                                                              const D3D11FrameSubmissionDesc* desc,
                                                              ce::media::FrameSubmissionResultV1* result);
MEDIAENGINE_API bool MediaEngine_RepeatLastFrameWithResultV1(MediaEngineHandle engine, int64_t timestamp,
    int64_t timelineElapsedUs, const ce::cursor::CaptureState* cursorState,
    ce::media::FrameSubmissionResultV1* result);

MEDIAENGINE_API bool MediaEngine_StartRecording(MediaEngineHandle engine);

MEDIAENGINE_API bool MediaEngine_StopRecording(MediaEngineHandle engine, bool cancelUncommittedVideo);
MEDIAENGINE_API uint32_t MediaEngine_GetLastOutputDegradedFlags(MediaEngineHandle engine);
MEDIAENGINE_API uint32_t MediaEngine_GetLastOutputPath(MediaEngineHandle engine, char* buffer, uint32_t capacity);

MEDIAENGINE_API void MediaEngine_ReleaseEncoderTextures(MediaEngineHandle engine);

MEDIAENGINE_API ID3D11Device* MediaEngine_GetD3D11Device(MediaEngineHandle engine);
MEDIAENGINE_API void MediaEngine_ReleaseSharedD3D11Device(MediaEngineHandle engine);
MEDIAENGINE_API bool MediaEngine_PrewarmStartupEncoder(MediaEngineHandle engine);

struct SharedMemoryLayout;
MEDIAENGINE_API bool MediaEngine_CreateSharedCaptureTextures(MediaEngineHandle engine, uint32_t width, uint32_t height,
                                                             uint32_t format, struct SharedMemoryLayout* sharedMem);

MEDIAENGINE_API int64_t MediaEngine_GetLastFrameEncodeTimeUs(MediaEngineHandle engine);

MEDIAENGINE_API int64_t MediaEngine_GetLastFrameFenceWaitUs(MediaEngineHandle engine);

MEDIAENGINE_API bool MediaEngine_GetMuxFlowSnapshotV1(MediaEngineHandle engine,
                                                      ce::media::MuxFlowSnapshotV1* snapshot);

MEDIAENGINE_API int32_t MediaEngine_QueryInjectFrameCopyCompletion(MediaEngineHandle engine, uint64_t fenceHandle,
                                                                   uint64_t fenceValue, uint32_t sourcePid,
                                                                   uint32_t transportGeneration);

MEDIAENGINE_API void MediaEngine_SetInjectTransportGeneration(MediaEngineHandle engine,
                                                              uint32_t transportGeneration);

MEDIAENGINE_API bool MediaEngine_TakeInjectSourceReadToken(MediaEngineHandle engine, uint64_t* sequence);
MEDIAENGINE_API bool MediaEngine_IsInjectSourceReadComplete(MediaEngineHandle engine, uint64_t sequence);
MEDIAENGINE_API void MediaEngine_SetInjectSourceReadWakeEvent(MediaEngineHandle engine, HANDLE event);
MEDIAENGINE_API bool MediaEngine_FinishInjectSourceReads(MediaEngineHandle engine, uint32_t timeoutMs);

MEDIAENGINE_API bool MediaEngine_MeasureRenderEndpointLatency(const char* cacheDir, bool forceRemeasure,
                                                              void* latencyChannel, double* outLatencyMs);

MEDIAENGINE_API int MediaEngine_RecoverRecording(const wchar_t* stagingPath, wchar_t* outputPath,
                                                 uint32_t outputCapacity, int64_t* endUs, const volatile long* cancel);

MEDIAENGINE_API void MediaEngine_SetSharedMem(MediaEngineHandle engine, void* pSharedMem, void* pShmem = nullptr);
MEDIAENGINE_API bool MediaEngine_DetachSharedMem(MediaEngineHandle engine, const void* live, void* detached);

MEDIAENGINE_API void MediaEngine_LockD3D11(MediaEngineHandle engine);
MEDIAENGINE_API void MediaEngine_UnlockD3D11(MediaEngineHandle engine);

MEDIAENGINE_API void MediaEngine_SetSourcePrefers10Bit(MediaEngineHandle engine, bool prefer10Bit);

MEDIAENGINE_API void MediaEngine_SetCursorCompositionSuppressed(MediaEngineHandle engine, bool suppressed);

MEDIAENGINE_API bool MediaEngine_SaveReplay(MediaEngineHandle engine, const char* outputPath);
MEDIAENGINE_API void MediaEngine_SetPaused(MediaEngineHandle engine, bool paused, int64_t pausedUs);
// Switches the encoder between normal file output and replay-standby (ring
// only). Must be called while no recording is active.
MEDIAENGINE_API void MediaEngine_SetReplayOnly(MediaEngineHandle engine, bool enabled);}
