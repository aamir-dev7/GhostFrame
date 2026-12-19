#include "runtime/core/engine_internal.h"

#include "common/ipc/media_finalization.h"
#include "common/ipc/shared_defs.h"
#include "common/logging/logging.h"
#include "common/platform/process_identity.h"
#include "runtime/core/service_policy.h"
#include "runtime/inject/game_detection.h"

#include <objbase.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace ce::engine {
namespace {
thread_local Engine* t_engine = nullptr;

std::string LowerAsciiCopy(std::string value) {
    for (char& ch : value)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return value;
}

std::string ExeLeafLower(std::string_view path) {
    const size_t slash = path.find_last_of("\\/");
    return LowerAsciiCopy(std::string(slash == std::string_view::npos ? path : path.substr(slash + 1)));
}

constexpr int64_t kLoopSummaryWindowUs = 60'000'000;
constexpr int64_t kSlowIterationUs = 100'000;

int32_t ModeOf(RecordingStartIntent intent) {
    return intent == RecordingStartIntent::AudioOnly ? CE_MODE_AUDIO_ONLY : CE_MODE_VIDEO;
}

RecordingStartIntent IntentOf(int32_t mode) {
    return mode == CE_MODE_AUDIO_ONLY ? RecordingStartIntent::AudioOnly : RecordingStartIntent::Video;
}

int32_t HotkeyEventAction(HotkeyAction action) {
    switch (action) {
        case HotkeyAction::Record:
            return CE_HOTKEY_RECORD;
        case HotkeyAction::AudioOnly:
            return CE_HOTKEY_AUDIO_ONLY;
        case HotkeyAction::Screenshot:
            return CE_HOTKEY_SCREENSHOT;
        case HotkeyAction::Overlay:
            return CE_HOTKEY_OVERLAY;
        case HotkeyAction::SideOverlay:
            return CE_HOTKEY_SIDE_OVERLAY;
        case HotkeyAction::SaveReplay:
            return CE_HOTKEY_SAVE_REPLAY;
        case HotkeyAction::PauseResume:
            return CE_HOTKEY_PAUSE_RESUME;
        case HotkeyAction::RegionScreenshot:
            return CE_HOTKEY_REGION_SHOT;
    }
    return 0;
}

const char* ReasonOr(const std::string& text, const char* fallback) {
    return text.empty() ? fallback : text.c_str();
}

// Event text room for one RECORDING_FINALIZED: the output path (eight MAX_PATH names, UTF-8) plus the message.
constexpr size_t kFinalizedTextBytes = 512 + 8 * MAX_PATH * 3;

// What one finalization says in its event. The path view points into the finalization, which outlives the push;
// the message is owned here because a degraded save composes its text.
struct FinalizationText {
    ce_status_t status = CE_OK;
    std::string_view path;
    std::string message;
};

FinalizationText FinalizationOutcome(const ce::media_result::Resolution& resolution) {
    using ce::media_result::Status;
    const ce::media_result::Result& result = resolution.result;
    switch (result.status) {
        case Status::kSaved: {
            if (result.flags & ce::media_result::kFlagLiveStream)
                return {CE_OK, {}, "live stream: no file"};
            if (result.paths.empty())
                return {CE_OK, {}, "output path not reported"};
            // A degraded save still produced a file, but silently dropping the
            // loss flags made it look clean. Say what was lost; keep CE_OK so a
            // usable recording does not trigger helper recovery.
            std::string message;
            if (result.flags & ce::media_result::kFlagVideoDegraded)
                message += "some video frames were dropped";
            if (result.flags & ce::media_result::kFlagAudioDegraded) {
                if (!message.empty())
                    message += "; ";
                message += "some audio was dropped";
            }
            return {CE_OK, result.paths.front(), std::move(message)};
        }
        case Status::kCanceled:
            return {CE_OK, {}, "canceled"};
        case Status::kFailed:
            return {CE_E_IO, {}, "finalization failed"};
        case Status::kLost:
            return {CE_E_PROCESS, {}, "media helper ended without a result"};
        case Status::kNone:
            return {CE_OK, {}, "nothing recorded"};
    }
    return {CE_E_INTERNAL, {}, "unknown finalization result"};
}

// The four helpers in CE_HELPER_* bit order; the index is ce::runtime::HostChild.
uint32_t HelperBit(ce::runtime::HostChild child) {
    switch (child) {
        case ce::runtime::HostChild::Inject:
            return CE_HELPER_INJECT;
        case ce::runtime::HostChild::Media:
            return CE_HELPER_MEDIA;
        case ce::runtime::HostChild::Logger:
            return CE_HELPER_LOGGER;
        case ce::runtime::HostChild::Sensors:
            return CE_HELPER_SENSORS;
    }
    return 0;
}

const char* HelperName(ce::runtime::HostChild child) {
    switch (child) {
        case ce::runtime::HostChild::Inject:
            return "inject";
        case ce::runtime::HostChild::Media:
            return "media";
        case ce::runtime::HostChild::Logger:
            return "logger";
        case ce::runtime::HostChild::Sensors:
            return "sensors";
    }
    return "unknown";
}

const char* HelperStateName(int32_t state) {
    switch (state) {
        case CE_HELPER_STATE_READY:
            return "ready";
        case CE_HELPER_STATE_LOST:
            return "lost";
        case CE_HELPER_STATE_RECOVERED:
            return "recovered";
        default:
            break;
    }
    return "unknown";
}
}  // namespace

Engine::Engine(RuntimeParts& parts, EngineShared& shared)
    : parts_(parts), shared_(shared), options_(parts.options), clock_(parts.clock) {
    if (parts_.setup)
        setupActions_ = std::make_unique<ce::runtime::SetupActions>(*parts_.setup);
}

Engine::~Engine() {
    StopRecovery();  // a startup that failed never reaches Shutdown; the worker must not outlive the engine
}

void Engine::PumpDuringWait() {
    if (t_engine)
        t_engine->PumpThreadMessages(true);
}

bool Engine::AcceptingWork() {
    return t_engine && !t_engine->stopping_ && !t_engine->ShutdownRequested();
}

bool Engine::ShutdownRequested() const {
    std::lock_guard<std::mutex> lock(shared_.mutex);
    return shared_.shutdownRequested;
}

