#include "ghostframe/diagnostics/logger_service.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "ghostframe/roles/role_entries.h"
#include "common/ipc/role_context.h"
#include "common/logging/logging.h"
#include "common/platform/package_module.h"
#include "common/platform/strict_integer_parse.h"

namespace {

HANDLE g_consoleStopEvent = nullptr;

BOOL WINAPI OnConsoleControl(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT || ctrlType == CTRL_CLOSE_EVENT ||
        ctrlType == CTRL_LOGOFF_EVENT || ctrlType == CTRL_SHUTDOWN_EVENT) {
        SetEvent(g_consoleStopEvent);
        return TRUE;
    }
    return FALSE;
}

uint32_t ParseControllerPid() {
    uint32_t controllerPid = 0;
    const char* cmdLine = GetCommandLineA();
    const char* pidArg = strstr(cmdLine, "--parent-pid=");
    if (pidArg) {
        const char* value = pidArg + 13;
        const char* end = value;
        while (*end >= '0' && *end <= '9')
            ++end;
        if ((*end == '\0' || *end == ' ' || *end == '\t') &&
            !ce::TryParseUInt32(std::string_view(value, static_cast<size_t>(end - value)), controllerPid)) {
            controllerPid = 0;
        }
    }
    return controllerPid;
}

std::string PackageLogsDirectory() {
    std::string directory = ce::ansi_path::ModuleDirectoryAnsi(ce::package::PackageModule());
    if (directory.empty())
        return directory;
    char logsDirectory[MAX_PATH];
    const int written = snprintf(logsDirectory, sizeof(logsDirectory), "%s\\logs", directory.c_str());
    if (written <= 0 || written >= static_cast<int>(sizeof(logsDirectory)))
        return directory;
    CreateDirectoryA(logsDirectory, NULL);
    return logsDirectory;
}

}

int LoggerProcessMain(const AppConfig& config) {
    if (!IsAnyLoggingEnabled(config.logLevel)) {
        return 0;
    }
    g_consoleStopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_consoleStopEvent) {
        LogError("[Logger] Cannot create the console stop event (error=%lu)", GetLastError());
        return 1;
    }
    SetConsoleCtrlHandler(OnConsoleControl, TRUE);
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);

    ce::role::RoleContext context;
    context.mode = ProcessMode::Logger;
    context.ownsProcess = true;
    context.controllerPid = ParseControllerPid();
    context.stopEvent = g_consoleStopEvent;
    context.logsRoot = PackageLogsDirectory();
    return ce::role::RunLoggerRole(context, config);
}
