#include "media_main_internal.h"
#include "profile_window_policy.h"

#include "common/capture/capture_retarget_policy.h"

namespace {

std::string ResolveWindowMonitorStableId(HWND targetWindow) {
    ce::monitor_selection::ResolveRequest request;
    request.selector.kind = ce::monitor_selection::SelectorKind::kWindow;
    request.targetWindow = targetWindow;
    const ce::monitor_selection::ResolveResult resolved = ce::monitor_selection::Resolve(request);
    return resolved ? resolved.descriptor.stableId : std::string{};
}

void RecordCaptureSourceLoss(const char* reason) {
    ce::capture_retarget::RecordSourceLossHealth(
        MediaState().sourceLossHealthFlags, MediaState().recordingHealthFlags,
        MediaState().pSharedMem ? &MediaState().pSharedMem->runtimeState.recordingHealthFlags : nullptr);
    LogError("[RecordingSourceLoss] %s; recording health latched to degraded", reason);
}

}

bool MediaProcessSession::markInjectPreferredTarget(HWND targetWindow, uint32_t sourcePid, const char* reason) {
    if (isExplicitScreenGrabConfig()) {
        return false;
    }

    if (!isInjectCaptureTargetForSource(sourcePid)) {
        return false;
    }

    if (!ShouldPreferInjectCaptureForFullscreenWindow(targetWindow, sourcePid)) {
        return false;
    }

    if (currentTargetPrefersInject && currentCapturedWindow == targetWindow) {
        SetPreferredScreenGrab(false);
        return true;
    }

    currentCapturedWindow = targetWindow;
    currentCapturedMonitorStableId.clear();
    currentTargetPrefersInject = true;
    SetPreferredScreenGrab(false);
    LogInfo("[Media] %s: hooked fullscreen-like window 0x%p will use inject capture instead of WGC", reason,
            targetWindow);
    return true;
}

bool MediaProcessSession::primeWgcMonitorTarget(HMONITOR targetMonitor) {
    if ((isExplicitInjectConfig() && isGameCaptureMode()) || !targetMonitor) {
        return false;
    }

    const bool preferDuplication = ce::capture_policy::ShouldPreferDxgiDuplicationForMonitorCapture(
        isExplicitDxgiDupConfig(), isExplicitWgcConfig(), isAutoCaptureConfig());

    {
        const auto existingCapture = MediaState().wgcCap.Read();
        HWND existingWindow = NULL;
        HMONITOR existingMonitor = NULL;
        if (existingCapture)
            existingCapture->GetTargetIdentity(&existingWindow, &existingMonitor);
        if (targetMonitor == existingMonitor && existingWindow == NULL && currentCapturedWindow == NULL &&
            !currentTargetPrefersInject && existingCapture &&
            existingCapture->IsUsingDesktopDuplication() == preferDuplication) {
            applyWgcOptions(existingCapture.get());
            existingCapture->SetCaptureCursor(
                ce::capture_policy::ShouldUseNativeWgcCursorCapture(config.video.captureCursor));
            existingCapture->SetThrottleFlag(nullptr);
            SetPreferredScreenGrab(true);
            return true;
        }
    }

    if (!ensureWgcDevice()) {
        return false;
    }

    auto capture = std::make_shared<WGCCapture>();
    capture->SetMediaPipeline(MediaState().engine);
    capture->SetCallbackScope(MediaSessionScope(MediaState()));
    applyWgcOptions(capture.get());
    bool initOk = false;
    if (preferDuplication) {
        initOk = capture->InitForMonitorDuplication(d3dDevice, targetMonitor);
        if (initOk) {
            LogInfo("[Media] Monitor capture backend selected: DXGI duplication (%s)",
                    isExplicitDxgiDupConfig() ? "explicit capture_method=dxgi_dup" : "auto desktop fallback");
        } else {
            LogWarn(
                "[Media] DXGI duplication monitor target unavailable (monitor=0x%p); "
                "falling back to WGC monitor capture",
                targetMonitor);
        }
    }
    if (!initOk && targetMonitor) {
        initOk = capture->InitForMonitor(d3dDevice, targetMonitor);
        if (!initOk) {
            LogWarn("[Media] Failed to init WGC for selected monitor 0x%p; refusing cross-monitor fallback",
                    targetMonitor);
        }
    }
    if (!initOk) {
        return false;
    }

    capture->SetCaptureCursor(ce::capture_policy::ShouldUseNativeWgcCursorCapture(config.video.captureCursor));
    capture->SetThrottleFlag(nullptr);
    PublishWgcCapture(std::move(capture), "monitor retarget");
    SetPreferredScreenGrab(true);
    currentCapturedWindow = NULL;
    currentTargetPrefersInject = false;
    return true;
}

