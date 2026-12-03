#include "role_host.h"

#include "main_internal.h"
#include "role_host_command_line.h"

#include "ghostframe/elevation/startup_control.h"
#include "ghostframe/roles/role_entries.h"
#include "common/platform/package_module.h"
#include "common/platform/path_utils.h"

namespace ce::role_host {
namespace {

bool RequestsGameLaunch(const char* commandLine) {
    const std::string_view text(commandLine ? commandLine : "");
    const size_t flag = text.find("--launch");
    if (flag == std::string_view::npos)
        return false;
    size_t value = flag + 8;
    while (value < text.size() && (text[value] == '=' || text[value] == ' '))
        ++value;
    return value < text.size();
}

int RunHelperRole(ProcessMode mode, const char* commandLine) {
    ce::runtime::PackagePathError pathError = ce::runtime::PackagePathError::None;
    const auto paths = ce::runtime::RuntimePackagePaths::FromModule(
        ce::package::PackageModule(), ce::runtime::ReadProcessConfigurationArgument(), pathError);
    if (!paths) {
        OutputDebugStringA("[GhostFrame] Invalid runtime executable/configuration paths\n");
        return 1;
    }
    const bool runtimePathsExact = paths->EncodingExact();
    const std::string& baseDir = paths->Directory();

    ce::runtime::RuntimeConfigurationSession configuration(paths->Configuration());
    if (!configuration.IsReady()) {
        OutputDebugStringA("[GhostFrame] Cannot acquire runtime configuration ownership\n");
        return 1;
    }

    std::string logsRootDir = baseDir + "\\logs";
    SetCrashSymbolStoreRoot(logsRootDir);

    g_SessionDirName = ParseSessionDir(commandLine);
    g_RecordingId = ParseRecordingId(commandLine);

    std::string earlyLogsDir;
    if (!g_SessionDirName.empty()) {
        earlyLogsDir = logsRootDir + "\\" + g_SessionDirName;
    } else {
        earlyLogsDir = logsRootDir;
    }

    if (IsAnyLoggingEnabled(RuntimeConfiguration().logLevel)) {
        CreateDirectoryA(logsRootDir.c_str(), NULL);
        CreateDirectoryA(earlyLogsDir.c_str(), NULL);
        SetCrashDumpDirectory(earlyLogsDir, !g_SessionDirName.empty());
        InstallCrashHandler();
        ce::wer_dump_adoption::PurgeInertGhostFrameLocalDumpsRegistration(logsRootDir);
    } else {
        OutputDebugStringA(
            "[GhostFrame] log_level=none: skipping log directory creation, crash handler, and all debug "
            "machinery\n");
    }

    std::string logsDir = earlyLogsDir;
    const std::string processLogName = GetProcessLogFileName(mode, g_RecordingId, GetCurrentProcessId());
    std::string logPath = logsDir + "\\" + processLogName;
    ce::runtime::SetRuntimeProcessLogPath(logPath);
    if (IsAnyLoggingEnabled(RuntimeConfiguration().logLevel)) {
        CreateDirectoryA(logsDir.c_str(), NULL);
        if (mode == ProcessMode::Media)
            WriteRecordingManifest(logsDir, RuntimeConfiguration(), processLogName);
    }

    if (IsAnyLoggingEnabled(RuntimeConfiguration().logLevel)) {
        Log_Init(logPath, RuntimeConfiguration().logLevel);
        LogInfo("GhostFrame Starting... Version: %s (Built: %s)", GetCaptureVersion(), GetBuildTimestamp());
        if (!runtimePathsExact) {
            LogWarn(
                "[Controller] A runtime or configuration path cannot be expressed in the Windows code page and has no 8.3 "
                "short name; config.ini and logs may not be found. Install GhostFrame to a folder with Latin "
                "characters or enable 8.3 names on that volume");
        }
        LogInfo("Process Mode: %s", mode == ProcessMode::Inject   ? "Inject"
                                    : mode == ProcessMode::Media    ? "Media"
                                    : mode == ProcessMode::Logger   ? "Logger"
                                    : mode == ProcessMode::Sensors  ? "Sensors"
                                                                    : "Unknown");
        const std::wstring host = std::filesystem::path(ce::ansi_path::ModulePathW(nullptr)).filename().wstring();
        const std::wstring package = std::filesystem::path(ce::package::PackageModulePath()).filename().wstring();
        LogInfo("[RoleHost] helper executable=%s package=%s", ce::ansi_path::CompatiblePath(host).c_str(),
                ce::ansi_path::CompatiblePath(package).c_str());
    }

    PROCESS_POWER_THROTTLING_STATE pts = {};
    pts.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pts.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pts.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pts, sizeof(pts));

    std::string crashDir = logsDir;
    if (!RuntimeConfiguration().crashDumpDir.empty()) {
        std::filesystem::path configured = std::filesystem::path(RuntimeConfiguration().crashDumpDir).lexically_normal();
        bool hasParentTraversal = false;
        for (const auto& part : configured) {
            if (part == std::filesystem::path("..")) {
                hasParentTraversal = true;
                break;
            }
        }
        if (!configured.empty() && configured != "." && !configured.is_absolute() && !hasParentTraversal) {
            crashDir = (std::filesystem::path(logsDir) / configured).string();
        }
    }
    if (IsAnyLoggingEnabled(RuntimeConfiguration().logLevel)) {
        SetCrashDumpDirectory(crashDir);
    }

    int result = 0;
    switch (mode) {
        case ProcessMode::Controller:
            break;
        case ProcessMode::Inject:
            result = InjectProcessMain(RuntimeConfiguration());
            break;
        case ProcessMode::Media:
            result = MediaProcessMain(RuntimeConfiguration());
            break;
        case ProcessMode::Logger:
            result = LoggerProcessMain(RuntimeConfiguration());
            break;
        case ProcessMode::Sensors:
            result = SensorProcessMain(RuntimeConfiguration());
            break;
    }

    Log_Shutdown();

    return result;
}

}

std::optional<int> TryRun(const char* commandLine) {
    if (const auto setupResult = ce::startup::TryRunSetup())
        return setupResult;
    if (const std::optional<int> workerResult = TryRunProcessLoopbackWorkerHost())
        return workerResult;

    if (IsDumpHelperCommandLine(commandLine))
        return RunDumpHelperFromCommandLine();

    ProcessMode mode = ParseProcessMode(commandLine);
    if (mode == ProcessMode::Controller || RequestsGameLaunch(commandLine))
        return std::nullopt;
    return RunHelperRole(mode, commandLine);
}

std::optional<int> TryRunForClient() {
    const char* tail = CommandLineTail(GetCommandLineA());
    if (!IsClientHelperLaunch(tail))
        return std::nullopt;
    using SetAwareness = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (const HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        if (const auto set = reinterpret_cast<SetAwareness>(
                GetProcAddress(user32, "SetProcessDpiAwarenessContext")))
            set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
    return TryRun(tail);
}

}

namespace ce::role {

int RunClientHelperLaunch() {
    try {
        const std::optional<int> result = ce::role_host::TryRunForClient();
        return result ? *result : -1;
    } catch (...) {
        OutputDebugStringA("[RoleHost] the client-hosted helper ended with an exception\n");
        return 1;
    }
}

}
