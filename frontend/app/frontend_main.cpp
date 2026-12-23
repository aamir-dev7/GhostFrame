#include "frontend/app/frontend_main.h"

#include "frontend/app/auto_record.h"
#include "frontend/app/desktop_user_open.h"
#include "frontend/app/setup_requests.h"
#include "frontend/app/updater.h"
#include "frontend/app/command_line.h"
#include "frontend/tray/tray.h"
#include "frontend/ui/ghostframe_ui.h"
#include "include/ghostframe/ghostframe.hpp"

#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {

class FrontendLog {
public:
    void Write(ghostframe::LogLevel level, const std::string& message) {
        std::lock_guard<std::mutex> lock(mutex_);
        switch (state_) {
            case State::Pending:
                pending_.push_back({level, message});
                break;
            case State::Attached:
                (void)runtime_->log(level, message);
                break;
            case State::Closed:
                OutputDebugStringA((message + "\n").c_str());
                break;
        }
    }

    void Attach(ghostframe::Runtime& runtime) {
        std::lock_guard<std::mutex> lock(mutex_);
        runtime_ = &runtime;
        state_ = State::Attached;
        for (const Line& line : pending_)
            (void)runtime.log(line.level, line.text);
        pending_.clear();
    }

    void Close() {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const Line& line : pending_)
            OutputDebugStringA((line.text + "\n").c_str());
        pending_.clear();
        runtime_ = nullptr;
        state_ = State::Closed;
    }

private:
    enum class State { Pending, Attached, Closed };
    struct Line {
        ghostframe::LogLevel level;
        std::string text;
    };

    std::mutex mutex_;
    State state_ = State::Pending;
    ghostframe::Runtime* runtime_ = nullptr;
    std::vector<Line> pending_;
};

FrontendLog& FrontendLogSink() {
    static FrontendLog log;
    return log;
}

std::atomic<ce_runtime_t*> g_ConsoleRuntime{nullptr};

BOOL WINAPI ControllerConsoleHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT || ctrlType == CTRL_CLOSE_EVENT ||
        ctrlType == CTRL_LOGOFF_EVENT || ctrlType == CTRL_SHUTDOWN_EVENT) {
        FrontendLogSink().Write(ghostframe::LogLevel::Info,
                                "[Controller] Console event " + std::to_string(ctrlType) + " received. Cleaning up...");
        if (ce_runtime_t* runtime = g_ConsoleRuntime.load())
            (void)ce_runtime_request_shutdown(runtime);
        return TRUE;
    }
    return FALSE;
}

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty())
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        return {};
    std::string utf8(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), utf8.data(), size,
                        nullptr, nullptr);
    return utf8;
}

std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty())
        return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0)
        return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), needed);
    return wide;
}

std::wstring PackageDirectory() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0)
            return {};
        if (length < path.size()) {
            path.resize(length);
            break;
        }
        path.resize(path.size() * 2);
    }
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring AbsolutePath(const std::wstring& path) {
    const DWORD required = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (required == 0)
        return {};
    std::wstring absolute(required, L'\0');
    const DWORD length = GetFullPathNameW(path.c_str(), required, absolute.data(), nullptr);
    if (length == 0 || length >= required)
        return {};
    absolute.resize(length);
    return absolute;
}

void WaitForPriorInstance(uint32_t priorPid, FrontendLog& log) {
    const HANDLE prior = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, priorPid);
    if (!prior)
        return;
    log.Write(ghostframe::LogLevel::Info, "[Controller] Waiting for prior instance (PID " + std::to_string(priorPid) +
                                           ") to exit...");
    if (WaitForSingleObject(prior, 5000) == WAIT_TIMEOUT) {
        log.Write(ghostframe::LogLevel::Warning, "[Controller] Prior instance did not exit in 5s; terminating it");
        TerminateProcess(prior, 0);
        WaitForSingleObject(prior, 1000);
    }
    CloseHandle(prior);
}

void DisablePowerThrottling() {
    PROCESS_POWER_THROTTLING_STATE state = {};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    state.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
}

}

