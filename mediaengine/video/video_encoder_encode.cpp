#include "video_encoder_internal.h"
#include "encoder_pool_frame.h"
#include "mediaengine/mux/crash_safe_muxing.h"
#include "frame_fence_policy.h"
#include "common/logging/log_meter.h"

#include <utility>

#include "encode_geometry_policy.h"

bool VideoEncoder::EncodeFrame(HANDLE sharedHandle, HANDLE fenceHandle, uint64_t fenceValue, int64_t timestamp,
                               uint32_t sourcePid, int frameWidth, int frameHeight, int format, bool isHDR, bool isShmem,
                               int shmemSlot) {
    lastFrameDeferred.store(false, std::memory_order_relaxed);
    if (removedFrameTransport.Matches(reinterpret_cast<uintptr_t>(fenceHandle), sourcePid, cachedTransportGeneration))
        return false;
    if (!recordingRequested || codecOpenPermanentlyFailed)
        return false;

    if (encodeFrameCounter % 60 == 0) {
        DLL_Log("[VideoEncoder] EncodeFrame Entry: PID=%u Handle=%p FenceVal=%llu", sourcePid, sharedHandle,
                fenceValue);
    }

    const bool wants10BitInput =
        isHDR || ce::video_format::IsHighPrecisionRgbInputFormat(static_cast<DXGI_FORMAT>(format));
    const bool contractChanged =
        initDone && (isHDR != currentIsHDR || wants10BitInput != currentUse10BitInput);
    if (ce::encode_geometry::ClassifySourceChange(fileOpened, contractChanged, static_cast<uint32_t>(frameWidth),
                                                  static_cast<uint32_t>(frameHeight), lockedGeometryWidth,
                                                  lockedGeometryHeight) ==
        ce::encode_geometry::SourceChangeAction::kFinalizeAndStop) {
        RequestStopForSourceContractChange("inject source", isHDR, wants10BitInput);
        return false;
    }
    if (!ReinitForFormatModeChange(isHDR, wants10BitInput, frameWidth, frameHeight))
        return false;

    if (!HandleResolutionChange(frameWidth, frameHeight))
        return false;

    if (!EnsureDevice())
        return false;

    if (!OpenOutputAndWriteHeader())
        return false;

    const int fpsLogIntervalFrames = (savedConfig.fps > 0) ? savedConfig.fps : 60;
    LogFrameRateStats(timestamp, fpsLogIntervalFrames);

    FrameStats stats;
    stats.frameNumber = encodeFrameCounter;
    stats.ptsMs = RoundUsToMs(timestamp);

    double expectedFrameMs = 1000.0 * static_cast<double>(codecCtx->framerate.den) /
                             static_cast<double>(codecCtx->framerate.num);
    if (diagnostics.frameAnalysis.lastFramePts >= 0) {
        stats.actualPtsDiff = RoundUsToMs(timestamp - diagnostics.frameAnalysis.lastFramePts);
        stats.expectedPtsDiff = RoundUsToMs(static_cast<int64_t>(expectedFrameMs * 1000.0));
    }

    auto frameStart = PerfTimer::now();

    ID3D11Texture2D* bgraTex = nullptr;
    ID3D11Fence* d3d11Fence = nullptr;

    if (!ResolveFrameInput(sharedHandle, fenceHandle, fenceValue, sourcePid, format, isShmem, shmemSlot,
                           &bgraTex, &d3d11Fence))
        return false;

    std::chrono::high_resolution_clock::time_point afterFence;
    if (!WaitForFrameFence(d3d11Fence, fenceValue, bgraTex, stats, afterFence, fenceHandle, sourcePid))
        return false;
    ce::ComGuard<ID3D11Texture2D> bgraTextureGuard(bgraTex);
    if (!isShmem && !PrepareSourceReadCompletion())
        return false;
    {
        D3D11ScopedLock lock(instance.d3d11Mutex);
        gpuStageMonitor.BeginStage(ce::media::gpu_stage::Path::Fresh, d3d11Device, d3d11Context);
    }
    struct SourceReadCompletionGuard {
        VideoEncoder* encoder;
        bool active;
        void Complete() {
            if (active)
                encoder->SignalSourceReadCompletion();
            active = false;
        }
        ~SourceReadCompletionGuard() { Complete(); }
    } sourceReadCompletion{this, !isShmem};
    ID3D11Texture2D* fittedSource = nullptr;
    if (!FitSourceToLockedGeometry(bgraTextureGuard.get(), &fittedSource))
        return false;
    if (fittedSource)
        bgraTextureGuard.reset(fittedSource);

    auto afterOpen = PerfTimer::now();
    const AVPixelFormat activeSwFormat = GetActiveD3D11SwFormat();
    const bool useDirectRgbPath = IsDirectRgbD3D11SwFormat(activeSwFormat);

    std::chrono::high_resolution_clock::time_point afterConvert;
    AVFrame* d3d11Frame = nullptr;
    if (!ConvertFrameToYuv(bgraTextureGuard.get(), useDirectRgbPath, &d3d11Frame, stats, afterConvert))
        return false;
    {
        D3D11ScopedLock lock(instance.d3d11Mutex);
        gpuStageMonitor.EndStage(ce::media::gpu_stage::Path::Fresh, d3d11Context);
    }

    const bool recomposeOverlaysForRepeats = false;
    const bool stagedDynamicOverlaySource = false;
    sourceReadCompletion.Complete();
    {
        D3D11ScopedLock lock(instance.d3d11Mutex);
        gpuStageMonitor.MarkSourceRead(ce::media::gpu_stage::Path::Fresh, d3d11Context);
    }

    RepeatFrameStageScope repeatFrameStage{this};
    if (!stagedDynamicOverlaySource || !repeatFrameTexture)
        StageRepeatFrameTexture(EncoderFrameTexture(d3d11Frame));

    const bool commitsStartPts = startPts.load(std::memory_order_relaxed) < 0;
    const int64_t effectiveStartPts = commitsStartPts ? timestamp : startPts.load(std::memory_order_relaxed);
    const bool encodeSuccess = SubmitFrameForEncode(d3d11Frame, timestamp, effectiveStartPts, frameStart,
                                                    afterOpen, afterConvert, afterFence, stats);
    if (!encodeSuccess) {
        DiscardStagedRepeatSourceFrameTexture();
        av_frame_free(&d3d11Frame);
        return false;
    }

    if (commitsStartPts) {
        startPts.store(effectiveStartPts, std::memory_order_relaxed);
        DLL_Log("[VideoEncoder] Recording started at PTS %lld us", static_cast<long long>(effectiveStartPts));
    }
    diagnostics.frameAnalysis.lastFramePts = timestamp;
    lastAssignedVideoPts = d3d11Frame->pts;

    diagnostics.frameAnalysis.framesEncoded++;
    outputFrameCount++;
    lastSubmittedRepeatOverlayState = {};
    if (stagedDynamicOverlaySource) {
        CommitStagedRepeatSourceFrameTexture(static_cast<uint32_t>(this->width), static_cast<uint32_t>(this->height), isHDR, 0,
                                             0);
        if (!repeatFrameTexture)
            CacheRepeatFrameTexture(EncoderFrameTexture(d3d11Frame));
    } else {
        InvalidateRepeatSourceFrameTexture();
        CacheRepeatFrameTexture(EncoderFrameTexture(d3d11Frame));
    }
    diagnostics.frameAnalysis.totalFenceWait += stats.fenceWaitMs;
    diagnostics.frameAnalysis.totalColorConvert += stats.colorConvertMs;
    diagnostics.frameAnalysis.totalEncode += stats.encodeMs;
    if (stats.totalMs > diagnostics.frameAnalysis.maxFrameTime)
        diagnostics.frameAnalysis.maxFrameTime = stats.totalMs;
    if (stats.totalMs > expectedFrameMs * 2)
        diagnostics.frameAnalysis.slowFrameCount++;

    LogFramePerformance(stats, expectedFrameMs, fpsLogIntervalFrames);
    ObserveFreshFrameDynamicOverlayPressure(EncoderFrameTexture(d3d11Frame));
    {
        D3D11ScopedLock lock(instance.d3d11Mutex);
        gpuStageMonitor.MarkFrameDone(ce::media::gpu_stage::Path::Fresh, d3d11Context);
    }

    av_frame_free(&d3d11Frame);

    return true;
}

