#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "common/logging/logging.h"

namespace display_timing_vrr_override {

class Monitor {
public:
    static constexpr std::size_t kProcessCapacity = 16;

    bool Observe(uint32_t processId) {
        ++overrides_;
        for (std::size_t i = 0; i < seenCount_; ++i) {
            if (seen_[i] == processId)
                return false;
        }
        if (seenCount_ < kProcessCapacity) {
            seen_[seenCount_++] = processId;
        } else {
            seen_[nextEviction_] = processId;
            nextEviction_ = (nextEviction_ + 1) % kProcessCapacity;
        }
        ++processes_;
        return true;
    }

    uint64_t overrides() const { return overrides_; }
    uint64_t processes() const { return processes_; }

private:
    std::array<uint32_t, kProcessCapacity> seen_{};
    std::size_t seenCount_ = 0;
    std::size_t nextEviction_ = 0;
    uint64_t overrides_ = 0;
    uint64_t processes_ = 0;
};

inline void LogVrrSyncIntervalOverride(uint32_t processId, uint32_t newSyncInterval) {
    LogWarn("[DisplayTiming] Windows replaces SyncInterval=1 with %u on the presents of PID %u: the \"Variable refresh "
            "rate\" graphics setting is on and the display runs variable refresh. V-Sync, vsync_mode=fifo included, "
            "then no longer holds frames back - each refresh shows the newest frame and, above the display's maximum "
            "refresh rate, the frames in between are dropped unshown. Queued V-Sync needs that Windows setting off "
            "(Settings > System > Display > Graphics), or a frame-rate cap below the refresh rate. Said once per "
            "process; counted as vrrSyncOverrides=",
            static_cast<unsigned>(newSyncInterval), static_cast<unsigned>(processId));
}

}
