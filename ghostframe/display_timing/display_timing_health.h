#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "common/ipc/display_timing_shared.h"
#include "common/logging/logging.h"
#include "common/logging/log_meter.h"
#include "display_timing_composed.h"
#include "display_timing_intervals.h"
#include "display_timing_nvidia.h"
#include "display_timing_submissions.h"
#include "display_timing_tokens.h"

enum class DisplayCompletionSource : std::size_t {
    VSyncDpc = 0,
    VSyncDpcMultiPlane = 1,
    HSyncDpcMultiPlane = 2,
    ImmediateFlip = 3,
    ImmediateMultiPlaneFlip = 4,
    Count = 5,
};

struct DisplayTimingHealth {
    uint64_t presents = 0;
    uint64_t ignoredTestPresents = 0;
    uint64_t vrrSyncOverrides = 0;
    uint64_t associations = 0;
    uint64_t expiredAssociations = 0;
    uint64_t staleCompletions = 0;
    bool submissionsExpiring = false;
    uint32_t composedPid = 0;
    uint32_t compositorPid = 0;
    uint64_t composedReady = 0;
    uint64_t composedPublished = 0;
    uint64_t composedSuperseded = 0;
    uint64_t composedRejected = 0;
    uint64_t composedOwnPublished = 0;
    uint64_t compositorPresents = 0;
    uint64_t compositorFlips = 0;
    uint64_t tokensCreated = 0;
    uint64_t tokensUnmatched = 0;
    uint64_t tokensUndecodable = 0;
    display_timing_tokens::TokenCounts tokens;
    uint64_t surfaceOnsetsLogged = 0;
    uint64_t surfaceOnsetsUnlogged = 0;
    uint64_t surfaceOnsetsDropped = 0;
    uint64_t queued = 0;
    uint64_t published = 0;
    uint64_t suppressed = 0;
    uint64_t regressed = 0;
    uint64_t payloadReceived = 0;
    uint64_t payloadValid = 0;
    uint64_t payloadCorrelated = 0;
    uint64_t payloadPending = 0;
    uint64_t payloadPendingObserved = 0;
    uint64_t authoritative = 0;
    uint64_t payloadDuplicate = 0;
    uint64_t payloadLate = 0;
    uint64_t fallbackPublished = 0;
    uint64_t fallbackSuppressed = 0;
    uint64_t inputRetrievals = 0;
    uint64_t inputBursts = 0;
    uint64_t milestoneReady = 0;
    uint64_t milestoneProgrammed = 0;
    uint64_t nvReceived = 0;
    uint64_t nvUndecodable = 0;
    uint64_t nvApplied = 0;
    int64_t nvAverageDelayUs = 0;
    int64_t nvMaxDelayUs = 0;
    int32_t nvFieldOffset = -1;
    bool nvFieldAbandoned = false;
    std::array<uint64_t, static_cast<std::size_t>(DisplayCompletionSource::Count)> completions = {};
    uint64_t publishedIntervalCount = 0;
    int64_t publishedIntervalMeanUs = 0;
    int64_t publishedIntervalStdDevUs = 0;
    int64_t publishedIntervalJaggednessUs = 0;
    int64_t publishedIntervalP1Us = 0;
    int64_t publishedIntervalP50Us = 0;
    int64_t publishedIntervalP99Us = 0;
    int64_t publishedIntervalMaxUs = 0;
    uint64_t graphIntervalCount = 0;
    int64_t graphIntervalMeanUs = 0;
    int64_t graphIntervalStdDevUs = 0;
    int64_t graphIntervalJaggednessUs = 0;
    int64_t graphIntervalP1Us = 0;
    int64_t graphIntervalP50Us = 0;
    int64_t graphIntervalP99Us = 0;
    int64_t graphIntervalMaxUs = 0;
    int64_t refreshPeriodUs = 0;
    uint64_t refreshBoundEligible = 0;
    uint64_t refreshBoundApplied = 0;
    uint64_t refreshBoundBlankMissing = 0;
    int64_t refreshBoundShiftMeanUs = 0;
    int64_t refreshBoundShiftMaxUs = 0;
    uint64_t runtimeIntervalCount = 0;
    int64_t runtimeIntervalMeanUs = 0;
    int64_t runtimeIntervalStdDevUs = 0;
    int64_t runtimeIntervalJaggednessUs = 0;
    uint64_t presentToDisplayCount = 0;
    int64_t presentToDisplayMeanUs = 0;
    int64_t presentToDisplayStdDevUs = 0;
    int64_t presentToDisplayMinUs = 0;
    int64_t presentToDisplayP50Us = 0;
    int64_t presentToDisplayP95Us = 0;
    int64_t presentToDisplayP99Us = 0;
    int64_t presentToDisplayMaxUs = 0;
    uint64_t blanksObserved = 0;
    int64_t blankIntervalUs = 0;
    bool blankClockPeriodic = false;
    uint64_t blankIntervalCount = 0;
    int64_t blankIntervalMeanUs = 0;
    int64_t blankIntervalP50Us = 0;
    int64_t blankIntervalP99Us = 0;
    int64_t blankIntervalMaxUs = 0;
    uint64_t latchIntervalCount = 0;
    int64_t latchIntervalMeanUs = 0;
    int64_t latchIntervalStdDevUs = 0;
    int64_t latchIntervalJaggednessUs = 0;
};

