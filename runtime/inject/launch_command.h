#pragma once

#include <string>
#include <string_view>

namespace ce::runtime {

struct LaunchCommand {
    std::string rawCommandLine;
    std::string executablePath;
    std::string workingDirectory;
    std::string fileName;
};

bool ParseLaunchCommand(std::string_view command, LaunchCommand* outCommand);

bool LooksLikeGameExecutable(std::string_view fileName);

bool Utf8ToWide(std::string_view utf8, std::wstring* outWide);
bool WideToUtf8(std::wstring_view wide, std::string* outUtf8);

}
