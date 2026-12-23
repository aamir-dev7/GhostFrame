#include "media_main_internal.h"

#include "common/capture/capture_retarget_policy.h"
#include "common/platform/ansi_path.h"

MediaProcessSession::MediaProcessSession(const ce::role::RoleContext& context)
    : roleContext(context), channel(context.channel) {}

int MediaProcessSession::Run(const AppConfig& initialConfig) {
    config = initialConfig;
    MediaState().recordingManifestLogPath =
        IsAnyLoggingEnabled(initialConfig.logLevel) ? initialConfig.logFilePath : std::string{};

    latencyChannel = ce::av_sync::MapInheritedLatencyChannel(roleContext.latencyChannelHandle);
    MediaState().resultSlot = ce::media_result::MapInheritedSlot(roleContext.resultSlotHandle);
    LogInfo("[MediaResult] Result slot %s", MediaState().resultSlot ? "attached" : "absent; exit code only");

    const int initStatus = Init();
    if (initStatus != 0) {
        Shutdown();
        return initStatus;
    }
    Loop();
    Shutdown();
    const uint32_t exitCode =
        ce::media_result::EncodeExitCode(MediaState().lastFinalization.status, MediaState().lastFinalization.flags);
    LogInfo("[MediaResult] Exiting with code 0x%08X (result=%s finalizations=%u)", exitCode,
            ce::media_result::StatusName(MediaState().lastFinalization.status),
            MediaState().lastFinalization.finalizationCount);
    return static_cast<int>(exitCode);
}

void MediaProcessSession::ensureReadinessEvents() {
    if (roleContext.controllerPid == 0) {
        return;
    }
    if (!mediaReadyEvent) {
        wchar_t name[96] = {};
        swprintf_s(name, L"Local\\GhostFrame_MediaReady_%08X", roleContext.controllerPid);
        mediaReadyEvent = CreateEventW(nullptr, TRUE, FALSE, name);
    }
    if (!mediaErrorEvent) {
        wchar_t name[96] = {};
        swprintf_s(name, L"Local\\GhostFrame_MediaError_%08X", roleContext.controllerPid);
        mediaErrorEvent = CreateEventW(nullptr, TRUE, FALSE, name);
    }
}

void MediaProcessSession::resetReadinessEvents() {
    ensureReadinessEvents();
    if (mediaReadyEvent) {
        ResetEvent(mediaReadyEvent);
    }
    if (mediaErrorEvent) {
        ResetEvent(mediaErrorEvent);
    }
}

void MediaProcessSession::signalMediaError() {
    ensureReadinessEvents();
    if (mediaReadyEvent) {
        ResetEvent(mediaReadyEvent);
    }
    if (mediaErrorEvent) {
        SetEvent(mediaErrorEvent);
    }
}

void MediaProcessSession::publishCurrentReadiness() {
    ensureReadinessEvents();
    const bool engineOk = mediaEngineReady && MediaState().engine != 0;
    const bool gameMode = isGameCaptureMode();
    const bool screenGrabOrAuto = IsPreferredScreenGrab() || isAutoCaptureConfig();
    bool captureOk = true;
    if (!MediaState().audioOnly) {
        if (gameMode) {
            // In Game Mode, idle startup before a game launches must stay Ready once D3D11 is prewarmed.
            captureOk = (d3dDevice != nullptr);
        } else if (screenGrabOrAuto) {
            captureOk = (d3dDevice != nullptr &&
                         (!isExplicitScreenGrabConfig() || static_cast<bool>(MediaState().wgcCap.Read())));
        }
    }
    const bool audioOnly = MediaState().audioOnly;
    const bool encoderOk =
        audioOnly || (MediaState().pSharedMem && MediaState().pSharedMem->runtimeState.activeEncoderName[0] != '\0');
    const bool ready = engineOk && captureOk && encoderOk;
    if (ready) {
        if (mediaErrorEvent) {
            ResetEvent(mediaErrorEvent);
        }
        if (mediaReadyEvent) {
            SetEvent(mediaReadyEvent);
        }
    } else {
        if (mediaReadyEvent) {
            ResetEvent(mediaReadyEvent);
        }
        if (mediaErrorEvent) {
            SetEvent(mediaErrorEvent);
        }
    }
    LogInfo("[Media] Readiness published: ready=%d engine=%d capture=%d encoder=%d encoderName=%s",
            ready ? 1 : 0, engineOk ? 1 : 0, captureOk ? 1 : 0, encoderOk ? 1 : 0,
            (MediaState().pSharedMem && MediaState().pSharedMem->runtimeState.activeEncoderName[0] != '\0')
                ? MediaState().pSharedMem->runtimeState.activeEncoderName
                : "(none)");
}