inline void SetPublishedIntervals(DisplayTimingHealth& health, const DisplayIntervalStats& stats) {
    health.publishedIntervalCount = stats.count();
    health.publishedIntervalMeanUs = stats.meanUs();
    health.publishedIntervalStdDevUs = stats.stdDevUs();
    health.publishedIntervalJaggednessUs = stats.jaggednessUs();
    health.publishedIntervalP1Us = stats.percentileUs(0.01);
    health.publishedIntervalP50Us = stats.percentileUs(0.50);
    health.publishedIntervalP99Us = stats.percentileUs(0.99);
    health.publishedIntervalMaxUs = stats.maxUs();
}

inline void SetGraphIntervals(DisplayTimingHealth& health, const DisplayIntervalStats& stats) {
    health.graphIntervalCount = stats.count();
    health.graphIntervalMeanUs = stats.meanUs();
    health.graphIntervalStdDevUs = stats.stdDevUs();
    health.graphIntervalJaggednessUs = stats.jaggednessUs();
    health.graphIntervalP1Us = stats.percentileUs(0.01);
    health.graphIntervalP50Us = stats.percentileUs(0.50);
    health.graphIntervalP99Us = stats.percentileUs(0.99);
    health.graphIntervalMaxUs = stats.maxUs();
}

inline void SetNvidiaFlipSchedule(DisplayTimingHealth& health, const NvidiaFlipSchedule& schedule,
                                  int64_t qpcFrequency) {
    health.nvReceived = schedule.received();
    health.nvUndecodable = schedule.undecodable();
    health.nvApplied = schedule.applied();
    health.nvFieldOffset = schedule.decoder().located() ? static_cast<int32_t>(schedule.decoder().offset()) : -1;
    health.nvFieldAbandoned = schedule.decoder().abandoned();
    health.nvMaxDelayUs = DisplayTimingQpcToUs(schedule.delayMax(), qpcFrequency);
    if (health.nvApplied != 0) {
        health.nvAverageDelayUs =
            DisplayTimingQpcToUs(schedule.delayTotal() / static_cast<int64_t>(health.nvApplied), qpcFrequency);
    }
}

inline void SetComposedPresentation(DisplayTimingHealth& health, const ComposedPresentation& composed) {
    health.composedPid = composed.processId();
    health.compositorPid = composed.compositorPid();
    health.composedReady = composed.readyObserved();
    health.composedPublished = composed.claimed();
    health.composedSuperseded = composed.superseded();
    health.composedRejected = composed.rejectedClaims();
}

inline void SetLatchIntervals(DisplayTimingHealth& health, const DisplayIntervalStats& stats) {
    health.latchIntervalCount = stats.count();
    health.latchIntervalMeanUs = stats.meanUs();
    health.latchIntervalStdDevUs = stats.stdDevUs();
    health.latchIntervalJaggednessUs = stats.jaggednessUs();
}

inline void SetBlankIntervals(DisplayTimingHealth& health, const DisplayIntervalStats& stats) {
    health.blankIntervalCount = stats.count();
    health.blankIntervalMeanUs = stats.meanUs();
    health.blankIntervalP50Us = stats.percentileUs(0.50);
    health.blankIntervalP99Us = stats.percentileUs(0.99);
    health.blankIntervalMaxUs = stats.maxUs();
}

inline void SetRuntimeIntervals(DisplayTimingHealth& health, const DisplayIntervalStats& stats) {
    health.runtimeIntervalCount = stats.count();
    health.runtimeIntervalMeanUs = stats.meanUs();
    health.runtimeIntervalStdDevUs = stats.stdDevUs();
    health.runtimeIntervalJaggednessUs = stats.jaggednessUs();
}

