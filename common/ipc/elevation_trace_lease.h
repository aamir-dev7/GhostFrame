#pragma once

#include <cstdint>

#include "elevation_protocol.h"

namespace ce::elevation {

template <typename Acquire, typename Query, typename Release>
bool AcquireProcessTraceLease(Acquire acquire, Query query, Release release) {
    if (!acquire())
        return false;
    Capabilities capabilities;
    if (query(capabilities) && (capabilities.features & kProcessStartTraceCapability) != 0)
        return true;
    release();
    return false;
}

class TraceLeaseCounter {
public:
    struct AcquirePlan {
        bool startSession = false;
        bool enableDisplay = false;
    };
    struct ReleasePlan {
        bool disableDisplay = false;
        bool stopSession = false;
    };

    AcquirePlan PlanAcquire(bool display) const {
        return AcquirePlan{users_ == 0, display && displayUsers_ == 0};
    }
    void CommitAcquire(bool display) {
        ++users_;
        if (display)
            ++displayUsers_;
    }
    ReleasePlan Release(bool display) {
        ReleasePlan plan;
        if (display ? displayUsers_ == 0 : users_ == displayUsers_)
            return plan;
        const bool lastDisplay = display && --displayUsers_ == 0;
        plan.stopSession = --users_ == 0;
        plan.disableDisplay = lastDisplay && !plan.stopSession;
        return plan;
    }
    void Reset() {
        users_ = 0;
        displayUsers_ = 0;
    }
    uint32_t users() const { return users_; }
    uint32_t displayUsers() const { return displayUsers_; }

private:
    uint32_t users_ = 0;
    uint32_t displayUsers_ = 0;
};

}
