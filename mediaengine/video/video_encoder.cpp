#include "video_encoder_internal.h"

extern "C" __attribute__((noinline)) HRESULT __cdecl CallOpenSharedFence(HandleFailureCache& failures, ID3D11Device5* dev,
                                                                         HANDLE h, ID3D11Fence** out) {
    if (failures.ShouldSkipFence(h)) {
        return E_INVALIDARG;
    }
    if (h == NULL || h == INVALID_HANDLE_VALUE) {
        return E_INVALIDARG;
    }

    HRESULT hr = E_FAIL;
    try {
        hr = dev->OpenSharedFence(h, IID_PPV_ARGS(out));

    } catch (...) {
        hr = E_FAIL;
    }
    if (FAILED(hr)) {
        failures.RecordFenceFailure(h);
    }
    return hr;
}

extern "C" __attribute__((noinline)) HRESULT __cdecl CallOpenSharedResource(HandleFailureCache& failures,
                                                                            ID3D11Device5* dev, HANDLE h, REFIID riid,
                                                                            void** out) {
    if (h == NULL || h == INVALID_HANDLE_VALUE) {
        return E_INVALIDARG;
    }
    HRESULT hr = E_FAIL;
    try {
        hr = dev->OpenSharedResource(h, riid, out);
    } catch (...) {
        hr = E_FAIL;
    }
    if (FAILED(hr)) {
        failures.RecordTextureFailure(h);
    }
    return hr;
}

extern "C" __attribute__((noinline)) HRESULT __cdecl CallOpenSharedResource1(HandleFailureCache& failures,
                                                                             ID3D11Device5* dev, HANDLE h, REFIID riid,
                                                                             void** out) {
    if (h == NULL || h == INVALID_HANDLE_VALUE) {
        return E_INVALIDARG;
    }
    HRESULT hr = E_FAIL;
    try {
        hr = dev->OpenSharedResource1(h, riid, out);
    } catch (...) {
        hr = E_FAIL;
    }
    if (FAILED(hr)) {
        failures.RecordTextureFailure(h);
    }
    return hr;
}

HANDLE NormalizeSourceHandleForWow64(HANDLE handle, uint32_t sourcePid) {
#if defined(_WIN64)
    if (!handle || sourcePid == 0) {
        return handle;
    }

    static std::mutex s_bitnessMutex;
    static std::unordered_map<uint32_t, bool> s_isWow64ByPid;

    bool isWow64Source = false;
    {
        std::lock_guard<std::mutex> lock(s_bitnessMutex);
        auto it = s_isWow64ByPid.find(sourcePid);
        if (it != s_isWow64ByPid.end()) {
            isWow64Source = it->second;
        } else {
            ce::HandleGuard hProcess(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, sourcePid));
            if (hProcess) {
                BOOL wow64 = FALSE;
                if (IsWow64Process(hProcess.get(), &wow64)) {
                    isWow64Source = (wow64 == TRUE);
                }
            }
            s_isWow64ByPid[sourcePid] = isWow64Source;
        }
    }

    const uint64_t rawHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(handle));
    if (!isWow64Source) {
        if ((rawHandle >> 32) == 0 && (rawHandle & 0x80000000ull) != 0) {
            const int64_t signExtended = static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(rawHandle)));
            if (signExtended != static_cast<int64_t>(rawHandle)) {
                static std::atomic<int> s_canonicalizeLogCount{0};
                if (s_canonicalizeLogCount.fetch_add(1, std::memory_order_relaxed) < 6) {
                    DLL_Log("[VideoEncoder] Canonicalizing shared handle for PID %u: %p -> %p", sourcePid,
                            (HANDLE)(uintptr_t)rawHandle, (HANDLE)(uint64_t)signExtended);
                }
                return reinterpret_cast<HANDLE>(static_cast<uint64_t>(signExtended));
            }
        }
        return handle;
    }

    const int64_t signExtended = static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(rawHandle)));
    if (signExtended != static_cast<int64_t>(rawHandle)) {
        static std::atomic<int> s_normalizeLogCount{0};
        if (s_normalizeLogCount.fetch_add(1, std::memory_order_relaxed) < 6) {
            DLL_Log("[VideoEncoder] WOW64 handle normalized for PID %u: %p -> %p", sourcePid,
                    (HANDLE)(uintptr_t)rawHandle, (HANDLE)(uint64_t)signExtended);
        }
    }
    return reinterpret_cast<HANDLE>(static_cast<uint64_t>(signExtended));
#else
    (void)sourcePid;
    return handle;
#endif
}