bool MediaProcessSession::primeConfiguredMonitorTarget(HWND targetWindow, HMONITOR targetHint, const std::string& selectorText,
                                            const char* context) {
    ce::monitor_selection::Selector selector;
    if (!ce::monitor_selection::TryParseSelector(selectorText, selector)) {
        LogError("[CaptureTarget] invalid normalized monitor selector '%s' (%s)", selectorText.c_str(), context);
        return false;
    }

    HWND foregroundWindow = NULL;
    if (selector.kind == ce::monitor_selection::SelectorKind::kAuto) {
        const ForegroundWgcWindowCandidate foreground = GetForegroundWgcWindowCandidate();
        if (foreground.usable)
            foregroundWindow = foreground.hwnd;
    }

    ce::monitor_selection::ResolveRequest request;
    request.selector = selector;
    request.targetWindow = targetWindow;
    request.hint = targetHint;
    request.foregroundWindow = foregroundWindow;
    const ce::monitor_selection::ResolveResult resolved = ce::monitor_selection::Resolve(request);
    if (!resolved) {
        LogError(
            "[CaptureTarget] monitor resolution failed: selector=%s context=%s error=%s; refusing fallback to "
            "another display",
            selector.canonical.c_str(), context, resolved.error.c_str());
        return false;
    }

    const ce::monitor_selection::MonitorDescriptor& monitor = resolved.descriptor;
    LogInfo(
        "[CaptureTarget] resolved selector=%s reason=%s context=%s monitor=0x%p id=%s device=%s name=%s "
        "bounds=(%ld,%ld)-(%ld,%ld) primary=%d adapter=%08X:%08lX source=%u target=%u",
        selector.canonical.c_str(), resolved.reason.c_str(), context, resolved.monitor, monitor.stableId.c_str(),
        monitor.deviceName.c_str(), monitor.friendlyName.c_str(), monitor.desktopRect.left, monitor.desktopRect.top,
        monitor.desktopRect.right, monitor.desktopRect.bottom, monitor.primary ? 1 : 0,
        static_cast<uint32_t>(monitor.adapterLuid.HighPart), monitor.adapterLuid.LowPart, monitor.sourceId,
        monitor.targetId);
    if (!primeWgcMonitorTarget(resolved.monitor))
        return false;
    currentCapturedMonitorStableId = monitor.stableId;
    return true;
}

bool MediaProcessSession::primePinnedMonitorTarget(HMONITOR previousMonitor, const char* context) {
    if (!currentCapturedMonitorStableId.empty()) {
        return primeConfiguredMonitorTarget(NULL, NULL, "id:" + currentCapturedMonitorStableId, context);
    }
    return primeConfiguredMonitorTarget(NULL, previousMonitor, "auto", context);
}

bool MediaProcessSession::monitorSelectorIsExplicit(const std::string& selectorText) {
    ce::monitor_selection::Selector selector;
    return ce::monitor_selection::TryParseSelector(selectorText, selector) &&
           ce::monitor_selection::IsExplicitSelector(selector);
}

bool MediaProcessSession::primeDxgiDupForWindowMonitor(HWND targetWindow, const std::string& selectorText,
                                            const char* reason) {
    if (isExplicitInjectConfig() || !targetWindow) {
        return false;
    }
    if (!primeConfiguredMonitorTarget(targetWindow, NULL, selectorText, reason))
        return false;

    const auto capture = MediaState().wgcCap.Read();
    const bool usingDuplication = capture && capture->IsUsingDesktopDuplication();
    LogInfo(
        "[Media] Fullscreen game target captured from its selected monitor via %s (%s hwnd=0x%p)",
        usingDuplication ? "DXGI duplication" : "same-monitor WGC fallback", reason, targetWindow);
    return true;
}

