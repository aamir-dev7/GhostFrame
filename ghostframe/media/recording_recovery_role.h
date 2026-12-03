#pragma once

#include "ghostframe/roles/role_entries.h"
#include "common/capture/inflight_journal.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ce::role {

using RecoverOneFn = std::function<int(const std::filesystem::path& staging, std::wstring* output, int64_t* endUs)>;

struct RecoveryPassSummary {
    uint32_t entries = 0;
    uint32_t recovered = 0;
    uint32_t discarded = 0;
    uint32_t keptIncomplete = 0;
    uint32_t writerAlive = 0;
    uint32_t missing = 0;
    uint32_t failed = 0;
    uint32_t canceled = 0;
};

std::vector<RecoveredRecording> RecoverJournalEntries(const ce::capture_output::InFlightJournal& journal,
                                                      const RecoverOneFn& recoverOne, const volatile long* cancel,
                                                      RecoveryPassSummary* summary);

}