inline void SetPresentToDisplay(DisplayTimingHealth& health, const DisplayDurationStats& stats) {
    health.presentToDisplayCount = stats.count();
    health.presentToDisplayMeanUs = stats.meanUs();
    health.presentToDisplayStdDevUs = stats.stdDevUs();
    health.presentToDisplayMinUs = stats.minUs();
    health.presentToDisplayP50Us = stats.percentileUs(0.50);
    health.presentToDisplayP95Us = stats.percentileUs(0.95);
    health.presentToDisplayP99Us = stats.percentileUs(0.99);
    health.presentToDisplayMaxUs = stats.maxUs();
}

inline void LogDisplayTimingHealth(const DisplayTimingHealth& health) {
    const bool stalled = health.published == 0;
    const char* stalledPrefix = health.submissionsExpiring
                                    ? " no screen-change timestamp published (presents expire without a flip):"
                                    : " no screen-change timestamp published yet:";
    if (!stalled && !Log_IsEnabled(LogLevel::Debug))
        return;
    Log(stalled ? LogLevel::Warn : LogLevel::Debug,
        "[DisplayTiming]%s runtimePresents=%llu runtimeTestProbesIgnored=%llu vrrSyncOverrides=%llu "
        "submitAssociations=%llu "
        "expired=%llu staleRejected=%llu "
        "queued=%llu published=%llu "
        "suppressed=%llu regressed=%llu frameType(received=%llu valid=%llu matched=%llu pendingCurrent=%llu "
        "pendingObserved=%llu authoritativeQueued=%llu duplicate=%llu late=%llu) "
        "fallback(committed=%llu suppressed=%llu) "
        "composed(pid=%u compositorPid=%u ready=%llu published=%llu superseded=%llu rejected=%llu ownWhileComposed=%llu "
        "compositorPresents=%llu compositorFlips=%llu) "
        "tokens(created=%llu confirmed=%llu retired=%llu flipped=%llu discarded=%llu otherProcess=%llu undecodable=%llu) "
        "surfaceOnsets(logged=%llu unlogged=%llu dropped=%llu) "
        "completion(vsyncDpc=%llu vsyncDpcMpo=%llu hsyncDpcMpo=%llu immediateFlip=%llu immediateMpoFlip=%llu) "
        "nvFlipSchedule(received=%llu undecodable=%llu applied=%llu avgDelayUs=%lld maxDelayUs=%lld "
        "fieldOffset=%d abandoned=%d) "
        "vblank(observed=%llu periodUs=%lld periodic=%d timestampPolicy=event "
        "gaps(n=%llu meanUs=%lld p50Us=%lld p99Us=%lld maxUs=%lld)) "
        "latchInterval(n=%llu meanUs=%lld stddevUs=%lld jaggednessUs=%lld) "
        "publishedInterval(n=%llu meanUs=%lld stddevUs=%lld jaggednessUs=%lld p1Us=%lld p50Us=%lld p99Us=%lld "
        "maxUs=%lld) graphInterval(n=%llu meanUs=%lld stddevUs=%lld jaggednessUs=%lld p1Us=%lld p50Us=%lld "
        "p99Us=%lld maxUs=%lld) refreshBound(periodUs=%lld eligible=%llu bounded=%llu noBlank=%llu "
        "meanShiftUs=%lld maxShiftUs=%lld) runtimeInterval(n=%llu meanUs=%lld stddevUs=%lld jaggednessUs=%lld) "
        "presentToDisplay(n=%llu meanUs=%lld stddevUs=%lld minUs=%lld p50Us=%lld p95Us=%lld p99Us=%lld "
        "maxUs=%lld) input(retrievals=%llu bursts=%llu) milestones(ready=%llu programmed=%llu)",
        stalled ? stalledPrefix : "", health.presents, health.ignoredTestPresents, health.vrrSyncOverrides,
        health.associations,
        health.expiredAssociations,
        health.staleCompletions, health.queued, health.published, health.suppressed, health.regressed,
        health.payloadReceived, health.payloadValid, health.payloadCorrelated, health.payloadPending, health.payloadPendingObserved,
        health.authoritative, health.payloadDuplicate, health.payloadLate, health.fallbackPublished,
        health.fallbackSuppressed, health.composedPid, health.compositorPid, health.composedReady,
        health.composedPublished, health.composedSuperseded, health.composedRejected, health.composedOwnPublished,
        health.compositorPresents, health.compositorFlips, health.tokensCreated, health.tokens.confirmed,
        health.tokens.retired, health.tokens.flipped, health.tokens.discarded, health.tokensUnmatched,
        health.tokensUndecodable, health.surfaceOnsetsLogged, health.surfaceOnsetsUnlogged, health.surfaceOnsetsDropped,
        health.completions[0], health.completions[1],
        health.completions[2], health.completions[3], health.completions[4], health.nvReceived, health.nvUndecodable, health.nvApplied,
        static_cast<long long>(health.nvAverageDelayUs), static_cast<long long>(health.nvMaxDelayUs),
        health.nvFieldOffset, health.nvFieldAbandoned ? 1 : 0, health.blanksObserved,
        static_cast<long long>(health.blankIntervalUs), health.blankClockPeriodic ? 1 : 0, health.blankIntervalCount, static_cast<long long>(health.blankIntervalMeanUs),
        static_cast<long long>(health.blankIntervalP50Us), static_cast<long long>(health.blankIntervalP99Us),
        static_cast<long long>(health.blankIntervalMaxUs), health.latchIntervalCount,
        static_cast<long long>(health.latchIntervalMeanUs), static_cast<long long>(health.latchIntervalStdDevUs),
        static_cast<long long>(health.latchIntervalJaggednessUs), health.publishedIntervalCount,
        static_cast<long long>(health.publishedIntervalMeanUs),
        static_cast<long long>(health.publishedIntervalStdDevUs),
        static_cast<long long>(health.publishedIntervalJaggednessUs),
        static_cast<long long>(health.publishedIntervalP1Us),
        static_cast<long long>(health.publishedIntervalP50Us),
        static_cast<long long>(health.publishedIntervalP99Us),
        static_cast<long long>(health.publishedIntervalMaxUs), health.graphIntervalCount,
        static_cast<long long>(health.graphIntervalMeanUs), static_cast<long long>(health.graphIntervalStdDevUs),
        static_cast<long long>(health.graphIntervalJaggednessUs), static_cast<long long>(health.graphIntervalP1Us),
        static_cast<long long>(health.graphIntervalP50Us), static_cast<long long>(health.graphIntervalP99Us),
        static_cast<long long>(health.graphIntervalMaxUs), static_cast<long long>(health.refreshPeriodUs),
        health.refreshBoundEligible, health.refreshBoundApplied, health.refreshBoundBlankMissing,
        static_cast<long long>(health.refreshBoundShiftMeanUs), static_cast<long long>(health.refreshBoundShiftMaxUs),
        health.runtimeIntervalCount,
        static_cast<long long>(health.runtimeIntervalMeanUs),
        static_cast<long long>(health.runtimeIntervalStdDevUs),
        static_cast<long long>(health.runtimeIntervalJaggednessUs), health.presentToDisplayCount,
        static_cast<long long>(health.presentToDisplayMeanUs),
        static_cast<long long>(health.presentToDisplayStdDevUs),
        static_cast<long long>(health.presentToDisplayMinUs),
        static_cast<long long>(health.presentToDisplayP50Us),
        static_cast<long long>(health.presentToDisplayP95Us),
        static_cast<long long>(health.presentToDisplayP99Us),
        static_cast<long long>(health.presentToDisplayMaxUs), health.inputRetrievals, health.inputBursts,
        health.milestoneReady, health.milestoneProgrammed);
}

