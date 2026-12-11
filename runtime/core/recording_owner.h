#pragma once

#include "runtime/children/host_children.h"
#include "runtime/core/clock.h"
#include "runtime/core/settings_source.h"
#include "runtime/recording/recording_session.h"

#include <optional>

namespace ce::engine {

class RecordingObserver {
public:
    virtual ~RecordingObserver() = default;
    virtual void OnStartIntent(RecordingStartIntent intent) = 0;
    virtual void OnRequestedChanged(bool requested) = 0;
    virtual void OnFinalizing() = 0;
    virtual void OnFailed(bool integrity) = 0;
};

struct ChildReadiness {
    bool media = false;
    bool inject = false;
};

class RecordingOwner final : private ce::controller::RecordingEffects {
public:
    RecordingOwner(ce::runtime::HostChildren& children, RecordingObserver& observer, const SettingsSource& settings,
                   const Clock& clock);
    RecordingOwner(const RecordingOwner&) = delete;
    RecordingOwner& operator=(const RecordingOwner&) = delete;

    ce::controller::RecordingSnapshot Snapshot() const { return session_.Snapshot(); }
    ce::controller::CommandOutcome Start(RecordingStartIntent intent, const char* reason);
    ce::controller::CommandOutcome Toggle(RecordingStartIntent intent, const char* reason);
    bool Stop(const char* reason);
    void Reconcile(std::optional<ChildReadiness> children);
    // Deadline watchdog for a start request that never reached live. Returns true
    // exactly once, when the request has been pending longer than timeoutMs.
    bool TakeStartTimeout(uint32_t timeoutMs, uint64_t& pendingMs);
    // Gives up on a stalled start: clears the request and stops whatever helper
    // started pointing at the abandoned session.
    bool AbortStalledStart(const char* reason);
    void PrepareDiagnosticIdentity();
    void Shutdown(const char* reason);
#ifdef CE_UNIT_TESTS
    ce::controller::RecordingEffects& EffectsForTesting() { return *this; }
#endif

private:
    void PrepareIdentity() override;
    bool PublishIntent(RecordingStartIntent intent, const char* reason) override;
    bool EnsureMedia() override;
    void EnsureSensor() override;
    bool InjectConnected() const override;
    ce::controller::CommandOutcome StartInject() override;
    ce::controller::CommandOutcome StartAudioMedia() override;
    ce::controller::CommandOutcome StopMedia(const char* reason, uint32_t timeoutMs) override;
    ce::controller::CommandOutcome StopInject(const char* reason, uint32_t timeoutMs) override;
    void ReleaseMedia() override;
    void Notice(ce::controller::RecordingNotice notice, const ce::controller::RecordingSnapshot& snapshot,
                const char* reason, uint64_t elapsedMs, bool exact) override;
    void ClearMediaFailure(uint32_t failure, bool mediaGone) override;
    void DisableAutomaticRecording() override;

    ce::controller::CommandOutcome RequestChildRecordingStop(ce::runtime::HostChild child, const char* childName,
                                                             const char* reason, uint32_t timeoutMs);
    void PublishRecordingFailureOverlayNotification(const char* reason, bool streaming);

    ce::runtime::HostChildren& children_;
    RecordingObserver& observer_;
    const SettingsSource& settings_;
    Clock clock_;
    ce::controller::RecordingSession session_;
    uint64_t startTimeoutRequest_ = 0;
};

}
