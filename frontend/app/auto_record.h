#pragma once

#include "include/ghostframe/ghostframe.h"

#include <cstdint>
#include <optional>

namespace ce::frontend {

inline constexpr uint32_t kRecordingFailureIntegrity = 2;

class AutoRecordScript {
public:
    enum class Step { None, ToggleRecording, RequestShutdown };
    static constexpr uint32_t kWaitForever = UINT32_MAX;

    AutoRecordScript() = default;
    AutoRecordScript(uint32_t delayMs, uint32_t durationMs)
        : enabled_(true),
          delayMs_(delayMs),
          durationMs_(durationMs) {}

    uint32_t delayMs() const {
        return delayMs_;
    }
    uint32_t durationMs() const {
        return durationMs_;
    }
    bool Active() const {
        return enabled_ && !disabled_ && !finished_;
    }
    bool RecordingRequested() const {
        return requested_;
    }

    void OnRuntimeState(int32_t state, uint64_t nowMs);
    bool OnRecordingState(int32_t state, uint32_t failure);
    void OnToggleIssued(ce_request_t request);
    void OnToggleRejected();
    void OnCommandCompleted(ce_request_t request, ce_status_t status);

    Step Poll(uint64_t nowMs);
    uint32_t WaitMs(uint64_t nowMs) const;

private:
    enum class Toggle { None, Start, Stop };

    bool Blocked() const {
        return settledAtEpoch_ && epoch_ <= *settledAtEpoch_;
    }
    uint64_t DueMs() const {
        return requested_ ? uint64_t{delayMs_} + durationMs_ : uint64_t{delayMs_};
    }
    uint64_t ElapsedMs(uint64_t nowMs) const {
        return nowMs >= readyMs_ ? nowMs - readyMs_ : 0;
    }

    bool enabled_ = false;
    uint32_t delayMs_ = 0;
    uint32_t durationMs_ = 0;
    bool armed_ = false;
    uint64_t readyMs_ = 0;
    bool requested_ = false;
    bool disabled_ = false;
    bool finished_ = false;
    uint64_t epoch_ = 0;
    Toggle offered_ = Toggle::None;
    bool inFlight_ = false;
    ce_request_t request_ = 0;
    uint64_t issuedEpoch_ = 0;
    std::optional<uint64_t> settledAtEpoch_;
    bool stopIssued_ = false;
    bool stopSettled_ = false;
};

}