int MediaProcessSession::Init() {
    const ce::media_role::RolePaths paths =
        ce::media_role::DeriveRolePaths(roleContext.packageDir, roleContext.configPath);
    configPath = paths.configPath;
    mediaCacheDir = paths.mediaCacheDir;

    ce::status_overlay::SetControllerPid(roleContext.controllerPid);
    ensureReadinessEvents();
    resetReadinessEvents();

    if (!ensureMediaEngineReady()) {
        signalMediaError();
        return 1;
    }

    LogInfo("[Media] SharedMemory Layout Check:");
    LogInfo("[Media] sizeof(FrameSlot) = %zu", sizeof(FrameSlot));
    LogInfo("[Media] sizeof(CaptureState) = %zu", sizeof(CaptureState));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
    LogInfo("[Media] offsetof(frameRing) = %zu", offsetof(SharedMemoryLayout, frameRing));
    LogInfo("[Media] offsetof(runtimeState) = %zu", offsetof(SharedMemoryLayout, runtimeState));
#pragma GCC diagnostic pop

    if (isExplicitScreenGrabConfig()) {
        SetPreferredScreenGrab(true);
        LogInfo("[Media] Using %s mode (explicit)", isExplicitDxgiDupConfig() ? "DXGI duplication" : "WGC");
    }

    LogInfo("[Media] Attempting to connect to shared memory...");

    for (int retry = 0; retry < 10 && !MediaState().pSharedMem; retry++) {
        HANDLE hDiscovery = OpenFileMappingW(FILE_MAP_READ, FALSE, SHARED_MEM_DISCOVERY);
        if (hDiscovery) {
            DiscoveryInfo* pDiscovery =
                (DiscoveryInfo*)MapViewOfFile(hDiscovery, FILE_MAP_READ, 0, 0, sizeof(DiscoveryInfo));

            if (ValidateDiscoveryInfo(pDiscovery) && pDiscovery->GetInjectPid() != 0) {
                wchar_t sharedMemName[64];
                GenerateSharedMemName(sharedMemName, 64, pDiscovery->GetInjectPid());

                MediaState().hMapFile = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, sharedMemName);
                if (MediaState().hMapFile) {
                    MediaState().liveSharedMem = (SharedMemoryLayout*)MapViewOfFile(
                        MediaState().hMapFile, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedMemoryLayout));
                    MediaState().pSharedMem = MediaState().liveSharedMem;

                    if (MediaState().pSharedMem && ValidateSharedMemory(MediaState().pSharedMem) && MediaState().pSharedMem->GetHostPID() != 0) {
                        LogInfo("[Media] Connected via discovery (inject PID: %u, ABI: 0x%08X)",
                                pDiscovery->injectPid.load(), SHARED_MEMORY_ABI_SIGNATURE);
                        UnmapViewOfFile(pDiscovery);
                        CloseHandle(hDiscovery);
                        break;
                    }

                    if (MediaState().pSharedMem) {
                        LogError(
                            "[Media] Rejected shared memory header: magic=0x%08X version=%u size=%u abi=0x%08X "
                            "expected=(0x%08X,%u,%zu,0x%08X)",
                            MediaState().pSharedMem->GetMagic(), MediaState().pSharedMem->GetVersion(),
                            MediaState().pSharedMem->structSize.load(std::memory_order_acquire),
                            MediaState().pSharedMem->abiSignature.load(std::memory_order_acquire), SHARED_MEMORY_MAGIC,
                            SHARED_MEMORY_VERSION, sizeof(SharedMemoryLayout), SHARED_MEMORY_ABI_SIGNATURE);
                    }

                    if (MediaState().liveSharedMem) {
                        MediaState().pSharedMem = nullptr;
                        UnmapViewOfFile(MediaState().liveSharedMem);
                        MediaState().liveSharedMem = nullptr;
                    }
                    CloseHandle(MediaState().hMapFile);
                    MediaState().hMapFile = NULL;
                }
                UnmapViewOfFile(pDiscovery);
            }
            CloseHandle(hDiscovery);
        }

        if (!MediaState().pSharedMem) {
            Sleep(50);
        }
    }

    if (MediaState().pSharedMem) {
        if (MediaState().pSharedMem->GetShmemMappingCreated()) {
            wchar_t shmemName[64];
            GenerateShmemName(shmemName, 64, MediaState().pSharedMem->GetHostPID());
            MediaState().hMapShmem = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, shmemName);
            if (MediaState().hMapShmem) {
                size_t mapSize = MediaState().pSharedMem->GetShmemMappingSize();
                MediaState().pShmem = (ShmemBuffer*)MapViewOfFile(MediaState().hMapShmem, FILE_MAP_ALL_ACCESS, 0, 0, mapSize);
                if (MediaState().pShmem) {
                    LogInfo("[Media] Connected to separate Shmem mapping '%ls' (mapped %zu bytes)", shmemName, mapSize);
                }
            }
        }

        if (mediaEngineReady) {
            ce::mediaengine_api::MediaEngine_SetSharedMem(MediaState().engine, MediaState().pSharedMem.get(),
                                                          MediaState().pShmem);
        }

        if (!isGameCaptureMode() || isExplicitScreenGrabConfig()) {
            SetPreferredScreenGrab(true);
            LogInfo("[Media] Connected to shared memory - using %s for %s capture",
                    isExplicitDxgiDupConfig() ? "DXGI duplication" : (!isGameCaptureMode() ? "DXGI duplication" : "WGC"),
                    isGameCaptureMode() ? "game" : "desktop");
        } else {
            SetPreferredScreenGrab(false);
            LogInfo("[Media] Connected to shared memory - using game mode target routing");
        }
    } else if (isExplicitInjectConfig() && config.profileWgcTargets.empty() &&
               config.profileDxgiDupTargets.empty()) {
        LogError("[Media] Failed to connect to shared memory in inject mode!");
        signalMediaError();
        unloadMediaEngineIdle();
        return 1;
    } else {
        SetPreferredScreenGrab(true);
        LogInfo("[Media] Shared memory not available - using a configured screen-grab route");
    }

    if (IsPreferredScreenGrab() || isAutoCaptureConfig() || isGameCaptureMode()) {
        if (!ensureMediaEngineReady()) {
            signalMediaError();
            return 1;
        }
        d3dDevice = ce::mediaengine_api::MediaEngine_GetD3D11Device(MediaState().engine);
        if (!d3dDevice) {
            if (IsPreferredScreenGrab() || isGameCaptureMode()) {
                LogError("[Media] Failed to get D3D11 device");
                signalMediaError();
                unloadMediaEngineIdle();
                return 1;
            }
        } else {
            ApplyMediaGpuSchedulingPriorityForDevice(config, d3dDevice);
            d3dDevice->GetImmediateContext(&d3dContext);
            if (!isExplicitInjectConfig() || !isGameCaptureMode()) {
                prepareCaptureForRecordingStart();
            }
            LogInfo("[Media] Screen-grab device ready; startup capture target primed");
        }
    }

    LogInfo("[Media] Process started (PID: %lu) Mode: %s", GetCurrentProcessId(),
            IsPreferredScreenGrab() ? "WGC" : "inject");
    if (roleContext.ownsProcess)
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);

    QueryPerformanceFrequency(&qpcFreq);
    publishCurrentReadiness();

    return 0;
}

