#pragma once

#include "common/platform/present_progress.h"
#include "runtime/children/host_children.h"
#include "runtime/children/process_residue.h"
#include "runtime/core/clock.h"
#include "runtime/core/core.h"
#include "runtime/core/event_queue.h"
#include "runtime/core/settings_source.h"
#include "runtime/inject/target_launcher.h"
#include "runtime/platform/diagnostics_session.h"
#include "runtime/platform/session_claim.h"
#include "runtime/platform/setup_actions.h"
#include "runtime/screenshot/screenshotter.h"

#include <windows.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

class HotkeySystem;

namespace ce::engine {

class DesktopPresence {
public:
    virtual ~DesktopPresence() = default;
    virtual bool Apply(const AppConfig& config, const char* reason) = 0;
    virtual void OnStartIntent(RecordingStartIntent intent) = 0;
    virtual void OnFinalizing() = 0;
    virtual void BeginCapture() = 0;
    virtual void EndCapture(bool saved) = 0;
    virtual void Stop() = 0;
};

struct ProcessSession {
    std::optional<ce::runtime::SessionClaim> claim;
    std::unique_ptr<ce::runtime::DiagnosticsSession> diagnostics;
    std::optional<ce::runtime::ProcessResidueSample> residueBaseline;
};

struct RecoveredRecordingInfo {
    std::string outputUtf8;
    int64_t endUs = 0;
};

struct RuntimeParts {
    RuntimeOptions options;
    std::function<std::unique_ptr<ce::runtime::HostChildren>(void (*pump)(), bool (*accepting)())> makeChildren;
    std::shared_ptr<ce::runtime::SettingsStore> store;
    std::unique_ptr<SettingsSource> settings;
    std::function<std::unique_ptr<DesktopPresence>()> makeDesktop;
    HotkeySystem* hotkeys = nullptr;
    ce::runtime::SetupBackend* setup = nullptr;
    std::function<ce::runtime::ScreenshotCapture(const std::string&, const std::string&)> capture;
    std::function<ce::runtime::ScreenshotCapture(const std::string&, const std::string&, int32_t, int32_t, int32_t, int32_t)> captureRegion;
    std::function<std::unique_ptr<ce::runtime::TargetLauncher>(const AppConfig&)> makeLauncher;
    Clock clock;
    bool vulkanResidency = false;
    bool heartbeat = false;
    std::function<std::unique_ptr<ce::present_progress::Feed>()> makePresentFeed;
    std::function<std::vector<RecoveredRecordingInfo>(const volatile long* cancel)> recoverRecordings;
    std::unique_ptr<ProcessSession> session;
};

struct PendingCommand {
    uint64_t request = 0;
    Command command;
    EventQueue::Reservation completion;
    EventQueue::Reservation screenshot;
};

struct EngineShared {
    std::unique_ptr<EventQueue> events;
    mutable std::mutex mutex;
    std::deque<PendingCommand> commands;
    StatusSnapshot status;
    ReadinessSnapshot readiness;
    uint64_t nextRequest = 0;
    bool shutdownRequested = false;
    std::atomic<bool> hotkeyCaptureSuspended{false};
    HardwareSensorsConfig hardwareSensors;
    HANDLE wake = nullptr;
    HANDLE stopped = nullptr;
};

class Runtime::Impl {
public:
    Impl(RuntimeParts parts, std::unique_ptr<EventQueue> events, ce_status_t* status);
    ~Impl();
    Admission Submit(Command command);
    StatusSnapshot Status() const;
    ReadinessSnapshot Readiness() const;
    ce_status_t SetHotkeyCaptureActive(bool active);
    void RequestShutdown();
    bool WaitStopped(uint32_t timeoutMs);
    bool Started() const { return thread_ != nullptr; }

    EngineShared shared;
    SettingsReader settings;
    ce::runtime::SetupBackend* setup = nullptr;

private:
    std::unique_ptr<ProcessSession> session_;
    HANDLE thread_ = nullptr;
};

class RuntimeFactory {
public:
    static std::unique_ptr<Runtime> Assemble(RuntimeParts parts, ce_status_t* status = nullptr);
};

void RunEngine(RuntimeParts parts, EngineShared& shared);

}
