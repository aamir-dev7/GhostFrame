#pragma once

#include "include/ghostframe/ghostframe.h"

#include <windows.h>

#include <optional>
#include <string>

namespace ce::capi {

struct PackageLayout {
    std::wstring roleHost;
    std::wstring packageDir;
    std::string configPath;
    std::wstring configPathWide;
    std::string logsRoot;
    HMODULE windowModule = nullptr;
};

ce_status_t ResolvePackage(const std::optional<std::string>& packageDir, const std::optional<std::string>& settingsPath,
                           uint32_t features, PackageLayout& out, const char** reason = nullptr);

}