void MediaProcessSession::unloadMediaEngineIdle() {
    releaseMediaEngine();
    LogInfo("[Media] MediaEngine unloaded for idle state");
}

void MediaProcessSession::releaseMediaEngine() {
    destroyMediaEngine();
    if (mediaEngineLoaded) {
        MediaEngine_Unload();
        mediaEngineLoaded = false;
    }
}

void MediaProcessSession::destroyMediaEngine() {
    if (MediaState().engine) {
        ce::mediaengine_api::MediaEngine_Destroy(MediaState().engine);
        MediaState().engine = 0;
    }
    mediaEngineReady = false;
}

bool MediaProcessSession::ensureMediaEngineReady() {
    if (mediaEngineReady && MediaState().audioOnly) {
        LogInfo("[Media] Re-initializing MediaEngine for audio-only mode");
        releaseMediaEngine();
        mediaEngineReady = false;
    }

    if (mediaEngineReady) {
        return true;
    }

    const MediaEngineDllSearch dllSearch =
        roleContext.ownsProcess ? MediaEngineDllSearch::ProcessDefault : MediaEngineDllSearch::LoadScoped;
    if (!MediaEngine_Load(roleContext.packageDir, dllSearch)) {
        LogError("[Media] Failed to load ghostframe_media.dll");
        return false;
    }
    mediaEngineLoaded = true;

    ApplyMediaEngineLogging(IsDebugLoggingEnabled(config.logLevel));
    MediaEngineCreateDesc desc{};
    desc.structSize = sizeof(desc);
    desc.logCallback = MediaEngineSessionLog;
    desc.logContext = &MediaState();
    desc.roleHostPath = roleContext.roleHostPath.empty() ? nullptr : roleContext.roleHostPath.c_str();
    if (!ce::mediaengine_api::MediaEngine_Create(&desc, &MediaState().engine)) {
        LogError("[Media] Failed to create the MediaEngine pipeline");
        releaseMediaEngine();
        return false;
    }
    if (MediaState().audioOnly && ce::mediaengine_api::MediaEngine_SetAudioOnly) {
        ce::mediaengine_api::MediaEngine_SetAudioOnly(MediaState().engine, true);
    }
    if (!MediaState().recording.load(std::memory_order_acquire)) {
        MeasureRenderLatencyOnce(config, mediaCacheDir, latencyChannel);
    }
    ApplyAutoDetectedRenderLatencyToConfig(config);
    ApplyOriginalFpsFromCaptureDisplay(config);
    ApplyEncoderCapacityFpsGuard(config);

    if (!ce::mediaengine_api::MediaEngine_Init(MediaState().engine, &config)) {
        LogError("[Media] Failed to initialize MediaEngine");
        releaseMediaEngine();
        return false;
    }

    if (MediaState().pSharedMem || MediaState().pShmem) {
        ce::mediaengine_api::MediaEngine_SetSharedMem(MediaState().engine, MediaState().pSharedMem.get(),
                                                      MediaState().pShmem);
    }

    mediaEngineReady = true;
    LogInfo("[Media] MediaEngine initialized");
    return true;
}

