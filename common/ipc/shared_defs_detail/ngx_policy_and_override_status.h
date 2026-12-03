#pragma once

#include <cstdint>

inline constexpr uint8_t kNgxOtaModeDefault = 0;
inline constexpr uint8_t kNgxOtaModeOff = 1;
inline constexpr uint8_t kNgxOtaModeOn = 2;

inline constexpr bool IsNgxOtaMode(uint8_t value) {
    return value <= kNgxOtaModeOn;
}

inline constexpr uint8_t kNgxLogLevelDefault = 0;
inline constexpr uint8_t kNgxLogLevelOff = 1;
inline constexpr uint8_t kNgxLogLevelOn = 2;
inline constexpr uint8_t kNgxLogLevelVerbose = 3;

inline constexpr bool IsNgxLogLevel(uint8_t value) {
    return value <= kNgxLogLevelVerbose;
}

inline constexpr const char* NgxLogLevelEnvironmentValue(uint8_t level) {
    return level == kNgxLogLevelOff       ? "0"
           : level == kNgxLogLevelOn      ? "1"
           : level == kNgxLogLevelVerbose ? "2"
                                          : nullptr;
}

inline constexpr uint32_t kRuntimeOverrideRefusalNone = 0;
inline constexpr uint32_t kRuntimeOverrideRefusalForeignStreamlineCore = 1;
inline constexpr uint32_t kRuntimeOverrideRefusalGenerationMismatch = 2;
inline constexpr uint32_t kRuntimeOverrideRefusalDuplicateModule = 3;
inline constexpr uint32_t kRuntimeOverrideRefusalNgxOtaForcedOn = 4;

inline constexpr const char* RuntimeOverrideRefusalText(uint32_t reason) {
    return reason == kRuntimeOverrideRefusalForeignStreamlineCore
               ? "the game's Streamline runtime had already resolved its core (sl.common) from another location, "
                 "so redirecting the remaining plugins would build a version-mixed Streamline stack"
           : reason == kRuntimeOverrideRefusalGenerationMismatch
               ? "the configured runtime speaks a different Streamline generation than this process uses"
           : reason == kRuntimeOverrideRefusalDuplicateModule
               ? "the module was already loaded from a different file, so redirecting would map a second instance "
                 "of a process-global runtime"
           : reason == kRuntimeOverrideRefusalNgxOtaForcedOn
               ? "ngx_ota=on stands the configured DLL overrides down on purpose so the driver's OTA files load"
               : "";
}
