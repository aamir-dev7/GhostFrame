#pragma once

#include "common/ipc/media_finalization.h"
#include "common/logging/logging.h"
#include "runtime/children/child_process_lifecycle.h"
#include "runtime/children/host_children.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace ce::runtime::detail {

class MediaFinalizations {
public:
    void Adopt(ChildToken process, std::unique_ptr<ce::media_result::ResultSlot> slot) {
        entries_.insert_or_assign(process, Entry{std::move(slot), 0, false});
    }

    void Retire(ChildToken process, uint64_t recordingRequest) {
        const auto it = entries_.find(process);
        if (it == entries_.end())
            return;
        it->second.recordingRequest = recordingRequest;
        it->second.retired = true;
    }

    void Closing(ChildToken process, uint32_t exitCode) {
        const auto it = entries_.find(process);
        if (it == entries_.end())
            return;
        if (it->second.retired) {
            ce::media_result::Result published;
            const bool hasResult = it->second.slot && it->second.slot->Read(published);
            FinalizedMedia finalized;
            finalized.recordingRequest = it->second.recordingRequest;
            finalized.resolution = ce::media_result::Resolve(exitCode, hasResult ? &published : nullptr);
            LogFinalized(finalized, exitCode);
            finalized_.push_back(std::move(finalized));
        }
        entries_.erase(it);
    }

    size_t Tracked() const {
        return entries_.size();
    }

    std::vector<FinalizedMedia> Take() {
        std::vector<FinalizedMedia> taken;
        taken.swap(finalized_);
        return taken;
    }

private:
    struct Entry {
        std::unique_ptr<ce::media_result::ResultSlot> slot;
        uint64_t recordingRequest = 0;
        bool retired = false;
    };

    static void LogFinalized(const FinalizedMedia& finalized, uint32_t exitCode) {
        const ce::media_result::Result& result = finalized.resolution.result;
        LogInfo("[Runtime] recording request=%llu finalized result=%s files=%zu exitCode=0x%08X",
                static_cast<unsigned long long>(finalized.recordingRequest),
                ce::media_result::StatusName(result.status), result.paths.size(), exitCode);
        if (finalized.resolution.statusDisagreed)
            LogWarn("[Runtime] recording request=%llu result channels disagree (slot=%s exitCode=0x%08X)",
                    static_cast<unsigned long long>(finalized.recordingRequest),
                    ce::media_result::StatusName(result.status), exitCode);
    }

    std::map<ChildToken, Entry> entries_;
    std::vector<FinalizedMedia> finalized_;
};

}