void Engine::Run() {
    t_engine = this;
    threadId_ = GetCurrentThreadId();
    // Shell, UAC and tray-adjacent work expect a single-threaded apartment; every COM user on this thread
    // also scopes its own apartment and tolerates RPC_E_CHANGED_MODE (llm-wiki/library/08 Q2).
    comInitialized_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    MSG msg{};
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // the queue hotkeys and the hook post to

    const AppConfig& config = parts_.settings->Current();
    settingsRevision_ = parts_.settings->Revision();
    PublishSensorSettings();
    if (parts_.vulkanResidency) {
        // Resident registration: intentionally outlives this process so a Vulkan title started before
        // GhostFrame still carries the layer and can be injected late.
        const int64_t startUs = clock_.nowUs();
        residency_ = std::make_unique<VulkanLayerResidency>();
        vulkanRegUs_ = clock_.nowUs() - startUs;
        if (!residency_->IsActive()) {
            LogWarn("[Controller] Vulkan layer registration is inactive; Vulkan capture may be unavailable for this "
                    "session");
        }
    }
    if (parts_.heartbeat) {
        heartbeat_ = std::make_unique<ce::window_heartbeat::Service>(parts_.makePresentFeed ? parts_.makePresentFeed()
                                                                                            : nullptr);
        heartbeat_->UpdateProfiles(config.applicationProfiles);
    }
    children_ = parts_.makeChildren ? parts_.makeChildren(&Engine::PumpDuringWait, &Engine::AcceptingWork) : nullptr;
    if (children_) {
        RecordingObserver& observer = *this;  // private base: converted here, inside the class
        recording_ = std::make_unique<RecordingOwner>(*children_, observer, *parts_.settings, clock_);
        injectLink_ = std::make_unique<ChildrenInjectLink>(*children_);
        inject_ = std::make_unique<ce::runtime::InjectControl>(*injectLink_);
        if ((options_.features & CE_FEATURE_DESKTOP_OVERLAY) && parts_.makeDesktop)
            desktop_ = parts_.makeDesktop();
        if (desktop_)
            screenshotOverlay_ = std::make_unique<DesktopScreenshotOverlay>(*desktop_);
        ce::runtime::ScreenshotHooks hooks;
        hooks.capture = parts_.capture;
        hooks.captureRegion = parts_.captureRegion;
        hooks.overlay = screenshotOverlay_.get();
        hooks.notify = [this](OverlayNotificationType type, uint64_t expiry) { inject_->Notify(type, expiry); };
        hooks.nowMs = [this]() { return clock_.nowMs(); };
        screenshotter_ = std::make_unique<ce::runtime::Screenshotter>(std::move(hooks));
        if ((options_.features & CE_FEATURE_GLOBAL_HOTKEYS) && parts_.hotkeys)
            hotkeys_ = std::make_unique<GlobalHotkeys>(*parts_.hotkeys);
        if (Startup())
            Loop();
    } else {
        LogError("[Controller] Failed to acquire runtime child ownership");
        SetRuntimeState(CE_RUNTIME_FAILED, "helper ownership unavailable");
    }
    Shutdown();
    t_engine = nullptr;
    if (comInitialized_)
        CoUninitialize();
    // Destroy accepts a runtime whose state is STOPPED (or FAILED) and whose engine has finished, and a client may
    // destroy as soon as it sees either signal: ce_runtime_shutdown returning (the stopped handle) or the STOPPED
    // event. So both facts hold before either is announced: the status, then the handle, then the event. FAILED was
    // published before the shutdown.
    bool failed = false;
    {
        std::lock_guard<std::mutex> lock(shared_.mutex);
        failed = shared_.status.runtimeState == CE_RUNTIME_FAILED;
        if (!failed) {
            shared_.status.runtimeState = CE_RUNTIME_STOPPED;
            ++shared_.status.publication;
        }
    }
    SetEvent(shared_.stopped);
    if (!failed)
        shared_.events->PushState(RuntimeStateEvent(CE_RUNTIME_STOPPED, std::string_view()));
}

