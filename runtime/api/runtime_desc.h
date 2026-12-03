#pragma once

#include "include/ghostframe/ghostframe.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ce::capi {

inline constexpr uint32_t kRuntimeDescBaseSize = 48;
static_assert(sizeof(ce_runtime_desc_t) == kRuntimeDescBaseSize, "append-only: bump the minor, not this size");

inline constexpr uint32_t kKnownFeatures =
    CE_FEATURE_GLOBAL_HOTKEYS | CE_FEATURE_DESKTOP_OVERLAY | CE_FEATURE_CRASH_HANDLER | CE_FEATURE_WATCH_SETTINGS |
    CE_FEATURE_ISOLATED_HELPERS | CE_FEATURE_PROCESS_TUNING | CE_FEATURE_SELF_ROLE_HOST;
inline constexpr size_t kMaxPathBytes = 98304;
inline constexpr size_t kMaxClientNameBytes = 256;

ce_status_t CheckApiVersion(uint32_t clientVersion, uint32_t runtimeVersion = CE_API_VERSION);

bool IsValidUtf8(std::string_view text);

struct RuntimeDescCopy {
    uint32_t apiVersion = 0;
    uint32_t features = 0;
    std::optional<std::string> packageDir;
    std::optional<std::string> dataDir;
    std::optional<std::string> settingsPath;
    std::string clientName;
};

ce_status_t ValidateRuntimeDesc(const ce_runtime_desc_t* desc, RuntimeDescCopy* out, const char** reason = nullptr);

}
