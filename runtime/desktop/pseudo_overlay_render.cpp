#include "pseudo_overlay_internal.h"
#include <algorithm>
#include <cmath>

void PseudoOverlay::InitGDI() {
    HDC hdcScreen = GetDC(NULL);
    hdcWarn_ = CreateCompatibleDC(hdcScreen);
    if (hdcWarn_)
        oldBmWarn_ = (HBITMAP)GetCurrentObject(hdcWarn_, OBJ_BITMAP);
    ReleaseDC(NULL, hdcScreen);

    UpdateScaleForDpi(currentDpi_);
}

void PseudoOverlay::OnTimerTick() {
    if (!initialized_.load(std::memory_order_acquire)) {
        return;
    }

    const int64_t tickStartUs = Log_GetQpcUs();
    ULONGLONG now = GetTickCount64();
    ApplyPendingConfig();
    const bool recordingStateChanged = RefreshRecordingState();
    RefreshActiveProfileConfig();

    if (lastTimerTickMs_ != 0 && now > lastTimerTickMs_) {
        const ULONGLONG tickGapMs = now - lastTimerTickMs_;
        if (tickGapMs >= kPumpStallWarnMs) {
            LogWarn(
                "[PseudoOverlay] UI-thread stall: %llums between timer ticks (interval=%ums)",
                static_cast<unsigned long long>(tickGapMs), kTimerInterval);
        }
    }
    lastTimerTickMs_ = now;

    const uint32_t rawFgPid = GetForegroundTargetPid();
    const bool currentHadTarget = IsForegroundTarget();
    UpdateForegroundGraceState(currentHadTarget, currentHadTarget ? rawFgPid : 0u);
    (void)now;

    if (recordingStateChanged) {
        UpdateOverlay();
    }

    if (config_.mode == 1 || config_.mode == 2) {
        bool warnTargetFocused = IsForegroundTarget();
        const bool isRecording = ce::recording_indicator::IsRecording(recordingIndicatorState_);
        const bool isStarting = ce::recording_indicator::IsStarting(recordingIndicatorState_);
        bool condition = warnTargetFocused && !isRecording && !isStarting;

        if (condition) {
            if (!warnActive_) {
                LogInfo("[PseudoOverlay] NOT RECORDING warning activated (foreground target focused, not recording)");
                warnActive_ = true;
                warnCycleStart_ = now;
                warnVisible_ = true;
                UpdateOverlay();
            } else {
                const bool shouldBeVisible = ce::recording_indicator::IsWarningBlinkVisible(now, warnCycleStart_);
                if (warnVisible_ != shouldBeVisible) {
                    warnVisible_ = shouldBeVisible;

                    UpdateOverlay();
                }
            }
        } else if (warnActive_ || warnVisible_) {
            if (warnActive_) {
                if (isRecording) {
                    LogInfo("[PseudoOverlay] NOT RECORDING warning deactivated: recording started");
                } else {
                    LogInfo("[PseudoOverlay] NOT RECORDING warning deactivated: foreground target lost");
                }
            }
            warnActive_ = false;
            warnVisible_ = false;
            UpdateOverlay();
        }
    } else if (warnActive_ || warnVisible_) {
        LogInfo("[PseudoOverlay] NOT RECORDING warning deactivated: mode changed to %d", config_.mode);
        warnActive_ = false;
        warnVisible_ = false;
        UpdateOverlay();
    }

    if (config_.showEncoderOverloadWarn) {
        static ULONGLONG lastOverloadWarnUntil = 0;
        ULONGLONG current = overloadWarnUntil_.load();
        if ((lastOverloadWarnUntil > 0 && current == 0) || (current > 0 && GetTickCount64() > current)) {
            UpdateOverlay();
        }
        lastOverloadWarnUntil = current;
    }

    static ULONGLONG lastScreenshotNotifyUntil = 0;
    ULONGLONG currentScreenshot = screenshotNotifyUntil_.load();
    if ((lastScreenshotNotifyUntil > 0 && currentScreenshot == 0) ||
        (currentScreenshot > 0 && GetTickCount64() > currentScreenshot)) {
        UpdateOverlay();
    }
    lastScreenshotNotifyUntil = currentScreenshot;

    static ULONGLONG lastRecordingNotifyUntil = 0;
    ULONGLONG currentRecordingNotification = recordingNotifyUntil_.load();
    if ((lastRecordingNotifyUntil > 0 && currentRecordingNotification == 0) ||
        (currentRecordingNotification > 0 && GetTickCount64() > currentRecordingNotification)) {
        UpdateOverlay();
    }
    lastRecordingNotifyUntil = currentRecordingNotification;

    if (EnsureSharedMemoryMapping() && pSharedMem_) {
        const uint64_t sharedNotificationExpiry =
            pSharedMem_->runtimeState.notificationExpiry.load(std::memory_order_acquire);
        const uint32_t sharedNotificationType =
            pSharedMem_->runtimeState.notificationType.load(std::memory_order_relaxed);
        const auto sharedRecordingNotification = ToPseudoRecordingNotification(sharedNotificationType);
        if (recordingIndicatorState_ == ce::recording_indicator::State::Idle &&
            sharedRecordingNotification != ce::pseudo_overlay::RecordingNotificationKind::None &&
            sharedNotificationExpiry > GetTickCount64() &&
            (recordingNotification_.load(std::memory_order_relaxed) != sharedRecordingNotification ||
             recordingNotifyUntil_.load(std::memory_order_relaxed) != sharedNotificationExpiry)) {
            recordingNotification_.store(sharedRecordingNotification, std::memory_order_relaxed);
            recordingNotifyUntil_.store(sharedNotificationExpiry, std::memory_order_relaxed);
            UpdateOverlay();
        }
    }

    if (config_.showEncoderOverloadWarn && ce::recording_indicator::IsRecording(recordingIndicatorState_) &&
        EnsureSharedMemoryMapping() && pSharedMem_) {
        const uint32_t overloadFlags = pSharedMem_->runtimeState.encoderOverloadFlags.load(std::memory_order_relaxed);
        const uint32_t captureHealthFlags =
            pSharedMem_->runtimeState.wgcCaptureHealthFlags.load(std::memory_order_relaxed);
        const uint32_t recordingHealthFlags =
            pSharedMem_->runtimeState.recordingHealthFlags.load(std::memory_order_relaxed);
        const uint32_t warningKind = ce::capture_policy::SelectWgcOverlayWarningKind(
            overloadFlags, captureHealthFlags, recordingHealthFlags);
        if (warningKind == ce::capture_policy::kOverlayWarningNone &&
            ce::capture_policy::IsWgcCaptureLimitedForOverlay(captureHealthFlags)) {
            const ULONGLONG previousWarnUntil = overloadWarnUntil_.exchange(0, std::memory_order_relaxed);
            if (previousWarnUntil != 0 && initialized_.load(std::memory_order_acquire)) {
                UpdateOverlay();
            }
        } else if (warningKind != ce::capture_policy::kOverlayWarningNone) {
            ULONGLONG current = GetTickCount64();
            uint32_t currentFps = pSharedMem_->runtimeState.encoderSustainFpsX100.load(std::memory_order_relaxed);
            uint32_t lastFps = overloadWarnSustainFpsX100_.load(std::memory_order_relaxed);
            bool fpsChanged = (currentFps > lastFps ? currentFps - lastFps : lastFps - currentFps) > 100;
            const bool encoderWarning = warningKind == ce::capture_policy::kOverlayWarningEncoderOverload;
            const bool encoderWarningStarted =
                encoderWarning &&
                (lastEncoderOverloadFlags_ & ce::capture_policy::kEncoderOverloadFlagEncoder) == 0;

            if (warningKind != overloadWarnKind_.load(std::memory_order_relaxed) ||
                encoderWarningStarted || (current > overloadWarnUntil_.load() - 2500) ||
                (encoderWarning && fpsChanged)) {
                TriggerRecordingHealthWarning(warningKind, currentFps);
            }
        }
        lastEncoderOverloadFlags_ = overloadFlags;
        lastCaptureHealthFlags_ = captureHealthFlags;
    }

    if (config_.mode == 0) {
        static ULONGLONG lastMode0Check = 0;
        if (now - lastMode0Check >= 500) {
            lastMode0Check = now;
            UpdateOverlay();
        }
    }

    const int64_t tickEndUs = Log_GetQpcUs();
    const int64_t tickElapsedUs = tickEndUs - tickStartUs;
    if (tickElapsedUs > 1000) {
        LogDebug("[PseudoOverlay] TimerTick took %lld us", (long long)tickElapsedUs);
    }
}

