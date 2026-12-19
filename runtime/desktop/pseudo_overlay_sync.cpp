#include "pseudo_overlay_internal.h"
#include "common/platform/thread_label.h"

void PseudoOverlay::ApplyPendingConfig() {
    const uint64_t generation = pendingConfigGeneration_.load(std::memory_order_acquire);
    if (generation == appliedConfigGeneration_) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(pendingConfigMutex_);
        baseConfig_ = pendingConfig_;
        profileConfigs_ = pendingProfileConfigs_;
    }
    appliedConfigGeneration_ = generation;
}

void PseudoOverlay::ApplyEffectiveConfig(const PseudoOverlayConfig& cfg, const std::string& profileSection) {
    if (PseudoOverlayConfigsEqual(config_, cfg) && activeProfileSection_ == profileSection)
        return;

    bool wasEnabled = config_.enabled;
    const uint32_t prevGraceMs = static_cast<uint32_t>(config_.foregroundAcquireGraceMs);
    const std::string previousProfile = activeProfileSection_;
    config_ = cfg;
    activeProfileSection_ = profileSection;
    lastWarnMsg_.clear();
    sizeWarn_ = {0, 0};

    if (_stricmp(previousProfile.c_str(), activeProfileSection_.c_str()) != 0) {
        LogInfo("[PseudoOverlay] Active DesktopOverlay settings: %s",
                activeProfileSection_.empty() ? "global" : activeProfileSection_.c_str());
    }

    if (wasEnabled && !cfg.enabled) {
        DestroyOverlayWindows();
    }

    if (prevGraceMs != static_cast<uint32_t>(cfg.foregroundAcquireGraceMs)) {
        lastForegroundAcquireTick_ = 0;
        lastForegroundAcquirePid_ = 0;
        hadForegroundTarget_ = false;
        prevGraceActive_ = false;
        foregroundGraceEverStarted_ = false;
        LogInfo("[PseudoOverlay] Foreground grace reset: grace_ms changed %u -> %u", prevGraceMs,
                static_cast<uint32_t>(cfg.foregroundAcquireGraceMs));
    }
}

void PseudoOverlay::SetRecordingStartIntent(RecordingStartIntent intent) {
    requestedStartIntent_.store(intent, std::memory_order_release);
    if (intent != RecordingStartIntent::Idle) {
        recordingNotifyUntil_.store(0, std::memory_order_relaxed);
        recordingNotification_.store(ce::pseudo_overlay::RecordingNotificationKind::None,
                                     std::memory_order_relaxed);
        overloadWarnUntil_.store(0, std::memory_order_relaxed);
        overloadWarnKind_.store(ce::capture_policy::kOverlayWarningNone, std::memory_order_relaxed);
    }
    PostRefresh();
}

void PseudoOverlay::RequestRefresh() {
    PostRefresh();
}

#ifdef CE_UNIT_TESTS
bool PseudoOverlay::WaitForUiIdleForTesting(DWORD timeoutMs) {
    const DWORD threadId = uiThreadId_.load(std::memory_order_acquire);
    if (threadId == 0) {
        return false;
    }
    HANDLE barrier = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!barrier) {
        return false;
    }
    const bool posted = PostThreadMessageW(threadId, kMsgTestBarrier, reinterpret_cast<WPARAM>(barrier), 0) != FALSE;
    const bool signaled = posted && WaitForSingleObject(barrier, timeoutMs) == WAIT_OBJECT_0;
    CloseHandle(barrier);
    return signaled;
}
#endif

void PseudoOverlay::PostRefresh() {
    const DWORD threadId = uiThreadId_.load(std::memory_order_acquire);
    if (threadId != 0) {
        PostThreadMessageW(threadId, kMsgRefresh, 0, 0);
    }
}

bool PseudoOverlay::StartStatusSyncWatcher() {
    wchar_t syncEventName[64] = {};
    wchar_t ackEventName[64] = {};
    const uint32_t controllerPid = static_cast<uint32_t>(GetCurrentProcessId());
    GenerateStatusOverlaySyncEventName(syncEventName, 64, controllerPid);
    GenerateStatusOverlayDarkAckEventName(ackEventName, 64, controllerPid);

    statusSyncStopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    statusSyncEvent_ = CreateEventW(nullptr, FALSE, FALSE, syncEventName);
    statusDarkAckEvent_ = CreateEventW(nullptr, FALSE, FALSE, ackEventName);
    if (!statusSyncStopEvent_ || !statusSyncEvent_ || !statusDarkAckEvent_) {
        LogError("[PseudoOverlay] Failed to create status-sync events (error=%lu); media falls back to polling",
                 GetLastError());
        StopStatusSyncWatcher();
        return false;
    }

    statusSyncThread_ = std::thread([this]() { StatusSyncWatcherMain(); });
    return true;
}

void PseudoOverlay::StatusSyncWatcherMain() {
    ce::platform::NameCurrentThread("CE pseudo overlay sync");
    const HANDLE waitHandles[2] = {statusSyncStopEvent_, statusSyncEvent_};
    for (;;) {
        const DWORD wait = WaitForMultipleObjects(2, waitHandles, FALSE, INFINITE);
        if (wait != WAIT_OBJECT_0 + 1) {
            if (wait != WAIT_OBJECT_0) {
                LogWarn("[PseudoOverlay] Status-sync watcher wait failed (result=%lu error=%lu)", wait,
                        GetLastError());
            }
            return;
        }
        const DWORD threadId = uiThreadId_.load(std::memory_order_acquire);
        if (threadId == 0 || !PostThreadMessageW(threadId, kMsgStatusSync, 0, 0)) {
            LogWarn("[PseudoOverlay] Status-sync notification could not reach the UI thread (threadId=%lu)",
                    threadId);
        }
    }
}

