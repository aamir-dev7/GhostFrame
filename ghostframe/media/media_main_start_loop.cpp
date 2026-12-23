#include "media_main_internal.h"

#include "common/capture/reserved_capture_output.h"
#include "common/logging/log_meter.h"

void MediaProcessSession::Loop() {
    HANDLE saveReplayEvent = CreateEventW(nullptr, FALSE, FALSE, L"Local\\GhostFrame_SaveReplay");
    HANDLE togglePauseEvent = CreateEventW(nullptr, FALSE, FALSE, L"Local\\GhostFrame_TogglePause");
    int64_t audioOnlyPauseStartQpc = 0;
    while (MediaState().running) {
        // Always consume the event, even when idle: an auto-reset event left
        // signaled would otherwise fire at the start of the next recording.
        const bool pausePressed =
            togglePauseEvent && WaitForSingleObject(togglePauseEvent, 0) == WAIT_OBJECT_0;
        if (pausePressed && MediaState().recording && MediaState().pSharedMem) {
            if (auto publication = MediaState().pSharedMem.Publish(); publication) {
                const uint32_t next =
                    publication->runtimeState.recordingPaused.load(std::memory_order_acquire) ? 0u : 1u;
                publication->runtimeState.recordingPaused.store(next, std::memory_order_release);
                // The video encoder loop consumes this flag itself. Audio-only has
                // no encoder loop, so pause the audio engine here and shift the
                // timeline on resume by the measured pause duration.
                if (MediaState().audioOnly && MediaState().engine && ce::mediaengine_api::MediaEngine_SetPaused) {
                    LARGE_INTEGER now;
                    QueryPerformanceCounter(&now);
                    if (next) {
                        audioOnlyPauseStartQpc = now.QuadPart;
                        ce::mediaengine_api::MediaEngine_SetPaused(MediaState().engine, true, 0);
                    } else {
                        LARGE_INTEGER freq;
                        QueryPerformanceFrequency(&freq);
                        const int64_t pausedTicks =
                            audioOnlyPauseStartQpc > 0 ? now.QuadPart - audioOnlyPauseStartQpc : 0;
                        const int64_t pausedUs = (freq.QuadPart > 0 && pausedTicks > 0)
                                                     ? (pausedTicks * 1000000LL / freq.QuadPart)
                                                     : 0;
                        audioOnlyPauseStartQpc = 0;
                        ce::mediaengine_api::MediaEngine_SetPaused(MediaState().engine, false, pausedUs);
                    }
                }
                LogInfo("[Media] TogglePause -> %s", next ? "PAUSED" : "RESUMED");
            }
        }
        const bool replayPressed =
            saveReplayEvent && WaitForSingleObject(saveReplayEvent, 0) == WAIT_OBJECT_0;
        if (replayPressed && MediaState().recording && MediaState().engine &&
            ce::mediaengine_api::MediaEngine_SaveReplay) {
            const std::filesystem::path dir = ce::capture_output::ResolveCaptureDirectory(
                config.video.outputDir, ce::capture_output::GetPackageDirectory());
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            SYSTEMTIME st{};
            GetLocalTime(&st);
            char name[96];
            const std::string ext = (config.video.container == "mp4") ? "mp4" : "mkv";
            snprintf(name, sizeof(name), "Replay_%04u%02u%02u_%02u%02u%02u.%s", st.wYear, st.wMonth, st.wDay,
                     st.wHour, st.wMinute, st.wSecond, ext.c_str());
            const std::string fullPath = (dir / name).string();
            if (ce::mediaengine_api::MediaEngine_SaveReplay(MediaState().engine, fullPath.c_str())) {
                LogInfo("[Media] Instant Replay saved -> %s", fullPath.c_str());
            } else {
                LogWarn("[Media] Instant Replay save returned false (%s)", fullPath.c_str());
            }
        }
        if (mediaEngineReady && MediaState().pSharedMem && isGameCaptureMode() && isAutoCaptureConfig() &&
            !config.wgcWindowTitles.empty() && !IsPreferredScreenGrab() && !MediaState().recording) {
            DWORD now = GetTickCount();
            if (now - lastEarlyWgcScan > 500) {
                lastEarlyWgcScan = now;
                HWND matchedWindow = FindMatchingWgcWindow(config.wgcWindowTitles);
                if (matchedWindow) {
                    uint32_t sourcePid = MediaState().pSharedMem->GetSourcePid();
                    if (!markInjectPreferredTarget(matchedWindow, sourcePid, "Early WGC scan")) {
                        if (!primeWgcWindowTarget(matchedWindow, false, false)) {
                            LogWarn("[Media] Early WGC window scan matched 0x%p but window init failed", matchedWindow);
                        }
                    }
                }
            }
        }

        if (MediaState().recording && MediaState().pSharedMem && !IsPreferredScreenGrab() &&
            MediaState().pSharedMem->runtimeState.HasRuntimeFlag(kCaptureRuntimeFlagEncoderKmtRequested) &&
            !MediaState().pSharedMem->encoderTextures.kmtReady.load(std::memory_order_acquire)) {
            uint32_t w = MediaState().pSharedMem->GetWidth();
            uint32_t h = MediaState().pSharedMem->GetHeight();
            uint32_t f = MediaState().pSharedMem->GetFormat();
            if (w > 0 && h > 0) {
                const bool created = ce::mediaengine_api::MediaEngine_CreateSharedCaptureTextures(
                    MediaState().engine, w, h, f, MediaState().pSharedMem);
                static ce::log_meter::ChangeGate textureRequestGate;
                if (const auto verdict = textureRequestGate.Observe(ce::log_meter::FieldKey(w, h, f, created)))
                    LogInfo("[Media] Encoder KMT textures %ux%u fmt=%u %s (main loop, repeats suppressed=%llu)", w, h,
                            f, created ? "created" : "not created",
                            static_cast<unsigned long long>(verdict.suppressed));
            }
        }

        ProcessCommand cmd;
        char cmdPayload[256] = {};
        if (channel->PollCommand(cmd, cmdPayload, sizeof(cmdPayload))) {
            switch (cmd) {
                case ProcessCommand::Shutdown:
                    LogInfo("[Media] Shutdown command received");
                    MediaState().running = false;
                    channel->SendResponse(ProcessResponse::Ack);
                    break;
                case ProcessCommand::StartRecording: {
                    if (MediaState().standby.load(std::memory_order_acquire)) {
                        LogInfo("[Media] Stopping Instant Replay standby for a real recording");
                        StopRecording();
                        prepareCaptureForRecordingStart();
                    }
                    MediaState().audioOnly = (strcmp(cmdPayload, "audio_only") == 0);
                    if (!ensureMediaEngineReady()) {
                        LogError("[Media] Failed to reinitialize MediaEngine for recording start");
                        PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed,
                                                     "MediaEngine reinitialization");
                        MediaState().audioOnly = false;
                        channel->SendResponse(ProcessResponse::Error, "recording_start_failed");
                        break;
                    }
                    prepareCaptureForRecordingStart();
                    PublishMediaScreenGrabTarget(activeConfigSourcePid, d3dDevice,
                                                 !MediaState().audioOnly && IsPreferredScreenGrab(), "recording start");
                    const bool started = StartRecording(config);
                    if (!started)
                        PublishMediaScreenGrabTarget(0, nullptr, false, "recording start failure");
                    MediaState().audioOnly = false;
                    channel->SendResponse(started ? ProcessResponse::RecordingStarted : ProcessResponse::Error,
                                     started ? nullptr : "recording_start_failed");
                    break;
                }
                case ProcessCommand::StopRecording:
                    if (MediaState().pSharedMem) {
                        StoreRelease(MediaState().pSharedMem->runtimeState.cmdStartRecording, false);
                        StoreRelease(MediaState().pSharedMem->runtimeState.cmdStopRecording, false);
                    }
                    ReleaseSharedLiveRecordingState("authenticated stop request");
                    DetachFromSharedLiveState("authenticated stop request");
                    if (!channel->SendResponse(ProcessResponse::Ack))
                        LogWarn("[Media] Failed to acknowledge graceful recording stop; finalizing anyway");
                    StopRecording();
                    CompleteAbortedRecordingStart("authenticated stop request");
                    releaseIdleWgcResources();
                    LogInfo("[Media] Recording finished, exiting to release GPU resources");
                    MediaState().running = false;
                    break;
                case ProcessCommand::Ping:
                    channel->SendResponse(ProcessResponse::Pong);
                    break;
                case ProcessCommand::ReloadConfig: {
                    channel->SendResponse(ProcessResponse::Ack);
                    refreshActiveConfig(true);
                    if (!MediaState().recording) {
                        prepareCaptureForRecordingStart();
                        publishCurrentReadiness();
                    }
                    break;
                }
                default:
                    channel->SendResponse(ProcessResponse::Ack);
                    break;
            }
        }
        if (!MediaState().running)
            break;
        if (channel->HasFatalDisconnect()) {
            LogWarn("[Media] Controller IPC disconnected; stopping for a clean respawn");
            if (MediaState().recording)
                ReleaseSharedLiveRecordingState("controller disconnected");
            DetachFromSharedLiveState("controller disconnected");
            if (MediaState().recording)
                StopRecording();
            MediaState().running = false;
            break;
        }

        // Instant Replay standby: keep a hidden encode session running while
        // nothing is recorded, so Alt+F10 can save the past window at any time.
        {
            const bool standbyWanted = config.replay.enabled && config.replay.standby;
            if (!standbyWanted && MediaState().standby.load(std::memory_order_acquire)) {
                LogInfo("[Media] Instant Replay standby disabled by configuration");
                StopRecording();
            } else if (standbyWanted && !MediaState().recording && !MediaState().standby && mediaEngineReady &&
                       MediaState().running) {
                prepareCaptureForRecordingStart();
                if (StartRecording(config, true)) {
                    LogInfo("[Media] Instant Replay standby started (hidden encode session)");
                } else {
                    LogWarn("[Media] Instant Replay standby could not start");
                }
            }
        }

        if (MediaState().privacyFailClosedStopRequested.exchange(false, std::memory_order_acq_rel) && MediaState().recording) {
            LogError("[PrivacyBlackout] Owner thread is stopping the recording after a fail-closed video error");
            StopRecording();
        }

        if (MediaState().pSharedMem) {
            if (MediaState().wgcCap && MediaState().recording && IsActiveScreenGrab() && MediaState().wgcCap->NeedsReset()) {
                HWND currentWindow = NULL;
                HMONITOR currentMonitor = NULL;
                MediaState().wgcCap->GetTargetIdentity(&currentWindow, &currentMonitor);
                const std::string resetReason = MediaState().wgcCap->ConsumeResetReason();
                queueWgcRetarget(currentWindow, currentMonitor, currentWindow == NULL,
                                 resetReason.empty() ? "runtime reset requested" : resetReason.c_str());
            }

            if (MediaState().wgcCap && MediaState().recording && IsActiveScreenGrab() && MediaState().wgcCap->IsWindowTarget() &&
                !MediaState().wgcCap->IsTargetWindowValid()) {
                HWND currentWindow = NULL;
                HMONITOR currentMonitor = NULL;
                MediaState().wgcCap->GetTargetIdentity(&currentWindow, &currentMonitor);
                if (isGameCaptureMode()) {
                    uint32_t targetPid = 0;
                    std::string targetExe;
                    HWND targetHwnd = NULL;
                    resolveGameModeTarget(targetPid, targetExe, targetHwnd);
                    queueWgcRetarget(targetHwnd, currentMonitor, false,
                                     "game target window invalid during recording");
                } else {
                    queueWgcRetarget(NULL, currentMonitor, true, "target window invalid during recording");
                }
            }

            if (pendingWgcRetarget.active && MediaState().recording && IsActiveScreenGrab()) {
                applyPendingWgcRetarget();
            }

            if (LoadAcquire(MediaState().pSharedMem->runtimeState.cmdStartRecording)) {
                StoreRelease(MediaState().pSharedMem->runtimeState.cmdStartRecording, false);
                if (!MediaState().recording) {
                    MediaState().audioOnly = LoadAcquire(MediaState().pSharedMem->runtimeState.audioOnly);
                    StoreRelease(MediaState().pSharedMem->runtimeState.audioOnly, false);
                    if (!ensureMediaEngineReady()) {
                        LogError("[Media] Failed to reinitialize MediaEngine for shared-memory recording start");
                        PublishRecordingStartFailure(RecordingFailureCode::RecordingStartFailed,
                                                     "shared-memory MediaEngine reinitialization");
                    } else {
                        prepareCaptureForRecordingStart();
                        PublishMediaScreenGrabTarget(activeConfigSourcePid, d3dDevice,
                                                     !MediaState().audioOnly && IsPreferredScreenGrab(),
                                                     "shared-memory recording start");
                        const bool started = StartRecording(config);
                        if (!started)
                            PublishMediaScreenGrabTarget(0, nullptr, false, "shared-memory start failure");
                        MediaState().audioOnly = false;
                        if (started) {
                            MediaState().pSharedMem->runtimeState.ackRecordingStarted.store(true, std::memory_order_release);
                        }
                    }
                }
            }
            if (LoadAcquire(MediaState().pSharedMem->runtimeState.cmdStopRecording)) {
                StoreRelease(MediaState().pSharedMem->runtimeState.cmdStopRecording, false);
                if (MediaState().recording) {
                    ReleaseSharedLiveRecordingState("shared-memory stop request");
                    DetachFromSharedLiveState("shared-memory stop request");
                    StopRecording();
                    releaseIdleWgcResources();
                    MediaState().pSharedMem->runtimeState.ackRecordingStopped.store(true, std::memory_order_release);
                } else {
                    MediaState().pSharedMem->runtimeState.SetRecordingStartIntent(RecordingStartIntent::Idle);
                    SetInjectVideoCaptureRequestedState(false, "shared-memory stop request");
                    SetCaptureRequestedState(false);
                    SetRecordingVisibleState(false);
                    PublishMediaScreenGrabTarget(0, nullptr, false, "shared-memory stop request");
                    CompleteAbortedRecordingStart("shared-memory stop request");
                }
                LogInfo("[Media] Recording finished (shmem), exiting to release GPU resources");
                MediaState().running = false;
            }

            {
                const uint32_t currentDesiredMode =
                    MediaState().pSharedMem->runtimeState.desiredCaptureMode.load(std::memory_order_acquire);
                const uint32_t currentTargetPid =
                    MediaState().pSharedMem->runtimeState.targetGamePid.load(std::memory_order_acquire);
                const char* shmTargetExe = MediaState().pSharedMem->runtimeState.targetGameExe;
                const std::string currentTargetExe(
                    shmTargetExe, strnlen(shmTargetExe, sizeof(MediaState().pSharedMem->runtimeState.targetGameExe)));
                const bool targetChanged =
                    currentTargetPid != lastObservedTargetGamePid || currentTargetExe != lastObservedTargetGameExe;
                if (!MediaState().recording) {
                    if (currentDesiredMode != lastObservedDesiredCaptureMode || targetChanged) {
                        lastObservedDesiredCaptureMode = currentDesiredMode;
                        lastObservedTargetGamePid = currentTargetPid;
                        lastObservedTargetGameExe = currentTargetExe;
                        prepareCaptureForRecordingStart();
                        publishCurrentReadiness();
                    }
                } else if ((isGameCaptureMode() || !config.captureWindowTargetProcess.empty()) && targetChanged &&
                           currentTargetPid != 0) {
                    lastObservedTargetGamePid = currentTargetPid;
                    lastObservedTargetGameExe = currentTargetExe;
                    uint32_t resolvedPid = 0;
                    std::string resolvedExe;
                    HWND resolvedHwnd = NULL;
                    resolveGameModeTarget(resolvedPid, resolvedExe, resolvedHwnd);
                    const uint32_t activeSourcePid = MediaState().pSharedMem->GetSourcePid();
                    if (IsActiveScreenGrab() || !isGameCaptureMode()) {
                        if (resolvedHwnd != NULL && IsWindow(resolvedHwnd) && resolvedHwnd != currentCapturedWindow) {
                            LogInfo("[Media] Game mode live target switched -> pid=%u exe=%s hwnd=0x%p",
                                    resolvedPid, resolvedExe.empty() ? "<unknown>" : resolvedExe.c_str(), resolvedHwnd);
                            queueWgcRetarget(resolvedHwnd, NULL, false, "game mode active target changed");
                            applyPendingWgcRetarget();
                        }
                    } else if (isGameCaptureMode() && activeSourcePid != resolvedPid && resolvedHwnd != NULL &&
                               IsWindow(resolvedHwnd)) {
                        MediaState().autoWgcFallbackArmed.store(false, std::memory_order_release);
                        if (primeWgcWindowTarget(resolvedHwnd, true, false)) {
                            MediaState().rejectInjectFrames.store(true, std::memory_order_release);
                            SetActiveScreenGrab(true);
                            SetInjectVideoCaptureRequestedState(false, "game mode target switched from inject");
                            StopInjectCapturePipeline();
                            refreshActiveConfig(false, resolvedHwnd, resolvedPid, resolvedExe);
                            {
                                const int fpsBeforeGuard = config.video.fps;
                                const bool fpsResolved = ApplyOriginalFpsFromCaptureDisplay(config);
                                ApplyEncoderCapacityFpsGuard(config);
                                if ((fpsResolved || config.video.fps != fpsBeforeGuard) &&
                                    ce::mediaengine_api::MediaEngine_ReloadConfig && MediaState().engine) {
                                    ce::mediaengine_api::MediaEngine_ReloadConfig(MediaState().engine, &config);
                                }
                            }
                            if (!StartWgcRecordingCapture(config)) {
                                LogError("[Media] Failed to start WGC capture after live game target switch");
                                StopRecording();
                            } else {
                                LogInfo("[Media] Game mode live switched Inject -> WGC window (pid=%u exe=%s hwnd=0x%p)",
                                        resolvedPid, resolvedExe.empty() ? "<unknown>" : resolvedExe.c_str(),
                                        resolvedHwnd);
                            }
                        } else {
                            LogWarn("[Media] Game mode live switch could not init WGC window for pid=%u exe=%s",
                                    resolvedPid, resolvedExe.empty() ? "<unknown>" : resolvedExe.c_str());
                        }
                    }
                }
            }

            DWORD now = GetTickCount();
            if (!MediaState().recording && isGameCaptureMode() && !isExplicitInjectConfig() && !isExplicitDxgiDupConfig() &&
                !config.wgcWindowTitles.empty() && (now - lastWindowScanTime > 1000)) {
                lastWindowScanTime = now;
                HWND foundWindow = FindMatchingWgcWindow(config.wgcWindowTitles);

                if (foundWindow) {
                    if (foundWindow != currentCapturedWindow) {
                        LogInfo(
                            "[Media] WGC Trigger: Found window (0x%p) matching config. "
                            "Switching capture...",
                            foundWindow);
                    }
                    if (markInjectPreferredTarget(foundWindow, MediaState().pSharedMem->GetSourcePid(), "WGC trigger")) {
                        continue;
                    }
                    if (!primeWgcWindowTarget(foundWindow, foundWindow != currentCapturedWindow, false)) {
                        LogWarn("[Media] WGC trigger window 0x%p failed to initialize (monitor fallback disabled in game mode)",
                                foundWindow);
                    }
                } else if (!foundWindow && currentCapturedWindow != NULL) {
                    if (!IsWindow(currentCapturedWindow)) {
                        LogInfo(
                            "[Media] Captured window 0x%p no longer valid; clearing stale target",
                            currentCapturedWindow);
                        discardCurrentWgcTarget("invalid WGC game window");
                    }
                }
            }

            uint32_t currentSourcePid = MediaState().pSharedMem->GetSourcePid();

            if (currentSourcePid != 0 && currentSourcePid != lastSourcePid) {
                lastSourcePid = currentSourcePid;
                std::string procName = refreshActiveConfig(false);
                if (procName.empty()) {
                    procName = GetProcessNameFromPID(currentSourcePid);
                }
                LogInfo("[Media] Hook connected: %s (PID: %u)", procName.c_str(), currentSourcePid);

                if (!isGameCaptureMode()) {
                    LogInfo("[Media] Desktop mode active; keeping monitor capture (ignoring hook %s)",
                            procName.c_str());
                } else {
                    const bool injectWhitelisted = isInjectCaptureTarget(procName, activeConfigProcessPath);
                    if (MediaState().recording && !IsActiveScreenGrab() && injectWhitelisted &&
                        MediaState().injectDeliveredFirstFrame.load(std::memory_order_acquire) &&
                        MediaState().autoWgcFallbackArmed.exchange(false, std::memory_order_acq_rel)) {
                        LogInfo("[Media] Inject delivery confirmed for %s; disarming WGC startup fallback",
                                procName.c_str());
                    }

                    if (!MediaState().recording) {
                        uint32_t targetPid = 0;
                        std::string targetExe;
                        HWND targetHwnd = NULL;
                        resolveGameModeTarget(targetPid, targetExe, targetHwnd);
                        if (targetPid == 0 || currentSourcePid == targetPid) {
                            prepareCaptureForRecordingStart();
                            publishCurrentReadiness();
                        } else {
                            LogInfo(
                                "[Media] Game mode ignoring unrelated hook source %s (pid=%u != targetPid=%u)",
                                procName.c_str(), currentSourcePid, targetPid);
                        }
                    }
                }
            }
        }

        if (!MediaState().recording && MediaState().pSharedMem &&
            ce::mediaengine_api::MediaEngine_ReleaseEncoderTextures) {
            bool curUseEncoderTextures = MediaState().pSharedMem->useEncoderTextures.load(std::memory_order_acquire);
            if (MediaState().lastUseEncoderTextures && !curUseEncoderTextures) {
                LogInfo("[Media] Game released encoder textures - freeing preserved D3D11/VRAM resources");
                ce::mediaengine_api::MediaEngine_ReleaseEncoderTextures(MediaState().engine);
            }
            MediaState().lastUseEncoderTextures = curUseEncoderTextures;
        }

        bool hasPendingInputs = false;

        if (IsActiveScreenGrab() && MediaState().recording) {
            if (recordingStartTime == 0) {
                LARGE_INTEGER now;
                QueryPerformanceCounter(&now);
                recordingStartTime = now.QuadPart;
            }

            if (MediaState().pSharedMem) {
                MediaState().pSharedMem->runtimeState.hostDroppedFrames.store(
                    static_cast<uint32_t>(MediaState().frameQueue.GetDroppedCount()), std::memory_order_relaxed);
            }
        } else if (!IsActiveScreenGrab() && MediaState().recording && MediaState().pSharedMem) {
            FrameRingBuffer& ring = MediaState().pSharedMem->frameRing;
            uint32_t wIdx = ring.writeIndex.load(std::memory_order_acquire);

            if (MediaState().injectSessionReset.exchange(false, std::memory_order_acq_rel)) {
                MediaState().sessionInitialized = false;
                MediaState().localReadIdx = 0;
                MediaState().receivedFirstFrame = false;
                MediaState().injectModeStartTime = 0;
                MediaState().sharedTexturesCreated = false;
            }

            if (!MediaState().sessionInitialized) {
                MediaState().localReadIdx = wIdx;
                MediaState().receivedFirstFrame = false;
                MediaState().injectModeStartTime = 0;
                MediaState().sessionInitialized = true;
                LogInfo("[Media] Inject mode session initialized, MediaState().localReadIdx=%u, wIdx=%u", MediaState().localReadIdx, wIdx);
            }

            static DWORD lastPollLog = 0;
            if (GetTickCount() - lastPollLog > 1000) {
                LogInfo("[Media] Polling: MediaState().localReadIdx=%u, wIdx=%u", MediaState().localReadIdx, wIdx);
                lastPollLog = GetTickCount();
            }

            if (MediaState().injectModeStartTime == 0) {
                MediaState().injectModeStartTime = GetTickCount();
                MediaState().receivedFirstFrame = false;
            }

            if (!MediaState().receivedFirstFrame && MediaState().injectDeliveredFirstFrame.load(std::memory_order_acquire)) {
                MediaState().receivedFirstFrame = true;
                LogInfo("[Media] Inject delivery confirmed before monitor observed ring activity");
            }

            if (autoWgcHandoff.GetPhase() == ce::capture_handoff::Phase::kStarting) {
                if (MediaState().receivedFirstFrame) {
                    const auto transition = autoWgcHandoff.OnInjectFrame();
                    if (transition.action == ce::capture_handoff::Action::kStopWgcKeepInject) {
                        StopWgcCapturePipeline();
                        MediaState().rejectInjectFrames.store(false, std::memory_order_release);
                        LogInfo(
                            "[Media] Inject delivered while WGC fallback was warming; WGC standby stopped and "
                            "inject remains authoritative");
                    }
                } else {
                    bool wgcReady = false;
                    bool wgcFailed = false;
                    uint32_t observedFrames = 0;
                    if (auto capture = MediaState().wgcCap.Read()) {
                        observedFrames = capture->GetCallbackFrameCount();
                        wgcFailed = !capture->IsCapturing() || capture->NeedsReset();
                        wgcReady = !wgcFailed && (config.video.useVFR ? HasStandbyWgcHandoffFrame()
                                                                      : observedFrames > autoWgcHandoffBaselineFrames);
                    } else {
                        wgcFailed = true;
                    }

                    if (wgcReady) {
                        const auto transition = autoWgcHandoff.OnWgcFirstFrame();
                        if (transition.action == ce::capture_handoff::Action::kCommitWgcStopInject) {
                            MediaState().rejectInjectFrames.store(true, std::memory_order_release);
                            MediaState().retainStandbyWgcFrameForHandoff.store(false, std::memory_order_release);
                            QueuedFrame retainedVfrFrame;
                            const bool hasRetainedVfrFrame =
                                config.video.useVFR && TakeStandbyWgcHandoffFrame(retainedVfrFrame);
                            SetActiveScreenGrab(true);
                            SetInjectVideoCaptureRequestedState(false, "auto inject-to-WGC handoff committed");
                            if (hasRetainedVfrFrame) {
                                SubmitWgcQueuedFrame(std::move(retainedVfrFrame));
                            }
                            StopInjectCapturePipeline();
                            LogInfo(
                                "[Media] Active recording path switched to WGC after first-frame proof "
                                "(inputFrames=%u); inject stopped only after the replacement was delivering",
                                observedFrames);
                        }
                    } else if (wgcFailed) {
                        const auto transition = autoWgcHandoff.OnWgcFailure();
                        if (transition.action == ce::capture_handoff::Action::kStopWgcKeepInject) {
                            StopWgcCapturePipeline();
                            MediaState().rejectInjectFrames.store(false, std::memory_order_release);
                            LogWarn(
                                "[Media] WGC fallback stopped before first-frame proof; inject capture remains "
                                "active");
                        }
                    } else if (GetTickCount64() >= autoWgcHandoffDeadlineTick) {
                        const auto transition = autoWgcHandoff.OnWgcReadinessTimeout();
                        if (transition.action == ce::capture_handoff::Action::kStopWgcKeepInject) {
                            StopWgcCapturePipeline();
                            MediaState().rejectInjectFrames.store(false, std::memory_order_release);
                            LogWarn(
                                "[Media] WGC fallback produced no frame within %llums; inject capture remains "
                                "active",
                                static_cast<unsigned long long>(kAutoWgcHandoffReadyTimeoutMs));
                        }
                    }
                }
            }

            if (!MediaState().receivedFirstFrame && autoWgcHandoff.GetPhase() == ce::capture_handoff::Phase::kIdle &&
                isAutoCaptureConfig() && MediaState().autoWgcFallbackArmed.load(std::memory_order_acquire) && MediaState().wgcCap) {
                DWORD elapsed = GetTickCount() - MediaState().injectModeStartTime;
                const uint32_t activeSourcePid = MediaState().pSharedMem ? MediaState().pSharedMem->GetSourcePid() : 0;
                if (ce::capture_policy::ShouldTriggerAutoWgcFallback(
                        MediaState().receivedFirstFrame, isAutoCaptureConfig(),
                        MediaState().autoWgcFallbackArmed.load(std::memory_order_acquire), MediaState().wgcCap != nullptr, elapsed,
                        activeSourcePid)) {
                    LogInfo("[Media] No frames from inject mode after %lums - starting WGC standby handoff", elapsed);

                    const auto transition = autoWgcHandoff.Begin();
                    MediaState().autoWgcFallbackArmed.store(false, std::memory_order_release);
                    ClearStandbyWgcHandoffFrame();
                    MediaState().retainStandbyWgcFrameForHandoff.store(config.video.useVFR, std::memory_order_release);
                    if (transition.action == ce::capture_handoff::Action::kStartWgcKeepInject &&
                        StartWgcRecordingCapture(config)) {
                        autoWgcHandoffBaselineFrames = 0;
                        autoWgcHandoffDeadlineTick = GetTickCount64() + kAutoWgcHandoffReadyTimeoutMs;
                        LogInfo(
                            "[Media] WGC fallback session started; inject remains active pending first-frame "
                            "proof (timeout=%llums)",
                            static_cast<unsigned long long>(kAutoWgcHandoffReadyTimeoutMs));
                    } else {
                        MediaState().retainStandbyWgcFrameForHandoff.store(false, std::memory_order_release);
                        ClearStandbyWgcHandoffFrame();
                        autoWgcHandoff.OnWgcFailure();
                        MediaState().rejectInjectFrames.store(false, std::memory_order_release);
                        LogWarn("[Media] WGC fallback failed to start; inject capture remains active");
                    }

                    MediaState().injectModeStartTime = 0;
                }
            }

            if (!MediaState().sharedTexturesCreated && MediaState().pSharedMem->GetWidth() > 0 && MediaState().pSharedMem->GetHeight() > 0) {
                if (MediaState().pSharedMem->encoderTextures.ready.load(std::memory_order_acquire)) {
                    MediaState().sharedTexturesCreated = true;
                }
            }

            if (wIdx > MediaState().localReadIdx + FRAME_RING_SIZE) {
                uint32_t newReadIdx = wIdx - FRAME_RING_SIZE;
                MediaState().localReadIdx = newReadIdx;
            }

            if (MediaState().localReadIdx < wIdx) {
                if (!MediaState().receivedFirstFrame) {
                    MediaState().receivedFirstFrame = true;
                    LogInfo("[Media] First frame detected (monitoring)");
                }
                MediaState().localReadIdx = wIdx;
            }

            hasPendingInputs = false;
        } else {
            recordingStartTime = 0;
        }

        const bool fastPoll = MediaState().recording && (MediaState().frameQueue.Size() > 0 || hasPendingInputs);
        const DWORD pollMs = fastPoll ? 1 : 5;
        if (ce::media_role::WaitForPollOrStop(roleContext.stopEvent, pollMs)) {
            LogInfo("[Media] Stop requested by the host");
            MediaState().running = false;
        }
    }

    PublishMediaScreenGrabTarget(0, nullptr, false, "media process exit");
    StopRecording();
    if (saveReplayEvent) {
        CloseHandle(saveReplayEvent);
        saveReplayEvent = nullptr;
    }

}

bool MediaProcessSession::ensureWgcDevice() {
    if (!ensureMediaEngineReady()) {
        return false;
    }
    if (d3dDevice) {
        return true;
    }
    d3dDevice = ce::mediaengine_api::MediaEngine_GetD3D11Device(MediaState().engine);
    if (!d3dDevice) {
        return false;
    }
    ApplyMediaGpuSchedulingPriorityForDevice(config, d3dDevice);
    if (!d3dContext) {
        d3dDevice->GetImmediateContext(&d3dContext);
    }
    return true;
}

void MediaProcessSession::releaseIdleWgcResources() {
    StopWgcCapturePipeline();
    PublishWgcCapture(nullptr, "idle WGC resource release");
    if (d3dContext) {
        d3dContext->ClearState();
        d3dContext->Flush();
        d3dContext->Release();
        d3dContext = nullptr;
    }
    d3dDevice = nullptr;
    if (ce::mediaengine_api::MediaEngine_ReleaseSharedD3D11Device) {
        ce::mediaengine_api::MediaEngine_ReleaseSharedD3D11Device(MediaState().engine);
    }
    if (roleContext.ownsProcess)
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    LogInfo("[Media] Released idle WGC D3D11 resources");
}