bool MediaProcessSession::primeWgcWindowTarget(HWND targetWindow, bool logPrimed, bool allowMonitorFallback) {
    if (isExplicitInjectConfig()) {
        return false;
    }

    if (!targetWindow) {
        return false;
    }

    // A minimized window renders nothing: WGC would deliver no frames and the
    // start would sit in "Starting" until the watchdog aborts it. Restore it
    // for every caller (desktop window-only and game mode alike).
    if (IsIconic(targetWindow)) {
        LogInfo("[Media] WGC target window 0x%p is minimized; restoring it for capture", targetWindow);
        ShowWindow(targetWindow, SW_RESTORE);
        for (int i = 0; i < 25 && IsWindow(targetWindow) && IsIconic(targetWindow); ++i)
            Sleep(20);
    }

    {
        const auto existingCapture = MediaState().wgcCap.Read();
        if (currentCapturedWindow == targetWindow && existingCapture && !currentTargetPrefersInject) {
            applyWgcOptions(existingCapture.get());
            existingCapture->SetCaptureCursor(
                ce::capture_policy::ShouldUseNativeWgcCursorCapture(config.video.captureCursor));
            existingCapture->SetThrottleFlag(nullptr);
            SetPreferredScreenGrab(true);
            return true;
        }
    }

    if (!ensureWgcDevice()) {
        setWgcPreferenceAfterFailure();
        return false;
    }

    auto capture = std::make_shared<WGCCapture>();
    capture->SetMediaPipeline(MediaState().engine);
    capture->SetCallbackScope(MediaSessionScope(MediaState()));
    applyWgcOptions(capture.get());
    if (capture->InitForWindow(d3dDevice, targetWindow)) {
        capture->SetCaptureCursor(ce::capture_policy::ShouldUseNativeWgcCursorCapture(config.video.captureCursor));

        capture->SetThrottleFlag(nullptr);
        PublishWgcCapture(std::move(capture), "window retarget");
        SetPreferredScreenGrab(true);
        currentCapturedWindow = targetWindow;
        currentCapturedMonitorStableId = ResolveWindowMonitorStableId(targetWindow);
        currentTargetPrefersInject = false;
        LogInfo("[CaptureTarget] window target 0x%p pinned display id=%s for source-loss retarget", targetWindow,
                currentCapturedMonitorStableId.empty() ? "<unresolved>" : currentCapturedMonitorStableId.c_str());
        if (logPrimed) {
            LogInfo("[Media] WGC target primed for window 0x%p", targetWindow);
        }
        return true;
    }

    LogError("[Media] Failed to init WGC for found window 0x%p.", targetWindow);
    currentCapturedWindow = NULL;
    currentTargetPrefersInject = false;
    if (!allowMonitorFallback) {
        return false;
    }

    LogWarn("[Media] Falling back to WGC monitor capture after window init failure");
    if (!primeConfiguredMonitorTarget(targetWindow, NULL, config.captureMonitor, "WGC window fallback")) {
        setWgcPreferenceAfterFailure();
        discardCurrentWgcTarget("WGC window monitor fallback unavailable");
        return false;
    }
    return true;
}

