#pragma once

#include "common/config/config.h"

#include <windows.h>

#include <cstddef>
#include <memory>
#include <string>

namespace ce::runtime {

std::string SessionDirectoryName(const SYSTEMTIME& localTime);

void CleanupOldSessionDirs(const std::string& logsRoot, size_t keep = 20);

void WriteSessionManifest(const std::string& sessionDir, const AppConfig& config, bool loggerEnabled,
                          bool sensorEnabled);

std::string CrashDumpDirectory(const std::string& sessionDir, const std::string& configured);

struct DiagnosticsOptions {
    std::string logsRoot;
    bool crashHandler = false;
    bool loggerEnabled = false;
    bool sensorEnabled = false;
};

class DiagnosticsSession {
public:
    static std::unique_ptr<DiagnosticsSession> Open(const DiagnosticsOptions& options, const AppConfig& config);
    DiagnosticsSession(const DiagnosticsSession&) = delete;
    DiagnosticsSession& operator=(const DiagnosticsSession&) = delete;
    ~DiagnosticsSession();

    const std::string& SessionName() const { return name_; }
    const std::string& LogPath() const { return logPath_; }

private:
    DiagnosticsSession() = default;
    std::string name_;
    std::string logPath_;
    bool logOpened_ = false;
};

}
