#include "runtime/core/engine_internal.h"

#include "common/ipc/av_sync_latency_channel.h"
#include "common/logging/logging.h"
#include "runtime/core/block_timer.h"
#include "runtime/core/service_policy.h"

namespace ce::engine {
namespace {
constexpr UINT kHookHotkeyMessage = WM_APP + 2;

double UsToMs(int64_t us) {
    return static_cast<double>(us) / 1000.0;
}
}

bool Engine::Startup() {
    using ce::runtime::HostChild;
    const int64_t engineStartUs = clock_.nowUs();
    const AppConfig& config = parts_.settings->Current();
    LogInfo("[Controller] Completing deferred startup...");
    LogInfo("[Controller] Spawning child processes...");

    const int64_t injectStartUs = clock_.nowUs();
    const bool injectReady = children_->Ensure(HostChild::Inject);
    const int64_t injectUs = clock_.nowUs() - injectStartUs;
    if (!injectReady) {
        LogError("[Controller] Failed to spawn inject process");
        SetRuntimeState(CE_RUNTIME_FAILED, "inject helper failed to start");
        return false;
    }

    int64_t mediaUs = 0;
    EnsureMediaReadinessEvents();
    ResetMediaReadinessEvents();
    if (options_.startMediaWithRuntime) {
        recording_->PrepareDiagnosticIdentity();
        nextStandbyMediaRespawnMs_ = clock_.nowMs() + 2000;
        const int64_t mediaStartUs = clock_.nowUs();
        const bool mediaReady = children_->Ensure(HostChild::Media);
        mediaUs = clock_.nowUs() - mediaStartUs;
        if (!mediaReady) {
            LogWarn("[Controller] Media helper did not connect during startup; recording readiness degraded");
            mediaStartupFailed_ = true;
        }
    } else {
        LogInfo("[Controller] Deferring media process startup until recording begins");
    }

    const int64_t auxStartUs = clock_.nowUs();
    if (ShouldStartLoggerProcess(config) && !children_->Ensure(HostChild::Logger)) {
        LogError("[Controller] Failed to spawn logger process");
        ReportHelperLost(HostChild::Logger);
    }
    if (ShouldStartSensorProcess(config, false) && !children_->Ensure(HostChild::Sensors)) {
        LogError("[Controller] Failed to spawn sensor process");
        ReportHelperLost(HostChild::Sensors);
    }
    const int64_t auxUs = clock_.nowUs() - auxStartUs;
    PumpThreadMessages(true);

    LogInfo("[Controller] Waiting for child processes to connect...");
    const int64_t connectStartUs = clock_.nowUs();
    int64_t connectUs = 0;
    if (children_->Present(HostChild::Inject) && !children_->Ready(HostChild::Inject)) {
        LogError("[Controller] Failed to connect to inject helper process");
        SetRuntimeState(CE_RUNTIME_FAILED, "inject helper did not connect");
        return false;
    }
    if (children_->Present(HostChild::Media) && !children_->Ready(HostChild::Media)) {
        LogWarn("[Controller] Media helper did not remain connected during startup; readiness will report error");
        mediaStartupFailed_ = true;
    }
    connectUs = clock_.nowUs() - connectStartUs;
    LogInfo("[Controller] All child processes connected");
    PumpThreadMessages(true);

    int64_t hotkeyUs = 0;
    if (hotkeys_) {
        LogInfo("[Controller] Registering hotkeys...");
        const int64_t hotkeyStartUs = clock_.nowUs();
        hotkeys_->Start(config, {threadId_, kHookHotkeyMessage});
        if (shared_.hotkeyCaptureSuspended.load(std::memory_order_acquire))
            hotkeys_->SetCaptureSuspended(true, config);
        hotkeyUs = clock_.nowUs() - hotkeyStartUs;
    }
    if (desktop_)
        desktop_->Apply(config, "startup");
    PumpThreadMessages(true);

    LogInfo("[Controller] Ready. Press hotkey to start recording.");
    const int64_t originUs = options_.clientStartUs ? options_.clientStartUs : engineStartUs;
    LogInfo(
        "[StartupPerf] Controller startup: VulkanRegistration=%.3f ms, SpawnInject=%.3f ms, "
        "SpawnMedia=%.3f ms, SpawnAux=%.3f ms, IPCConnect=%.3f ms, TrayCreate=%.3f ms, "
        "RegisterHotkeys=%.3f ms, TotalToReady=%.3f ms",
        UsToMs(vulkanRegUs_), UsToMs(injectUs), UsToMs(mediaUs), UsToMs(auxUs), UsToMs(connectUs),
        UsToMs(options_.clientUiUs), UsToMs(hotkeyUs), UsToMs(clock_.nowUs() - originUs));
    PublishRecordingState();
    PublishStatus();
    {
        std::optional<AppConfig> ignoredReplaced;
        SyncGameModeTarget(false, ignoredReplaced);
    }
    PublishReadiness();
    SetRuntimeState(CE_RUNTIME_READY);
    StartRecovery("startup");
    return true;
}

void Engine::ApplySettings(const AppConfig& previous, int32_t source) {
    const AppConfig& current = parts_.settings->Current();
    PublishSensorSettings();
    LogInfo("[Controller] Applying published configuration to frontend/services");
    Log_SetLevel(current.logLevel);
    if (heartbeat_)
        heartbeat_->UpdateProfiles(current.applicationProfiles);
    if (hotkeys_)
        hotkeys_->Apply(previous, current);
    {
        BlockTimer block("config-reload service sync");
        children_->ReconfigureServices({ShouldStartLoggerProcess(current),
                                        ShouldStartSensorProcess(current, recording_->Snapshot().requested),
                                        !HardwareSensorServiceConfigEquals(previous, current)});
        children_->SendToAll(ProcessCommand::ReloadConfig);
    }
    if (desktop_)
        desktop_->Apply(current, "config reload");
    mediaStartupFailed_ = false;
    standbyMediaRespawnFailures_ = 0;
    nextStandbyMediaRespawnMs_ = 0;
    settingsRevision_ = parts_.settings->Revision();
    PublishStatus();
    {
        std::optional<AppConfig> ignoredReplaced;
        SyncGameModeTarget(false, ignoredReplaced);
    }
    PublishReadiness();
    shared_.events->PushState(SettingsChangedEvent(settingsRevision_, source));
}

namespace {
std::string FirstErrorText(const ConfigDiagnostics& diagnostics, const char* fallback) {
    for (const ConfigDiagnostic& entry : diagnostics.entries) {
        if (entry.severity != ConfigDiagnosticSeverity::kError)
            continue;
        std::string text = entry.section.empty() ? std::string() : "[" + entry.section + "] ";
        if (!entry.key.empty())
            text += entry.key + ": ";
        return text + entry.message;
    }
    return fallback;
}
}

ce_status_t Engine::CommitSettings(const Command& command, std::string& message, std::optional<AppConfig>& replaced) {
    const ce::runtime::CommitResult result = parts_.settings->Commit(command.edits, command.baseRevision, replaced);
    switch (result.status) {
        case ce::runtime::CommitStatus::Committed:
            return CE_OK;
        case ce::runtime::CommitStatus::Invalid:
            message = FirstErrorText(result.diagnostics, "the settings are invalid");
            return CE_E_SETTINGS;
        case ce::runtime::CommitStatus::Conflict:
            message = FirstErrorText(result.diagnostics, "the settings changed since the edit began");
            return CE_E_CONFLICT;
        case ce::runtime::CommitStatus::IoError:
            message = FirstErrorText(result.diagnostics, "config.ini could not be read or written");
            return CE_E_IO;
    }
    return CE_E_INTERNAL;
}

void Engine::Shutdown() {
    stopping_ = true;
    StopRecovery();
    const bool failed = [&] {
        std::lock_guard<std::mutex> lock(shared_.mutex);
        return shared_.status.runtimeState == CE_RUNTIME_FAILED;
    }();
    if (!failed)
        SetRuntimeState(CE_RUNTIME_STOPPING);
    FailPendingCommands(CE_E_INVALID_STATE, "the runtime is shutting down");
    ShutdownSetup();
    if (heartbeat_)
        heartbeat_->Stop();
    if (hotkeys_)
        hotkeys_->Stop();
    if (desktop_)
        desktop_->Stop();
    if (children_) {
        LogInfo("[Controller] Shutting down child processes...");
        recording_->Shutdown("controller shutdown");
        if (children_->Shutdown()) {
            ce::av_sync::ReleaseSessionLatencyChannel();
        } else {
            LogError("[Controller] Child shutdown incomplete; retaining session latency ownership");
        }
        ReportFinalizations();
        if (!finalizations_.empty())
            LogWarn("[Runtime] %zu finalization(s) not reported at shutdown", finalizations_.size());
        finalizations_.clear();
        finalizationSlots_.clear();
    }
    PublishRecordingState();
    CloseMediaReadinessEvents();
    launcher_.reset();
    LogInfo("[Controller] Engine stopped");
}

void Engine::SetRuntimeState(int32_t state, const char* message) {
    {
        std::lock_guard<std::mutex> lock(shared_.mutex);
        if (shared_.status.runtimeState == state)
            return;
        shared_.status.runtimeState = state;
        ++shared_.status.publication;
    }
    shared_.events->PushState(RuntimeStateEvent(state, message ? std::string_view(message) : std::string_view()));
}

void Engine::FailPendingCommands(ce_status_t status, const char* message) {
    std::deque<PendingCommand> pending;
    {
        std::lock_guard<std::mutex> lock(shared_.mutex);
        pending.swap(shared_.commands);
    }
    for (PendingCommand& command : pending) {
        if (command.screenshot)
            shared_.events->PushReserved(std::move(command.screenshot),
                                         ScreenshotEvent(command.request, status, {}, message));
        shared_.events->PushReserved(std::move(command.completion),
                                     CommandCompletedEvent(command.request, status, message));
    }
}

}