struct DisplayExpiryEpisodeActivity {
    uint32_t compositorPid = 0;
    uint64_t compositorPresents = 0;
    uint64_t compositorFlips = 0;
    display_timing_tokens::TokenCounts tokens;
};

inline void LogSubmissionExpiryTransition(DisplaySubmissionExpiryMonitor::Transition transition,
                                          uint32_t processId, uint32_t compositorPid, uint64_t expired,
                                          uint64_t completed, uint64_t composedClaimed, uint64_t refusedStops,
                                          uint64_t episodeDurationMs,
                                          const DisplayExpiryEpisodeActivity& activity = {}) {
    if (transition == DisplaySubmissionExpiryMonitor::Transition::None)
        return;
    static std::array<ce::log_meter::ChangeGate, 3> gates{
        ce::log_meter::ChangeGate{10'000}, ce::log_meter::ChangeGate{10'000}, ce::log_meter::ChangeGate{10'000}};
    const auto verdict = gates[static_cast<std::size_t>(transition) - 1].Observe(processId, GetTickCount64());
    if (!verdict)
        return;
    const ce::log_meter::SuppressedNote note(verdict.suppressed);
    if (transition == DisplaySubmissionExpiryMonitor::Transition::Started && compositorPid != 0) {
        LogInfo("[DisplayTiming] Present submissions of PID %u now expire without a flip completion "
                "(expired=%llu completed=%llu in the last prune): following compositor PID %u to check "
                "whether it shows the process's frames; own display intervals remain usable until confirmed%s",
                processId, static_cast<unsigned long long>(expired), static_cast<unsigned long long>(completed),
                compositorPid, note.c_str());
    } else if (transition == DisplaySubmissionExpiryMonitor::Transition::Started) {
        LogWarn("[DisplayTiming] Present submissions of PID %u now expire without a flip completion "
                "(expired=%llu completed=%llu in the last prune): its frames no longer reach the screen as flips "
                "of their own and no compositor process was found; waiting for display evidence%s",
                processId, static_cast<unsigned long long>(expired), static_cast<unsigned long long>(completed),
                note.c_str());
    } else if (transition == DisplaySubmissionExpiryMonitor::Transition::Stopped) {
        LogInfo("[DisplayTiming] Flip completions resumed for tracked presents (completed=%llu expired=%llu "
                "composedShown=0 in the last prune, refusedStops=%llu episodeMs=%llu); screen-change timing "
                "follows the process's own flips again; episode: compositor(pid=%u presents=%llu flips=%llu) "
                "tokens(confirmed=%llu retired=%llu flipped=%llu discarded=%llu)%s",
                static_cast<unsigned long long>(completed), static_cast<unsigned long long>(expired),
                static_cast<unsigned long long>(refusedStops), static_cast<unsigned long long>(episodeDurationMs),
                activity.compositorPid, static_cast<unsigned long long>(activity.compositorPresents),
                static_cast<unsigned long long>(activity.compositorFlips),
                static_cast<unsigned long long>(activity.tokens.confirmed),
                static_cast<unsigned long long>(activity.tokens.retired),
                static_cast<unsigned long long>(activity.tokens.flipped),
                static_cast<unsigned long long>(activity.tokens.discarded), note.c_str());
    } else if (transition == DisplaySubmissionExpiryMonitor::Transition::StopRefused) {
        LogInfo("[DisplayTiming] Own flip completions while composed (completed=%llu expired=%llu composedShown=%llu "
                "in the last prune): the compositor still shows the process's frames, so composed timing is kept "
                "(reported once per composed episode; the resume line carries the total); so far compositor(pid=%u "
                "presents=%llu flips=%llu) tokens(confirmed=%llu retired=%llu flipped=%llu discarded=%llu)%s",
                static_cast<unsigned long long>(completed), static_cast<unsigned long long>(expired),
                static_cast<unsigned long long>(composedClaimed), activity.compositorPid,
                static_cast<unsigned long long>(activity.compositorPresents),
                static_cast<unsigned long long>(activity.compositorFlips),
                static_cast<unsigned long long>(activity.tokens.confirmed),
                static_cast<unsigned long long>(activity.tokens.retired),
                static_cast<unsigned long long>(activity.tokens.flipped),
                static_cast<unsigned long long>(activity.tokens.discarded), note.c_str());
    }
}

// A finished surface onset (display_timing_tokens.h): how long the compositor took to show the first frame of a
// process's new swapchain binding, and how many of its presents it discarded unshown before that. GTA's cold DLSS-G
// loads were black for ~1.4 s with ~150 presents discarded this way; a healthy switch shows within a few frames.
// Windows reports a composed present retired when the compositor builds its next frame, and an independently flipped
// one released when the next flip replaces it, so the time is an upper bound about one refresh after the scanout
// (GTA trace 20261111_162241: on the display at 20.4 ms, retired at 29.0 ms).
inline void LogSurfaceOnset(const display_timing_tokens::SurfaceOnset& onset) {
    if (onset.shownUs != 0) {
        LogInfo("[DisplayTiming] Surface onset: PID %u composition surface %llu bind %llu on screen by %.1f ms after "
                "its first present (by %s; presents=%llu discardedBefore=%llu)",
                onset.processId, static_cast<unsigned long long>(onset.surfaceLuid),
                static_cast<unsigned long long>(onset.bindId),
                static_cast<double>(onset.shownUs - onset.firstPresentUs) / 1000.0,
                onset.shownByIndependentFlip ? "independent flip" : "composition",
                static_cast<unsigned long long>(onset.presents), static_cast<unsigned long long>(onset.discardedBefore));
    } else {
        LogInfo("[DisplayTiming] Surface onset: PID %u composition surface %llu bind %llu was left before any of its "
                "presents was shown (presents=%llu discarded=%llu)",
                onset.processId, static_cast<unsigned long long>(onset.surfaceLuid),
                static_cast<unsigned long long>(onset.bindId), static_cast<unsigned long long>(onset.presents),
                static_cast<unsigned long long>(onset.discardedBefore));
    }
}