void Engine::Loop() {
    struct LoopWindow {
        int64_t startUs = 0;
        uint64_t iterations = 0;
        uint64_t messages = 0;
        uint64_t zeroWaits = 0;
        int64_t maxMsgUs = 0;
        int64_t maxHealthUs = 0;
        int64_t maxConfigUs = 0;
    } window{clock_.nowUs()};
    uint64_t iteration = 0;
    while (!ShutdownRequested()) {
        // Without CE_FEATURE_WATCH_SETTINGS the file is not polled, so its check schedule does not wake the loop.
        DWORD waitMs = (std::min)(2000u, (options_.features & CE_FEATURE_WATCH_SETTINGS) != 0
                                             ? parts_.settings->WaitMs()
                                             : 2000u);
        if (options_.startMediaWithRuntime && !mediaStartupFailed_ && children_->Present(ce::runtime::HostChild::Media)) {
            const bool readySignaled = mediaReadyEvent_ && WaitForSingleObject(mediaReadyEvent_, 0) == WAIT_OBJECT_0;
            const bool errorSignaled = mediaErrorEvent_ && WaitForSingleObject(mediaErrorEvent_, 0) == WAIT_OBJECT_0;
            if (!readySignaled && !errorSignaled)
                waitMs = (std::min<DWORD>)(waitMs, 150u);
        }
        if (waitMs > 0)
            MsgWaitForMultipleObjectsEx(1, &shared_.wake, waitMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (ShutdownRequested())
            break;
        ++iteration;
        const int64_t startUs = clock_.nowUs();
        const uint32_t messages = PumpThreadMessages(false);
        while (!deferredHotkeys_.empty()) {
            const HotkeyAction action = deferredHotkeys_.front();
            deferredHotkeys_.erase(deferredHotkeys_.begin());
            RunHotkey(action);
        }
        ExecutePendingCommands();
        const int64_t afterMsgUs = clock_.nowUs();
        int64_t healthUs = 0;
        int64_t configUs = 0;
        ServiceOnce(healthUs, configUs);
        PublishRecordingState();
        PublishStatus();
        PublishReadiness();

        const int64_t msgUs = afterMsgUs - startUs;
        if (msgUs + healthUs + configUs >= kSlowIterationUs) {
            LogDebug("[ControllerDiag] slow iteration %llu: msg=%lldus health=%lldus config=%lldus messages=%u",
                     static_cast<unsigned long long>(iteration), static_cast<long long>(msgUs),
                     static_cast<long long>(healthUs), static_cast<long long>(configUs), messages);
        }
        window.iterations++;
        window.messages += messages;
        window.zeroWaits += waitMs == 0 ? 1 : 0;
        window.maxMsgUs = (std::max)(window.maxMsgUs, msgUs);
        window.maxHealthUs = (std::max)(window.maxHealthUs, healthUs);
        window.maxConfigUs = (std::max)(window.maxConfigUs, configUs);
        const int64_t nowUs = clock_.nowUs();
        if (nowUs - window.startUs >= kLoopSummaryWindowUs) {
            LogDebug("[ControllerDiag] %llds: iterations=%llu messages=%llu zeroWaits=%llu "
                     "max(msg=%lldus health=%lldus config=%lldus) hotkeyHook=%d",
                     static_cast<long long>((nowUs - window.startUs) / 1000000),
                     static_cast<unsigned long long>(window.iterations),
                     static_cast<unsigned long long>(window.messages),
                     static_cast<unsigned long long>(window.zeroWaits), static_cast<long long>(window.maxMsgUs),
                     static_cast<long long>(window.maxHealthUs), static_cast<long long>(window.maxConfigUs),
                     hotkeys_ && hotkeys_->HookActive() ? 1 : 0);
            window = LoopWindow{nowUs};
        }
    }
}

// Drains this thread's queue. Hotkey presses that arrive while a spawn wait pumps (deferHotkeys) are only
uint32_t Engine::PumpThreadMessages(bool deferHotkeys) {
    uint32_t count = 0;
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        ++count;
        if (msg.hwnd == nullptr && hotkeys_) {
            if (const std::optional<HotkeyAction> action = hotkeys_->Dispatch(msg)) {
                if (shared_.hotkeyCaptureSuspended.load(std::memory_order_acquire))
                    continue;
                if (deferHotkeys)
                    deferredHotkeys_.push_back(*action);
                else
                    RunHotkey(*action);
                continue;
            }
        }
        if (msg.message == WM_QUIT)
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return count;
}

void Engine::RunHotkey(HotkeyAction action) {
    if (shared_.hotkeyCaptureSuspended.load(std::memory_order_acquire) ||
        (hotkeys_ && hotkeys_->CaptureSuspended())) {
        return;
    }
    shared_.events->PushState(HotkeyEvent(HotkeyEventAction(action)));
    std::string message;
    switch (action) {
        case HotkeyAction::Record:
        case HotkeyAction::AudioOnly: {
            Command command;
            command.kind = CommandKind::ToggleRecording;
            command.mode = action == HotkeyAction::AudioOnly ? CE_MODE_AUDIO_ONLY : CE_MODE_VIDEO;
            command.text = action == HotkeyAction::AudioOnly ? "audio-only hotkey" : "record hotkey";
            RunRecordingCommand(command, message);
            break;
        }
        case HotkeyAction::Overlay:
            inject_->ToggleOverlay();
            break;
        case HotkeyAction::SideOverlay:
        case HotkeyAction::SaveReplay:
        case HotkeyAction::PauseResume:
        case HotkeyAction::RegionScreenshot:
            break;
        case HotkeyAction::Screenshot: {
            const ce::runtime::ScreenshotOutcome shot = screenshotter_->Take(parts_.settings->Current());
            std::vector<std::string_view> paths(shot.paths.begin(), shot.paths.end());
            shared_.events->PushState(ScreenshotEvent(
                0, shot.status == ce::runtime::ScreenshotStatus::Saved ? CE_OK : CE_E_IO, paths));
            break;
        }
    }
    PublishRecordingState();
}

void Engine::ExecutePendingCommands() {
    for (;;) {
        PendingCommand pending;
        {
            std::lock_guard<std::mutex> lock(shared_.mutex);
            if (shared_.commands.empty() || shared_.shutdownRequested)
                return;
            pending = std::move(shared_.commands.front());
            shared_.commands.pop_front();
        }
        if (pending.command.kind == CommandKind::Setup) {
            StartSetup(pending);
            continue;
        }
        std::string message;
        ce::runtime::ScreenshotOutcome shot;
        std::optional<AppConfig> replaced;
        const ce_status_t status = Execute(pending.command, message, &shot, replaced);
        PublishRecordingState();
        if (pending.screenshot) {
            std::vector<std::string_view> paths(shot.paths.begin(), shot.paths.end());
            shared_.events->PushReserved(std::move(pending.screenshot),
                                         ScreenshotEvent(pending.request, status, paths, message));
        }
        shared_.events->PushReserved(std::move(pending.completion),
                                     CommandCompletedEvent(pending.request, status, message));
        if (replaced)
            ApplySettings(*replaced, CE_SETTINGS_SOURCE_API);
    }
}

ce_status_t Engine::Execute(const Command& command, std::string& message, ce::runtime::ScreenshotOutcome* shot,
                            std::optional<AppConfig>& replaced) {
    switch (command.kind) {
        case CommandKind::CommitSettings:
            return CommitSettings(command, message, replaced);
        case CommandKind::StartRecording:
        case CommandKind::StopRecording:
        case CommandKind::ToggleRecording:
            return RunRecordingCommand(command, message);
        case CommandKind::ToggleOverlay: {
            const auto outcome = inject_->ToggleOverlay();
            if (outcome == ce::runtime::ToggleOutcome::Accepted)
                return CE_OK;
            message = outcome == ce::runtime::ToggleOutcome::NotConnected ? "inject helper is not connected"
                                                                          : "inject helper rejected the toggle";
            return CE_E_IPC;
        }
        case CommandKind::TakeScreenshot: {
            *shot = screenshotter_->Take(parts_.settings->Current());
            if (shot->status == ce::runtime::ScreenshotStatus::Saved)
                return CE_OK;
            message = "screenshot was not saved";
            return CE_E_IO;
        }
        case CommandKind::TakeRegionScreenshot: {
            *shot = screenshotter_->TakeRegion(parts_.settings->Current(), command.regionX, command.regionY,
                                               command.regionW, command.regionH);
            if (shot->status == ce::runtime::ScreenshotStatus::Saved)
                return CE_OK;
            message = "region screenshot was not saved";
            return CE_E_IO;
        }
        case CommandKind::LaunchTarget: {
            if (!launcher_ && parts_.makeLauncher)
                launcher_ = parts_.makeLauncher(parts_.settings->Current());
            if (!launcher_) {
                message = "launcher unavailable";
                return CE_E_INTERNAL;
            }
            const ce::runtime::LaunchResult result = launcher_->Launch(command.text);
            if (result.started) {
                message = "pid=" + std::to_string(result.processId);
                return CE_OK;
            }
            message = "launch failed (error " + std::to_string(result.error) + ")";
            return result.error == ERROR_INVALID_PARAMETER ? CE_E_INVALID_ARGUMENT : CE_E_PROCESS;
        }
        case CommandKind::Setup:
            message = "setup command reached the immediate path";
            return CE_E_INTERNAL;
        case CommandKind::SetHotkeyCapture:
            if (hotkeys_)
                hotkeys_->SetCaptureSuspended(command.hotkeyCaptureActive, parts_.settings->Current());
            return CE_OK;
        case CommandKind::AddManualGame:
        case CommandKind::RemoveManualGame: {
            const bool add = (command.kind == CommandKind::AddManualGame);
            bool changed = false;
            const ce::runtime::CommitResult result =
                parts_.settings->UpdateManualGame(command.text, add, &changed, replaced);
            switch (result.status) {
                case ce::runtime::CommitStatus::Committed:
                    if (!add && !changed) {
                        message = "game is not in the manual list";
                        return CE_E_NOT_FOUND;
                    }
                    return CE_OK;
                case ce::runtime::CommitStatus::Invalid:
                    message = "invalid executable name";
                    return CE_E_INVALID_ARGUMENT;
                case ce::runtime::CommitStatus::Conflict:
                    message = "config.ini changed concurrently; please retry";
                    return CE_E_CONFLICT;
                case ce::runtime::CommitStatus::IoError:
                    message = "config.ini could not be read or written";
                    return CE_E_IO;
            }
            return CE_E_INTERNAL;
        }
        case CommandKind::SetCaptureMode: {
            std::string mode = command.text;
            for (char& ch : mode)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (mode != "desktop" && mode != "game") {
                message = "capture mode must be desktop or game";
                return CE_E_INVALID_ARGUMENT;
            }
            const ce::runtime::CommitResult result =
                parts_.settings->CommitLatest({{"Capture", "mode", mode}}, replaced);
            if (result.status != ce::runtime::CommitStatus::Committed) {
                message = "could not save Capture.mode";
                return result.status == ce::runtime::CommitStatus::IoError ? CE_E_IO : CE_E_SETTINGS;
            }
            explicitTargetSelection_ = false;
            if (mode == "desktop") {
                selectedTargetPid_ = 0;
                selectedTargetExe_.clear();
                std::optional<AppConfig> ignored;
                SyncGameModeTarget(false, ignored);
            } else {
                SyncGameModeTarget(true, replaced);
            }
            PublishReadiness();
            return CE_OK;
        }
        case CommandKind::SelectGameTarget: {
            std::string exe = command.text;
            uint32_t pid = command.targetPid;
            if (exe.empty() && pid != 0) {
                const ce::process::ProcessIdentityResult identity = ce::process::QueryProcessIdentity(pid);
                exe = identity.imageName;
            }
            if (!exe.empty()) {
                const size_t slash = exe.find_last_of("\\/");
                if (slash != std::string::npos)
                    exe = exe.substr(slash + 1);
            }
            if (exe.empty() && pid == 0) {
                // Clear the single selection (game + desktop window keys) so
                // the recorder falls back to its mode default.
                explicitTargetSelection_ = false;
                selectedTargetPid_ = 0;
                selectedTargetExe_.clear();
                const ce::runtime::CommitResult result = parts_.settings->CommitLatest(
                    {{"Capture", "target_process", std::string()},
                     {"Capture", "window_target_process", std::string()}},
                    replaced);
                if (result.status != ce::runtime::CommitStatus::Committed) {
                    message = "could not clear the capture target";
                    return CE_E_IO;
                }
                std::optional<AppConfig> ignored;
                SyncGameModeTarget(false, ignored);
                PublishReadiness();
                return CE_OK;
            }
            selectedTargetExe_ = exe;
            selectedTargetPid_ = pid;
            explicitTargetSelection_ = true;
            // The same picker selection is stored under the key for the active
            // recorder: Game mode owns target_process, Desktop mode owns
            // window_target_process (window-only capture). They never cross.
            const bool desktopMode = parts_.settings->Current().captureMode != "game";
            const ce::runtime::CommitResult result =
                parts_.settings->CommitLatest(
                    {{ "Capture", desktopMode ? "window_target_process" : "target_process", exe }}, replaced);
            if (result.status != ce::runtime::CommitStatus::Committed) {
                message = "could not save the capture target";
                return result.status == ce::runtime::CommitStatus::IoError ? CE_E_IO : CE_E_SETTINGS;
            }
            std::optional<AppConfig> ignored;
            SyncGameModeTarget(false, ignored);
            PublishReadiness();
            return CE_OK;
        }
    }
    return CE_E_INVALID_ARGUMENT;
}

ce_status_t Engine::RunRecordingCommand(const Command& command, std::string& message) {
    const ce::controller::RecordingSnapshot before = recording_->Snapshot();
    const bool stopping = command.kind == CommandKind::StopRecording ||
                          (command.kind == CommandKind::ToggleRecording && before.requested);
    const bool startingVideo =
        command.mode == CE_MODE_VIDEO &&
        (command.kind == CommandKind::StartRecording ||
         (command.kind == CommandKind::ToggleRecording && !before.requested));
    if (startingVideo && parts_.settings->Current().captureMode == "game") {
        std::optional<AppConfig> targetReplaced;
        SyncGameModeTarget(true, targetReplaced);
        if (targetReplaced)
            ApplySettings(*targetReplaced, CE_SETTINGS_SOURCE_API);
        if (selectedTargetPid_ == 0) {
            message = "No running target game selected in Game Mode";
            LogWarn("[Controller] Refused recording start in Game Mode: no running target game");
            return CE_E_NOT_FOUND;
        }
    }
    if (startingVideo && parts_.settings->Current().captureMode != "game") {
        // Desktop window-only recording must never silently degrade into
        // full-monitor capture: if the selected window app is not running,
        // refuse to start and say so.
        const std::string windowExe = parts_.settings->Current().captureWindowTargetProcess;
        if (!windowExe.empty()) {
            std::optional<AppConfig> ignored;
            SyncGameModeTarget(false, ignored);
            if (selectedTargetPid_ == 0) {
                message = "Selected window app is not running: " + windowExe +
                          " (full-screen recording was NOT started)";
                LogWarn("[Controller] Refused recording start in Desktop window mode: %s not running",
                        windowExe.c_str());
                return CE_E_NOT_FOUND;
            }
        }
    }
    if (stopping && before.requested) {
        publishedRecordingState_ = CE_RECORDING_STOPPING;
        PublishStatus();
        shared_.events->PushState(RecordingStateEvent(0, before.request, CE_RECORDING_STOPPING,
                                                      activeRecordingMode_, 0));
    }
    switch (command.kind) {
        case CommandKind::StartRecording: {
            if (before.requested) {
                message = "a recording is already requested";
                return CE_E_INVALID_STATE;
            }
            const auto outcome = recording_->Start(IntentOf(command.mode), ReasonOr(command.text, "client start"));
            if (outcome == ce::controller::CommandOutcome::Accepted)
                return CE_OK;
            message = "recording did not start";
            return CE_E_PROCESS;
        }
        case CommandKind::StopRecording:
            if (!before.requested) {
                message = "no recording is requested";
                return CE_E_INVALID_STATE;
            }
            if (recording_->Stop(ReasonOr(command.text, "client stop")))
                return CE_OK;
            message = "a helper did not acknowledge the stop";
            return CE_E_IPC;
        default: {
            const auto outcome = recording_->Toggle(IntentOf(command.mode), ReasonOr(command.text, "client toggle"));
            if (outcome == ce::controller::CommandOutcome::Accepted)
                return CE_OK;
            if (stopping) {
                message = "a helper did not acknowledge the stop";
                return CE_E_IPC;
            }
            // A start rejected up front never becomes a recording, so say why
            // instead of leaving the caller to guess at a generic failure.
            const ce::controller::RecordingSnapshot after = recording_->Snapshot();
            message = after.requested ? "recording start was refused by the media helper"
                                      : "no capture target could be armed for this recording";
            return CE_E_PROCESS;
        }
    }
}

void Engine::ExpireStalledRecordingStart() {
    // A start request that never reaches live used to sit in CE_RECORDING_STARTING
    // forever, so the UI showed "Starting" with no way out and every later click
    // was swallowed. Fail it loudly instead: stop the half-started helpers and
    // publish a failure the UI can surface.
    // Must exceed the 10 s media-helper ensure plus first-frame capture init
    // (WGC pool/shaders, encoder open, AV-sync probe). A 5 s deadline aborted
    // otherwise-healthy first starts on slow disks/low-end PCs.
    static constexpr uint32_t kStartDeadlineMs = 20000;
    uint64_t pendingMs = 0;
    if (!recording_->TakeStartTimeout(kStartDeadlineMs, pendingMs))
        return;
    const ce::controller::RecordingSnapshot snapshot = recording_->Snapshot();
    LogError("[Controller] Recording start stalled: never reached live within %llu ms (request=%llu); aborting",
             static_cast<unsigned long long>(pendingMs), static_cast<unsigned long long>(snapshot.request));
    (void)recording_->AbortStalledStart("recording start timed out");
    pendingFailure_ = static_cast<uint32_t>(CE_E_TIMEOUT);
    PublishRecordingState();
}

void Engine::ServiceOnce(int64_t& healthUs, int64_t& configUs) {
    const int64_t startUs = clock_.nowUs();
    recording_->Reconcile(std::nullopt);
    ExpireStalledRecordingStart();
    ReportHelpers();
    if (hotkeys_)
        hotkeys_->ReportDiagnostics();
    const AppConfig& config = parts_.settings->Current();
    children_->Service({ShouldStartLoggerProcess(config),
                        ShouldStartSensorProcess(config, recording_->Snapshot().requested)},
                       [this]() {
                           const uint32_t ready = ReportHelpers();
                           recording_->Reconcile(
                               ChildReadiness{(ready & CE_HELPER_MEDIA) != 0, (ready & CE_HELPER_INJECT) != 0});
                       });
    ReportFinalizations();
    CollectSetup();
    CollectRecovery();
    if (parts_.settings->Current().captureMode == "game" &&
        clock_.nowMs() - lastTargetScanMs_ >= 300) {
        lastTargetScanMs_ = clock_.nowMs();
        const uint32_t prevPid = selectedTargetPid_;
        const std::string prevExe = selectedTargetExe_;
        std::optional<AppConfig> targetReplaced;
        SyncGameModeTarget(true, targetReplaced);
        if (targetReplaced)
            ApplySettings(*targetReplaced, CE_SETTINGS_SOURCE_API);
        else if (selectedTargetPid_ != prevPid || selectedTargetExe_ != prevExe)
            PublishReadiness();
    } else if (parts_.settings->Current().captureMode != "game" &&
               ((clock_.nowMs() - lastTargetScanMs_ >= 300 &&
                 !parts_.settings->Current().captureWindowTargetProcess.empty()) ||
                lastPublishedCaptureMode_ != 0)) {
        if (clock_.nowMs() - lastTargetScanMs_ >= 300)
            lastTargetScanMs_ = clock_.nowMs();
        std::optional<AppConfig> ignored;
        SyncGameModeTarget(false, ignored);
    }
    if (options_.startMediaWithRuntime && !stopping_) {
        const bool readySignaled = mediaReadyEvent_ && WaitForSingleObject(mediaReadyEvent_, 0) == WAIT_OBJECT_0;
        const bool errorSignaled = mediaErrorEvent_ && WaitForSingleObject(mediaErrorEvent_, 0) == WAIT_OBJECT_0;
        if (readySignaled) {
            standbyMediaObservedReady_ = true;
            standbyMediaRespawnFailures_ = 0;
        }
        if (errorSignaled && !children_->Present(ce::runtime::HostChild::Media))
            mediaStartupFailed_ = true;
        if (recording_->Snapshot().requested) {
            standbyMediaObservedReady_ = true;
        } else if (!mediaStartupFailed_ && !children_->Present(ce::runtime::HostChild::Media) &&
                   finalizations_.empty() && children_->FinalizingCount() == 0 &&
                   clock_.nowMs() >= nextStandbyMediaRespawnMs_) {
            if (!standbyMediaObservedReady_ && nextStandbyMediaRespawnMs_ != 0) {
                ++standbyMediaRespawnFailures_;
                if (standbyMediaRespawnFailures_ >= 2) {
                    LogWarn("[Controller] Standby media helper failed repeatedly without reaching ready; latching error");
                    mediaStartupFailed_ = true;
                }
            }
            if (!mediaStartupFailed_) {
                nextStandbyMediaRespawnMs_ = clock_.nowMs() + 2000;
                standbyMediaObservedReady_ = false;
                recording_->PrepareDiagnosticIdentity();
                ResetMediaReadinessEvents();
                if (!children_->Ensure(ce::runtime::HostChild::Media)) {
                    LogWarn("[Controller] Standby media helper respawn failed");
                    ++standbyMediaRespawnFailures_;
                    if (standbyMediaRespawnFailures_ >= 2)
                        mediaStartupFailed_ = true;
                }
            }
        }
    }
    const int64_t afterHealthUs = clock_.nowUs();
    healthUs = afterHealthUs - startUs;
    if ((options_.features & CE_FEATURE_WATCH_SETTINGS) != 0) {
        if (std::optional<AppConfig> previous = parts_.settings->Poll())
            ApplySettings(*previous, CE_SETTINGS_SOURCE_FILE);
        if (std::optional<std::string> refused = parts_.settings->TakeRejection())
            shared_.events->PushState(SettingsRejectedEvent(*refused));
    }
    configUs = clock_.nowUs() - afterHealthUs;
}

void Engine::PublishRecordingState() {
    if (!recording_)
        return;
    const ce::controller::RecordingSnapshot snapshot = recording_->Snapshot();
    if (snapshot.requested)
        ReserveFinalization(snapshot.request);
    const int32_t state = !snapshot.requested      ? CE_RECORDING_IDLE
                          : snapshot.observedLive  ? CE_RECORDING_LIVE
                                                   : CE_RECORDING_STARTING;
    const int32_t mode = snapshot.requested ? activeRecordingMode_ : publishedRecordingMode_;
    const uint32_t failure = state == CE_RECORDING_IDLE ? pendingFailure_ : 0;
    if (state == publishedRecordingState_ && snapshot.request == publishedRecordingId_ && failure == 0)
        return;
    publishedRecordingState_ = state;
    publishedRecordingMode_ = mode;
    publishedRecordingId_ = snapshot.request;
    if (state == CE_RECORDING_IDLE)
        pendingFailure_ = 0;
    PublishStatus();
    shared_.events->PushState(RecordingStateEvent(0, snapshot.request, state, mode, failure));
}

uint32_t Engine::HelpersReady() const {
    using ce::runtime::HostChild;
    uint32_t bits = 0;
    if (children_->Ready(HostChild::Inject))
        bits |= CE_HELPER_INJECT;
    if (children_->Ready(HostChild::Media))
        bits |= CE_HELPER_MEDIA;
    if (children_->Running(HostChild::Logger))
        bits |= CE_HELPER_LOGGER;
    if (children_->Running(HostChild::Sensors))
        bits |= CE_HELPER_SENSORS;
    return bits;
}

void Engine::PublishStatus() {
    if (!children_)
        return;
    const uint32_t helpers = HelpersReady();
    const uint32_t finalizing = children_->FinalizingCount();
    std::lock_guard<std::mutex> lock(shared_.mutex);
    StatusSnapshot& status = shared_.status;
    if (status.recordingState == publishedRecordingState_ && status.recordingMode == publishedRecordingMode_ &&
        status.recordingId == publishedRecordingId_ && status.helpersReady == helpers &&
        status.settingsRevision == settingsRevision_ && status.finalizingCount == finalizing)
        return;
    status.recordingState = publishedRecordingState_;
    status.recordingMode = publishedRecordingMode_;
    status.recordingId = publishedRecordingId_;
    status.helpersReady = helpers;
    status.settingsRevision = settingsRevision_;
    status.finalizingCount = finalizing;
    ++status.publication;
}

namespace {
struct SharedReadinessTelemetry {
    bool paused = false;
    std::string encoderName;
    std::string fallbackReason;
};

SharedReadinessTelemetry ReadSharedReadinessTelemetry() {
    SharedReadinessTelemetry out;
    HANDLE hDisc = OpenFileMappingW(FILE_MAP_READ, FALSE, SHARED_MEM_DISCOVERY);
    if (!hDisc)
        return out;
    auto* disc = static_cast<const DiscoveryInfo*>(MapViewOfFile(hDisc, FILE_MAP_READ, 0, 0, sizeof(DiscoveryInfo)));
    uint32_t injectPid = 0;
    if (disc && ValidateDiscoveryInfo(disc))
        injectPid = disc->GetInjectPid();
    if (disc)
        UnmapViewOfFile(disc);
    CloseHandle(hDisc);
    if (!injectPid)
        return out;

    wchar_t name[64]{};
    GenerateSharedMemName(name, std::size(name), injectPid);
    HANDLE hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
    if (!hMap)
        return out;
    auto* shm = static_cast<const SharedMemoryLayout*>(
        MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, sizeof(SharedMemoryLayout)));
    if (shm && ValidateSharedMemory(shm) && shm->GetVersion() == SHARED_MEMORY_VERSION) {
        out.paused = shm->runtimeState.recordingPaused.load(std::memory_order_acquire) != 0;
        const size_t encLen = strnlen(shm->runtimeState.activeEncoderName, sizeof(shm->runtimeState.activeEncoderName));
        out.encoderName.assign(shm->runtimeState.activeEncoderName, encLen);
        const size_t reasonLen =
            strnlen(shm->runtimeState.activeFallbackReason, sizeof(shm->runtimeState.activeFallbackReason));
        out.fallbackReason.assign(shm->runtimeState.activeFallbackReason, reasonLen);
    }
    if (shm)
        UnmapViewOfFile(shm);
    CloseHandle(hMap);
    return out;
}
}  // namespace

