#pragma once

#include "mediaengine/engine/mediaengine_abi.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace ce::media {

const char* RecoveryOutcomeName(RecoveryOutcome outcome);

struct RecoveryReport {
    RecoveryOutcome outcome = RecoveryOutcome::kFailed;
    std::filesystem::path output;
    uint32_t streams = 0;
    int64_t endUs = 0;
    int64_t longestTailUs = 0;
    std::string detail;
};

RecoveryReport RecoverInterruptedRecording(const std::filesystem::path& staging,
                                           const volatile long* cancel = nullptr,
                                           const std::filesystem::path& spoolDirectory = {});

}
