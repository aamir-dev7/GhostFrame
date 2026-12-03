#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ce::frontend {

struct AutoRecordOptions {
    uint32_t delayMs = 0;
    uint32_t durationMs = 0;
};

enum class ConfigArgumentStatus { Missing, Supplied, Invalid };

struct FrontendOptions {
    bool listMonitors = false;
    bool startMinimized = false;
    bool autoRecordRequested = false;
    AutoRecordOptions autoRecord;
    std::string launchCommand;
    uint32_t restartFromPid = 0;
    ConfigArgumentStatus config = ConfigArgumentStatus::Missing;
    std::wstring configPath;
    std::vector<std::string> warnings;

    bool SkipsElevationBootstrap() const {
        return listMonitors;
    }
};

FrontendOptions ParseCommandLine(std::wstring_view fullCommandLine);

FrontendOptions ParseCommandLine(const std::vector<std::wstring>& argv, std::wstring_view arguments,
                                 std::wstring_view fullCommandLine);

std::wstring_view ArgumentsAfterProgramName(std::wstring_view fullCommandLine);

}