void Engine::EnsureMediaReadinessEvents() {
    const DWORD pid = GetCurrentProcessId();
    if (!mediaReadyEvent_) {
        wchar_t name[96]{};
        swprintf(name, std::size(name), L"Local\\GhostFrame_MediaReady_%08X", static_cast<unsigned>(pid));
        mediaReadyEvent_ = CreateEventW(nullptr, TRUE, FALSE, name);
    }
    if (!mediaErrorEvent_) {
        wchar_t name[96]{};
        swprintf(name, std::size(name), L"Local\\GhostFrame_MediaError_%08X", static_cast<unsigned>(pid));
        mediaErrorEvent_ = CreateEventW(nullptr, TRUE, FALSE, name);
    }
}

void Engine::ResetMediaReadinessEvents() {
    if (mediaReadyEvent_)
        ResetEvent(mediaReadyEvent_);
    if (mediaErrorEvent_)
        ResetEvent(mediaErrorEvent_);
}

void Engine::CloseMediaReadinessEvents() {
    if (mediaReadyEvent_) {
        CloseHandle(mediaReadyEvent_);
        mediaReadyEvent_ = nullptr;
    }
    if (mediaErrorEvent_) {
        CloseHandle(mediaErrorEvent_);
        mediaErrorEvent_ = nullptr;
    }
}