bool VideoEncoder::ReinitForFormatModeChange(bool isHDR, bool wants10BitInput, int newWidth, int newHeight) {
    if (!initDone || isHDR != currentIsHDR || wants10BitInput != currentUse10BitInput) {
        const bool reinitializingActiveRecording = initDone;
        const std::string preservedOutputFilename = outputFilename;
        auto preservedOutputReservation = std::move(outputReservation);
        if (reinitializingActiveRecording) {
            DLL_Log("[VideoEncoder] Format mode changed (hdr=%d->%d use10bit=%d->%d). Re-initializing...", currentIsHDR,
                    isHDR, currentUse10BitInput, wants10BitInput);
            Stop();
            initDone = false;
            if (!codecOpenPermanentlyFailed) {
                codecOpenFailed = false;
            }
        }

        currentIsHDR = isHDR;
        currentUse10BitInput = wants10BitInput;
        if (!ReinitWithSavedConfig(newWidth, newHeight)) {
            DLL_Log("[VideoEncoder] Failed to Re-Init for format mode change");
            return false;
        }
        if (reinitializingActiveRecording) {
            if (!preservedOutputFilename.empty()) {
                outputReservation = std::move(preservedOutputReservation);
                outputFilename = preservedOutputFilename;
                DLL_Log("[VideoEncoder] Preserving output filename across format mode re-init: %s",
                        OutputTargetForLog().c_str());
            }
            BeginDeferredRecording();
        } else if (!preservedOutputFilename.empty()) {
            outputReservation = std::move(preservedOutputReservation);
            outputFilename = preservedOutputFilename;
            DLL_Log("[VideoEncoder] Restored deferred staging output for first frame: %s",
                    OutputTargetForLog().c_str());
            BeginDeferredRecording();
        }
    }
    return true;
}

