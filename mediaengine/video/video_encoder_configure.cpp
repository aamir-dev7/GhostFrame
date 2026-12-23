#include "video_encoder_internal.h"

namespace {
bool InitializeLiveNetwork() {
    static std::once_flag once;
    static int result = AVERROR_UNKNOWN;
    std::call_once(once, [] { result = avformat_network_init(); });
    return result >= 0;
}
}

bool VideoEncoder::Init(const VideoConfig& config, int frameWidth, int frameHeight, int fps,
                        std::function<void(AVPacket*)> packetCallback) {
    diagnostics.handleFailures.Clear();
    DLL_Log("[VideoEncoder] Init Entry - config.encoder=%s w=%d h=%d fps=%d", config.encoder.c_str(), frameWidth, frameHeight,
            fps);
    if (initDone || fileOpened) {
        DLL_Log("[VideoEncoder] Init refused: encoder still open (initDone=%d fileOpened=%d)", initDone ? 1 : 0,
                fileOpened ? 1 : 0);
        return false;
    }

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    DLL_Log("[VideoEncoder] Step 1: Setting member variables");
    this->width = frameWidth;
    this->height = frameHeight;
    this->captureCursor = config.captureCursor;
    this->gpuPriority = config.gpuPriority;
    this->onPacket = std::move(packetCallback);
    savedConfig = config;
    if (!recordingRequested) {
        codecOpenPermanentlyFailed = false;
        startupEncoderUnavailable = false;
    }
    autoEncoder = {};
    if (ce::encoder_auto::IsAutoEncoderRequest(config.encoder)) {
        autoEncoder.request = config.encoder;
        savedConfig.encoder = ce::media::ProvisionalAutoEncoder(config.encoder, instance.autoEncoderLastResolutions);
        DLL_Log("[EncoderAuto] encoder=%s: provisional %s until the encode GPU is known", config.encoder.c_str(),
                savedConfig.encoder.c_str());
    }
    liveOutput = false;
    liveOutputFailed.store(false, std::memory_order_relaxed);
    outputIoAbort.store(false, std::memory_order_relaxed);
    outputIoDeadlineMs.store(0, std::memory_order_relaxed);
    lastDiskSpaceCheckMs.store(0, std::memory_order_relaxed);
    liveQueueLimitBytes = 1024 * 1024;
    hdrPacketMetadataLogged = false;

    if (captureCursor) {
        cursorRenderer = std::make_unique<CursorRenderer>();
        DLL_Log("[VideoEncoder] Cursor capture enabled (renderer created)");
    }

    if (captureCursor && !retainedYuv.patcher.PrepareShaders()) {
        DLL_Log("[RetainedYuv] Overlay shader preparation failed during configuration");
        return false;
    }

    DLL_Log("[VideoEncoder] Step 2: Setting av_log level");
    av_log_set_level(AV_LOG_WARNING);

    DLL_Log("[VideoEncoder] Step 3: Deferring staging output reservation until recording start");
    outputReservation.CleanupOwnedFile();
    outputFilename.clear();

    if (fmtCtx || codecCtx) {
        DLL_Log("[VideoEncoder] Init: releasing the previous unopened contexts (fmtCtx=%d codecCtx=%d stream=%d)",
                fmtCtx ? 1 : 0, codecCtx ? 1 : 0, stream ? 1 : 0);
    }
    stream = nullptr;
    if (fmtCtx) {
        avformat_free_context(fmtCtx);
        fmtCtx = nullptr;
    }
    avcodec_free_context(&codecCtx);

    DLL_Log("[VideoEncoder] Step 4: Calling avformat_alloc_output_context2");
    if (AllocateOutputContext() < 0) {
        DLL_Log("[VideoEncoder] Failed to alloc output context");
        return false;
    }
    DLL_Log("[VideoEncoder] Step 4 done, fmtCtx=%p", (void*)fmtCtx);

    DLL_Log("[VideoEncoder] Step 5: Finding encoder: %s", savedConfig.encoder.c_str());
    const AVCodec* codec = avcodec_find_encoder_by_name(savedConfig.encoder.c_str());
    if (!codec) {
        DLL_Log("[VideoEncoder] Codec not found: %s", savedConfig.encoder.c_str());
        return false;
    }
    DLL_Log("[VideoEncoder] Step 5 done, codec=%p name=%s", (void*)codec, codec->name);

    DLL_Log("[VideoEncoder] Step 6: Allocating codec context");
    codecCtx = avcodec_alloc_context3(codec);
    if (!codecCtx) {
        DLL_Log("[VideoEncoder] Failed to alloc codec context");
        return false;
    }
    DLL_Log("[VideoEncoder] Step 6 done, codecCtx=%p", (void*)codecCtx);

    DLL_Log("[VideoEncoder] Init Complete - returning true");
    return true;
}

void VideoEncoder::SetAdapterLUID(int32_t low, int32_t high) {
    this->luidLow = low;
    this->luidHigh = high;
}

void VideoEncoder::SetWebcam(WebcamCapture* capture, int sizePercent, int corner, bool mirror) {
    webcam = capture;
    webcamSizePercent = sizePercent < 5 ? 5 : (sizePercent > 100 ? 100 : sizePercent);
    webcamCorner = corner;
    webcamMirror = mirror;
}