void Engine::PublishReadiness() {
    const SharedReadinessTelemetry telemetry = ReadSharedReadinessTelemetry();
    const bool readyEventSignaled = mediaReadyEvent_ && WaitForSingleObject(mediaReadyEvent_, 0) == WAIT_OBJECT_0;
    const bool errorEventSignaled = mediaErrorEvent_ && WaitForSingleObject(mediaErrorEvent_, 0) == WAIT_OBJECT_0;
    const uint32_t helpers = children_ ? HelpersReady() : 0u;
    const uint32_t finalizing = children_ ? children_->FinalizingCount() : 0u;
    const bool mediaPresent = children_ && children_->Present(ce::runtime::HostChild::Media);

    const AppConfig& cfg = parts_.settings->Current();
    std::lock_guard<std::mutex> lock(shared_.mutex);
    const int32_t rtState = shared_.status.runtimeState;
    ReadinessSnapshot next;
    next.encoderName = telemetry.encoderName;
    next.captureMode = cfg.captureMode;
    // Both modes must report their selected target: the drawer's live preview
    // gates on target_pid, and Desktop window-only selection lives in
    // captureWindowTargetProcess — without this branch the preview never
    // appeared for window/app recordings (pid was always 0).
    next.targetExe = !selectedTargetExe_.empty()
                         ? selectedTargetExe_
                         : (cfg.captureMode == "game" ? cfg.captureTargetProcess
                                                      : cfg.captureWindowTargetProcess);
    next.targetPid = selectedTargetPid_;

    if (rtState == CE_RUNTIME_FAILED) {
        next.state = CE_READINESS_ERROR;
        next.detail = "Runtime initialization failed";
    } else if (rtState == CE_RUNTIME_STOPPING || rtState == CE_RUNTIME_STOPPED) {
        next.state = CE_READINESS_ERROR;
        next.detail = "Runtime stopped";
    } else if (publishedRecordingState_ == CE_RECORDING_LIVE) {
        next.encoderReady = true;
        next.captureReady = true;
        if (telemetry.paused) {
            next.state = CE_READINESS_PAUSED;
            next.detail = "Recording paused";
        } else {
            next.state = CE_READINESS_RECORDING;
            next.detail = "Recording";
        }
    } else if (publishedRecordingState_ == CE_RECORDING_STARTING) {
        next.state = CE_READINESS_INITIALIZING;
        next.detail = "Starting recording...";
    } else if (publishedRecordingState_ == CE_RECORDING_STOPPING || finalizing > 0) {
        next.state = CE_READINESS_INITIALIZING;
        next.detail = "Finalizing recording...";
    } else if (errorEventSignaled || mediaStartupFailed_) {
        next.state = CE_READINESS_ERROR;
        next.detail = !telemetry.fallbackReason.empty() ? telemetry.fallbackReason : "No compatible GPU encoder found";
    } else if (!options_.startMediaWithRuntime) {
        if (rtState == CE_RUNTIME_READY && (helpers & CE_HELPER_INJECT) != 0) {
            next.state = CE_READINESS_READY;
            next.encoderReady = true;
            next.captureReady = true;
            next.detail = "Ready";
        } else {
            next.state = CE_READINESS_INITIALIZING;
            next.detail = "Starting runtime...";
        }
    } else if (rtState == CE_RUNTIME_STARTING || !mediaPresent || (helpers & CE_HELPER_MEDIA) == 0 ||
               (helpers & CE_HELPER_INJECT) == 0) {
        next.state = CE_READINESS_INITIALIZING;
        next.detail = "Setting up recorder & GPU encoder...";
    } else if (readyEventSignaled) {
        next.state = CE_READINESS_READY;
        next.encoderReady = true;
        next.captureReady = true;
        next.detail = "Ready";
    } else {
        next.state = CE_READINESS_INITIALIZING;
        next.detail = "Probing GPU encoder & display...";
    }

    shared_.readiness = std::move(next);
}