void PseudoOverlay::CleanupGDI() {
    if (hdcWarn_ && oldBmWarn_)
        SelectObject(hdcWarn_, oldBmWarn_);
    if (bmWarn_) {
        DeleteObject(bmWarn_);
        bmWarn_ = NULL;
    }
    if (hdcWarn_) {
        DeleteDC(hdcWarn_);
        hdcWarn_ = NULL;
    }
    if (fontWarn_) {
        DeleteObject(fontWarn_);
        fontWarn_ = NULL;
    }
}

void PseudoOverlay::UpdateOverlay() {
    if (!initialized_.load(std::memory_order_acquire))
        return;

    const auto recordingState = recordingIndicatorState_;
    const bool isRecording = ce::recording_indicator::IsRecording(recordingState);
    const bool isStarting = ce::recording_indicator::IsStarting(recordingState);
    const bool ghostActive = config_.alwaysRender && (!config_.alwaysRenderOnlyWhenGame || IsForegroundTarget());

    const bool shouldHaveVisibleOverlay = ShouldOverlayBeVisible(
        config_, recordingState, warnVisible_, overloadWarnUntil_.load(), screenshotNotifyUntil_.load(),
        recordingNotifyUntil_.load(), recordingNotification_.load(std::memory_order_relaxed), ghostActive,
        statusDarkForCapture_);

    static bool s_firstUpdateOverlayLog = true;
    static int s_lastMode = -1;
    static int s_lastRecordingState = -1;
    static int s_lastIsRecording = -1;
    static int s_lastWarnVisible = -1;
    static int s_lastGhost = -1;
    static int s_lastStatusDark = -1;
    static int s_lastShouldHaveVisible = -1;
    const int currentMode = config_.mode;
    const int currentRecordingState = static_cast<int>(recordingState);
    const int currentIsRecording = isRecording ? 1 : 0;
    const int currentWarnVisible = warnVisible_ ? 1 : 0;
    const int currentGhost = ghostActive ? 1 : 0;
    const int currentStatusDark = statusDarkForCapture_ ? 1 : 0;
    const int currentShouldHaveVisible = shouldHaveVisibleOverlay ? 1 : 0;
    const bool blinkPhaseOnly = warnActive_ && currentWarnVisible != s_lastWarnVisible;
    if (s_firstUpdateOverlayLog || currentMode != s_lastMode || currentRecordingState != s_lastRecordingState ||
        currentIsRecording != s_lastIsRecording || currentGhost != s_lastGhost ||
        currentStatusDark != s_lastStatusDark ||
        (!blinkPhaseOnly &&
         (currentWarnVisible != s_lastWarnVisible || currentShouldHaveVisible != s_lastShouldHaveVisible))) {
        LogDebug(
            "[PseudoOverlay] UpdateOverlay: mode=%d recordingState=%u isRecording=%d warnVisible=%d ghost=%d "
            "statusDark=%d shouldHaveVisible=%d",
            currentMode, static_cast<unsigned>(recordingState), currentIsRecording, currentWarnVisible, currentGhost,
            currentStatusDark, currentShouldHaveVisible);
        s_firstUpdateOverlayLog = false;
        s_lastMode = currentMode;
        s_lastRecordingState = currentRecordingState;
        s_lastIsRecording = currentIsRecording;
        s_lastWarnVisible = currentWarnVisible;
        s_lastGhost = currentGhost;
        s_lastStatusDark = currentStatusDark;
        s_lastShouldHaveVisible = currentShouldHaveVisible;
    }

    if (!config_.enabled) {
        DestroyOverlayWindows();
        lastOv_ = {};
        lastWarnVis_ = false;
        lastOverlaySuppressed_ = false;
        lastFullscreenSuppressed_ = false;
        return;
    }

    const bool injectPending = IsInjectOverlayPending();
    const bool injectActive = IsInjectOverlayActive();
    const bool suppressOverlay =
        ShouldSuppressPseudoOverlayForInjectOverlayHandoff(injectPending, injectActive, config_.coexistWithInject);
    if (suppressOverlay) {
        if (!lastOverlaySuppressed_) {
            LogInfo("[PseudoOverlay] Suppressed while inject overlay handoff is active (pending=%d active=%d)",
                    injectPending ? 1 : 0, injectActive ? 1 : 0);
        }
        DestroyOverlayWindows();
        lastOv_ = {};
        lastWarnVis_ = false;
        lastOverlaySuppressed_ = true;
        lastFullscreenSuppressed_ = false;
        return;
    }

    if (lastOverlaySuppressed_) {
        LogInfo("[PseudoOverlay] Resuming after inject overlay suppression");
        lastOverlaySuppressed_ = false;
    }

    if (!shouldHaveVisibleOverlay) {
        if (hOv_ || hWarn_) {
            LogInfo("[PseudoOverlay] Destroying idle overlay windows (isRecording=%d warnVis=%d ghost=%d)",
                    isRecording ? 1 : 0, warnVisible_ ? 1 : 0, ghostActive ? 1 : 0);
            DestroyOverlayWindows();
        }
        lastOv_ = {};
        lastWarnVis_ = false;
        return;
    }

    const uint32_t rawFgPid = GetForegroundTargetPid();
    const bool currentHadTarget = IsForegroundTarget();
    const ULONGLONG nowForGrace = GetTickCount64();
    const auto graceDecision = EvaluateForegroundGrace(currentHadTarget, currentHadTarget ? rawFgPid : 0u, nowForGrace);
    if (graceDecision.suppressVisibleOverlay) {
        (void)ResolveAnchorInfo();
        return;
    }

    if (!EnsureOverlayWindows()) {
        LogWarn("[PseudoOverlay] EnsureOverlayWindows failed");
        return;
    }

    if (screenshotInProgress_.load(std::memory_order_acquire)) {
        if (hOv_)
            ShowWindow(hOv_, SW_HIDE);
        if (hWarn_)
            ShowWindow(hWarn_, SW_HIDE);
        return;
    }

    LogDebug("[PseudoOverlay] Overlay windows present: hOv=%p hWarn=%p", (void*)hOv_, (void*)hWarn_);

    const AnchorInfo anchor = ResolveAnchorInfo();
    if (anchor.fullscreenLike) {
        if (!lastFullscreenSuppressed_) {
            LogInfo("[PseudoOverlay] Fullscreen-like anchor detected");
            lastFullscreenSuppressed_ = true;
        }
    } else if (lastFullscreenSuppressed_) {
        LogInfo("[PseudoOverlay] Fullscreen-like anchor cleared");
        lastFullscreenSuppressed_ = false;
    }

    UpdateScaleForDpi(anchor.dpi);

    const int monitorLeft = anchor.monitorRect.left;
    const int monitorTop = anchor.monitorRect.top;
    const int sw = anchor.monitorRect.right - anchor.monitorRect.left;
    const int sh = anchor.monitorRect.bottom - anchor.monitorRect.top;
    int p = config_.pad;
    int s = config_.size;
    int fullS = s + p;

    int winX = 0, winY = 0;
    if (config_.pos == 3) {
        winX = 0;
        winY = 0;
    }
    else if (config_.pos == 2) {
        winX = sw - fullS;
        winY = 0;
    }
    else if (config_.pos == 1) {
        winX = 0;
        winY = sh - fullS;
    }
    else {
        winX = sw - fullS;
        winY = sh - fullS;
    }
    winX += monitorLeft;
    winY += monitorTop;

    int indX = 0, indY = 0;
    if (config_.pos == 3) {
        indX = p;
        indY = p;
    }
    else if (config_.pos == 2) {
        indX = 0;
        indY = p;
    }
    else if (config_.pos == 1) {
        indX = p;
        indY = 0;
    }
    else {
        indX = 0;
        indY = 0;
    }

    int pixX = 0, pixY = 0;
    if (config_.pos == 3) {
        pixX = 0;
        pixY = 0;
    }
    else if (config_.pos == 2) {
        pixX = fullS - 1;
        pixY = 0;
    }
    else if (config_.pos == 1) {
        pixX = 0;
        pixY = fullS - 1;
    }
    else {
        pixX = fullS - 1;
        pixY = fullS - 1;
    }

    bool showInd = false;
    if (ce::recording_indicator::IsVisible(recordingState) && config_.mode != 2 &&
        !(statusDarkForCapture_ && isStarting))
        showInd = true;

    BYTE indAlpha = 0;
    if (ghostActive) {
        indAlpha = showInd ? 255 : 1;
    } else {
        indAlpha = showInd ? 255 : 0;
    }

    COLORREF curCol = isStarting ? pseudo_overlay_kColStarting : (isRecording ? RGB(255, 0, 0) : RGB(0, 100, 255));

    bool doUpdateInd = false;
    if (indAlpha != (lastOv_.vis ? 255 : (lastOv_.ghost ? 1 : 0)) || curCol != lastCol_ || lastOv_.x != winX ||
        lastOv_.y != winY || lastOv_.s != fullS) {
        doUpdateInd = true;
    }

    if (doUpdateInd) {
        if (indAlpha > 0) {
            if (!IsWindowVisible(hOv_))
                ShowWindow(hOv_, SW_SHOWNA);
            SetWindowPos(hOv_, NULL, winX, winY, fullS, fullS, SWP_NOACTIVATE | SWP_NOZORDER);
        } else {
            ShowWindow(hOv_, SW_HIDE);
        }

        if (indAlpha > 1) {
            HDC hdcScreen = GetDC(NULL);
            if (hdcScreen) {
                HDC hdcMem = CreateCompatibleDC(hdcScreen);
                if (hdcMem) {
                    void* pBits = nullptr;
                    HBITMAP hBm = CreateArgbDibSection(fullS, fullS, &pBits);
                    if (hBm && pBits) {
                        HBITMAP hOldBm = (HBITMAP)SelectObject(hdcMem, hBm);

                        memset(pBits, 0, static_cast<size_t>(fullS) * fullS * 4);

                        // Analytical anti-aliased studio tally indicator (obsidian housing + white ring + core LED)
                        const float cx = static_cast<float>(indX) + static_cast<float>(s) * 0.5f;
                        const float cy = static_cast<float>(indY) + static_cast<float>(s) * 0.5f;
                        const float outerR = (static_cast<float>(s) * 0.5f) - 1.0f;
                        const float rimR = outerR - std::max(1.2f, static_cast<float>(S(2)) * 0.8f);
                        const float coreR = rimR - std::max(1.1f, static_cast<float>(S(1)) * 1.2f);
                        const BYTE cR = GetRValue(curCol);
                        const BYTE cG = GetGValue(curCol);
                        const BYTE cB = GetBValue(curCol);

                        auto* px = static_cast<DWORD*>(pBits);
                        for (int py = 0; py < fullS; ++py) {
                            for (int pxX = 0; pxX < fullS; ++pxX) {
                                const float dx = (static_cast<float>(pxX) + 0.5f) - cx;
                                const float dy = (static_cast<float>(py) + 0.5f) - cy;
                                const float dist = sqrtf(dx * dx + dy * dy);
                                if (dist > outerR + 0.8f)
                                    continue;
                                const float covOuter = std::clamp(outerR + 0.5f - dist, 0.0f, 1.0f);
                                const float covRim = std::clamp(rimR + 0.5f - dist, 0.0f, 1.0f);
                                const float covCore = std::clamp(coreR + 0.5f - dist, 0.0f, 1.0f);

                                // Layers: outer dark ring (12,14,20), crisp rim (235,238,246), inner LED core
                                float outR = 12.0f * (1.0f - covRim) + 232.0f * covRim;
                                float outG = 14.0f * (1.0f - covRim) + 236.0f * covRim;
                                float outB = 20.0f * (1.0f - covRim) + 245.0f * covRim;
                                outR = outR * (1.0f - covCore) + static_cast<float>(cR) * covCore;
                                outG = outG * (1.0f - covCore) + static_cast<float>(cG) * covCore;
                                outB = outB * (1.0f - covCore) + static_cast<float>(cB) * covCore;

                                const BYTE a = static_cast<BYTE>(std::clamp(covOuter * 244.0f, 0.0f, 255.0f));
                                const BYTE pr = static_cast<BYTE>(std::clamp(outR * a / 255.0f, 0.0f, 255.0f));
                                const BYTE pg = static_cast<BYTE>(std::clamp(outG * a / 255.0f, 0.0f, 255.0f));
                                const BYTE pb = static_cast<BYTE>(std::clamp(outB * a / 255.0f, 0.0f, 255.0f));
                                px[py * fullS + pxX] = (static_cast<DWORD>(a) << 24) |
                                                       (static_cast<DWORD>(pr) << 16) |
                                                       (static_cast<DWORD>(pg) << 8) |
                                                       static_cast<DWORD>(pb);
                            }
                        }

                        POINT ptDst = {winX, winY};
                        SIZE szWnd = {fullS, fullS};
                        POINT ptSrc = {0, 0};
                        BLENDFUNCTION blend = {AC_SRC_OVER, 0, indAlpha, AC_SRC_ALPHA};
                        UpdateLayeredWindow(hOv_, hdcScreen, &ptDst, &szWnd, hdcMem, &ptSrc, 0, &blend, ULW_ALPHA);

                        SelectObject(hdcMem, hOldBm);
                        DeleteObject(hBm);
                    }
                    DeleteDC(hdcMem);
                }
                ReleaseDC(NULL, hdcScreen);
            }
        } else if (indAlpha == 1) {
            HDC hdcScreen = GetDC(NULL);
            if (hdcScreen) {
                HDC hdcMem = CreateCompatibleDC(hdcScreen);
                if (hdcMem) {
                    void* pBits = nullptr;
                    HBITMAP hBm = CreateArgbDibSection(fullS, fullS, &pBits);
                    if (hBm && pBits) {
                        HBITMAP hOldBm = (HBITMAP)SelectObject(hdcMem, hBm);
                        memset(pBits, 0, static_cast<size_t>(fullS) * fullS * 4);
                        static_cast<DWORD*>(pBits)[pixY * fullS + pixX] = 0xFFFFFFFFu;

                        POINT ptDst = {winX, winY};
                        SIZE szWnd = {fullS, fullS};
                        POINT ptSrc = {0, 0};
                        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 1, AC_SRC_ALPHA};
                        UpdateLayeredWindow(hOv_, hdcScreen, &ptDst, &szWnd, hdcMem, &ptSrc, 0, &blend, ULW_ALPHA);

                        SelectObject(hdcMem, hOldBm);
                        DeleteObject(hBm);
                    }
                    DeleteDC(hdcMem);
                }
                ReleaseDC(NULL, hdcScreen);
            }
        }

        lastOv_ = {winX, winY, fullS, showInd, ghostActive};
        lastCol_ = curCol;
    }

    ULONGLONG now = GetTickCount64();
    ce::pseudo_overlay::OverlayVisibilityInputs textInputs;
    textInputs.mode = config_.mode;
    textInputs.recordingState = recordingState;
    textInputs.warnVisible = warnVisible_;
    textInputs.showEncoderOverloadWarn = config_.showEncoderOverloadWarn;
    textInputs.overloadWarnUntilMs = overloadWarnUntil_.load();
    textInputs.screenshotNotifyUntilMs = screenshotNotifyUntil_.load();
    textInputs.recordingNotifyUntilMs = recordingNotifyUntil_.load();
    textInputs.recordingNotification = recordingNotification_.load(std::memory_order_relaxed);
    textInputs.nowMs = now;
    textInputs.statusDarkForCapture = statusDarkForCapture_;
    const auto textKind = ce::pseudo_overlay::SelectPseudoOverlayText(textInputs);
    const bool showStarting = textKind == ce::pseudo_overlay::OverlayTextKind::Starting;
    const bool showScreenshot = textKind == ce::pseudo_overlay::OverlayTextKind::Screenshot;
    const bool screenshotSucceeded = screenshotNotificationSucceeded_.load(std::memory_order_relaxed);
    const bool showOverload = textKind == ce::pseudo_overlay::OverlayTextKind::EncoderOverload;
    const bool showW = textKind != ce::pseudo_overlay::OverlayTextKind::None;
    BYTE warnAlpha = 0;
    bool doUpdateWarn = false;

    const uint32_t overloadWarnSustainFpsX100 = this->overloadWarnSustainFpsX100_.load();
    uint32_t overloadTargetFps = 0;
    if (showOverload && EnsureSharedMemoryMapping() && pSharedMem_) {
        overloadTargetFps = pSharedMem_->runtimeState.wgcTargetFps.load(std::memory_order_relaxed);
    }
    const std::string overloadMsg = FormatRecordingHealthMessage(
        overloadWarnKind_.load(std::memory_order_relaxed), overloadWarnSustainFpsX100, overloadTargetFps);
    const bool showRecordingFinalizing = textKind == ce::pseudo_overlay::OverlayTextKind::RecordingFinalizing;
    const auto completion = ce::output_completion::DescribeOutputCompletion(ToOutputCompletionNotification(textKind));
    const char* msg = showStarting ? "Starting capture..."
                       : showScreenshot ? (screenshotSucceeded ? "Screenshot saved" : "Screenshot failed")
                       : showRecordingFinalizing ? "Saving recording..."
                       : completion.text ? completion.text
                       : showOverload   ? overloadMsg.c_str()
                                        : "Standby";
    if (ghostActive) {
        warnAlpha = showW ? 255 : 0;
        if ((warnAlpha > 0) != lastWarnVis_ || ghostActive != lastOv_.ghost || msg != lastWarnMsg_)
            doUpdateWarn = true;
    } else {
        if (showW) {
            warnAlpha = 255;
            if (!lastWarnVis_ || msg != lastWarnMsg_ || lastOv_.ghost)
                doUpdateWarn = true;
        } else {
            if (lastWarnVis_ || lastOv_.ghost) {
                warnAlpha = 0;
                doUpdateWarn = true;
            }
        }
    }

    if (doUpdateWarn) {
        if (!hdcWarn_)
            return;

        if (warnAlpha > 0) {
            if (!IsWindowVisible(hWarn_))
                ShowWindow(hWarn_, SW_SHOWNA);
            SetWindowPos(hWarn_, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        } else {
            if (hWarn_) {
                ShowWindow(hWarn_, SW_HIDE);
            }
        }

        bool cacheStale = (msg != lastWarnMsg_) || (bmWarn_ == NULL);

        int warnW = 0;
        int warnH = 0;

        if (cacheStale) {
            HDC hdcScreen = GetDC(NULL);
            if (!hdcScreen)
                return;

            HDC dc = CreateCompatibleDC(hdcScreen);
            if (!dc) {
                ReleaseDC(NULL, hdcScreen);
                return;
            }

            HFONT oldFont = (HFONT)SelectObject(dc, fontWarn_);
            RECT rText = {0, 0, 0, 0};
            DrawTextA(dc, msg, -1, &rText, DT_CALCRECT);
            const int dotSize = S(8);
            const int padX = S(16);
            const int padY = S(9);
            const int dotGap = S(10);
            warnW = padX + dotSize + dotGap + (rText.right - rText.left) + padX;
            warnH = (std::max)(S(34), static_cast<int>(rText.bottom - rText.top) + padY * 2);
            SelectObject(dc, oldFont);
            DeleteDC(dc);

            if (bmWarn_) {
                SelectObject(hdcWarn_, oldBmWarn_);
                DeleteObject(bmWarn_);
                bmWarn_ = NULL;
                oldBmWarn_ = NULL;
            }

            void* pWarnBits = nullptr;
            bmWarn_ = CreateArgbDibSection(warnW, warnH, &pWarnBits);
            if (!bmWarn_ || !pWarnBits) {
                if (bmWarn_) {
                    DeleteObject(bmWarn_);
                    bmWarn_ = NULL;
                }
                ReleaseDC(NULL, hdcScreen);
                return;
            }

            HBITMAP prevBm = (HBITMAP)SelectObject(hdcWarn_, bmWarn_);
            if (oldBmWarn_ == NULL)
                oldBmWarn_ = prevBm;

            memset(pWarnBits, 0, static_cast<size_t>(warnW) * warnH * 4);

            const bool isOk = showScreenshot ? screenshotSucceeded
                                             : (completion.text ? !completion.warning : showRecordingFinalizing);
            const bool isStart = showStarting;
            const BYTE dotR = isStart ? 245 : (isOk ? 34 : 255);
            const BYTE dotG = isStart ? 158 : (isOk ? 197 : 42);
            const BYTE dotB = isStart ? 11 : (isOk ? 94 : 62);

            // Render crisp anti-aliased obsidian glass pill with colored semantic accent ring & left glow dot.
            // 1. Draw text cleanly first on an isolated temporary DIB so GDI ClearType blends cleanly over obsidian.
            HFONT prevFont = (HFONT)SelectObject(hdcWarn_, fontWarn_);
            RECT rT = {padX + dotSize + dotGap, 0, warnW - padX, warnH};
            SetTextColor(hdcWarn_, RGB(242, 245, 252));
            SetBkMode(hdcWarn_, TRANSPARENT);
            DrawTextA(hdcWarn_, msg, -1, &rT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdcWarn_, prevFont);

            const float fw = static_cast<float>(warnW);
            const float fh = static_cast<float>(warnH);
            const float rPill = fh * 0.5f - 0.6f;
            const float hw = fw * 0.5f - rPill;
            const float cyPill = fh * 0.5f;
            const float dotCx = static_cast<float>(padX) + static_cast<float>(dotSize) * 0.5f;
            const float dotRpx = static_cast<float>(dotSize) * 0.5f;
            const float haloRpx = dotRpx + static_cast<float>(S(4));
            const float borderThick = std::max(1.0f, static_cast<float>(S(1)));

            auto* px = static_cast<DWORD*>(pWarnBits);
            for (int py = 0; py < warnH; ++py) {
                const float y = static_cast<float>(py) + 0.5f;
                const float vGrad = y / fh;
                for (int pxX = 0; pxX < warnW; ++pxX) {
                    const float x = static_cast<float>(pxX) + 0.5f;
                    // Signed distance to rounded stadium pill centered at (fw/2, fh/2)
                    const float dx = std::max(0.0f, fabsf(x - fw * 0.5f) - hw);
                    const float dy = y - cyPill;
                    const float sdf = sqrtf(dx * dx + dy * dy) - rPill;
                    if (sdf > 0.8f) {
                        px[py * warnW + pxX] = 0;
                        continue;
                    }
                    const float pillCov = std::clamp(0.5f - sdf, 0.0f, 1.0f);
                    const float borderMix = std::clamp((sdf + borderThick + 0.35f) * 1.1f, 0.0f, 1.0f);

                    // Obsidian body vertical gradient (#11141E -> #090B10) + subtle top accent highlight
                    float bgR = 17.0f - 8.0f * vGrad;
                    float bgG = 20.0f - 9.0f * vGrad;
                    float bgB = 30.0f - 14.0f * vGrad;

                    // Subtle semantic rim tint at border (#343A4D base blended 22% toward dot accent)
                    const float rimR = (54.0f * 0.78f + static_cast<float>(dotR) * 0.22f) * (1.12f - 0.24f * vGrad);
                    const float rimG = (60.0f * 0.78f + static_cast<float>(dotG) * 0.22f) * (1.12f - 0.24f * vGrad);
                    const float rimB = (78.0f * 0.78f + static_cast<float>(dotB) * 0.22f) * (1.12f - 0.24f * vGrad);

                    float outR = bgR * (1.0f - borderMix) + rimR * borderMix;
                    float outG = bgG * (1.0f - borderMix) + rimG * borderMix;
                    float outB = bgB * (1.0f - borderMix) + rimB * borderMix;

                    // Semantic LED dot + soft glow halo on left
                    const float ddx = x - dotCx;
                    const float ddy = y - cyPill;
                    const float dDist = sqrtf(ddx * ddx + ddy * ddy);
                    if (dDist < haloRpx) {
                        const float halo = (1.0f - dDist / haloRpx) * 0.24f;
                        outR = outR * (1.0f - halo) + static_cast<float>(dotR) * halo;
                        outG = outG * (1.0f - halo) + static_cast<float>(dotG) * halo;
                        outB = outB * (1.0f - halo) + static_cast<float>(dotB) * halo;
                    }
                    if (dDist < dotRpx + 0.7f) {
                        const float dCov = std::clamp(dotRpx + 0.5f - dDist, 0.0f, 1.0f);
                        outR = outR * (1.0f - dCov) + static_cast<float>(dotR) * dCov;
                        outG = outG * (1.0f - dCov) + static_cast<float>(dotG) * dCov;
                        outB = outB * (1.0f - dCov) + static_cast<float>(dotB) * dCov;
                    }

                    // Composite anti-aliased text drawn by GDI into pixel
                    const DWORD gdiPx = px[py * warnW + pxX];
                    const float gdiR = static_cast<float>((gdiPx >> 16) & 0xFF);
                    const float gdiG = static_cast<float>((gdiPx >> 8) & 0xFF);
                    const float gdiB = static_cast<float>(gdiPx & 0xFF);
                    const float textLum = std::clamp(std::max({gdiR, gdiG, gdiB}) / 245.0f, 0.0f, 1.0f);
                    if (textLum > 0.02f) {
                        outR = outR * (1.0f - textLum) + 244.0f * textLum;
                        outG = outG * (1.0f - textLum) + 247.0f * textLum;
                        outB = outB * (1.0f - textLum) + 252.0f * textLum;
                    }

                    const float baseAlpha = (textLum > 0.08f) ? 248.0f : 232.0f;
                    const BYTE a = static_cast<BYTE>(std::clamp(pillCov * baseAlpha, 0.0f, 255.0f));
                    const BYTE pr = static_cast<BYTE>(std::clamp(outR * a / 255.0f, 0.0f, 255.0f));
                    const BYTE pg = static_cast<BYTE>(std::clamp(outG * a / 255.0f, 0.0f, 255.0f));
                    const BYTE pb = static_cast<BYTE>(std::clamp(outB * a / 255.0f, 0.0f, 255.0f));
                    px[py * warnW + pxX] = (static_cast<DWORD>(a) << 24) |
                                           (static_cast<DWORD>(pr) << 16) |
                                           (static_cast<DWORD>(pg) << 8) |
                                           static_cast<DWORD>(pb);
                }
            }

            ReleaseDC(NULL, hdcScreen);

            sizeWarn_ = {warnW, warnH};
            lastWarnMsg_ = msg;
        }

        int wx = 0, wy = 0;
        int off = s + p + S(10);
        int wW = sizeWarn_.cx;
        int wH = sizeWarn_.cy;

        if (config_.pos == 3) {
            wx = monitorLeft + off;
            wy = monitorTop + p;
        }
        else if (config_.pos == 2) {
            wx = monitorLeft + sw - off - wW;
            wy = monitorTop + p;
        }
        else if (config_.pos == 1) {
            wx = monitorLeft + off;
            wy = monitorTop + sh - p - wH;
        }
        else {
            wx = monitorLeft + sw - off - wW;
            wy = monitorTop + sh - p - wH - S(16);
        }

        POINT ptDst = {wx, wy};
        SIZE szWnd = {wW, wH};
        POINT ptSrc = {0, 0};
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, warnAlpha, AC_SRC_ALPHA};
        const BOOL ulwOk = UpdateLayeredWindow(hWarn_, NULL, &ptDst, &szWnd, hdcWarn_, &ptSrc, 0, &blend, ULW_ALPHA);

        LogDebug("[PseudoOverlay] Warning overlay: msg='%s' alpha=%d wx=%d wy=%d w=%d h=%d ulw=%d", msg, warnAlpha, wx,
                 wy, wW, wH, ulwOk ? 1 : 0);

        lastWarnVis_ = warnAlpha > 0;
    }
}

LRESULT CALLBACK PseudoOverlay::IndicatorWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEACTIVATE) {
        return MA_NOACTIVATE;
    }
    if (m == WM_ACTIVATE || m == WM_ACTIVATEAPP) {
        return 0;
    }
    if (m == WM_SETFOCUS) {
        SetFocus(NULL);
        return 0;
    }
    if (m == WM_NCACTIVATE) {
        return FALSE;
    }
    if (m == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    if (m == WM_TIMER && w == kTimerId && instance_ &&
        instance_->initialized_.load(std::memory_order_acquire)) {
        instance_->OnTimerTick();
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}