ce::capture_output::ReservedCaptureOutput ReserveOutputStagingFile(const VideoConfig& config) {
    const fs::path exeDir = ce::capture_output::GetPackageDirectory();
    const fs::path outDir = ce::capture_output::ResolveCaptureDirectory(config.outputDir, exeDir);
    const std::wstring ext(config.container.begin(), config.container.end());
    auto reservation = ce::capture_output::ReservedCaptureOutput::Reserve(outDir, L"capture_stage", ext);
    if (reservation) {
        reservation.TrackInFlight(ce::capture_output::InFlightJournal::ForThisUser());
        DLL_Log("[VideoEncoder] Reserved unpublished staging output: %s",
                ce::privacy::CollapsePathForLog(reservation.Utf8Path()).c_str());
    } else {
        DLL_Log("[VideoEncoder] ERROR: Could not reserve a collision-safe staging output in: %s",
                ce::privacy::CollapsePathForLog(outDir.string()).c_str());
    }
    return reservation;
}

int AllocateOutputContextForContainer(AVFormatContext** formatContext, const VideoConfig& config) {
    const std::string formatHint = "capture." + config.container;
    return avformat_alloc_output_context2(formatContext, nullptr, nullptr, formatHint.c_str());
}

int64_t RoundUsToMs(int64_t valueUs) {
    if (valueUs >= 0) {
        return (valueUs + 500) / 1000;
    }
    return (valueUs - 500) / 1000;
}

void FreeScopedAvFrame(AVFrame** frame) {
    if (frame && *frame) {
        av_frame_free(frame);
    }
}

VideoEncoder::VideoEncoder(MediaEngineInstance& owner)
    : instance(owner),
      fmtCtx(nullptr),
      codecCtx(nullptr),
      stream(nullptr),
      hwDeviceCtx(nullptr),
      hwFramesCtx(nullptr),
      d3d11DeviceCtx(nullptr),
      d3d11FramesCtx(nullptr),
      d3d11Device(nullptr),
      d3d11Context(nullptr),
      luidLow(0),
      luidHigh(0),
      initDone(false),
      currentIsHDR(false),
      currentUse10BitInput(false),
      fileOpened(false),
      recordingRequested(false),
      isStopping(false),
      flushRequested(false),
      codecOpenFailed(false),
      startPts(-1),
      width(0),
      height(0),
      cachedSourcePid(0),
      pSharedMem(owner.recordingMemory),
      lastEncodeTimeUs(owner.lastVideoEncodeUs),
      lastFenceWaitUs(owner.lastVideoFenceWaitUs),
      fenceEvent(nullptr),
      videoProcessorInit(false) {}

VideoEncoder::~VideoEncoder() {
    try {
    Stop();

    if (writerThread.joinable()) {
        DLL_Log("[VideoEncoder] Destructor: Waiting for async writer to finish...");
        writerThread.join();
    }

    if (fenceEvent) {
        CloseHandle(fenceEvent);
        fenceEvent = nullptr;
        }
    } catch (...) {
        DLL_Log("[VideoEncoder] Suppressed exception during destruction");
    }
    lastEncodeTimeUs.store(0, std::memory_order_relaxed);
    lastFenceWaitUs.store(0, std::memory_order_relaxed);
}

int64_t VideoEncoder::GetExpectedFinalDurationUs() const {
    if (lastAssignedVideoPts < 0)
        return 0;

    if (savedConfig.useVFR) {
        const int64_t num = (codecCtx && codecCtx->framerate.num > 0 && codecCtx->framerate.den > 0)
                                ? codecCtx->framerate.den
                                : 1;
        const int64_t den = (codecCtx && codecCtx->framerate.num > 0)
                                ? codecCtx->framerate.num
                                : (savedConfig.fps > 0 ? savedConfig.fps : 60);
        return lastAssignedVideoPts + av_rescale(1000000LL, num, den);
    } else {
        int fps = (codecCtx && codecCtx->framerate.num > 0) ? codecCtx->framerate.num : savedConfig.fps;
        if (fps <= 0)
            fps = 60;
        return av_rescale(lastAssignedVideoPts + 1, 1000000, fps);
    }
}

int64_t VideoEncoder::GetAssignedCfrFrameCount() const {
    return !savedConfig.useVFR && lastAssignedVideoPts >= 0 ? lastAssignedVideoPts + 1 : 0;
}

int VideoEncoder::GetConfiguredFps() const {
    return savedConfig.fps > 0 ? savedConfig.fps : 0;
}

int64_t VideoEncoder::GetEncodedDurationUs() const {
    int64_t encodedUs = encodedDurationUs.load(std::memory_order_relaxed);
    if (encodedUs > 0) {
        return encodedUs;
    }

    if (!codecCtx || codecCtx->framerate.num == 0)
        return 0;

    if (lastAssignedVideoPts >= 0) {
        return GetExpectedFinalDurationUs();
    }
    return av_rescale(encodeFrameCounter, 1000000 * (int64_t)codecCtx->framerate.den, codecCtx->framerate.num);
}

