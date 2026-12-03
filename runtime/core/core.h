#pragma once

#include "include/ghostframe/ghostframe_draft.h"
#include "runtime/core/settings_reader.h"
#include "runtime/settings/settings_store.h"

#include <windows.h>

#include "runtime/platform/setup_actions.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

enum class RecordingStartIntent : uint8_t;

namespace ce::engine {

class EventQueue;

struct RuntimeOptions {
    std::string configPath;
    std::wstring configPathWide;
    std::wstring roleHost;
    std::wstring packageDir;
    std::string logsRoot;
    HINSTANCE windowModule = nullptr;
    uint32_t features = 0;
    bool startMediaWithRuntime = false;
    int64_t clientStartUs = 0;
    int64_t clientUiUs = 0;
};

enum class CommandKind : uint8_t {
    StartRecording,
    StopRecording,
    ToggleRecording,
    ToggleOverlay,
    ToggleBenchmark,
    TakeScreenshot,
    TakeRegionScreenshot,
    LaunchTarget,
    CommitSettings,
    Setup,
    SetHotkeyCapture,
    AddManualGame,
    RemoveManualGame,
    SetCaptureMode,
    SelectGameTarget,
};

struct Command {
    CommandKind kind = CommandKind::ToggleRecording;
    int32_t mode = CE_MODE_VIDEO;
    std::string text;
    std::vector<ce::runtime::SettingsEdit> edits;
    uint64_t baseRevision = 0;
    int32_t setupAction = 0;
    int32_t regionX = 0;
    int32_t regionY = 0;
    int32_t regionW = 0;
    int32_t regionH = 0;
    uint32_t targetPid = 0;
    bool hotkeyCaptureActive = false;
};

struct Admission {
    ce_status_t status = CE_OK;
    uint64_t request = 0;
};

inline constexpr uint32_t kRecordingFailureGeneric = 1;
inline constexpr uint32_t kRecordingFailureIntegrity = 2;

struct StatusSnapshot {
    int32_t runtimeState = CE_RUNTIME_STARTING;
    int32_t recordingState = CE_RECORDING_IDLE;
    int32_t recordingMode = 0;
    uint64_t recordingId = 0;
    uint32_t helpersReady = 0;
    uint32_t finalizingCount = 0;
    uint64_t settingsRevision = 0;
    uint64_t publication = 0;
};

struct ReadinessSnapshot {
    int32_t state = CE_READINESS_INITIALIZING;
    bool encoderReady = false;
    bool captureReady = false;
    std::string encoderName;
    std::string detail = "Setting up recorder...";
    std::string captureMode = "desktop";
    std::string targetExe;
    uint32_t targetPid = 0;
};

class Runtime {
public:
    static std::unique_ptr<Runtime> Create(const RuntimeOptions& options, ce_status_t* status = nullptr);
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    Admission Submit(Command command);
    StatusSnapshot Status() const;
    ReadinessSnapshot Readiness() const;
    ce_status_t SetHotkeyCaptureActive(bool active);
    bool SetupState(ce::runtime::SetupStatus& out) const;
    EventQueue& Events();
    void RequestShutdown();
    bool WaitStopped(uint32_t timeoutMs);
    const SettingsReader& Settings() const;

    class Impl;

private:
    friend class RuntimeFactory;
    explicit Runtime(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}
