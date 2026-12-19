#pragma once

// Reads and writes the encoder capacity cache file. Kept apart from
// encoder_capacity_policy.h (pure logic) so tests can pin the decisions
// without touching the filesystem.

#include <windows.h>

#include <shlobj.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "common/capture/encoder_capacity_policy.h"

namespace ce::capture {

inline std::filesystem::path CapacityCachePath() {
    std::filesystem::path directory;
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known))) {
        directory = std::filesystem::path(known) / L"GhostFrame";
        CoTaskMemFree(known);
    } else {
        char tempPath[MAX_PATH];
        if (GetTempPathA(MAX_PATH, tempPath))
            directory = std::filesystem::path(tempPath) / "GhostFrame";
        else
            directory = std::filesystem::path("GhostFrame");
    }
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    return directory / "encoder_capacity.ini";
}

inline bool LoadCapacityCache(std::vector<EncoderCapacityEntry>& out) {
    std::ifstream file(CapacityCachePath(), std::ios::binary);
    if (!file)
        return false;
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return ParseCapacityCache(text, out);
}

inline bool SaveCapacityCache(const std::vector<EncoderCapacityEntry>& entries) {
    std::error_code ec;
    const std::filesystem::path path = CapacityCachePath();
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
        return false;
    file << SerializeCapacityCache(entries);
    return static_cast<bool>(file);
}

}  // namespace ce::capture
