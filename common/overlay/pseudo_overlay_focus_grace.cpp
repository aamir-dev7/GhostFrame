#include "pseudo_overlay_focus_grace.h"

#include <algorithm>

namespace ce::pseudo_overlay {

namespace {

bool IsUnsetTick(uint64_t tickMs) {
    return tickMs == 0;
}

}

FocusGraceDecision ComputeFocusGraceDecision(uint64_t nowMs, uint64_t lastAcquireTickMs, uint32_t lastAcquirePid,
                                             uint32_t currentPid, bool hadForegroundTarget, bool currentHadTarget,
                                             bool prevGraceActive, uint32_t graceMs, bool recordingStateChanged) {
    FocusGraceDecision out;
    const uint32_t effectiveGraceMs = (graceMs > 10000u) ? 10000u : graceMs;
    out.graceMs = effectiveGraceMs;

    if (effectiveGraceMs == 0) {
        out.suppressVisibleOverlay = false;
        out.justStartedGrace = false;
        out.justEndedGrace = false;
        out.graceActive = false;
        return out;
    }

    if (!currentHadTarget) {
        out.suppressVisibleOverlay = false;
        out.justStartedGrace = false;
        out.justEndedGrace = false;
        out.graceActive = false;
        return out;
    }

    const bool pidChanged = (lastAcquirePid != 0) && (lastAcquirePid != currentPid);
    const bool isTransition =
        IsUnsetTick(lastAcquireTickMs) || pidChanged || (!hadForegroundTarget && currentHadTarget);

    if (isTransition) {
        out.justStartedGrace = true;
        out.suppressVisibleOverlay = IsUnsetTick(lastAcquireTickMs);
        out.justEndedGrace = false;
        out.graceActive = !IsUnsetTick(lastAcquireTickMs);
        return out;
    }

    if (recordingStateChanged) {
        out.suppressVisibleOverlay = false;
        out.justStartedGrace = false;
        out.justEndedGrace = prevGraceActive;
        out.graceActive = false;
        return out;
    }

    if (IsUnsetTick(lastAcquireTickMs) || nowMs < lastAcquireTickMs) {
        out.suppressVisibleOverlay = false;
        out.justStartedGrace = false;
        out.justEndedGrace = false;
        out.graceActive = false;
        return out;
    }

    const uint64_t elapsed = nowMs - lastAcquireTickMs;
    if (elapsed < effectiveGraceMs) {
        out.suppressVisibleOverlay = true;
        out.justStartedGrace = false;
        out.justEndedGrace = false;
        out.graceActive = true;
        return out;
    }

    out.suppressVisibleOverlay = false;
    out.justStartedGrace = false;
    out.justEndedGrace = prevGraceActive;
    out.graceActive = false;
    return out;
}

bool ShouldSuppressPseudoOverlayForFocusGrace(uint64_t nowMs, uint64_t lastAcquireTickMs, uint32_t lastAcquirePid,
                                              uint32_t currentPid, bool hadForegroundTarget, bool currentHadTarget,
                                              bool prevGraceActive, uint32_t graceMs, bool recordingStateChanged) {
    return ComputeFocusGraceDecision(nowMs, lastAcquireTickMs, lastAcquirePid, currentPid, hadForegroundTarget,
                                     currentHadTarget, prevGraceActive, graceMs, recordingStateChanged)
        .suppressVisibleOverlay;
}

}
