#pragma once

namespace ce::capture_handoff {

enum class Phase {
    kIdle,
    kStarting,
    kCommitted,
    kFailed,
    kInjectWon,
    kTimedOut,
};

enum class Action {
    kNone,

    kStartWgcKeepInject,

    kCommitWgcStopInject,

    kStopWgcKeepInject,
};

struct Transition {
    Phase phase = Phase::kIdle;
    Action action = Action::kNone;
    bool changed = false;
};

class InjectToWgcHandoff {
public:
    constexpr Phase GetPhase() const noexcept {
        return phase_;
    }

    constexpr bool IsTerminal() const noexcept {
        return phase_ == Phase::kCommitted || phase_ == Phase::kFailed || phase_ == Phase::kInjectWon ||
               phase_ == Phase::kTimedOut;
    }

    constexpr bool MustKeepInjectActive() const noexcept {
        return phase_ != Phase::kCommitted;
    }

    constexpr Transition Begin() noexcept {
        if (phase_ != Phase::kIdle) {
            return Current();
        }
        return MoveTo(Phase::kStarting, Action::kStartWgcKeepInject);
    }

    constexpr Transition OnWgcFirstFrame() noexcept {
        if (phase_ != Phase::kStarting) {
            return Current();
        }
        return MoveTo(Phase::kCommitted, Action::kCommitWgcStopInject);
    }

    constexpr Transition OnWgcFailure() noexcept {
        if (phase_ != Phase::kStarting) {
            return Current();
        }
        return MoveTo(Phase::kFailed, Action::kStopWgcKeepInject);
    }

    constexpr Transition OnInjectFrame() noexcept {
        if (phase_ == Phase::kIdle) {
            return MoveTo(Phase::kInjectWon, Action::kNone);
        }
        if (phase_ == Phase::kStarting) {
            return MoveTo(Phase::kInjectWon, Action::kStopWgcKeepInject);
        }
        return Current();
    }

    constexpr Transition OnWgcReadinessTimeout() noexcept {
        if (phase_ != Phase::kStarting) {
            return Current();
        }
        return MoveTo(Phase::kTimedOut, Action::kStopWgcKeepInject);
    }

    constexpr Transition Reset() noexcept {
        if (phase_ == Phase::kIdle) {
            return Current();
        }
        return MoveTo(Phase::kIdle, Action::kNone);
    }

private:
    constexpr Transition Current() const noexcept {
        return {phase_, Action::kNone, false};
    }

    constexpr Transition MoveTo(Phase phase, Action action) noexcept {
        phase_ = phase;
        return {phase_, action, true};
    }

    Phase phase_ = Phase::kIdle;
};

}