bool VideoEncoder::HandleResolutionChange(int newWidth, int newHeight) {
    if (this->width != newWidth || this->height != newHeight) {
        if (this->width == 0) {
            DLL_Log("[VideoEncoder] Initial resolution discovered: %dx%d (Input: %dx%d)", newWidth, newHeight, newWidth, newHeight);
        } else if (fileOpened) {
            return true;
        } else {
            DLL_Log("[VideoEncoder] Resolution CHANGE detected: %dx%d -> %dx%d", this->width, this->height, newWidth,
                    newHeight);
            if (!fileOpened && initDone) {
                DLL_Log("[VideoEncoder] Reinitializing encoder at correct resolution (pre-file-open)");
                CleanupVideoProcessor();
                avcodec_free_context(&codecCtx);
                ReleaseEncoderFramesContexts();
                stream = nullptr;
                if (fmtCtx) {
                    avformat_free_context(fmtCtx);
                    fmtCtx = nullptr;
                    AllocateOutputContextForContainer(&fmtCtx, savedConfig);
                }
                const AVCodec* c = avcodec_find_encoder_by_name(savedConfig.encoder.c_str());
                if (c)
                    codecCtx = avcodec_alloc_context3(c);
                audioStreamIndex = -1;
                initDone = false;
            }
        }
        this->width = newWidth;
        this->height = newHeight;
    }
    return true;
}