bool MediaProcessSession::applyPendingWgcRetarget() {
    if (!pendingWgcRetarget.active) {
        return false;
    }

    WgcRetargetRequest request = pendingWgcRetarget;
    pendingWgcRetarget = {};

    const bool restartActiveCapture = MediaState().recording && IsActiveScreenGrab();
    const auto previousCapture = MediaState().wgcCap.Load();
    const HWND previousCapturedWindow = currentCapturedWindow;
    const std::string previousCapturedMonitorStableId = currentCapturedMonitorStableId;
    const bool previousTargetPrefersInject = currentTargetPrefersInject;
    const bool previousPreferredScreenGrab = IsPreferredScreenGrab();
    const bool requestedWindowSourceLost = previousCapturedWindow != NULL && !IsWindow(previousCapturedWindow);
    if (restartActiveCapture && requestedWindowSourceLost && !isGameCaptureMode()) {
        RecordCaptureSourceLoss("capture target window is gone");
    }
    if (restartActiveCapture) {
        StopWgcCapturePipeline();
    }

    auto restorePreviousCapture = [&](const char* failureReason) -> bool {
        if (!previousCapture) {
            LogError("[Media] WGC retarget rollback unavailable (%s): no previous capture", failureReason);
            return false;
        }
        const auto publishedCapture = MediaState().wgcCap.Load();
        if (publishedCapture.get() != previousCapture.get()) {
            PublishWgcCapture(previousCapture, "retarget rollback");
        }
        currentCapturedWindow = previousCapturedWindow;
        currentCapturedMonitorStableId = previousCapturedMonitorStableId;
        currentTargetPrefersInject = previousTargetPrefersInject;
        SetPreferredScreenGrab(previousPreferredScreenGrab);
        if (restartActiveCapture) {
            ApplyOriginalFpsFromCaptureDisplay(config);
            ApplyEncoderCapacityFpsGuard(config);
        }
        if (restartActiveCapture && !StartWgcRecordingCapture(config)) {
            LogError("[Media] WGC retarget rollback failed to restart previous source (%s)", failureReason);
            return false;
        }
        LogWarn("[Media] WGC retarget rolled back to previous source (%s)", failureReason);
        return true;
    };

    if (!request.preferMonitor && request.window && !IsWindow(request.window)) {
        request.window = NULL;
        request.preferMonitor = true;
    }

    auto failRetarget = [&](const char* failureReason) {
        bool rolledBack = false;
        if (ce::capture_retarget::ShouldRollBackFailedRetarget(restartActiveCapture, requestedWindowSourceLost)) {
            rolledBack = restorePreviousCapture(failureReason);
        } else {
            LogError("[Media] WGC retarget failed (%s) after the captured window 0x%p died; not rolling back onto "
                     "the dead source",
                     failureReason, previousCapturedWindow);
        }
        switch (ce::capture_retarget::SelectSourceLossRecovery(restartActiveCapture, requestedWindowSourceLost,
                                                              rolledBack)) {
            case ce::capture_retarget::SourceLossRecovery::kStopDegraded:
                if (!requestedWindowSourceLost) {
                    RecordCaptureSourceLoss("capture replacement and rollback restart both failed");
                }
                LogError("[Media] WGC capture is gone; stopping the recording and keeping the captured prefix");
                StopRecording();
                break;
            case ce::capture_retarget::SourceLossRecovery::kContinue:
            case ce::capture_retarget::SourceLossRecovery::kNone:
                break;
        }
    };

    bool primed = false;
    if (isGameCaptureMode()) {
        uint32_t targetPid = 0;
        std::string targetExe;
        HWND targetHwnd = request.window;
        if (!targetHwnd || !IsWindow(targetHwnd)) {
            resolveGameModeTarget(targetPid, targetExe, targetHwnd);
            // Allow transient window transitions (splash -> game or mode switch) ~1.5s before declaring loss.
            for (int attempt = 0; attempt < 10 && (!targetHwnd || !IsWindow(targetHwnd)); ++attempt) {
                Sleep(150);
                targetHwnd = NULL;
                resolveGameModeTarget(targetPid, targetExe, targetHwnd);
            }
        }
        if (targetHwnd && IsWindow(targetHwnd)) {
            primed = primeWgcWindowTarget(targetHwnd, true, false);
        }
        if (!primed) {
            if (restartActiveCapture && requestedWindowSourceLost) {
                RecordCaptureSourceLoss("capture target window is gone");
            }
            LogError("[CaptureTarget] Game mode lost target window (pid=%u exe=%s); refusing desktop fallback",
                     targetPid, targetExe.empty() ? "<none>" : targetExe.c_str());
        }
    } else {
        if (!request.preferMonitor && request.window) {
            primed = primeWgcWindowTarget(request.window, true, false);
        }
        if (!primed) {
            const ce::capture_retarget::TargetOrigin origin =
                previousCapturedWindow != NULL
                    ? ce::capture_retarget::TargetOrigin::kWindowTarget
                    : (monitorSelectorIsExplicit(config.captureMonitor)
                           ? ce::capture_retarget::TargetOrigin::kExplicitMonitor
                           : ce::capture_retarget::TargetOrigin::kAutoMonitor);
            const auto retargetSelector =
                ce::capture_retarget::SelectSourceLossRetarget(origin, !previousCapturedMonitorStableId.empty());
            switch (retargetSelector) {
                case ce::capture_retarget::RetargetSelector::kPinnedMonitorId:
                    primed = primePinnedMonitorTarget(request.monitor, "runtime monitor retarget");
                    break;
                case ce::capture_retarget::RetargetSelector::kAutoMonitor:
                    primed = primeConfiguredMonitorTarget(NULL, request.monitor, "auto", "runtime monitor retarget");
                    break;
                case ce::capture_retarget::RetargetSelector::kStopRecording:
                    LogError(
                        "[CaptureTarget] source-loss retarget has no pinned display identity (origin=%s); "
                        "refusing automatic foreground/primary fallback",
                        ce::capture_retarget::TargetOriginName(origin));
                    break;
            }
        }
    }
    if (!primed) {
        LogWarn("[Media] Failed to initialize queued WGC retarget");
        failRetarget("replacement initialization failed");
        return false;
    }

    if (restartActiveCapture) {
        if (isGameCaptureMode()) {
            uint32_t retargetPid = 0;
            std::string retargetExe;
            HWND retargetHwnd = NULL;
            resolveGameModeTarget(retargetPid, retargetExe, retargetHwnd);
            if (retargetPid != 0 || !retargetExe.empty()) {
                const ce::process::ProcessIdentityResult identity =
                    retargetPid != 0 ? GetProcessIdentityFromPID(retargetPid) : ce::process::ProcessIdentityResult{};
                refreshActiveConfig(false, currentCapturedWindow, retargetPid,
                                    !retargetExe.empty() ? retargetExe : identity.imageName, identity.imagePath);
            }
        }
        {
            const int fpsBeforeGuard = config.video.fps;
            const bool fpsResolved = ApplyOriginalFpsFromCaptureDisplay(config);
            ApplyEncoderCapacityFpsGuard(config);
            if (fpsResolved || config.video.fps != fpsBeforeGuard) {
                LogInfo("[Media] Original FPS: retarget resolved %d fps (%d/%d)", config.video.fps,
                        config.video.fpsNumerator, config.video.fpsDenominator);
                if (ce::mediaengine_api::MediaEngine_ReloadConfig && MediaState().engine)
                    ce::mediaengine_api::MediaEngine_ReloadConfig(MediaState().engine, &config);
            }
        }
        if (!StartWgcRecordingCapture(config)) {
            LogError("[Media] Failed to start replacement WGC capture");
            failRetarget("replacement start failed");
            return false;
        }
        LogInfo("[Media] WGC capture restarted after retarget");
    }
    return true;
}