void VideoEncoder::SetReplayOnly(bool enabled) {
    if (replayOnly == enabled)
        return;
    if (fileOpened || initDone) {
        DLL_Log("[VideoEncoder] Replay-only change refused: encoder already active");
        return;
    }
    replayOnly = enabled;
    if (fmtCtx) {
        avformat_free_context(fmtCtx);
        fmtCtx = nullptr;
    }
    if (outputReservation) {
        outputReservation.CleanupOwnedFile();
        outputReservation = ce::capture_output::ReservedCaptureOutput();
    }
    DLL_Log("[VideoEncoder] Replay-only mode %s", enabled ? "enabled" : "disabled");
}

bool VideoEncoder::AdoptTextureDevice(ID3D11Texture2D* texture) {
    if (!texture) {
        return false;
    }

    ID3D11Device* texDevice = nullptr;
    texture->GetDevice(&texDevice);
    if (!texDevice) {
        DLL_Log("[VideoEncoder] Framegrab: Failed to get D3D11 device from texture");
        return false;
    }

    ID3D11Device5* adoptedDevice = nullptr;
    HRESULT hr = texDevice->QueryInterface(__uuidof(ID3D11Device5), (void**)&adoptedDevice);
    if (FAILED(hr) || !adoptedDevice) {
        DLL_Log("[VideoEncoder] Framegrab: Failed to query ID3D11Device5 from texture device. HR=%x", hr);
        texDevice->Release();
        return false;
    }

    ID3D11DeviceContext* immediateContext = nullptr;
    texDevice->GetImmediateContext(&immediateContext);
    ID3D11DeviceContext4* adoptedContext = nullptr;
    if (immediateContext) {
        hr = immediateContext->QueryInterface(__uuidof(ID3D11DeviceContext4), (void**)&adoptedContext);
        immediateContext->Release();
    } else {
        hr = E_NOINTERFACE;
    }
    texDevice->Release();

    if (FAILED(hr) || !adoptedContext) {
        DLL_Log("[VideoEncoder] Framegrab: Failed to query ID3D11DeviceContext4 from texture device. HR=%x", hr);
        adoptedDevice->Release();
        return false;
    }

    FlushGpuStageTiming();
    gpuStageMonitor.Reset();
    exportedTextureViews.Reset();
    if (d3d11Context) {
        d3d11Context->Release();
    }
    if (d3d11Device) {
        d3d11Device->Release();
    }

    d3d11Device = adoptedDevice;
    d3d11Context = adoptedContext;
    return true;
}

void VideoEncoder::ReleaseInjectDeviceStateForScreenGrab() {
    const bool hadInjectLuid = (luidLow != 0 || luidHigh != 0);
    const bool hadSharedCapture = instance.encoderTextures.Exported();
    if (!hadInjectLuid && !hadSharedCapture) {
        return;
    }

    DLL_Log("[VideoEncoder] ScreenGrab: Releasing inject device state (luid=%08x %08x shared=%d)", luidLow, luidHigh,
            hadSharedCapture ? 1 : 0);
    luidLow = 0;
    luidHigh = 0;

    if (auto publication = pSharedMem.Publish(); publication) {
        publication->useEncoderTextures.store(false, std::memory_order_release);
        publication->encoderTextures.ready.store(false, std::memory_order_release);
        publication->encoderTextures.kmtReady.store(false, std::memory_order_release);
    }

    if (hadSharedCapture) {
        instance.encoderTextures.Release("screen-grab switch");
    }
    exportedTextureViews.Reset();

    for (int i = 0; i < SHARED_TEXTURE_SLOT_COUNT; i++) {
        if (cachedSharedTextures[i]) {
            cachedSharedTextures[i]->Release();
            cachedSharedTextures[i] = nullptr;
        }
        cachedTextureHandles[i] = nullptr;
    }

    if (cachedD3D11Fence) {
        cachedD3D11Fence->Release();
        cachedD3D11Fence = nullptr;
    }
    cachedFenceHandle = nullptr;
    removedFrameTransport = {};
    cachedSourcePid = 0;

    if (bgraStagingTexture) {
        bgraStagingTexture->Release();
        bgraStagingTexture = nullptr;
    }
    if (shmemUploadTexture) {
        shmemUploadTexture->Release();
        shmemUploadTexture = nullptr;
    }

    CleanupVideoProcessor();
    if (cursorRenderer) {
        cursorRenderer->Cleanup();
    }

    FlushGpuStageTiming();
    gpuStageMonitor.Reset();
    TrimD3D11Residency(d3d11Device, d3d11Context, "screen-grab-switch");
    if (d3d11Context) {
        d3d11Context->Release();
        d3d11Context = nullptr;
    }
    if (d3d11Device) {
        d3d11Device->Release();
        d3d11Device = nullptr;
    }
    ReleaseEncoderFramesContexts();
    if (d3d11DeviceCtx) {
        av_buffer_unref(&d3d11DeviceCtx);
    }
    initDone = false;
}

AVPixelFormat VideoEncoder::GetActiveD3D11SwFormat() const {
    if (!d3d11FramesCtx) {
        return AV_PIX_FMT_NONE;
    }

    const auto* framesCtx = reinterpret_cast<const AVHWFramesContext*>(d3d11FramesCtx->data);
    if (!framesCtx) {
        return AV_PIX_FMT_NONE;
    }
    return framesCtx->sw_format;
}