namespace {
bool IsTargetProcessRunningAndMatches(uint32_t pid, const std::string& expectedExe) {
    if (pid == 0)
        return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!proc)
        return false;
    DWORD exitCode = 0;
    const bool alive = GetExitCodeProcess(proc, &exitCode) && exitCode == STILL_ACTIVE;
    CloseHandle(proc);
    if (!alive)
        return false;
    if (expectedExe.empty())
        return true;
    const ce::process::ProcessIdentityResult identity = ce::process::QueryProcessIdentity(pid);
    if (identity.imageName.empty())
        return false;
    return _stricmp(identity.imageName.c_str(), expectedExe.c_str()) == 0;
}

// Lightweight pid-by-exe lookup (toolhelp snapshot). Prefers pidHint when it
// still names expectedExe (avoids picking a different instance).
uint32_t FindProcessPidByExeName(const std::string& expectedExe, uint32_t pidHint = 0) {
    if (pidHint != 0 && IsTargetProcessRunningAndMatches(pidHint, expectedExe))
        return pidHint;
    if (expectedExe.empty())
        return 0;
    const std::string want = ExeLeafLower(expectedExe);
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    uint32_t found = 0;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (ExeLeafLower(ce::utf8::FromWide(entry.szExeFile)) == want) {
                found = entry.th32ProcessID;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}
}  // namespace