void MediaProcessSession::clearCurrentWgcTarget() {
    currentCapturedWindow = NULL;
    currentCapturedMonitorStableId.clear();
    currentTargetPrefersInject = false;
    pendingWgcRetarget = {};
}

void MediaProcessSession::discardCurrentWgcTarget(const char* reason) {
    PublishWgcCapture(nullptr, reason);
    clearCurrentWgcTarget();
}

void MediaProcessSession::queueWgcRetarget(HWND targetWindow, HMONITOR targetMonitor, bool preferMonitor, const char* reason) {
    pendingWgcRetarget.window = targetWindow;
    pendingWgcRetarget.monitor = targetMonitor;
    pendingWgcRetarget.preferMonitor = preferMonitor || targetWindow == NULL;
    pendingWgcRetarget.active = true;
    LogWarn("[Media] Queued WGC retarget: %s (window=0x%p monitor=0x%p monitorOnly=%d)", reason, targetWindow,
            targetMonitor, pendingWgcRetarget.preferMonitor ? 1 : 0);
}

bool MediaProcessSession::isGameCaptureMode() {
    if (MediaState().pSharedMem &&
        MediaState().pSharedMem->runtimeState.desiredCaptureMode.load(std::memory_order_acquire) == 1u) {
        return true;
    }
    return ce::utf8::AsciiLowerCopy(config.captureMode) == "game";
}