int FrontendMain(HINSTANCE hInstance) {
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    struct ComUninitGuard {
        bool active = false;
        ~ComUninitGuard() {
            if (active)
                CoUninitialize();
        }
    } comGuard{SUCCEEDED(comInit)};
    using AutoRecordStep = ce::frontend::AutoRecordScript::Step;
    PrimeStartupCursor();
    const ce::frontend::FrontendOptions cli = ce::frontend::ParseCommandLine(GetCommandLineW());
    const std::wstring packageDir = PackageDirectory();

    const std::wstring settingsFile =
        cli.config == ce::frontend::ConfigArgumentStatus::Supplied ? AbsolutePath(cli.configPath)
                                                                  : packageDir + L"\\config.ini";
    if (cli.config == ce::frontend::ConfigArgumentStatus::Invalid || settingsFile.empty() || packageDir.empty()) {
        OutputDebugStringA("[GhostFrame] Invalid runtime executable/configuration paths\n");
        return 1;
    }
    FrontendLog& frontendLog = FrontendLogSink();
    frontendLog.Write(ghostframe::LogLevel::Info, "[Controller] Starting...");
    for (const std::string& warning : cli.warnings)
        frontendLog.Write(ghostframe::LogLevel::Warning, warning);
    if (!cli.launchCommand.empty())
        frontendLog.Write(ghostframe::LogLevel::Info, "[Launcher] Deferred launch path: " + cli.launchCommand);
    DisablePowerThrottling();
    if (cli.restartFromPid != 0)
        WaitForPriorInstance(cli.restartFromPid, frontendLog);

    ghostframe::Runtime runtime;
    std::unique_ptr<ce::ui::GhostFrameUi> ui;
    bool quitRequested = false;
    ce::frontend::SetupRequests setup;
    std::unique_ptr<ce::frontend::Updater> updater;
    std::atomic<bool> recordingNow{false};

    frontendLog.Write(ghostframe::LogLevel::Info, "[Controller] Creating tray icon...");
    TrayIcon::Callbacks trayCallbacks;
    trayCallbacks.onShowMain = [&]() {
        if (ui)
            ui->ToggleSideOverlay();
    };
    trayCallbacks.onToggleSideOverlay = [&]() {
        if (ui)
            ui->ToggleSideOverlay();
    };
    trayCallbacks.onQuit = [&]() {
        quitRequested = true;
        if (runtime)
            (void)runtime.requestShutdown();
    };
    trayCallbacks.onOpenConfig = [&]() {
        const ce::frontend::OpenResult opened = ce::frontend::OpenForDesktopUser(settingsFile);
        frontendLog.Write(opened.opened ? ghostframe::LogLevel::Info : ghostframe::LogLevel::Warning,
                          "[Controller] Open config: " + opened.description);
    };
    trayCallbacks.setupState = [&]() {
        ce::frontend::TraySetupState state = setup.State(runtime);
        if (updater) {
            state.autoUpdateChecked = updater->AutoEnabled();
            state.betaUpdateChecked = updater->BetaChannel();
            state.autoInstallChecked = updater->AutoInstallEnabled();
            state.updateReady = updater->UpdateReady();
            state.updateBusy = updater->Busy();
            if (state.updateReady)
                state.updateVersion = Utf8ToWide(updater->ReadyVersion());
        }
        return state;
    };
    trayCallbacks.onSetupCommand = [&](ce::frontend::TrayCommand command) {
        if (runtime)
            setup.Command(runtime, command);
    };
    trayCallbacks.onUpdateCommand = [&](ce::frontend::UpdateCommand command) {
        if (!updater)
            return;
        switch (command) {
            case ce::frontend::UpdateCommand::InstallReady:
                updater->InstallReady();
                break;
            case ce::frontend::UpdateCommand::CheckNow:
                updater->CheckNow();
                break;
            case ce::frontend::UpdateCommand::ToggleAuto:
                updater->ToggleAuto();
                break;
            case ce::frontend::UpdateCommand::ToggleChannel:
                updater->ToggleChannel();
                break;
            case ce::frontend::UpdateCommand::ToggleAutoInstall:
                updater->ToggleAutoInstall();
                break;
        }
    };
    trayCallbacks.log = [](int32_t level, const char* message) {
        FrontendLogSink().Write(static_cast<ghostframe::LogLevel>(level), message);
    };
    auto tray = std::make_unique<TrayIcon>(hInstance, std::move(trayCallbacks));
    PrimeStartupCursor();

    ghostframe::Options options;
    options.clientName = "GhostFrame";
    if (cli.config == ce::frontend::ConfigArgumentStatus::Supplied)
        options.settingsPath = WideToUtf8(settingsFile);
    options.features = CE_FEATURE_GLOBAL_HOTKEYS | CE_FEATURE_DESKTOP_OVERLAY | CE_FEATURE_CRASH_HANDLER |
                       CE_FEATURE_WATCH_SETTINGS | CE_FEATURE_ISOLATED_HELPERS | CE_FEATURE_PROCESS_TUNING;
    const ghostframe::Status created = ghostframe::Runtime::create(options, runtime);
    if (!created) {
        frontendLog.Write(ghostframe::LogLevel::Error, std::string("[Controller] Failed to create the runtime: ") +
                                                        created.message());
        frontendLog.Close();
        tray->Remove();
        if (created.code() == CE_E_BUSY) {
            MessageBoxA(nullptr, "GhostFrame is already running.", "Error", MB_ICONERROR);
        } else if (created.code() == CE_E_PACKAGE) {
            MessageBoxA(nullptr,
                        "GhostFrame cannot run from this folder: its path cannot be expressed in the Windows code "
                        "page and has no 8.3 short name. Install GhostFrame to a folder with Latin characters or "
                        "enable 8.3 names on that volume.",
                        "GhostFrame", MB_ICONERROR);
        }
        return 1;
    }
    frontendLog.Attach(runtime);
    updater = std::make_unique<ce::frontend::Updater>(
        packageDir,
        ce::frontend::Updater::Callbacks{
            [](int32_t level, const char* message) {
                FrontendLogSink().Write(static_cast<ghostframe::LogLevel>(level), message);
            },
            [&](const std::string& title, const std::string& text) {
                if (tray)
                    tray->ShowNotification(title.c_str(), text.c_str());
            },
            [&]() { return recordingNow.load(std::memory_order_acquire); },
            [&]() {
                quitRequested = true;
                if (runtime)
                    (void)runtime.requestShutdown();
            },
        });
    updater->Start();
    g_ConsoleRuntime.store(runtime.raw());
    SetConsoleCtrlHandler(ControllerConsoleHandler, TRUE);

    ui = std::make_unique<ce::ui::GhostFrameUi>(
        hInstance, runtime,
        ce::ui::GhostFrameUi::Callbacks{
            .onOpenCapturesFolder = nullptr,
            .onOpenConfig =
                [&]() {
                    const ce::frontend::OpenResult opened = ce::frontend::OpenForDesktopUser(settingsFile);
                    frontendLog.Write(opened.opened ? ghostframe::LogLevel::Info : ghostframe::LogLevel::Warning,
                                      "[Controller] Open config: " + opened.description);
                },
            .onExitRequested =
                [&]() {
                    quitRequested = true;
                    if (runtime)
                        (void)runtime.requestShutdown();
                },
            .onToast = nullptr,
            .updateReady = [&]() { return updater && updater->UpdateReady(); },
            .updateVersion = [&]() { return updater ? updater->ReadyVersion() : std::string(); },
            .onInstallUpdate =
                [&]() {
                    if (!updater)
                        return;
                    if (recordingNow.load(std::memory_order_acquire)) {
                        if (ui)
                            ui->SyncFromRuntime("Stop the current recording to install the update");
                        return;
                    }
                    updater->InstallReady();
                },
            .onCheckUpdate = [&]() {
                if (updater)
                    updater->CheckNow();
            },
        },
        settingsFile);
    const bool showOverlayOnLaunch =
        !cli.startMinimized && !cli.autoRecordRequested && cli.launchCommand.empty();
    ui->Initialize(showOverlayOnLaunch);

    ce::frontend::AutoRecordScript autoRecord =
        cli.autoRecordRequested ? ce::frontend::AutoRecordScript(cli.autoRecord.delayMs, cli.autoRecord.durationMs)
                                : ce::frontend::AutoRecordScript();
    const HANDLE eventHandle = static_cast<HANDLE>(runtime.eventHandle());
    bool shutdownRequested = false;
    bool runtimeEnded = false;
    bool runtimeFailed = false;
    int32_t lastReadinessState = 0;
    std::string lastReadinessDetail;
    ULONGLONG lastVisibleSyncMs = 0;
    while (!runtimeEnded) {
        DWORD uiRefreshMs = 15000;
        const auto st = runtime.status();
        const bool isLive = st.result && st.value.recording_state == CE_RECORDING_LIVE;
        recordingNow.store(st.result && (st.value.recording_state == CE_RECORDING_STARTING ||
                                         st.value.recording_state == CE_RECORDING_LIVE),
                           std::memory_order_release);
        ce_readiness_info_t readiness{};
        const bool hasReadiness = static_cast<bool>(runtime.readiness(readiness));
        if (ui && (isLive || ui->IsOverlayVisible())) {
            const bool initializing = hasReadiness && readiness.state == CE_READINESS_INITIALIZING;
            uiRefreshMs = isLive ? 500 : (initializing ? 250 : 1500);
            const ULONGLONG nowMs = GetTickCount64();
            const bool readinessChanged =
                hasReadiness && (readiness.state != lastReadinessState || lastReadinessDetail != readiness.detail);
            if (isLive || readinessChanged || (nowMs - lastVisibleSyncMs) >= 1500) {
                if (hasReadiness) {
                    lastReadinessState = readiness.state;
                    lastReadinessDetail = readiness.detail;
                }
                lastVisibleSyncMs = nowMs;
                ui->SyncFromRuntime();
            }
        }
        const DWORD waitMs = (std::min<DWORD>)(uiRefreshMs, autoRecord.WaitMs(GetTickCount64()));
        MsgWaitForMultipleObjectsEx(1, &eventHandle, waitMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);

        for (;;) {
            ghostframe::Event event;
            if (!runtime.nextEvent(std::chrono::milliseconds(0), event))
                break;
            const ce_event_t* raw = event.raw();
            switch (event.type()) {
                case CE_EVENT_RUNTIME_STATE: {
                    const int32_t state = raw->data.runtime.state;
                    autoRecord.OnRuntimeState(state, GetTickCount64());
                    if (state == CE_RUNTIME_READY) {
                        setup.OnReady(runtime);
                        if (!cli.launchCommand.empty()) {
                            frontendLog.Write(ghostframe::LogLevel::Info,
                                              "[Controller] Launching deferred game: " + cli.launchCommand);
                            const ghostframe::Status launched = runtime.launch(cli.launchCommand);
                            if (!launched)
                                frontendLog.Write(ghostframe::LogLevel::Error,
                                                  std::string("[Controller] Deferred game launch refused: ") +
                                                      launched.message());
                        }
                        if (cli.autoRecordRequested)
                            frontendLog.Write(ghostframe::LogLevel::Info,
                                              "[Controller] Auto-record enabled: delay=" +
                                                  std::to_string(cli.autoRecord.delayMs) + "ms, duration=" +
                                                  std::to_string(cli.autoRecord.durationMs) + "ms");
                        PrimeStartupCursor();
                    } else if (state == CE_RUNTIME_STOPPED || state == CE_RUNTIME_FAILED) {
                        runtimeFailed = state == CE_RUNTIME_FAILED;
                        runtimeEnded = true;
                    }
                    break;
                }
                case CE_EVENT_RECORDING_STATE: {
                    const int32_t state = raw->data.recording.state;
                    recordingNow.store(state == CE_RECORDING_STARTING || state == CE_RECORDING_LIVE,
                                       std::memory_order_release);
                    tray->SetRecordingState(state == CE_RECORDING_STARTING || state == CE_RECORDING_LIVE);
                    if (autoRecord.OnRecordingState(state, raw->data.recording.failure))
                        frontendLog.Write(ghostframe::LogLevel::Error,
                                          "[Controller] Auto-record disabled after a recording-integrity failure");
                    if (ui)
                        ui->SyncFromRuntime();
                    break;
                }
                case CE_EVENT_HOTKEY:
                    if (ui)
                        ui->HandleHotkey(raw->data.hotkey.action);
                    break;
                case CE_EVENT_RECORDING_FINALIZED: {
                    const char* outPath = raw->data.finalized.output_path ? raw->data.finalized.output_path : "";
                    if (ui)
                        ui->HandleFinalized(outPath, raw->status == CE_OK, raw->message);
                    break;
                }
                case CE_EVENT_SCREENSHOT: {
                    const char* shotPath = (raw->data.screenshot.path_count > 0 && raw->data.screenshot.paths)
                                               ? raw->data.screenshot.paths[0]
                                               : "";
                    if (ui)
                        ui->HandleScreenshot(raw->status == CE_OK, shotPath);
                    break;
                }
                case CE_EVENT_SETTINGS_CHANGED:
                    if (ui)
                        ui->SyncFromRuntime();
                    break;
                case CE_EVENT_RECORDING_RECOVERED: {
                    const char* path = raw->data.finalized.output_path ? raw->data.finalized.output_path : "";
                    const std::u8string leaf =
                        std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path))).filename().u8string();
                    const std::string fileName(reinterpret_cast<const char*>(leaf.data()), leaf.size());
                    frontendLog.Write(ghostframe::LogLevel::Info,
                                      "[Controller] Recovered an interrupted recording: " + fileName);
                    tray->ShowNotification("GhostFrame",
                                           ("Recovered an interrupted recording: " + fileName).c_str());
                    break;
                }
                case CE_EVENT_COMMAND_COMPLETED:
                    (void)setup.Completed(runtime, event.request(), event.status().code(), raw->message);
                    autoRecord.OnCommandCompleted(event.request(), event.status().code());
                    break;
                default:
                    break;
            }
        }

        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quitRequested = true;
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        const AutoRecordStep step = autoRecord.Poll(GetTickCount64());
        if (step == AutoRecordStep::ToggleRecording) {
            frontendLog.Write(ghostframe::LogLevel::Info,
                              autoRecord.RecordingRequested() ? "[Controller] Auto-record: stopping recording..."
                                                              : "[Controller] Auto-record: starting recording...");
            ce_request_t request = 0;
            if (runtime.toggleRecording(ghostframe::Mode::Video, "auto-record", &request))
                autoRecord.OnToggleIssued(request);
            else
                autoRecord.OnToggleRejected();
        } else if (step == AutoRecordStep::RequestShutdown) {
            quitRequested = true;
        }

        if (quitRequested && !shutdownRequested) {
            shutdownRequested = true;
            tray->StartShutdownAnimation();
            (void)runtime.requestShutdown();
        }
    }

    if (updater)
        updater->Stop();
    g_ConsoleRuntime.store(nullptr);
    (void)runtime.setHotkeyCaptureActive(false);
    if (ui) {
        ui->Shutdown();
        ui.reset();
    }
    tray->StartShutdownAnimation();
    frontendLog.Write(ghostframe::LogLevel::Info, "[Controller] Exiting");
    frontendLog.Close();
    const ghostframe::Status destroyed = runtime.destroy();
    if (!destroyed)
        frontendLog.Write(ghostframe::LogLevel::Error,
                          std::string("[Controller] Runtime destroy failed: ") + destroyed.message());
    tray->Remove();
    tray.reset();
    return runtimeFailed ? 1 : 0;
}
