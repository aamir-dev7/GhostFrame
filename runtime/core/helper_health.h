#pragma once

#include "include/ghostframe/ghostframe_draft.h"

#include <cstdint>

namespace ce::engine {

enum class HelperHealth : uint8_t {
    kDown,
    kUp,
    kLost,
};

struct HelperStep {
    HelperHealth health = HelperHealth::kDown;
    int32_t event = 0;
};

inline HelperStep StepHelper(HelperHealth health, bool ready, bool wanted) {
    if (ready) {
        if (health == HelperHealth::kUp)
            return {HelperHealth::kUp, 0};
        return {HelperHealth::kUp, health == HelperHealth::kLost ? CE_HELPER_STATE_RECOVERED : CE_HELPER_STATE_READY};
    }
    if (!wanted)
        return {HelperHealth::kDown, 0};
    if (health == HelperHealth::kUp)
        return {HelperHealth::kLost, CE_HELPER_STATE_LOST};
    return {health, 0};
}

}
