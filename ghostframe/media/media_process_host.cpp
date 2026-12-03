#include <windows.h>
#include "ghostframe/roles/role_entries.h"
#include "common/platform/package_module.h"
#include "common/config/config.h"
#include "common/ipc/process_ipc.h"
#include "common/ipc/role_context.h"
#include "common/logging/logging.h"
#include "common/platform/ansi_path.h"
#include "common/platform/runtime_package_paths.h"
#include "media_main_internal.h"

namespace {

HANDLE g_consoleStopEvent = nullptr;

BOOL WINAPI MediaConsoleHandler(DWORD ctrlType) {
    LogInfo("[Media] Console event %lu received, shutting down...", ctrlType);
    SetEvent(g_consoleStopEvent);
    return TRUE;
}

}

int MediaProcessMain(const AppConfig& config) {
    Log_SetLevel(config.logLevel);

    g_consoleStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_consoleStopEvent) {
        LogError("[Media] Failed to create the stop event: %lu", GetLastError());
        return 1;
    }
    SetConsoleCtrlHandler(MediaConsoleHandler, TRUE);

    ProcessIPCServer ipc(ProcessMode::Media);
    if (!ipc.Init()) {
        LogError("[Media] Failed to initialize IPC");
        return 1;
    }

    ce::runtime::PackagePathError pathError = ce::runtime::PackagePathError::None;
    const auto paths =
        ce::runtime::RuntimePackagePaths::FromModule(ce::package::PackageModule(),
                                                         ce::runtime::ConfigurationArgument{}, pathError);
    if (!paths) {
        LogError("[Media] Cannot resolve the executable directory reliably (error=%d); refusing ambiguous config path",
                 static_cast<int>(pathError));
        return 1;
    }

    ce::role::RoleContext context;
    context.mode = ProcessMode::Media;
    context.ownsProcess = true;
    context.processTuning = true;
    context.channel = &ipc;
    context.stopEvent = g_consoleStopEvent;
    context.controllerPid = ipc.ControllerPid();
    context.packageDir = ce::ansi_path::ParentDirectoryW(paths->Executable());
    context.roleHostPath = ce::ansi_path::ModulePathW(nullptr);
    context.configPath = paths->Configuration();
    context.recordingId = g_RecordingId;
    context.latencyChannelHandle = ParseInheritedLatencyChannelHandle();
    context.resultSlotHandle = ParseInheritedMediaResultHandle();
    return ce::role::RunMediaRole(context, config);
}
