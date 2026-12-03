#include "media_main_internal.h"

#include "media_gpu_priority_claims.h"

void MediaProcessSession::Shutdown() {
    if (auto capture = MediaState().wgcCap.LockExclusive()) {
        capture->StopCapture();
    }
    PublishWgcCapture(nullptr, "media role shutdown");
    if (d3dContext)
        d3dContext->Release();
    d3dContext = nullptr;
    d3dDevice = nullptr;

    releaseMediaEngine();

    if (latencyChannel) {
        ce::av_sync::UnmapInheritedLatencyChannel(latencyChannel);
        latencyChannel = nullptr;
    }

    ce::media_result::UnmapInheritedSlot(MediaState().resultSlot);
    MediaState().resultSlot = nullptr;

    MediaState().frameQueue.Clear();
    ClearStandbyWgcHandoffFrame();
    ResetLastQueuedFrameCache();

    if (MediaState().injectFrameReadyEvent) {
        CloseHandle(MediaState().injectFrameReadyEvent);
        MediaState().injectFrameReadyEvent = NULL;
    }
    if (MediaState().injectCaptureShutdownEvent) {
        CloseHandle(MediaState().injectCaptureShutdownEvent);
        MediaState().injectCaptureShutdownEvent = NULL;
    }
    if (mediaReadyEvent) {
        CloseHandle(mediaReadyEvent);
        mediaReadyEvent = NULL;
    }
    if (mediaErrorEvent) {
        CloseHandle(mediaErrorEvent);
        mediaErrorEvent = NULL;
    }

    if (MediaState().pShmem)
        UnmapViewOfFile(MediaState().pShmem);
    if (MediaState().hMapShmem)
        CloseHandle(MediaState().hMapShmem);

    MediaState().pSharedMem = nullptr;
    MediaState().detachedSharedMem.reset();
    if (MediaState().liveSharedMem) {
        UnmapViewOfFile(MediaState().liveSharedMem);
        MediaState().liveSharedMem = nullptr;
    }
    if (MediaState().hMapFile)
        CloseHandle(MediaState().hMapFile);

    RestoreMediaProcessPriority();
    RestoreMediaGpuSchedulingPriority();
    LogInfo("[Media] Process exiting");
}