bool MediaProcessSession::resolveGameModeTarget(uint32_t& outPid, std::string& outExe, HWND& outHwnd) {
    outPid = 0;
    outExe.clear();
    outHwnd = NULL;
    if (MediaState().pSharedMem) {
        outPid = MediaState().pSharedMem->runtimeState.targetGamePid.load(std::memory_order_acquire);
        const char* shmExe = MediaState().pSharedMem->runtimeState.targetGameExe;
        const size_t exeLen = strnlen(shmExe, sizeof(MediaState().pSharedMem->runtimeState.targetGameExe));
        if (exeLen > 0) {
            outExe.assign(shmExe, exeLen);
        }
    }
    if (outExe.empty()) {
        // Game mode resolves its configured target; desktop window-only mode
        // resolves the selected window process. Never cross the two.
        outExe = isGameCaptureMode() ? config.captureTargetProcess : config.captureWindowTargetProcess;
    }
    if (outPid != 0) {
        outHwnd = GetMainWindowForProcess(outPid);
        if (outExe.empty()) {
            outExe = GetProcessIdentityFromPID(outPid).imageName;
        }
        if (outHwnd != NULL) {
            return true;
        }
        // Multi-process apps (browsers, launchers) often have no main window
        // on the reported pid: fall through to the exe-based window search
        // below instead of reporting a target that cannot be captured.
    }
    if (!outExe.empty()) {
        if (MediaState().pSharedMem) {
            const uint32_t sourcePid = MediaState().pSharedMem->GetSourcePid();
            if (sourcePid != 0) {
                const ce::process::ProcessIdentityResult identity = GetProcessIdentityFromPID(sourcePid);
                if (!identity.imageName.empty() &&
                    ce::utf8::AsciiLowerCopy(identity.imageName) == ce::utf8::AsciiLowerCopy(outExe)) {
                    outPid = sourcePid;
                    outHwnd = GetMainWindowForProcess(sourcePid);
                    return true;
                }
            }
        }
        uint32_t matchedPid = 0;
        std::string matchedName;
        WhitelistEntry targetEntry{outExe, {}, MatchMode::kExact};
        HWND matchedHwnd =
            FindMatchingWgcWindow({targetEntry}, nullptr, true, &matchedPid, &matchedName, nullptr, nullptr);
        if (matchedHwnd != NULL && matchedPid != 0) {
            outPid = matchedPid;
            outHwnd = matchedHwnd;
            return true;
        }
    }
    return false;
}