bool VideoEncoder::OpenOutputAndWriteHeader() {
    if (fileOpened)
        return true;

    DLL_Log("[VideoEncoder] Opening output target: %s", OutputTargetForLog().c_str());
    auto closeRejectedOutput = [this](const char* reason) {
        if (!(fmtCtx->oformat->flags & AVFMT_NOFILE) && fmtCtx->pb) {
            if (!liveOutput && outputSink.IsOpen()) {
                outputSink.Discard(&fmtCtx->pb);
                return;
            }
            ArmOutputIoDeadline();
            const int closeResult = avio_closep(&fmtCtx->pb);
            ClearOutputIoDeadline();
            if (closeResult < 0)
                DLL_Log("[VideoEncoder] ERROR: Failed to close %s output: %d", reason, closeResult);
        }
    };

    if (!(fmtCtx->oformat->flags & AVFMT_NOFILE)) {
        AVDictionary* ioOptions = nullptr;
        fmtCtx->interrupt_callback.callback = InterruptOutputIo;
        fmtCtx->interrupt_callback.opaque = this;
        if (liveOutput) {
            fmtCtx->flags |= AVFMT_FLAG_FLUSH_PACKETS;
            fmtCtx->max_delay = 0;
            fmtCtx->max_interleave_delta = 100000;
            ConfigureLiveMuxTimestampOffset();
            av_dict_set(&ioOptions, "rw_timeout", "5000000", 0);
            av_dict_set(&ioOptions, "tcp_nodelay", "1", 0);
            if (outputFilename.rfind("rtmps://", 0) == 0)
                av_dict_set(&ioOptions, "tls_verify", "1", 0);
        } else if (!outputReservation.ReleaseToWriter()) {
            DLL_Log("[VideoEncoder] ERROR: Reserved output identity changed before mux open: %s",
                    OutputTargetForLog().c_str());
            return false;
        }

        ArmOutputIoDeadline();
        const int openResult = OpenOutputIo(&ioOptions);
        ClearOutputIoDeadline();
        av_dict_free(&ioOptions);
        if (openResult < 0) {
            DLL_Log("[VideoEncoder] Failed to open output target: %d", openResult);
            RequestLiveOutputFailure("open", openResult);
            return false;
        }
    }

    DLL_Log("[VideoEncoder] fmtCtx has %d streams before write_header", fmtCtx->nb_streams);
    for (unsigned int i = 0; i < fmtCtx->nb_streams; i++) {
        AVStream* currentStream = fmtCtx->streams[i];
        AVCodecParameters* parameters = currentStream->codecpar;
        DLL_Log(
            "[VideoEncoder] Stream %d: type=%d codec_id=%d w=%d h=%d extradata=%p extradata_size=%d",
            i, parameters->codec_type, parameters->codec_id, parameters->width, parameters->height,
            parameters->extradata, parameters->extradata_size);
    }

    if (fmtCtx->priv_data) {
        if (liveOutput) {
            av_opt_set(fmtCtx->priv_data, "flvflags", "no_duration_filesize", 0);
        } else {
            av_opt_set(fmtCtx->priv_data, "reserve_index_space", "2000000", 0);
            const char* muxer = fmtCtx->oformat && fmtCtx->oformat->name ? fmtCtx->oformat->name : "?";
            const char* crashSafety = "none (index at the end)";
            if (ce::media::IsMatroskaMuxer(fmtCtx))
                crashSafety = "clusters <= 1000 ms";
            else if (savedConfig.fragmentedMp4 && ce::media::IsMp4FamilyMuxer(fmtCtx))
                crashSafety = "fragments of ~1 s";
            if (ce::media::ApplyCrashSafeMuxing(fmtCtx, savedConfig.fragmentedMp4))
                DLL_Log("[VideoEncoder] crash-safe muxing: %s %s", muxer, crashSafety);
            else
                DLL_Log("[VideoEncoder] WARN: %s refused the crash-safe muxing options; an interrupted recording may "
                        "lose more of its end", muxer);
        }
    }
    if (!liveOutput && !ce::media::RequireMicrosecondMatroskaTimestampPrecision(fmtCtx)) {
        DLL_Log("[VideoEncoder] ERROR: Matroska timestamp_precision=1000 is required but unavailable");
        closeRejectedOutput("rejected");
        return false;
    }
    if (!ValidateFormatContextForHeader(fmtCtx)) {
        closeRejectedOutput("invalid");
        return false;
    }

    ArmOutputIoDeadline();
    const int headerResult = avformat_write_header(fmtCtx, nullptr);
    ClearOutputIoDeadline();
    if (headerResult < 0) {
        char error[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(headerResult, error, sizeof(error));
        DLL_Log("[VideoEncoder] Failed to write output header: %d (%s)", headerResult, error);
        RequestLiveOutputFailure("write_header", headerResult);
        closeRejectedOutput("header-failed");
        return false;
    }

    DLL_Log("[VideoEncoder] Stream time_base after write_header: %d/%d (codec: %d/%d)", stream->time_base.num,
            stream->time_base.den, codecCtx->time_base.num, codecCtx->time_base.den);
    if (replayBufferEnabled) {
        replayBuffer.CaptureStreams(fmtCtx, stream ? stream->index : 0);
    }
    if (fmtCtx->pb) {
        ArmOutputIoDeadline();
        avio_flush(fmtCtx->pb);
        ClearOutputIoDeadline();
        if (fmtCtx->pb->error < 0) {
            const int flushError = fmtCtx->pb->error;
            DLL_Log("[VideoEncoder] Failed to flush output header: %d", flushError);
            RequestLiveOutputFailure("flush_header", flushError);
            closeRejectedOutput("flush-failed");
            return false;
        }
    }

    fileOpened = true;
    lockedGeometryWidth = static_cast<uint32_t>(width);
    lockedGeometryHeight = static_cast<uint32_t>(height);
    DLL_Log("[VideoEncoder] Output header accepted target=%s mode=%s geometry=%ux%u", OutputTargetForLog().c_str(),
            liveOutput ? "live" : "recording", lockedGeometryWidth, lockedGeometryHeight);
    return true;
}

void VideoEncoder::LogFrameRateStats(int64_t timestamp, int fpsLogIntervalFrames) {
    inputFrameCount++;

    if (startPts < 0) {
        needsCounterReset = true;
    }

    if (outputFrameCount - lastLogFrameCount >= fpsLogIntervalFrames) {
        if (startPts >= 0 && timestamp > startPts) {
            double elapsedSec = (double)(timestamp - startPts) / 1000000.0;
            double outputFps = (elapsedSec > 0.001) ? ((double)outputFrameCount / elapsedSec) : 0.0;
            DLL_Log("[FPS] Output: %.1f frames, %.1f fps over %.1fs", (double)outputFrameCount, outputFps, elapsedSec);
        }
        lastLogFrameCount = outputFrameCount;
    }

    if (needsCounterReset) {
        encodeFrameCounter = 0;
        lastLogFrameCount = 0;
        needsCounterReset = false;
        DLL_Log("[VideoEncoder] Reset frameCounter for new recording");
    }

    encodeFrameCounter++;

}

bool VideoEncoder::WaitForFrameFence(ID3D11Fence*& d3d11Fence, uint64_t fenceValue,
                                     ID3D11Texture2D* bgraTex, FrameStats& stats,
                                     std::chrono::high_resolution_clock::time_point& afterFence,
                                     HANDLE inputFenceHandle, uint32_t sourcePid) {
    D3D11ScopedLock lock(instance.d3d11Mutex);

    HRESULT hr = S_OK;

    auto beforeFence = PerfTimer::now();
    if (d3d11Fence) {
        const uint64_t completedValue = d3d11Fence->GetCompletedValue();
        const auto readiness = ce::frame_fence::Classify(completedValue, fenceValue);
        if (readiness == ce::frame_fence::Readiness::Removed) {
            const HRESULT deviceReason = d3d11Device->GetDeviceRemovedReason();
            const auto log = diagnostics.deviceRemovalLog.Observe(ce::log_meter::FieldKey(cachedTransportGeneration, deviceReason),
                                                GetTickCount64());
            if (log) {
                DLL_Log("[VideoEncoder] Shared fence removed: generation=%u deviceReason=0x%08X; "
                        "rejecting removed transport without submitting a GPU wait%s", cachedTransportGeneration,
                        static_cast<unsigned>(deviceReason), ce::log_meter::SuppressedNote(log.suppressed).c_str());
            }
            bgraTex->Release();
            d3d11Fence->Release();
            d3d11Fence = nullptr;
            removedFrameTransport.Mark(reinterpret_cast<uintptr_t>(inputFenceHandle), sourcePid, cachedTransportGeneration);
            for (int slot = 0; slot < SHARED_TEXTURE_SLOT_COUNT; ++slot) {
                if (cachedSharedTextures[slot]) cachedSharedTextures[slot]->Release();
                cachedSharedTextures[slot] = nullptr;
                cachedTextureHandles[slot] = nullptr;
            }
            if (cachedD3D11Fence) cachedD3D11Fence->Release();
            cachedD3D11Fence = nullptr;
            cachedFenceHandle = nullptr;
            lastFrameDeferred.store(false, std::memory_order_relaxed);
            return false;
        }
        if (readiness == ce::frame_fence::Readiness::Pending) {
            if (!fenceEvent) {
                fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
                if (!fenceEvent) {
                    hr = HRESULT_FROM_WIN32(GetLastError());
                }
            }
            if (SUCCEEDED(hr)) {
                hr = d3d11Fence->SetEventOnCompletion(fenceValue, fenceEvent);
            }
            DWORD waitRes = SUCCEEDED(hr) ? WaitForSingleObject(fenceEvent, 0) : WAIT_FAILED;
            if (waitRes == WAIT_FAILED && SUCCEEDED(hr)) {
                hr = HRESULT_FROM_WIN32(GetLastError());
            }
            if (waitRes == WAIT_TIMEOUT) {
                const uint64_t nowTick = GetTickCount64();
                if (nowTick - diagnostics.fenceDeferLogTick >= 1000) {
                    diagnostics.fenceDeferLogTick = nowTick;
                    DLL_Log(
                        "[VideoEncoder] Frame %d: fence not ready (value=%llu completed=%llu generation=%u); "
                        "deferring frame",
                        encodeFrameCounter, static_cast<unsigned long long>(fenceValue),
                        static_cast<unsigned long long>(d3d11Fence->GetCompletedValue()), cachedTransportGeneration);
                }
                bgraTex->Release();
                d3d11Fence->Release();
                d3d11Fence = nullptr;
                lastFrameDeferred.store(true, std::memory_order_relaxed);
                return false;
            }
        }
    }
    afterFence = PerfTimer::now();
    stats.fenceWaitMs = PerfTimer::elapsed_ms(beforeFence, afterFence);

    if (d3d11Fence) {
        d3d11Fence->Release();
        d3d11Fence = nullptr;
    }

    if (FAILED(hr)) {
        const auto log = diagnostics.fenceWaitFailureLog.Observe(ce::log_meter::FieldKey(hr, cachedTransportGeneration),
                                                GetTickCount64());
        if (log) {
            DLL_Log("[VideoEncoder] Shared fence completion check failed HR=%x generation=%u%s", hr,
                    cachedTransportGeneration, ce::log_meter::SuppressedNote(log.suppressed).c_str());
        }
        bgraTex->Release();
        return false;
    }

    return true;
}

bool VideoEncoder::ConvertFrameToYuv(ID3D11Texture2D* bgraTex, bool useDirectRgbPath, AVFrame** outFrame,
                                     FrameStats& stats, std::chrono::high_resolution_clock::time_point& afterConvert) {
    AVFrame* d3d11Frame = nullptr;

    if (!useDirectRgbPath && !videoProcessorInit) {
        if (!InitVideoProcessor()) {
            DLL_Log("[VideoEncoder] Frame %d: VP init failed", encodeFrameCounter);
            return false;
        }
    }

    auto beforeConvert = PerfTimer::now();
    d3d11Frame = av_frame_alloc();
    if (!d3d11Frame) {
        return false;
    }
    d3d11Frame->format = AV_PIX_FMT_D3D11;
    d3d11Frame->width = codecCtx->width;
    d3d11Frame->height = codecCtx->height;

    if (useDirectRgbPath) {
        const int frameRet = ce::media::GetEncoderPoolFrame(d3d11FramesCtx, d3d11Frame);
        if (frameRet < 0 || !d3d11Frame->data[0]) {
            DLL_Log("[VideoEncoder] Frame %d: Failed to allocate D3D11 HW frame for direct RGB path: %d",
                    encodeFrameCounter, frameRet);
            av_frame_free(&d3d11Frame);
            return false;
        }

        if (!PrepareD3D11TextureForEncode(bgraTex, EncoderFrameTexture(d3d11Frame), CursorCompositionActive(), 0,
                                          0)) {
            DLL_Log("[VideoEncoder] Frame %d: Direct D3D11 RGB preparation failed", encodeFrameCounter);
            av_frame_free(&d3d11Frame);
            return false;
        }
    } else {
        if (!ConvertBGRAtoNV12(bgraTex, d3d11Frame, CursorCompositionActive(), true)) {
            DLL_Log("[VideoEncoder] Frame %d: GPU color conversion failed", encodeFrameCounter);
            av_frame_free(&d3d11Frame);
            return false;
        }

        d3d11Frame->width = scalingEnabled ? outputWidth : width;
        d3d11Frame->height = scalingEnabled ? outputHeight : height;
    }

    afterConvert = PerfTimer::now();
    stats.colorConvertMs = PerfTimer::elapsed_ms(beforeConvert, afterConvert);
    if (!ApplyFrameColorMetadata(d3d11Frame, codecCtx, savedConfig.hdrNominalPeakNits)) {
        av_frame_free(&d3d11Frame);
        return false;
    }

    *outFrame = d3d11Frame;
    return true;
}

bool VideoEncoder::SubmitFrameForEncode(AVFrame* d3d11Frame, int64_t timestamp, int64_t effectiveStartPts,
                                         std::chrono::high_resolution_clock::time_point frameStart, std::chrono::high_resolution_clock::time_point afterOpen,
                                         std::chrono::high_resolution_clock::time_point afterConvert,
                                         std::chrono::high_resolution_clock::time_point afterFence, FrameStats& stats) {
    const int64_t targetPts = ComputeTargetVideoPts(timestamp, savedConfig.useVFR, savedConfig.fps,
                                                    effectiveStartPts, lastAssignedVideoPts, false);

    AVPacket* pkt = av_packet_alloc();
    int packetCount = 0;

    auto encodeStart = PerfTimer::now();

    bool success = true;

    d3d11Frame->pts = targetPts;
    if (forceKeyframeOnResume) {
        d3d11Frame->pict_type = AV_PICTURE_TYPE_I;
        forceKeyframeOnResume = false;
    } else {
        d3d11Frame->pict_type = AV_PICTURE_TYPE_NONE;
    }
    AVFrame* encoderInputFrame = PrepareEncoderInputFrame(d3d11Frame);

    if (encoderInputFrame) {
        success = SendFrameToEncoder(encoderInputFrame, ce::media::gpu_stage::Path::Fresh, "Inject", pkt,
                                     &packetCount);
    } else {
        success = false;
    }
    if (encoderInputFrame != d3d11Frame) {
        av_frame_free(&encoderInputFrame);
    }

    auto afterEncode = PerfTimer::now();
    stats.ptsMs = RoundUsToMs(timestamp);
    stats.textureOpenMs = PerfTimer::elapsed_ms(frameStart, afterOpen);
    stats.colorConvertMs = PerfTimer::elapsed_ms(afterOpen, afterConvert);
    stats.encodeMs = PerfTimer::elapsed_ms(encodeStart, afterEncode);
    stats.totalMs = PerfTimer::elapsed_ms(frameStart, afterEncode);

    lastEncodeTimeUs = (int64_t)(PerfTimer::elapsed_ms(afterFence, afterEncode) * 1000.0);
    lastFenceWaitUs = (int64_t)(stats.fenceWaitMs * 1000.0);
    stats.packetsProduced = packetCount;

    av_packet_free(&pkt);

    return success;
}

void VideoEncoder::LogFramePerformance(const FrameStats& stats, double expectedFrameMs,
                                       int fpsLogIntervalFrames) {
    if (stats.totalMs > expectedFrameMs * 2 || encodeFrameCounter <= 5 || encodeFrameCounter % 30 == 0) {
        std::string features = "";
        if (IsConfiguredNvencLookaheadActive(savedConfig.lookahead))
            features += "Lookahead ";
        if (savedConfig.spatialAq || savedConfig.temporalAq)
            features += "AQ ";
        if (savedConfig.bFrames > 0)
            features += "B-Frames ";
        if (IsConfiguredNvencMultipassActive(savedConfig))
            features += "Multipass ";

        const char* slowLabel = (stats.totalMs > expectedFrameMs * 2) ? "(SLOW!)" : "";

        DLL_Log(
            "[PERF] Frame %d: TOTAL=%.2fms %s fence=%.2f convert=%.2f "
            "encode=%.2f pts=%lldms packets=%d [Features: %s] timing=cpu-wall-or-submit",
            encodeFrameCounter, stats.totalMs, slowLabel, stats.fenceWaitMs, stats.colorConvertMs, stats.encodeMs,
            stats.ptsMs, stats.packetsProduced, features.c_str());
    }

    if (encodeFrameCounter % fpsLogIntervalFrames == 0) {
        double avgFence = diagnostics.frameAnalysis.totalFenceWait / diagnostics.frameAnalysis.framesEncoded;
        double avgConvert = diagnostics.frameAnalysis.totalColorConvert / diagnostics.frameAnalysis.framesEncoded;
        double avgEncode = diagnostics.frameAnalysis.totalEncode / diagnostics.frameAnalysis.framesEncoded;
        double avgTotal = avgFence + avgConvert + avgEncode;

        const char* bottleneck = "ENCODE";
        double maxTime = avgEncode;
        if (avgFence > maxTime) {
            bottleneck = "FENCE_WAIT";
            maxTime = avgFence;
        }
        if (avgConvert > maxTime) {
            bottleneck = "COLOR_CONV";
            maxTime = avgConvert;
        }

        DLL_Log(
            "[PERF SUMMARY] Frames=%lld Avg: total=%.2fms fence=%.2f "
            "convert=%.2f "
            "encode=%.2f | Max=%.2fms SlowFrames=%d | Bottleneck=%s | timing=cpu-wall-or-submit",
            diagnostics.frameAnalysis.framesEncoded, avgTotal, avgFence, avgConvert, avgEncode, diagnostics.frameAnalysis.maxFrameTime, diagnostics.frameAnalysis.slowFrameCount, bottleneck);

        if (stats.actualPtsDiff > 0) {
            const double jitter = static_cast<double>(stats.actualPtsDiff - stats.expectedPtsDiff);
            DLL_Log("[SMOOTHNESS] Expected=%0.2fms Actual=%0.2fms Jitter=%0.2fms",
                    static_cast<double>(stats.expectedPtsDiff), static_cast<double>(stats.actualPtsDiff), jitter);
        }
    }
}