bool MediaProcessSession::isExplicitInjectConfig() {
    return IsInjectCaptureMethod(config.captureMethod);
}

bool MediaProcessSession::isExplicitWgcConfig() {
    return IsWgcCaptureMethod(config.captureMethod);
}

bool MediaProcessSession::isExplicitDxgiDupConfig() {
    return IsDxgiDupCaptureMethod(config.captureMethod);
}

bool MediaProcessSession::isExplicitScreenGrabConfig() {
    return IsScreenGrabCaptureMethod(config.captureMethod);
}

bool MediaProcessSession::isAutoCaptureConfig() {
    return IsAutoCaptureMethod(config.captureMethod);
}

void MediaProcessSession::setWgcPreferenceAfterFailure() {
    SetPreferredScreenGrab(isExplicitScreenGrabConfig() || isAutoCaptureConfig());
}

bool MediaProcessSession::isInjectCaptureTarget(const std::string& processName, const std::string& processPath) {
    if (const ApplicationProfile* profile = FindApplicationProfileForProcess(config, processName, processPath)) {
        return profile->resolvedVideoCapture == ApplicationVideoCapture::kInject;
    }
    const bool gameWhitelistMatched =
        !processName.empty() && MatchesProcessEntries(config.gameWhitelist, processName, processPath);
    return ce::capture_policy::ShouldUseInjectCaptureForAutoTarget(isExplicitInjectConfig(), isAutoCaptureConfig(),
                                                                   gameWhitelistMatched);
}

bool MediaProcessSession::isInjectCaptureTargetForSource(uint32_t sourcePid, const std::string& knownName) {
    const ce::process::ProcessIdentityResult identity = GetProcessIdentityFromPID(sourcePid);
    const std::string processName = !knownName.empty() && knownName != "unknown" ? knownName : identity.imageName;
    return isInjectCaptureTarget(processName, identity.imagePath);
}

void MediaProcessSession::applyWgcOptions(WGCCapture* capture) {
    if (!capture) {
        return;
    }
    capture->SetSkipSplitDeviceFlush(config.wgcSkipSplitDeviceFlush);
    capture->SetSameDeviceCapture(config.wgcSameDeviceCapture);
    capture->SetAllowLossyBgra8Pool(config.wgcAllowLossyBgra8Pool);
    capture->SetVideoMemoryReservationMode(config.wgcVideoMemoryReservation);
    capture->SetHdrMode(config.hdrMode);
}

static void PublishLatchedSourceLossBeforeFinalization() {
    ce::capture_retarget::PublishLatchedSourceLossHealth(
        MediaState().sourceLossHealthFlags, MediaState().recordingHealthFlags,
        MediaState().pSharedMem ? &MediaState().pSharedMem->runtimeState.recordingHealthFlags : nullptr);
}