void PseudoOverlay::StopStatusSyncWatcher() {
    if (statusSyncStopEvent_) {
        SetEvent(statusSyncStopEvent_);
    }
    if (statusSyncThread_.joinable()) {
        statusSyncThread_.join();
    }
    if (statusSyncStopEvent_) {
        CloseHandle(statusSyncStopEvent_);
        statusSyncStopEvent_ = NULL;
    }
    if (statusSyncEvent_) {
        CloseHandle(statusSyncEvent_);
        statusSyncEvent_ = NULL;
    }
    if (statusDarkAckEvent_) {
        CloseHandle(statusDarkAckEvent_);
        statusDarkAckEvent_ = NULL;
    }
}

void PseudoOverlay::HandleStatusSyncOnUiThread() {
    ApplyPendingConfig();
    RefreshRecordingState();
    RefreshActiveProfileConfig();
    UpdateOverlay();

    if (!statusDarkForCapture_ || !statusDarkAckEvent_) {
        return;
    }

    DwmFlushComposition();
    SetEvent(statusDarkAckEvent_);
    LogInfo("[PseudoOverlay] Capture-dark acknowledged: startup status is off the composited screen");
}

void PseudoOverlay::TriggerRecordingHealthWarning(uint32_t warningKind, uint32_t sustainFpsX100) {
    overloadWarnKind_.store(warningKind, std::memory_order_relaxed);
    overloadWarnSustainFpsX100_.store(sustainFpsX100, std::memory_order_relaxed);
    overloadWarnUntil_.store(GetTickCount64() + 5000ULL);
    PostRefresh();
}

void PseudoOverlay::ShowScreenshotNotification(bool succeeded) {
    screenshotNotificationSucceeded_.store(succeeded, std::memory_order_relaxed);
    screenshotNotifyUntil_.store(GetTickCount64() + 2000ULL);
    PostRefresh();
}

void PseudoOverlay::BeginScreenshotCapture() {
    screenshotInProgress_.store(true, std::memory_order_release);
    if (hOv_)
        ShowWindow(hOv_, SW_HIDE);
    if (hWarn_)
        ShowWindow(hWarn_, SW_HIDE);
    LogDebug("[PseudoOverlay] Overlay hidden for screenshot capture");
}

void PseudoOverlay::EndScreenshotCapture() {
    screenshotInProgress_.store(false, std::memory_order_release);
    PostRefresh();
    LogDebug("[PseudoOverlay] Screenshot capture ended, overlay restore requested");
}

void PseudoOverlay::ShowRecordingFinalizingNotification() {
    recordingNotification_.store(ce::pseudo_overlay::RecordingNotificationKind::Finalizing,
                                 std::memory_order_relaxed);
    recordingNotifyUntil_.store(GetTickCount64() + 60000ULL);
    PostRefresh();
}

bool PseudoOverlay::EnsureOverlayWindows() {
    if (hOv_ && hWarn_) {
        return true;
    }

    if (!hInstance_) {
        LogError("[PseudoOverlay] Missing HINSTANCE for overlay window creation");
        return false;
    }

    if (!hOv_) {
        hOv_ = CreateWindowExA(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                               kIndicatorClass, "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, hInstance_, 0);
        if (!hOv_) {
            LogError("[PseudoOverlay] Failed to create indicator overlay window");
            return false;
        }
    }

    if (!hWarn_) {
        hWarn_ =
            CreateWindowExA(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                            kWarningClass, "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, hInstance_, 0);
        if (!hWarn_) {
            LogError("[PseudoOverlay] Failed to create warning overlay window");
            DestroyWindow(hOv_);
            hOv_ = NULL;
            return false;
        }
    }

    EnsureDwmApi();
    if (pseudo_overlay_g_DwmSetWindowAttribute) {
        BOOL peekExclude = TRUE;
        pseudo_overlay_g_DwmSetWindowAttribute(hOv_, DWMWA_EXCLUDED_FROM_PEEK, &peekExclude, sizeof(peekExclude));
        pseudo_overlay_g_DwmSetWindowAttribute(hWarn_, DWMWA_EXCLUDED_FROM_PEEK, &peekExclude, sizeof(peekExclude));
    }

    // Never leak status/degraded indicator overlays into captured video or screenshots.
    constexpr DWORD kWdaExcludeFromCapture = 0x00000011;
    if (!SetWindowDisplayAffinity(hOv_, kWdaExcludeFromCapture) ||
        !SetWindowDisplayAffinity(hWarn_, kWdaExcludeFromCapture)) {
        // WDA_EXCLUDEFROMCAPTURE requires Windows 10 2004+; on older or
        // modified systems the call fails and the indicator can appear in
        // recordings. Say so once instead of silently.
        LogWarn("[PseudoOverlay] WDA_EXCLUDEFROMCAPTURE failed (error=%lu); status overlays may appear in captures",
                GetLastError());
    }

    return true;
}

void PseudoOverlay::DestroyOverlayWindows() {
    if (hWarn_) {
        DestroyWindow(hWarn_);
        hWarn_ = NULL;
    }
    if (hOv_) {
        DestroyWindow(hOv_);
        hOv_ = NULL;
    }
}
