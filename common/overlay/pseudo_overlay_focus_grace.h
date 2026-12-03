#pragma once

#include <cstdint>

namespace ce::pseudo_overlay {

struct FocusGraceDecision {
    bool suppressVisibleOverlay = false;
    bool justStartedGrace = false;
    bool justEndedGrace = false;
    bool graceActive = false;
    uint32_t graceMs = 0;
};

FocusGraceDecision ComputeFocusGraceDecision(uint64_t nowMs, uint64_t lastAcquireTickMs, uint32_t lastAcquirePid,
                                             uint32_t currentPid, bool hadForegroundTarget, bool currentHadTarget,
                                             bool prevGraceActive, uint32_t graceMs, bool recordingStateChanged);

bool ShouldSuppressPseudoOverlayForFocusGrace(uint64_t nowMs, uint64_t lastAcquireTickMs, uint32_t lastAcquirePid,
                                              uint32_t currentPid, bool hadForegroundTarget, bool currentHadTarget,
                                              bool prevGraceActive, uint32_t graceMs, bool recordingStateChanged);

}
