#pragma once

#include <cstddef>
#include <cstdint>

namespace ce::post_process_route {

enum class SkipCause : uint8_t {
    None = 0,
    FocusLossHold,
    FgTransitionCooldown,
    PostSlWarmup,
    PostSlRecent,
};

enum class Outcome : uint8_t {
    Applied = 0,
    AppliedOverlayUnavailable,
    AlreadyApplied,
    CoveredByPostSl,
    CoveredByRuntimeRoute,
    SkippedFocusLossHold,
    SkippedFgTransition,
    SkippedUnclassified,
    SkippedOverlayUnavailable,
    Failed,
    NotReached,
};

constexpr size_t kOutcomeCount = static_cast<size_t>(Outcome::NotReached) + 1;

enum class PassResult : uint8_t { NotRequested = 0, Applied, AlreadyApplied, Failed, Unavailable };

constexpr bool IsGap(Outcome outcome) {
    switch (outcome) {
        case Outcome::SkippedFocusLossHold:
        case Outcome::SkippedFgTransition:
        case Outcome::SkippedUnclassified:
        case Outcome::SkippedOverlayUnavailable:
        case Outcome::Failed:
        case Outcome::NotReached:
            return true;
        default:
            return false;
    }
}

constexpr bool IsCovered(Outcome outcome) {
    return outcome == Outcome::CoveredByPostSl || outcome == Outcome::CoveredByRuntimeRoute;
}

constexpr Outcome ResolveRecordedOutcome(Outcome outcome, bool appliedThisPresent, bool runtimeOwnsPresentation) {
    if (!IsGap(outcome))
        return outcome;
    if (appliedThisPresent)
        return Outcome::AlreadyApplied;
    if (outcome == Outcome::NotReached && runtimeOwnsPresentation)
        return Outcome::CoveredByRuntimeRoute;
    return outcome;
}

constexpr const char* Name(Outcome outcome) {
    switch (outcome) {
        case Outcome::Applied: return "applied";
        case Outcome::AppliedOverlayUnavailable: return "applied-without-overlay";
        case Outcome::AlreadyApplied: return "already-applied";
        case Outcome::CoveredByPostSl: return "covered-by-postsl";
        case Outcome::CoveredByRuntimeRoute: return "covered-by-runtime-route";
        case Outcome::SkippedFocusLossHold: return "focus-loss-hold";
        case Outcome::SkippedFgTransition: return "fg-transition";
        case Outcome::SkippedUnclassified: return "unclassified-skip";
        case Outcome::SkippedOverlayUnavailable: return "overlay-unavailable";
        case Outcome::Failed: return "pass-failed";
        case Outcome::NotReached: return "left-before-decision";
    }
    return "unknown";
}

constexpr Outcome FromPassResult(PassResult result, bool withoutOverlay) {
    switch (result) {
        case PassResult::Applied:
            return withoutOverlay ? Outcome::AppliedOverlayUnavailable : Outcome::Applied;
        case PassResult::AlreadyApplied:
            return Outcome::AlreadyApplied;
        case PassResult::Failed:
        case PassResult::Unavailable:
            return Outcome::Failed;
        case PassResult::NotRequested:
            break;
    }
    return Outcome::Applied;
}

enum class RuntimeRoute : uint8_t {
    PostSl = 0,
    FsrCallback,
    FsrOverlayOutput
};
constexpr size_t kRuntimeRouteCount = 3;

constexpr const char* RouteName(RuntimeRoute route) {
    switch (route) {
        case RuntimeRoute::PostSl: return "postsl";
        case RuntimeRoute::FsrCallback: return "fsr-callback";
        case RuntimeRoute::FsrOverlayOutput: return "fsr-overlay-output";
    }
    return "unknown";
}

struct NormalRouteInputs {
    bool skipOverlayDraw = false;
    SkipCause cause = SkipCause::None;
    bool preSlDrawKeptThroughToggleOn = false;
    bool separateGpuWorkBlocked = false;
};

constexpr bool NormalRouteMayPostProcess(const NormalRouteInputs& in) {
    if (in.separateGpuWorkBlocked)
        return false;
    if (!in.skipOverlayDraw)
        return true;
    return in.preSlDrawKeptThroughToggleOn && in.cause != SkipCause::FocusLossHold;
}

constexpr Outcome ClassifyNormalRouteSkip(const NormalRouteInputs& in) {
    if (in.separateGpuWorkBlocked)
        return Outcome::CoveredByRuntimeRoute;
    switch (in.cause) {
        case SkipCause::PostSlRecent:
        case SkipCause::PostSlWarmup: return Outcome::CoveredByPostSl;
        case SkipCause::FocusLossHold: return Outcome::SkippedFocusLossHold;
        case SkipCause::FgTransitionCooldown: return Outcome::SkippedFgTransition;
        case SkipCause::None: break;
    }
    return Outcome::SkippedUnclassified;
}

struct OverlayUnavailableInputs {
    bool focusLossHold = false;
    bool deviceLost = false;
    bool insideExecuteCommandLists = false;
    bool fgTransitionCooldown = false;
    bool streamlineOffGrace = false;
    bool streamlineFgRunning = false;
    bool fgActive = false;
    bool runtimeOwnsSwapchain = false;
    bool postSlRouteActive = false;
    bool postSlKeepAlive = false;
};

constexpr bool MayPostProcessWithoutOverlay(const OverlayUnavailableInputs& in) {
    return !(in.focusLossHold || in.deviceLost || in.insideExecuteCommandLists || in.fgTransitionCooldown ||
             in.streamlineOffGrace || in.streamlineFgRunning || in.fgActive || in.runtimeOwnsSwapchain ||
             in.postSlRouteActive || in.postSlKeepAlive);
}

struct FsrSuspendOverlayPostProcessInputs {
    bool applyPostProcess = false;
    bool renderOverlay = false;
    bool clearTransparent = false;
};

constexpr bool MayRecordFsrSuspendOverlayPostProcess(const FsrSuspendOverlayPostProcessInputs& in) {
    return in.applyPostProcess && in.renderOverlay && !in.clearTransparent;
}

class FrameLedger {
public:
    static constexpr uint32_t kLoggedRunBurst = 16;
    static constexpr uint32_t kLoggedRunStride = 64;
    static constexpr uint64_t kHeartbeatFrames = 1200;
    static constexpr uint64_t kSummaryFrames = 7200;

