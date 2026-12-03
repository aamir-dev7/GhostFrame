#include "target_launcher.h"

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "common/logging/logging.h"
#include "launch_command.h"

namespace ce::runtime {

TargetLauncher::TargetLauncher(std::unique_ptr<TargetInjector> injector) : injector_(std::move(injector)) {}

TargetLauncher::~TargetLauncher() = default;

LaunchResult TargetLauncher::Launch(std::string_view commandLine) {
    LaunchResult result;
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};

    LaunchCommand launchCommand = {};
    if (!ParseLaunchCommand(commandLine, &launchCommand)) {
        LogError("[Launcher] Failed to parse launch command: %s", std::string(commandLine).c_str());
        result.error = ERROR_INVALID_PARAMETER;
        return result;
    }

    std::wstring widePath;
    std::wstring wideWorkingDirectory;
    std::wstring wideCommandLine;
    if (!Utf8ToWide(launchCommand.executablePath, &widePath) ||
        !Utf8ToWide(launchCommand.workingDirectory, &wideWorkingDirectory) ||
        !Utf8ToWide(launchCommand.rawCommandLine, &wideCommandLine)) {
        LogError("[Launcher] Launch command is not valid UTF-8: %s", launchCommand.rawCommandLine.c_str());
        result.error = ERROR_NO_UNICODE_TRANSLATION;
        return result;
    }

    std::vector<wchar_t> commandLineBuffer(wideCommandLine.begin(), wideCommandLine.end());
    commandLineBuffer.push_back(L'\0');
    LPWSTR mutableCommandLine = commandLineBuffer.data();
    LPCWSTR workingDir = wideWorkingDirectory.empty() ? NULL : wideWorkingDirectory.c_str();

    const std::wstring& cleanPath = widePath;

    bool looksLikeGame = LooksLikeGameExecutable(launchCommand.fileName);
    bool looksLikeLauncher = !looksLikeGame;

    if (looksLikeLauncher) {
        LogInfo("[Launcher] Detected launcher (not game): %s - Starting normally",
                launchCommand.rawCommandLine.c_str());

        if (CreateProcessW(cleanPath.c_str(), mutableCommandLine, NULL, NULL, FALSE, 0, NULL, workingDir, &si, &pi)) {
            LogInfo("[Launcher] Launcher started (PID: %lu). WMI will catch the game.", pi.dwProcessId);
            result.started = true;
            result.processId = pi.dwProcessId;
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        } else {
            result.error = GetLastError();
            LogError("[Launcher] Failed to start launcher: %lu", static_cast<unsigned long>(result.error));
        }
    } else {
        result.kind = LaunchKind::Game;
        LogInfo("[Launcher] Detected game: %s - Launching Suspended", launchCommand.rawCommandLine.c_str());

        if (CreateProcessW(cleanPath.c_str(), mutableCommandLine, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, workingDir,
                           &si, &pi)) {
            result.started = true;
            result.processId = pi.dwProcessId;
            LogInfo(
                "[Launcher] Process Created (PID: %lu). Attempting early APC "
                "injection...",
                pi.dwProcessId);

            {
                bool injected = injector_ && injector_->InjectEarly(pi.dwProcessId, pi.hThread);

                if (injected) {
                    LogInfo("[Launcher] Early APC injection successful. Resuming thread.");
                    ResumeThread(pi.hThread);
                    result.injection = LaunchInjection::EarlyApc;
                } else {
                    LogInfo(
                        "[Launcher] APC injection failed, falling back to "
                        "CreateRemoteThread...");
                    ResumeThread(pi.hThread);

                    if (injector_ && injector_->InjectResumed(pi.dwProcessId, launchCommand.fileName)) {
                        LogInfo("[Launcher] Fallback injection successful.");
                        result.injection = LaunchInjection::Fallback;
                    } else {
                        LogError(
                            "[Launcher] Fallback injection FAILED. Game running without "
                            "hooks.");
                        result.injection = LaunchInjection::Failed;
                    }
                }
            }

            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        } else {
            result.error = GetLastError();
            LogError("[Launcher] Failed to CreateProcess: %lu", static_cast<unsigned long>(result.error));
        }
    }
    return result;
}

}