void Engine::SyncGameModeTarget(bool persistAutoPick, std::optional<AppConfig>& replaced) {
    const AppConfig& config = parts_.settings->Current();
    const uint32_t desiredMode = (config.captureMode == "game") ? 1u : 0u;
    // Manually added games still act as foreground-follow candidates, so the
    // recorder can pick one up even when detection does not recognise it.
    std::vector<std::string> pinnedLower;
    for (const auto& entry : config.manualWhitelist) {
        if (!entry.HasProcess())
            continue;
        const std::string leaf = ExeLeafLower(entry.pattern);
        if (!leaf.empty() && std::find(pinnedLower.begin(), pinnedLower.end(), leaf) == pinnedLower.end())
            pinnedLower.push_back(leaf);
    }
    const auto isPinnedExe = [&](const std::string& exe) {
        const std::string leaf = ExeLeafLower(exe);
        return std::find(pinnedLower.begin(), pinnedLower.end(), leaf) != pinnedLower.end();
    };

    if (desiredMode == 0) {
        // Desktop mode with a selected window records ONLY that window. With
        // no window target this stays plain full-monitor desktop capture
        // (selectedTarget stays empty).
        const std::string windowExe = config.captureWindowTargetProcess;
        if (windowExe.empty()) {
            selectedTargetPid_ = 0;
            selectedTargetExe_.clear();
        } else {
            uint32_t resolvedPid = 0;
            std::string resolvedExe = windowExe;
            bool resolvedForeground = false;
            const uint32_t fgPid = ce::runtime::QueryForegroundProcessPid();
            if (fgPid != 0 && !explicitTargetSelection_) {
                const ce::process::ProcessIdentityResult fgIdentity =
                    ce::process::QueryProcessIdentity(fgPid);
                if (!fgIdentity.imageName.empty() &&
                    ExeLeafLower(fgIdentity.imageName) == ExeLeafLower(windowExe)) {
                    resolvedPid = fgPid;
                    resolvedExe = fgIdentity.imageName;
                    resolvedForeground = true;
                }
            }
            if (!resolvedForeground) {
                resolvedPid = FindProcessPidByExeName(windowExe, selectedTargetPid_);
                resolvedExe = windowExe;
            }
            const bool changed = resolvedPid != selectedTargetPid_ || resolvedExe != selectedTargetExe_;
            selectedTargetPid_ = resolvedPid;
            selectedTargetExe_ = resolvedExe;
            if (changed && resolvedPid != 0) {
                LogInfo("[Controller] Desktop window target: %s (pid=%u%s)", selectedTargetExe_.c_str(),
                        selectedTargetPid_, resolvedForeground ? ", foreground" : "");
            }
        }
    } else {
        const std::string configuredExe = config.captureTargetProcess;
        const std::vector<ce_game_info_t> games = ce::runtime::QueryDetectedAndConfiguredGames(config);
        std::vector<const ce_game_info_t*> runningGames;
        for (const ce_game_info_t& game : games) {
            if ((game.flags & CE_GAME_FLAG_DETECTED) != 0 && game.pid != 0)
                runningGames.push_back(&game);
        }

        // With manual games configured, only those are follow candidates; if
        // none of them is running, fall back to every running game.
        std::vector<const ce_game_info_t*> candidates = runningGames;
        if (!pinnedLower.empty()) {
            std::vector<const ce_game_info_t*> pinnedGames;
            for (const ce_game_info_t* game : runningGames) {
                if (isPinnedExe(game->exe_name))
                    pinnedGames.push_back(game);
            }
            if (!pinnedGames.empty())
                candidates = pinnedGames;
        }

        const uint32_t foregroundPid = ce::runtime::QueryForegroundProcessPid();
        const ce_game_info_t* focusedGame = nullptr;
        if (foregroundPid != 0) {
            for (const ce_game_info_t* game : candidates) {
                if (game->pid == foregroundPid) {
                    focusedGame = game;
                    break;
                }
            }
        }

        const ce_game_info_t* matched = nullptr;
        bool currentAlive = false;
        // An explicit picker selection is locked while its process lives;
        // foreground-follow (single or multi-pin) resumes when it exits.
        const bool explicitAlive = explicitTargetSelection_ &&
                                   IsTargetProcessRunningAndMatches(selectedTargetPid_, selectedTargetExe_);
        if (focusedGame && !explicitAlive) {
            matched = focusedGame;
        } else {
            currentAlive = IsTargetProcessRunningAndMatches(
                selectedTargetPid_, !selectedTargetExe_.empty() ? selectedTargetExe_ : configuredExe);
            if (currentAlive) {
                for (const ce_game_info_t* game : runningGames) {
                    if (game->pid == selectedTargetPid_) {
                        matched = game;
                        break;
                    }
                }
                if (!matched && !explicitAlive) {
                    selectedTargetPid_ = 0;
                    selectedTargetExe_.clear();
                    currentAlive = false;
                }
                if (!matched && runningGames.size() == 1)
                    matched = runningGames.front();
            } else {
                selectedTargetPid_ = 0;
                if (!configuredExe.empty()) {
                    for (const ce_game_info_t* game : runningGames) {
                        if (_stricmp(game->exe_name, configuredExe.c_str()) == 0) {
                            matched = game;
                            break;
                        }
                    }
                }
                if (!matched && runningGames.size() == 1)
                    matched = runningGames.front();
            }
        }

        if (matched) {
            const bool targetChanged = (selectedTargetPid_ != matched->pid) ||
                                       (_stricmp(selectedTargetExe_.c_str(), matched->exe_name) != 0);
            selectedTargetPid_ = matched->pid;
            selectedTargetExe_ = matched->exe_name;
            if (targetChanged) {
                LogInfo("[Controller] Game Mode target: %s (pid=%u%s)", selectedTargetExe_.c_str(),
                        selectedTargetPid_, focusedGame ? ", foreground" : "");
            }
            if (persistAutoPick && _stricmp(configuredExe.c_str(), matched->exe_name) != 0) {
                parts_.settings->CommitLatest({{"Capture", "target_process", selectedTargetExe_}}, replaced);
            }
        } else if (!currentAlive && runningGames.empty()) {
            selectedTargetPid_ = 0;
            selectedTargetExe_ = configuredExe;
        }
    }

    if (inject_) {
        const bool changed = (lastPublishedCaptureMode_ != desiredMode) ||
                             (lastPublishedTargetPid_ != selectedTargetPid_) ||
                             (_stricmp(lastPublishedTargetExe_.c_str(), selectedTargetExe_.c_str()) != 0);
        if (changed) {
            if (inject_->PublishCaptureTarget(desiredMode, selectedTargetPid_, selectedTargetExe_.c_str())) {
                lastPublishedCaptureMode_ = desiredMode;
                lastPublishedTargetPid_ = selectedTargetPid_;
                lastPublishedTargetExe_ = selectedTargetExe_;
            }
        }
    }
}