    struct Report {
        Outcome outcome = Outcome::Applied;
        bool logRunEnd = false;
        Outcome endedOutcome = Outcome::Applied;
        uint64_t endedFrames = 0;
        uint64_t endedRunIndex = 0;
        bool logHeartbeat = false;
        uint64_t runFrames = 0;
        uint64_t runIndex = 0;
        bool logSummary = false;
    };

    Report Note(Outcome outcome) {
        Report report;
        report.outcome = outcome;
        const bool gap = IsGap(outcome);
        ++totalFrames_;
        ++byOutcome_[static_cast<size_t>(outcome)];
        if (gap) {
            ++gapFrames_;
        } else if (IsCovered(outcome)) {
            ++coveredFrames_;
        } else {
            ++correctedFrames_;
        }

        if (inRun_ && (!gap || outcome != runOutcome_)) {
            report.logRunEnd = runIndex_ <= kLoggedRunBurst || (runIndex_ % kLoggedRunStride) == 0;
            report.endedOutcome = runOutcome_;
            report.endedFrames = runFrames_;
            report.endedRunIndex = runIndex_;
            inRun_ = false;
        }
        if (gap && !inRun_) {
            inRun_ = true;
            runOutcome_ = outcome;
            runFrames_ = 0;
            ++runIndex_;
        }
        if (inRun_) {
            ++runFrames_;
            report.runFrames = runFrames_;
            report.runIndex = runIndex_;
            report.logHeartbeat = (runFrames_ % kHeartbeatFrames) == 0;
        }
        if (totalFrames_ - framesAtLastSummary_ >= kSummaryFrames) {
            framesAtLastSummary_ = totalFrames_;
            report.logSummary = gapFrames_ != gapFramesAtLastSummary_;
            gapFramesAtLastSummary_ = gapFrames_;
        }
        return report;
    }

    uint64_t CorrectedFrames() const { return correctedFrames_; }
    uint64_t CoveredFrames() const { return coveredFrames_; }
    uint64_t GapFrames() const { return gapFrames_; }
    uint64_t GapRuns() const { return runIndex_; }
    uint64_t TotalFrames() const { return totalFrames_; }
    uint64_t OutcomeCount(Outcome outcome) const { return byOutcome_[static_cast<size_t>(outcome)]; }

private:
    uint64_t byOutcome_[kOutcomeCount] = {};
    uint64_t totalFrames_ = 0;
    uint64_t correctedFrames_ = 0;
    uint64_t coveredFrames_ = 0;
    uint64_t gapFrames_ = 0;
    uint64_t runIndex_ = 0;
    uint64_t runFrames_ = 0;
    uint64_t framesAtLastSummary_ = 0;
    uint64_t gapFramesAtLastSummary_ = 0;
    Outcome runOutcome_ = Outcome::Applied;
    bool inRun_ = false;
};

}