int64_t VideoEncoder::GetLastFrameEncodeTimeUs() const {
    return lastEncodeTimeUs;
}

int64_t VideoEncoder::GetLastFrameFenceWaitUs() const {
    return lastFenceWaitUs;
}

bool VideoEncoder::CanRepeatLastFrame() const {
    return recordingRequested &&
           (repeatFrameTexture != nullptr ||
            (repeatSourceNeedsOverlayRecompose && repeatSourceFrameTexture != nullptr));
}

void VideoEncoder::ResetRepeatFrameCache() {
    const bool hadCachedContent = repeatFrameTexture != nullptr || repeatSourceFrameTexture != nullptr;
    if (repeatFrameTexture) {
        repeatFrameTexture->Release();
        repeatFrameTexture = nullptr;
    }
    ReleaseStagedRepeatFrameTexture();
    InvalidateRepeatSourceFrameTexture();
    repeatSourceCacheFailureLogged = false;
    repeatOverlayRecomposeFallbackLogged = false;
    repeatSourceCacheKeyedMutexLogged = false;
    repeatSourceCacheKeyedAcquireFailCount = 0;
    if (hadCachedContent) {
        DLL_Log("[VideoEncoder] Repeat-frame cache invalidated for capture-source transition");
    }
}

bool VideoEncoder::WasLastFrameDeferred() const {
    return lastFrameDeferred.load(std::memory_order_relaxed);
}

int32_t VideoEncoder::QueryInjectFrameCopyCompletion(HANDLE fenceHandle, uint64_t fenceValue, uint32_t sourcePid,
                                                     uint32_t transportGeneration) const {
    if (fenceValue == 0 || !fenceHandle || fenceHandle == INVALID_HANDLE_VALUE) {
        return 1;
    }
    if (!cachedD3D11Fence || sourcePid == 0 || sourcePid != cachedSourcePid || fenceHandle != cachedFenceHandle ||
        transportGeneration != cachedTransportGeneration) {
        return -1;
    }
    const uint64_t completedValue = cachedD3D11Fence->GetCompletedValue();
    if (completedValue == UINT64_MAX) {
        return -1;
    }
    return completedValue >= fenceValue ? 1 : 0;
}

void VideoEncoder::SetInjectTransportGeneration(uint32_t transportGeneration) {
    if (transportGeneration == cachedTransportGeneration) {
        return;
    }
    int releasedTextures = 0;
    for (int i = 0; i < SHARED_TEXTURE_SLOT_COUNT; i++) {
        if (cachedSharedTextures[i]) {
            cachedSharedTextures[i]->Release();
            cachedSharedTextures[i] = nullptr;
            ++releasedTextures;
        }
        cachedTextureHandles[i] = nullptr;
    }
    const bool releasedFence = cachedD3D11Fence != nullptr;
    if (cachedD3D11Fence) {
        cachedD3D11Fence->Release();
        cachedD3D11Fence = nullptr;
    }
    cachedFenceHandle = nullptr;
    DLL_Log("[VideoEncoder] Inject transport generation %u -> %u: dropped %d opened texture(s)%s", cachedTransportGeneration,
            transportGeneration, releasedTextures, releasedFence ? " and the opened fence" : "");
    cachedTransportGeneration = transportGeneration;
}

int VideoEncoder::GetAudioTrackCount() const {
    return (int)audioContexts.size();
}

void VideoEncoder::SetSourcePrefers10Bit(bool prefer) {
    sourcePrefers10Bit_.store(prefer, std::memory_order_relaxed);
}

void VideoEncoder::SetCursorCompositionSuppressed(bool suppressed) {
    cursorCompositionSuppressed.store(suppressed, std::memory_order_relaxed);
}

bool VideoEncoder::CursorCompositionActive() const {
    return captureCursor && !cursorCompositionSuppressed.load(std::memory_order_relaxed);
}

bool VideoEncoder::DynamicOverlayRecompositionActive() const {
    return CursorCompositionActive() && cursorRenderer != nullptr;
}

ce::media::Av1RepeatOverlayState VideoEncoder::CurrentRepeatOverlayState() const {
    return {true, CursorCompositionActive() && cursorRenderer != nullptr, cursorCaptureState};
}

bool VideoEncoder::IsLiveOutput() const {
    return liveOutput;
}

bool VideoEncoder::ShouldUse10BitOutput(bool input10Bit) const {
    if (savedConfig.bitDepth == "10") {
        return true;
    }
    if (savedConfig.bitDepth == "8") {
        return false;
    }
    return input10Bit || sourcePrefers10Bit_.load(std::memory_order_relaxed);
}

bool VideoEncoder::ShouldUse10BitOutput() const {
    return ShouldUse10BitOutput(currentUse10BitInput);
}