bool Engine::ReserveFinalization(uint64_t recordingRequest) {
    if (finalizationSlots_.count(recordingRequest))
        return true;
    EventQueue::Reservation slot = shared_.events->Reserve(kFinalizedTextBytes, 0);
    if (!slot)
        return false;
    finalizationSlots_.emplace(recordingRequest, std::move(slot));
    return true;
}

void Engine::ReportFinalizations() {
    for (ce::runtime::FinalizedMedia& media : children_->CollectFinalizedMedia())
        finalizations_.push_back(std::move(media));
    bool triggerRecovery = false;
    while (!finalizations_.empty()) {
        const uint64_t request = finalizations_.front().recordingRequest;
        if (!ReserveFinalization(request)) {
            if (!finalizationHeld_)
                LogWarn("[Runtime] recording request=%llu finalization waits for an event slot",
                        static_cast<unsigned long long>(request));
            finalizationHeld_ = true;
            break;
        }
        finalizationHeld_ = false;
        const FinalizationText text = FinalizationOutcome(finalizations_.front().resolution);
        if (text.status != CE_OK)
            triggerRecovery = true;
        const auto slot = finalizationSlots_.find(request);
        shared_.events->PushReserved(std::move(slot->second),
                                     RecordingFinalizedEvent(request, text.status, text.path, text.message));
        finalizationSlots_.erase(slot);
        finalizations_.pop_front();
    }
    if (triggerRecovery)
        StartRecovery("degraded or failed finalization");
    if (finalizations_.empty() && children_->FinalizingCount() == 0) {
        const ce::controller::RecordingSnapshot snapshot = recording_->Snapshot();
        for (auto it = finalizationSlots_.begin(); it != finalizationSlots_.end();) {
            if (snapshot.requested && it->first == snapshot.request)
                ++it;
            else
                it = finalizationSlots_.erase(it);
        }
    }
}

uint32_t Engine::ReportHelpers() {
    using ce::runtime::HostChild;
    const uint32_t ready = HelpersReady();
    const AppConfig& config = parts_.settings->Current();
    const bool recording = recording_->Snapshot().requested;
    const std::array<bool, 4> wanted{
        true,
        children_->Present(HostChild::Media),
        ShouldStartLoggerProcess(config),
        ShouldStartSensorProcess(config, recording),
    };
    for (size_t i = 0; i < helperHealth_.size(); ++i) {
        const HostChild child = static_cast<HostChild>(i);
        const HelperStep step = StepHelper(helperHealth_[i], (ready & HelperBit(child)) != 0, wanted[i]);
        helperHealth_[i] = step.health;
        if (step.event)
            PublishHelper(child, step.event);
    }
    return ready;
}

void Engine::ReportHelperLost(ce::runtime::HostChild child) {
    HelperHealth& health = helperHealth_[static_cast<size_t>(child)];
    if (health == HelperHealth::kLost)
        return;
    health = HelperHealth::kLost;
    PublishHelper(child, CE_HELPER_STATE_LOST);
}

void Engine::PublishHelper(ce::runtime::HostChild child, int32_t state) {
    if (state == CE_HELPER_STATE_LOST) {
        LogWarn("[Runtime] helper %s %s", HelperName(child), HelperStateName(state));
        shared_.events->PushState(HelperEvent(HelperBit(child), state, "helper is not ready"));
        return;
    }
    LogInfo("[Runtime] helper %s %s", HelperName(child), HelperStateName(state));
    shared_.events->PushState(HelperEvent(HelperBit(child), state));
}

void Engine::OnStartIntent(RecordingStartIntent intent) {
    if (intent != RecordingStartIntent::Idle)
        activeRecordingMode_ = ModeOf(intent);
    if (desktop_)
        desktop_->OnStartIntent(intent);
}

void Engine::OnRequestedChanged(bool) {}

void Engine::OnFinalizing() {
    if (desktop_)
        desktop_->OnFinalizing();
}

void Engine::OnFailed(bool integrity) {
    pendingFailure_ = (std::max)(pendingFailure_, integrity ? kRecordingFailureIntegrity : kRecordingFailureGeneric);
    StartRecovery("recording failed");
}

void RunEngine(RuntimeParts parts, EngineShared& shared) {
    Engine engine(parts, shared);
    engine.Run();
}

}
