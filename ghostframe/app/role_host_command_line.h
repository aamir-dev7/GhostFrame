#pragma once

#include <cstring>
#include <string_view>

namespace ce::role_host {

inline const char* CommandLineTail(const char* commandLine) {
    if (!commandLine)
        return "";
    const char* cursor = commandLine;
    if (*cursor == '"') {
        ++cursor;
        while (*cursor && *cursor != '"')
            ++cursor;
        if (*cursor == '"')
            ++cursor;
    } else {
        while (*cursor && *cursor != ' ' && *cursor != '\t')
            ++cursor;
    }
    while (*cursor == ' ' || *cursor == '\t')
        ++cursor;
    return cursor;
}

inline bool IsClientHelperLaunch(const char* tail) {
    if (!tail)
        return false;
    const std::string_view text(tail);
    const std::string_view first = text.substr(0, text.find_first_of(" \t"));
    constexpr std::string_view kCommands[] = {"--mode=inject",   "--mode=media",      "--mode=logger",
                                              "--mode=sensors",  "--ce-setup",        "--process-loopback-worker",
                                              "--sensor-bridge", "--install-pawnio", "--uninstall-pawnio"};
    for (const std::string_view command : kCommands) {
        if (first == command)
            return true;
    }
    return false;
}

}
