#pragma once

#include <cstdint>

#include "common/ipc/inject_control_channel.h"
#include "common/ipc/process_ipc.h"
#include "common/ipc/shared_defs.h"

namespace ce::runtime {

class InjectLink {
public:
    virtual ~InjectLink() = default;
    virtual bool Present() const = 0;
    virtual bool Ready() const = 0;
    virtual ce::ipc::InjectControlChannel Channel() const = 0;
    virtual bool Send(ProcessCommand command, ProcessResponse& response, uint32_t timeoutMs) = 0;
};

enum class ToggleOutcome : uint8_t { Accepted, NotConnected, Rejected };

class InjectControl {
public:
    static constexpr uint32_t kToggleTimeoutMs = 1000;
    static constexpr uint64_t kBlockWarnThresholdMs = 250;

    explicit InjectControl(InjectLink& link) : link_(link) {}

    ToggleOutcome ToggleOverlay();
    ToggleOutcome ToggleBenchmark();

    ce::ipc::ControlResult Notify(OverlayNotificationType type, uint64_t expiryTick);
    ce::ipc::ControlResult PublishRecordingIntent(RecordingStartIntent intent);
    ce::ipc::ControlResult PublishCaptureTarget(uint32_t captureMode, uint32_t targetPid, const char* targetExe);
    ce::ipc::ControlResult ReadHealth(ce::ipc::RecordingHealthObservation& observation);
    void ClearMediaFailure(uint32_t failure, bool mediaGone);

    static constexpr bool ShouldWarnBlocked(uint64_t elapsedMs) {
        return elapsedMs >= kBlockWarnThresholdMs;
    }

private:
    ToggleOutcome Toggle(ProcessCommand command);

    InjectLink& link_;
};

}