bool StartRecording(AppConfig& config, bool replayOnly) {
    if (MediaState().recording)
        return true;

    MediaState().privacyFailClosedStopRequested.store(false, std::memory_order_release);
    ResetRecordingHealthPublication();
    ce::capture_retarget::ResetSourceLossHealth(MediaState().sourceLossHealthFlags);
    LogInfo("[Media] Starting recording...");

    timeBeginPeriod(1);

    SetInjectVideoCaptureRequestedState(false, "recording start reset");

    if (MediaState().audioOnly) {
        LogInfo("[Media] Audio-only recording mode - skipping video capture");

        if (MediaState().pSharedMem) {
            StoreRelease(MediaState().pSharedMem->runtimeState.cmdStartRecording, false);
            StoreRelease(MediaState().pSharedMem->runtimeState.cmdStopRecording, false);
            StoreRelease(MediaState().pSharedMem->runtimeState.recordingFailureCode,
                         static_cast<uint32_t>(RecordingFailureCode::None));
            StoreRelease(MediaState().pSharedMem->runtimeState.mediaEndedRecording, uint64_t{0});
            SetRecordingVisibleState(false);
        }

        if (!ce::mediaengine_api::MediaEngine_StartRecording ||
            !ce::mediaengine_api::MediaEngine_StartRecording(MediaState().engine)) {
            LogError("[Media] Failed to start MediaEngine audio-only recording");
            SetRecordingVisibleState(false);
            PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed,
                                         "MediaEngine audio-only initialization");
            timeEndPeriod(1);
            MediaState().audioOnly = false;
            return false;
        }

        MediaState().recording = true;
        MediaState().recordingEverStarted.store(true, std::memory_order_release);
        SetRecordingVisibleState(true);
        SetCapturePipelinePhase(CapturePipelinePhase::kLive);

        LogInfo("[Media] Audio-only recording active");
        return true;
    }

    if (IsVideoCaptureDisabledMethod(config.captureMethod)) {
        LogError("[Media] Video recording is disabled by the active application profile");
        SetCaptureRequestedState(false);
        SetRecordingVisibleState(false);
        PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed,
                                     "active profile has video_capture=none");
        timeEndPeriod(1);
        return false;
    }

    const bool gameMode =
        (MediaState().pSharedMem &&
         MediaState().pSharedMem->runtimeState.desiredCaptureMode.load(std::memory_order_acquire) == 1u) ||
        ce::utf8::AsciiLowerCopy(config.captureMode) == "game";

    bool useScreenGrab = IsPreferredScreenGrab();
    if (!gameMode) {
        // Desktop mode strictly records the display monitor via DXGI duplication / WGC, never inject.
        useScreenGrab = true;
    } else if (IsScreenGrabCaptureMethod(config.captureMethod)) {
        useScreenGrab = true;
    } else if (IsInjectCaptureMethod(config.captureMethod)) {
        useScreenGrab = false;
    }
    SetActiveScreenGrab(useScreenGrab);

    if (gameMode && useScreenGrab) {
        const auto cap = MediaState().wgcCap.Read();
        if (!cap || !cap->IsWindowTarget()) {
            LogError("[Media] Game mode refused recording start: isolated game window target is unavailable");
            SetActiveScreenGrab(false);
            SetCaptureRequestedState(false);
            SetRecordingVisibleState(false);
            PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed,
                                         "Game mode target window unavailable");
            timeEndPeriod(1);
            return false;
        }
    }

    if (useScreenGrab && !MediaState().wgcCap) {
        LogError("[Media] WGC capture requested but no WGC target is available");
        SetActiveScreenGrab(false);
        SetCaptureRequestedState(false);
        SetRecordingVisibleState(false);
        PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed, "WGC target unavailable");
        timeEndPeriod(1);
        return false;
    }

    if (gameMode && !useScreenGrab && MediaState().pSharedMem) {
        const uint32_t targetPid = MediaState().pSharedMem->runtimeState.targetGamePid.load(std::memory_order_acquire);
        const uint32_t sourcePid = MediaState().pSharedMem->GetSourcePid();
        if (targetPid == 0 || (sourcePid != 0 && sourcePid != targetPid)) {
            LogError("[Media] Game mode inject start rejected target mismatch (targetPid=%u sourcePid=%u)",
                     targetPid, sourcePid);
            SetActiveScreenGrab(false);
            SetCaptureRequestedState(false);
            SetRecordingVisibleState(false);
            PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed,
                                         "Selected game target is not active");
            timeEndPeriod(1);
            return false;
        }
    }

    if (!useScreenGrab && MediaState().pSharedMem) {
        const uint32_t writeIndex = MediaState().pSharedMem->frameRing.writeIndex.load(std::memory_order_acquire);
        const uint32_t ingestIndex = MediaState().pSharedMem->frameRing.ingestIndex.load(std::memory_order_acquire);
        const uint32_t readIndex = MediaState().pSharedMem->frameRing.readIndex.load(std::memory_order_acquire);
        if (!IsFrameRingWindowValid(writeIndex, readIndex) ||
            static_cast<uint32_t>(ingestIndex - readIndex) > static_cast<uint32_t>(writeIndex - readIndex)) {
            LogError(
                "[Media] Inject recording rejected corrupt shared frame ring "
                "(write=%u ingest=%u read=%u distance=%u version=%u ABI=0x%08X)",
                writeIndex, ingestIndex, readIndex, static_cast<uint32_t>(writeIndex - readIndex),
                MediaState().pSharedMem->GetVersion(), MediaState().pSharedMem->abiSignature.load(std::memory_order_acquire));
            StoreRelease(MediaState().pSharedMem->runtimeState.recordingFailureCode,
                         static_cast<uint32_t>(RecordingFailureCode::SharedMemoryProtocolIntegrity));
            SetCaptureRequestedState(false);
            SetRecordingVisibleState(false);
            PublishRecordingStartFailure(RecordingFailureCode::SharedMemoryProtocolIntegrity,
                                         "corrupt shared frame ring");
            timeEndPeriod(1);
            return false;
        }
    }

    if (MediaState().pSharedMem) {
        StoreRelease(MediaState().pSharedMem->runtimeState.cmdStartRecording, false);
        StoreRelease(MediaState().pSharedMem->runtimeState.cmdStopRecording, false);
        StoreRelease(MediaState().pSharedMem->runtimeState.recordingFailureCode,
                     static_cast<uint32_t>(RecordingFailureCode::None));
        StoreRelease(MediaState().pSharedMem->runtimeState.mediaEndedRecording, uint64_t{0});
        SetRecordingVisibleState(false);
    }

    MediaState().injectSessionReset.store(true, std::memory_order_release);

    StopWgcCapturePipeline();
    StopInjectCapturePipeline();
    MediaState().frameQueue.Clear();
    ResetLastQueuedFrameCache();
    ResetInjectFrameRingToLatest("recording start");
    MediaState().injectDeliveredFirstFrame.store(false, std::memory_order_release);
    MediaState().rejectInjectFrames.store(false, std::memory_order_release);
    MediaState().isEncoderBottlenecked.store(false, std::memory_order_relaxed);
    MediaState().injectBufferedTrimmedFrames.store(0, std::memory_order_relaxed);
    MediaState().injectCadenceDroppedFrames.store(0, std::memory_order_relaxed);
    MediaState().injectDeferredFrames.store(0, std::memory_order_relaxed);
    MediaState().activePathMismatchFramesDiscarded.store(0, std::memory_order_relaxed);

    if (MediaState().pSharedMem) {
        ResetRuntimeDiagnostics(MediaState().pSharedMem);
        MediaState().pSharedMem->encoderQueueDepth.store(0, std::memory_order_relaxed);
        MediaState().pSharedMem->throttleCapture.store(false, std::memory_order_release);
        // A new recording never inherits the previous session's pause: leaving
        // the flag set starts it paused and the drawer shows "Resume".
        MediaState().pSharedMem->runtimeState.recordingPaused.store(0, std::memory_order_release);
    }

    EnsureInjectCaptureEvents();
    if (MediaState().injectCaptureShutdownEvent) {
        ResetEvent(MediaState().injectCaptureShutdownEvent);
    }
    if (MediaState().injectFrameReadyEvent) {
        ResetEvent(MediaState().injectFrameReadyEvent);
    }

    SetInjectVideoCaptureRequestedState(!useScreenGrab,
                                        useScreenGrab ? "screen-grab recording path" : "inject recording path");
    SetCaptureRequestedState(true);

    {
        const int fpsBeforeGuard = config.video.fps;
        const bool fpsResolved = ApplyOriginalFpsFromCaptureDisplay(config);
        ApplyEncoderCapacityFpsGuard(config);
        if (fpsResolved || config.video.fps != fpsBeforeGuard) {
            LogInfo("[Media] Original FPS: reloading encoder config with resolved %d fps (%d/%d)", config.video.fps,
                    config.video.fpsNumerator, config.video.fpsDenominator);
            if (ce::mediaengine_api::MediaEngine_ReloadConfig && MediaState().engine) {
                ce::mediaengine_api::MediaEngine_ReloadConfig(MediaState().engine, &config);
            }
        }
    }

    if (ce::mediaengine_api::MediaEngine_SetReplayOnly && MediaState().engine) {
        // Replay standby encodes into the ring only: the null muxer still
        // provides stream metadata, but no file is reserved or published.
        ce::mediaengine_api::MediaEngine_SetReplayOnly(MediaState().engine, replayOnly);
    }
    if (!ce::mediaengine_api::MediaEngine_StartRecording ||
        !ce::mediaengine_api::MediaEngine_StartRecording(MediaState().engine)) {
        LogError("[Media] Failed to start MediaEngine recording");
        SetInjectVideoCaptureRequestedState(false, "recording start failure");
        SetCaptureRequestedState(false);
        SetRecordingVisibleState(false);
        PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed, "MediaEngine initialization");
        timeEndPeriod(1);
        return false;
    }

    if (useScreenGrab) {
        RequestStatusOverlayDarkForCapture("screen-grab capture start");
    }

    MediaState().recording = true;
    MediaState().standby.store(replayOnly, std::memory_order_release);
    MediaState().recordingEverStarted.store(true, std::memory_order_release);
    MediaState().encoderRunning = true;
    MediaState().recordingUsesVfr.store(config.video.useVFR, std::memory_order_release);
    MediaState().drainOutstandingCfrTicks.store(false, std::memory_order_release);
    MediaState().cfrDrainStopQpc.store(0, std::memory_order_release);

    {
        auto configSnapshot = std::make_shared<const AppConfig>(config);
        MediaSessionState* session = &MediaState();
        MediaState().encoderThread = std::thread([configSnapshot, session]() {
            MediaSessionBinding binding(*session);
            NameMediaThread("encoder");
            EncoderThreadFunc(*configSnapshot);
        });
    }

    if (useScreenGrab && MediaState().wgcCap) {
        if (!StartWgcRecordingCapture(config)) {
            LogError("[Media] Failed to start WGC capture");
            MediaState().encoderRunning = false;
            JoinThreadWithTimeout(MediaState().encoderThread, 10000, "encoder");
            MediaState().recording = false;
            SetCaptureRequestedState(false);
            SetRecordingVisibleState(false);
            ce::mediaengine_api::MediaEngine_StopRecording(MediaState().engine, true);
            SetActiveScreenGrab(false);
            PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed, "WGC capture initialization");
            timeEndPeriod(1);
            return false;
        }
        LogInfo("[Media] Active recording path: %s bounded pull-drain %s (%d fps output)",
                MediaState().wgcCap->IsUsingDesktopDuplication() ? "DXGI-duplication" : "WGC",
                config.video.useVFR ? "VFR" : "CFR", config.video.fps);
    } else if (!useScreenGrab) {
        if (config.captureMethod == "auto" && MediaState().wgcCap && MediaState().autoWgcFallbackArmed.load(std::memory_order_acquire)) {
            LogInfo("[Media] Active recording path: inject shared-memory capture (WGC auto-fallback armed)");
        } else {
            LogInfo("[Media] Active recording path: inject shared-memory capture");
        }
        ApplyMediaGpuSchedulingPriorityForSharedAdapter(config);
        MediaState().injectCaptureShutdown = false;
        EnsureInjectCaptureEvents();
        {
            auto configSnapshot = std::make_shared<const AppConfig>(config);
            MediaSessionState* session = &MediaState();
            MediaState().injectCaptureThread = std::thread([configSnapshot, session]() {
                MediaSessionBinding binding(*session);
                NameMediaThread("inject capture");
                InjectCaptureThreadFunc(*configSnapshot);
            });
        }
    }

    LogInfo("[Media] Recording warmup armed");
    return true;
}
void StopRecording() {
    const bool wasStandby = MediaState().standby.load(std::memory_order_acquire);
    MediaState().standby.store(false, std::memory_order_release);
    if (MediaState().pSharedMem) {
        MediaState().pSharedMem->runtimeState.SetRecordingStartIntent(RecordingStartIntent::Idle);
        // Clear the pause latch for both the UI and the next recording. Done
        // before the early return so a stop after a failed start also clears it.
        MediaState().pSharedMem->runtimeState.recordingPaused.store(0, std::memory_order_release);
    }
    if (!MediaState().recording)
        return;

    LogInfo("[Media] Stopping recording...");

    SetInjectVideoCaptureRequestedState(false, "recording stop");

    if (MediaState().audioOnly) {
        MediaState().recording = false;
        SetRecordingVisibleState(false);
        SetCapturePipelinePhase(CapturePipelinePhase::kStopping);

        const bool outputSaved = ce::mediaengine_api::MediaEngine_StopRecording(MediaState().engine, false);
        PublishLatchedSourceLossBeforeFinalization();
        CompleteRecordingFinalization(false, outputSaved);

        if (MediaState().pSharedMem) {
            ResetRuntimeDiagnostics(MediaState().pSharedMem);
            MediaState().pSharedMem->encoderQueueDepth.store(0, std::memory_order_relaxed);
            MediaState().pSharedMem->throttleCapture.store(false, std::memory_order_release);
        }

        SetActiveScreenGrab(false);
        MediaState().audioOnly = false;
        timeEndPeriod(1);
        LogInfo("[Media] Audio-only recording stopped");
        return;
    }

    const bool wasActiveScreenGrab = IsActiveScreenGrab();
    const bool recordingUsesVfr = MediaState().recordingUsesVfr.load(std::memory_order_acquire);
    MediaState().recording = false;
    const CapturePipelinePhase stopTransition = BeginCapturePipelineStop();
    const bool cancelBeforeLive = stopTransition == CapturePipelinePhase::kCancelling;
    const bool drainOutstandingCfrTicks =
        !cancelBeforeLive &&
        ce::capture_policy::ShouldDrainOutstandingCfrTicksAtStop(wasActiveScreenGrab, recordingUsesVfr);
    LogInfo("[RecordingLifecycle] Stop accepted as %s (path=%s liveFrames=%u)",
            cancelBeforeLive ? "pre-live cancellation" : "live finalization",
            wasActiveScreenGrab ? "WGC" : "inject",
            MediaState().pSharedMem ? MediaState().pSharedMem->runtimeState.liveFramesEncoded.load(std::memory_order_acquire) : 0u);
    int64_t drainStopQpc = 0;
    if (drainOutstandingCfrTicks) {
        LARGE_INTEGER stopQpc;
        QueryPerformanceCounter(&stopQpc);
        drainStopQpc = stopQpc.QuadPart;
    }

    SetCaptureRequestedState(false);
    SetRecordingVisibleState(false);
    MediaState().cfrDrainStopQpc.store(drainStopQpc, std::memory_order_release);
    MediaState().drainOutstandingCfrTicks.store(drainOutstandingCfrTicks && drainStopQpc > 0, std::memory_order_release);
    if (wasActiveScreenGrab) {
        MediaState().encoderRunning = false;
    }
    if (drainOutstandingCfrTicks && drainStopQpc > 0) {
        LogInfo("[Media] CFR stop drain armed at QPC=%lld path=%s", drainStopQpc,
                IsActiveScreenGrab() ? "WGC" : "inject");
    } else if (wasActiveScreenGrab && recordingUsesVfr) {
        LogInfo("[Media] WGC VFR exact-stop: no CFR debt to drain");
    }

    StopWgcCapturePipeline();
    StopInjectCapturePipeline();
    if (!wasActiveScreenGrab) {
        MediaState().encoderRunning = false;
    }

    MediaState().injectDeliveredFirstFrame.store(false, std::memory_order_release);
    MediaState().rejectInjectFrames.store(false, std::memory_order_release);
    MediaState().autoWgcFallbackArmed.store(false, std::memory_order_release);

    const bool encoderJoined = JoinThreadWithTimeout(MediaState().encoderThread, 60000, "encoder");

    if (wasActiveScreenGrab && !encoderJoined) {
        LogWarn("[Media] WGC encoder join timed out after exact-stop shutdown");
    }

    MediaState().frameQueue.Clear();
    ResetLastQueuedFrameCache();
    if (encoderJoined && ce::mediaengine_api::MediaEngine_FinishInjectSourceReads &&
        !ce::mediaengine_api::MediaEngine_FinishInjectSourceReads(MediaState().engine, 5000))
        LogWarn("[Inject SourceRead] Encoder still has GPU reads pending at teardown");
    if (!MediaState().injectSourceReadReleases.Drain(5000)) {
        LogError("[Inject SourceRead] Teardown timed out with %zu GPU read(s) pending; ring leases remain held",
                 MediaState().injectSourceReadReleases.Pending());
    }
    LARGE_INTEGER sourceReadFrequency{};
    QueryPerformanceFrequency(&sourceReadFrequency);
    LogInjectSourceReadSummary(sourceReadFrequency.QuadPart);
    ResetInjectFrameRingToLatest("recording stop");

    if (MediaState().pSharedMem) {
        MediaState().pSharedMem->useEncoderTextures.store(false, std::memory_order_release);
        MediaState().pSharedMem->encoderTextures.ready.store(false, std::memory_order_release);
        MediaState().pSharedMem->encoderTextures.kmtReady.store(false, std::memory_order_release);

    }

    const bool outputSaved = ce::mediaengine_api::MediaEngine_StopRecording(MediaState().engine, cancelBeforeLive);
    if (wasStandby) {
        // A standby session has no output file: do not report it as a
        // finalized/failed recording to the UI.
        LogInfo("[Media] Instant Replay standby stopped (no output file)");
    } else {
        PublishLatchedSourceLossBeforeFinalization();
        CompleteRecordingFinalization(cancelBeforeLive, outputSaved);
    }
    if (ce::mediaengine_api::MediaEngine_ReleaseEncoderTextures) {
        ce::mediaengine_api::MediaEngine_ReleaseEncoderTextures(MediaState().engine);
    }
    if (ce::mediaengine_api::MediaEngine_SetSourcePrefers10Bit) {
        ce::mediaengine_api::MediaEngine_SetSourcePrefers10Bit(MediaState().engine, false);
    }
    MediaState().isEncoderBottlenecked.store(false, std::memory_order_relaxed);

    if (MediaState().pSharedMem) {
        ResetRuntimeDiagnostics(MediaState().pSharedMem);
        MediaState().pSharedMem->encoderQueueDepth.store(0, std::memory_order_relaxed);
        MediaState().pSharedMem->throttleCapture.store(false, std::memory_order_release);
    }

    MediaState().drainOutstandingCfrTicks.store(false, std::memory_order_release);
    MediaState().cfrDrainStopQpc.store(0, std::memory_order_release);
    MediaState().recordingUsesVfr.store(false, std::memory_order_release);
    SetActiveScreenGrab(false);
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);

    LogInfo("[Media] Recording stopped");
    timeEndPeriod(1);
}
