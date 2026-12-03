#pragma once

#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common/config/config.h"
#include "common/capture/capture_policy/constants.h"
#include "common/overlay/pseudo_overlay_focus_grace.h"
#include "common/overlay/pseudo_overlay_visibility.h"
#include "common/overlay/recording_indicator_policy.h"
#include "common/ipc/shared_defs.h"

class PseudoOverlay {
public:
    PseudoOverlay();
    ~PseudoOverlay();

    bool Init(HINSTANCE hInstance);

    void Shutdown();

    void UpdateConfig(const PseudoOverlayConfig& cfg,
                      const std::vector<PseudoOverlayApplicationConfig>& profiles = {});

    void SetRecordingStartIntent(RecordingStartIntent intent);

    void RequestRefresh();

    void TriggerRecordingHealthWarning(uint32_t warningKind, uint32_t sustainFpsX100 = 0);

    void ShowScreenshotNotification(bool succeeded);

    void ShowRecordingFinalizingNotification();

    void BeginScreenshotCapture();
    void EndScreenshotCapture();

    bool IsInitialized() const {
        return initialized_.load(std::memory_order_acquire);
    }

#ifdef CE_UNIT_TESTS
    bool WaitForUiIdleForTesting(DWORD timeoutMs = 2000);
    ce::recording_indicator::State GetRecordingIndicatorStateForTesting() const {
        return publishedRecordingIndicatorState_.load(std::memory_order_acquire);
    }
    void ForceStatusDarkForCaptureForTesting(bool dark) {
        forcedStatusDarkForCapture_.store(dark, std::memory_order_release);
    }
    void ForceRecordingActiveForTesting(int active) {
        forcedRecordingActiveOverride_.store(active, std::memory_order_release);
    }
#endif

private:
    struct AnchorInfo {
        RECT monitorRect = {0, 0, 0, 0};
        HWND window = NULL;
        HMONITOR monitor = NULL;
        UINT dpi = 96;
        bool fullscreenLike = false;
    };

    struct OvState {
        int x = -1, y = -1, s = -1;
        bool vis = false;
        bool ghost = false;
    };

    void RefreshActiveProfileConfig();
    bool IsForegroundTarget();
    uint32_t GetForegroundTargetPid();

    bool EnsureSharedMemoryMapping();
    bool IsInjectOverlayActive();
    bool IsInjectOverlayPending();
    bool EnsureOverlayWindows();
    void DestroyOverlayWindows();
    AnchorInfo ResolveAnchorInfo();
    void UpdateScaleForDpi(UINT dpi);
    void OnTimerTick();
    void UpdateOverlay();
    void ThreadMain();
    bool InitializeOnUiThread();
    void ShutdownOnUiThread();
    void ApplyPendingConfig();
    void ApplyEffectiveConfig(const PseudoOverlayConfig& cfg, const std::string& profileSection);
    bool RefreshRecordingState();
    void PostRefresh();
    void StatusSyncWatcherMain();
    bool StartStatusSyncWatcher();
    void StopStatusSyncWatcher();
    void HandleStatusSyncOnUiThread();
    void UpdateForegroundGraceState(bool currentHadTarget, uint32_t currentPid);
    ce::pseudo_overlay::FocusGraceDecision EvaluateForegroundGrace(bool currentHadTarget, uint32_t currentPid,
                                                                   ULONGLONG now);

    void InitGDI();
    void CleanupGDI();

    std::atomic<bool> initialized_{false};
    HINSTANCE hInstance_ = NULL;
    PseudoOverlayConfig config_;
    std::mutex pendingConfigMutex_;
    PseudoOverlayConfig pendingConfig_;
    std::vector<PseudoOverlayApplicationConfig> pendingProfileConfigs_;
    std::atomic<uint64_t> pendingConfigGeneration_{0};
    uint64_t appliedConfigGeneration_ = 0;
    PseudoOverlayConfig baseConfig_;
    std::vector<PseudoOverlayApplicationConfig> profileConfigs_;
    std::string activeProfileSection_;
    std::string pinnedProfileSection_;
    std::string foregroundProcessName_;
    std::string foregroundProcessPath_;
    uint32_t foregroundPid_ = 0;
    std::string sourceProcessName_;
    std::string sourceProcessPath_;
    uint32_t sourceProfilePid_ = 0;
    bool foregroundIsTarget_ = false;
    std::thread uiThread_;
    std::atomic<DWORD> uiThreadId_{0};
    HANDLE uiReadyEvent_ = NULL;
    std::atomic<bool> uiInitSucceeded_{false};
    std::thread statusSyncThread_;
    HANDLE statusSyncEvent_ = NULL;
    HANDLE statusDarkAckEvent_ = NULL;
    HANDLE statusSyncStopEvent_ = NULL;
    float scale_ = 1.0f;

