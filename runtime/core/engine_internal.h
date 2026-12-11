#pragma once

#include "runtime/core/helper_health.h"
#include "runtime/core/recording_owner.h"
#include "runtime/core/runtime_internal.h"
#include "runtime/desktop/global_hotkeys.h"
#include "runtime/inject/inject_control.h"
#include "runtime/platform/main_vulkan_residency.h"
#include "runtime/platform/setup_actions.h"
#include "common/platform/window_heartbeat.h"

#include <array>
#include <atomic>
#include <deque>
#include <map>
#include <optional>
#include <thread>

namespace ce::engine {

class ChildrenInjectLink final : public ce::runtime::InjectLink {
public:
    explicit ChildrenInjectLink(ce::runtime::HostChildren& children) : children_(children) {}
    bool Present() const override { return children_.Present(ce::runtime::HostChild::Inject); }
    bool Ready() const override { return children_.Ready(ce::runtime::HostChild::Inject); }
    ce::ipc::InjectControlChannel Channel() const override { return children_.InjectChannel(); }
    bool Send(ProcessCommand command, ProcessResponse& response, uint32_t timeoutMs) override {
        return children_.Send(ce::runtime::HostChild::Inject, command, nullptr, &response, timeoutMs);
    }

private:
    ce::runtime::HostChildren& children_;
};

class DesktopScreenshotOverlay final : public ce::runtime::ScreenshotOverlay {
public:
    explicit DesktopScreenshotOverlay(DesktopPresence& desktop) : desktop_(desktop) {}
    void BeginCapture() override { desktop_.BeginCapture(); }
    void EndCapture(bool saved) override { desktop_.EndCapture(saved); }

private:
    DesktopPresence& desktop_;
};

class Engine final : private RecordingObserver {
public:
    Engine(RuntimeParts& parts, EngineShared& shared);
    ~Engine() override;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    void Run();

    static void PumpDuringWait();
    static bool AcceptingWork();

private:
    void OnStartIntent(RecordingStartIntent intent) override;
    void OnRequestedChanged(bool requested) override;
    void OnFinalizing() override;
    void OnFailed(bool integrity) override;

    bool Startup();
    void ApplySettings(const AppConfig& previous, int32_t source);
    ce_status_t CommitSettings(const Command& command, std::string& message, std::optional<AppConfig>& replaced);
    void Shutdown();
    void SetRuntimeState(int32_t state, const char* message = nullptr);
    void FailPendingCommands(ce_status_t status, const char* message);

    void Loop();
    uint32_t PumpThreadMessages(bool deferHotkeys);
    void RunHotkey(HotkeyAction action);
    void ExecutePendingCommands();
    ce_status_t Execute(const Command& command, std::string& message, ce::runtime::ScreenshotOutcome* shot,
                        std::optional<AppConfig>& replaced);
    ce_status_t RunRecordingCommand(const Command& command, std::string& message);
    void ServiceOnce(int64_t& healthUs, int64_t& configUs);
    void ExpireStalledRecordingStart();
    void StartSetup(PendingCommand& pending);
    void PublishSensorSettings();
    void CollectSetup();
    void ShutdownSetup();
    void FinishSetup(unsigned long win32Result);
    void PublishRecordingState();
    void PublishStatus();
    void PublishReadiness();
    void SyncGameModeTarget(bool persistAutoPick, std::optional<AppConfig>& replaced);
    void EnsureMediaReadinessEvents();
    void ResetMediaReadinessEvents();
    void CloseMediaReadinessEvents();
    uint32_t HelpersReady() const;
    bool ReserveFinalization(uint64_t recordingRequest);
    void ReportFinalizations();
    uint32_t ReportHelpers();
    void ReportHelperLost(ce::runtime::HostChild child);
    void PublishHelper(ce::runtime::HostChild child, int32_t state);
    bool ShutdownRequested() const;
    void StartRecovery(const char* reason);
    void CollectRecovery();
    void StopRecovery();

    RuntimeParts& parts_;
    EngineShared& shared_;
    const RuntimeOptions options_;
    Clock clock_;
    DWORD threadId_ = 0;
    bool comInitialized_ = false;
    bool stopping_ = false;

    std::unique_ptr<ce::runtime::HostChildren> children_;
    std::unique_ptr<RecordingOwner> recording_;
    std::unique_ptr<ChildrenInjectLink> injectLink_;
    std::unique_ptr<ce::runtime::InjectControl> inject_;
    std::unique_ptr<GlobalHotkeys> hotkeys_;
    std::unique_ptr<DesktopPresence> desktop_;
    std::unique_ptr<DesktopScreenshotOverlay> screenshotOverlay_;
    std::unique_ptr<ce::runtime::Screenshotter> screenshotter_;
    std::unique_ptr<ce::runtime::TargetLauncher> launcher_;
    std::unique_ptr<VulkanLayerResidency> residency_;
    std::unique_ptr<ce::window_heartbeat::Service> heartbeat_;
    int64_t vulkanRegUs_ = 0;

    std::vector<HotkeyAction> deferredHotkeys_;
    uint64_t settingsRevision_ = 0;

    int32_t publishedRecordingState_ = CE_RECORDING_IDLE;
    int32_t publishedRecordingMode_ = 0;
    int32_t activeRecordingMode_ = CE_MODE_VIDEO;
    uint64_t publishedRecordingId_ = 0;
    uint32_t pendingFailure_ = 0;

    HANDLE mediaReadyEvent_ = nullptr;
    HANDLE mediaErrorEvent_ = nullptr;
    bool mediaStartupFailed_ = false;
    bool standbyMediaObservedReady_ = false;
    uint32_t standbyMediaRespawnFailures_ = 0;
    uint64_t nextStandbyMediaRespawnMs_ = 0;

    uint32_t selectedTargetPid_ = 0;
    std::string selectedTargetExe_;
    // True after an explicit picker selection; the foreground-follow logic
    // must not override the user's choice while that process stays alive.
    bool explicitTargetSelection_ = false;
    uint32_t lastPublishedCaptureMode_ = UINT32_MAX;
    uint32_t lastPublishedTargetPid_ = 0;
    std::string lastPublishedTargetExe_;
    uint64_t lastTargetScanMs_ = 0;

    std::map<uint64_t, EventQueue::Reservation> finalizationSlots_;
    std::deque<ce::runtime::FinalizedMedia> finalizations_;
    bool finalizationHeld_ = false;
    std::array<HelperHealth, 4> helperHealth_{};

    struct SetupPending {
        uint64_t request = 0;
        EventQueue::Reservation completion;
    };
    std::unique_ptr<ce::runtime::SetupActions> setupActions_;
    std::optional<SetupPending> setupPending_;

    struct RecoveryRun {
        std::thread worker;
        std::atomic<bool> done{false};
        volatile long cancel = 0;
        std::vector<RecoveredRecordingInfo> results;
        bool rerun = false;
    };
    RecoveryRun recovery_;
};

}