void MediaProcessSession::prepareCaptureForRecordingStart() {
    if (MediaState().pSharedMem) {
        lastObservedDesiredCaptureMode =
            MediaState().pSharedMem->runtimeState.desiredCaptureMode.load(std::memory_order_acquire);
        lastObservedTargetGamePid =
            MediaState().pSharedMem->runtimeState.targetGamePid.load(std::memory_order_acquire);
        const char* shmTargetExe = MediaState().pSharedMem->runtimeState.targetGameExe;
        lastObservedTargetGameExe.assign(
            shmTargetExe, strnlen(shmTargetExe, sizeof(MediaState().pSharedMem->runtimeState.targetGameExe)));
    }
    std::string processName = refreshActiveConfig(false);
    uint32_t sourcePid = MediaState().pSharedMem ? MediaState().pSharedMem->GetSourcePid() : 0;

    autoWgcHandoff.Reset();
    autoWgcHandoffBaselineFrames = 0;
    autoWgcHandoffDeadlineTick = 0;
    MediaState().autoWgcFallbackArmed.store(false, std::memory_order_release);

    if (!isGameCaptureMode()) {
        if (!config.captureWindowTargetProcess.empty()) {
            // Desktop WINDOW-only mode: record only the selected process's
            // window. An explicit selection NEVER falls back to the full
            // monitor — if the window cannot be captured, nothing is captured
            // and the failure is logged instead of silently widening scope.
            uint32_t targetPid = 0;
            std::string targetExe;
            HWND targetHwnd = NULL;
            resolveGameModeTarget(targetPid, targetExe, targetHwnd);
            if (targetHwnd != NULL && IsWindow(targetHwnd)) {
                // A minimized window renders no frames, so WGC would stall the
                // start forever (the "stuck on Starting" case). Restore it —
                // the same thing OBS does when a window source has no image.
                if (IsIconic(targetHwnd)) {
                    LogInfo("[Media] Desktop window-only target is minimized; restoring it for capture");
                    ShowWindow(targetHwnd, SW_RESTORE);
                    for (int i = 0; i < 25 && IsWindow(targetHwnd) && IsIconic(targetHwnd); ++i)
                        Sleep(20);
                }
                const ce::process::ProcessIdentityResult targetIdentity =
                    targetPid != 0 ? GetProcessIdentityFromPID(targetPid)
                                   : ce::process::ProcessIdentityResult{};
                const std::string resolvedName = !targetExe.empty() ? targetExe : targetIdentity.imageName;
                processName = refreshActiveConfig(false, targetHwnd, targetPid, resolvedName,
                                                  targetIdentity.imagePath);
                if (primeWgcWindowTarget(targetHwnd, true, false)) {
                    LogInfo("[Media] Desktop window-only capture pinned: %s (pid=%u hwnd=0x%p)",
                            resolvedName.empty() ? "<unknown>" : resolvedName.c_str(), targetPid, targetHwnd);
                    return;
                }
                LogError("[Media] Desktop window-only capture failed to init WGC for %s (pid=%u); "
                         "NOT falling back to monitor capture",
                         resolvedName.c_str(), targetPid);
            } else {
                LogError("[Media] Desktop window-only target window not found (%s); "
                         "NOT falling back to monitor capture",
                         config.captureWindowTargetProcess.c_str());
            }
            SetPreferredScreenGrab(true);
            clearCurrentWgcTarget();
            return;
        }
        // Desktop Mode strictly captures the display monitor (DXGI duplication / WGC monitor), never game hooks.
        SetPreferredScreenGrab(true);
        clearCurrentWgcTarget();
        if (!primeConfiguredMonitorTarget(NULL, NULL, config.captureMonitor, "desktop mode capture")) {
            setWgcPreferenceAfterFailure();
            discardCurrentWgcTarget("desktop mode monitor unavailable");
        }
        return;
    }

    uint32_t targetPid = 0;
    std::string targetExe;
    HWND targetHwnd = NULL;
    resolveGameModeTarget(targetPid, targetExe, targetHwnd);
    if (targetPid != 0 || !targetExe.empty()) {
        const ce::process::ProcessIdentityResult targetIdentity =
            targetPid != 0 ? GetProcessIdentityFromPID(targetPid) : ce::process::ProcessIdentityResult{};
        const std::string resolvedName = !targetExe.empty() ? targetExe : targetIdentity.imageName;
        processName = refreshActiveConfig(false, targetHwnd, targetPid, resolvedName, targetIdentity.imagePath);
        if (targetExe.empty()) {
            targetExe = resolvedName;
        }
    }

    if (targetPid == 0 && targetExe.empty()) {
        LogInfo("[Media] Game mode: no target game selected or running yet; desktop capture disabled");
        SetPreferredScreenGrab(true);
        discardCurrentWgcTarget("game mode has no active target");
        return;
    }

    const bool injectWhitelisted = isInjectCaptureTarget(targetExe, activeConfigProcessPath);
    const bool hookMatchesTarget = (targetPid != 0 && sourcePid == targetPid);
    const bool injectAllowed = isExplicitInjectConfig() || (isAutoCaptureConfig() && injectWhitelisted);
    if (hookMatchesTarget && injectAllowed) {
        bool fallbackReady = false;
        if (isAutoCaptureConfig() && targetHwnd != NULL) {
            fallbackReady = primeWgcWindowTarget(targetHwnd, false, false);
        } else {
            clearCurrentWgcTarget();
        }
        MediaState().autoWgcFallbackArmed.store(fallbackReady, std::memory_order_release);
        SetPreferredScreenGrab(false);
        LogInfo(
            "[Media] Game mode: direct GPU hook selected for %s (pid=%u wgcWindowFallback=%s hwnd=0x%p)",
            targetExe.empty() ? "target" : targetExe.c_str(), targetPid,
            fallbackReady ? "armed" : "unavailable", targetHwnd);
        return;
    }

    if (isExplicitInjectConfig()) {
        SetPreferredScreenGrab(false);
        clearCurrentWgcTarget();
        LogInfo("[Media] Game mode: waiting for explicit GPU hook on %s (pid=%u)",
                targetExe.empty() ? "target" : targetExe.c_str(), targetPid);
        return;
    }

    if (targetHwnd != NULL && primeWgcWindowTarget(targetHwnd, false, false)) {
        LogInfo("[Media] Game mode: isolated WGC window capture selected (pid=%u exe=%s hwnd=0x%p)",
                targetPid, targetExe.empty() ? "target" : targetExe.c_str(), targetHwnd);
        return;
    }

    LogWarn("[Media] Game mode: target game window/hook unavailable (pid=%u exe=%s); refusing desktop fallback",
            targetPid, targetExe.empty() ? "<none>" : targetExe.c_str());
    SetPreferredScreenGrab(true);
    discardCurrentWgcTarget("game mode target window unavailable");
    return;
}