    int S(int v) const;

    std::atomic<RecordingStartIntent> requestedStartIntent_{RecordingStartIntent::Idle};
    std::atomic<bool> isRecording_{false};
    ce::recording_indicator::State recordingIndicatorState_ = ce::recording_indicator::State::Idle;
    std::atomic<ce::recording_indicator::State> publishedRecordingIndicatorState_{
        ce::recording_indicator::State::Idle};
    std::atomic<ULONGLONG> overloadWarnUntil_{0};
    std::atomic<uint32_t> overloadWarnSustainFpsX100_{0};
    std::atomic<uint32_t> overloadWarnKind_{ce::capture_policy::kOverlayWarningNone};
    std::atomic<ULONGLONG> screenshotNotifyUntil_{0};
    std::atomic<bool> screenshotNotificationSucceeded_{true};
    std::atomic<bool> screenshotInProgress_{false};
    std::atomic<ULONGLONG> recordingNotifyUntil_{0};
    std::atomic<ce::pseudo_overlay::RecordingNotificationKind> recordingNotification_{
        ce::pseudo_overlay::RecordingNotificationKind::None};
    bool statusDarkForCapture_ = false;
#ifdef CE_UNIT_TESTS
    std::atomic<bool> forcedStatusDarkForCapture_{false};
    std::atomic<int> forcedRecordingActiveOverride_{-1};
#endif
    bool warnActive_ = false;
    bool warnVisible_ = false;
    ULONGLONG warnCycleStart_ = 0;

    ULONGLONG lastTimerTickMs_ = 0;

    ULONGLONG lastForegroundAcquireTick_ = 0;
    uint32_t lastForegroundAcquirePid_ = 0;
    bool hadForegroundTarget_ = false;
    ce::recording_indicator::State prevRecordingIndicatorState_ = ce::recording_indicator::State::Idle;
    bool prevGraceActive_ = false;
    bool foregroundGraceEverStarted_ = false;

    OvState lastOv_;
    COLORREF lastCol_ = 0;
    bool lastWarnVis_ = false;
    std::string lastWarnMsg_;

    HWND hOv_ = NULL;
    HWND hWarn_ = NULL;

    HDC hdcWarn_ = NULL;
    HBITMAP bmWarn_ = NULL;
    HBITMAP oldBmWarn_ = NULL;
    HFONT fontWarn_ = NULL;
    SIZE sizeWarn_ = {0, 0};
    UINT currentDpi_ = 96;
    UINT_PTR timerHandle_ = 0;
    uint32_t mappedInjectPid_ = 0;
    uint32_t lastEncoderOverloadFlags_ = 0;
    uint32_t lastCaptureHealthFlags_ = 0;
    bool lastOverlaySuppressed_ = false;
    bool lastFullscreenSuppressed_ = false;
    HWND stickyAnchorWindow_ = NULL;
    HMONITOR stickyAnchorMonitor_ = NULL;

    static constexpr UINT_PTR kTimerId = 1001;
    static constexpr UINT kTimerInterval = 500;
    static constexpr ULONGLONG kPumpStallWarnMs = 1500;

    static constexpr const char* kIndicatorClass = "CE_PseudoOv";
    static constexpr const char* kWarningClass = "CE_PseudoWarn";
    static constexpr UINT kMsgRefresh = WM_APP + 0x41;
    static constexpr UINT kMsgShutdown = WM_APP + 0x42;
    static constexpr UINT kMsgTestBarrier = WM_APP + 0x43;
    static constexpr UINT kMsgStatusSync = WM_APP + 0x44;

    static LRESULT CALLBACK IndicatorWndProc(HWND h, UINT m, WPARAM w, LPARAM l);
    static LRESULT CALLBACK WarningWndProc(HWND h, UINT m, WPARAM w, LPARAM l);
    static VOID CALLBACK TimerProc(HWND hwnd, UINT msg, UINT_PTR timerId, DWORD time);

    static PseudoOverlay* instance_;

    HANDLE hDiscoveryMap_ = NULL;
    HANDLE hSharedMemMap_ = NULL;
    struct DiscoveryInfo* pDiscovery_ = nullptr;
    struct SharedMemoryLayout* pSharedMem_ = nullptr;
};
