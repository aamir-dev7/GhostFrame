#pragma once

#include <filesystem>
#include <string>

namespace ce::crash_symbols {

inline constexpr const wchar_t* kSymbolStoreDirName = L"symbol_store";

struct PlaceResult {
    bool placed = false;
    bool linked = false;
    bool alreadyPresent = false;
};

PlaceResult PlaceArtifact(const std::filesystem::path& source, const std::filesystem::path& destination,
                          const std::filesystem::path& storeDir);

size_t PruneUnreferencedStoreFiles(const std::filesystem::path& storeDir);

unsigned long QueryLinkCount(const std::filesystem::path& file);

inline std::filesystem::path StoreDirForLogsRoot(const std::filesystem::path& logsRoot) {
    return logsRoot / kSymbolStoreDirName;
}

}
