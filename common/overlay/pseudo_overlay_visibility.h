#pragma once

#include <cstdint>
#include "recording_indicator_policy.h"

namespace ce::pseudo_overlay {

enum class RecordingNotificationKind : uint8_t {
    None = 0,
    Finalizing,
    Saved,
    SavedDegraded,
    Canceled,
    Failed,
    StreamEnded,
    StreamEndedDegraded,
    StreamFailed,
    SavedAudioDegraded,
    SavedAudioVideoDegraded,
    StreamEndedAudioDegraded,
    StreamEndedAudioVideoDegraded,
};

struct OverlayVisibilityInputs {
    int mode = 0;
    ce::recording_indicator::State recordingState = ce::recording_indicator::State::Idle;
    bool warnVisible = false;
    bool showEncoderOverloadWarn = true;
    bool ghostActive = false;
    uint64_t nowMs = 0;
    uint64_t overloadWarnUntilMs = 0;
    uint64_t screenshotNotifyUntilMs = 0;
    uint64_t recordingNotifyUntilMs = 0;
    RecordingNotificationKind recordingNotification = RecordingNotificationKind::None;
    bool statusDarkForCapture = false;
};

inline bool IsStartupStatusDarkForCapture(const OverlayVisibilityInputs& in) {
    return in.statusDarkForCapture && ce::recording_indicator::IsStarting(in.recordingState);
}

enum class OverlayTextKind : uint8_t {
    None = 0,
    Starting,
    NotRecording,
    EncoderOverload,
    Screenshot,
    RecordingFinalizing,
    RecordingSaved,
    RecordingSavedDegraded,
    RecordingCanceled,
    RecordingFailed,
    StreamingEnded,
    StreamingEndedDegraded,
    StreamingFailed,
    RecordingSavedAudioDegraded,
    RecordingSavedAudioVideoDegraded,
    StreamingEndedAudioDegraded,
    StreamingEndedAudioVideoDegraded,
};

inline OverlayTextKind SelectPseudoOverlayText(const OverlayVisibilityInputs& in) {
    if (ce::recording_indicator::IsStarting(in.recordingState)) {
        if (in.statusDarkForCapture) {
            return OverlayTextKind::None;
        }
        return in.mode != 0 ? OverlayTextKind::Starting : OverlayTextKind::None;
    }
    if (in.screenshotNotifyUntilMs != 0 && in.nowMs < in.screenshotNotifyUntilMs) {
        return OverlayTextKind::Screenshot;
    }
    if (in.recordingState == ce::recording_indicator::State::Idle &&
        in.recordingNotifyUntilMs != 0 && in.nowMs < in.recordingNotifyUntilMs) {
        switch (in.recordingNotification) {
            case RecordingNotificationKind::Finalizing:
                return OverlayTextKind::RecordingFinalizing;
            case RecordingNotificationKind::Saved:
                return OverlayTextKind::RecordingSaved;
            case RecordingNotificationKind::SavedDegraded:
                return OverlayTextKind::RecordingSavedDegraded;
            case RecordingNotificationKind::Canceled:
                return OverlayTextKind::RecordingCanceled;
            case RecordingNotificationKind::Failed:
                return OverlayTextKind::RecordingFailed;
            case RecordingNotificationKind::StreamEnded:
                return OverlayTextKind::StreamingEnded;
            case RecordingNotificationKind::StreamEndedDegraded:
                return OverlayTextKind::StreamingEndedDegraded;
            case RecordingNotificationKind::StreamFailed:
                return OverlayTextKind::StreamingFailed;
            case RecordingNotificationKind::SavedAudioDegraded:
                return OverlayTextKind::RecordingSavedAudioDegraded;
            case RecordingNotificationKind::SavedAudioVideoDegraded:
                return OverlayTextKind::RecordingSavedAudioVideoDegraded;
            case RecordingNotificationKind::StreamEndedAudioDegraded:
                return OverlayTextKind::StreamingEndedAudioDegraded;
            case RecordingNotificationKind::StreamEndedAudioVideoDegraded:
                return OverlayTextKind::StreamingEndedAudioVideoDegraded;
            default:
                break;
        }
    }
    if (in.showEncoderOverloadWarn && in.overloadWarnUntilMs != 0 && in.nowMs < in.overloadWarnUntilMs) {
        return OverlayTextKind::EncoderOverload;
    }
    if (in.warnVisible && in.recordingState == ce::recording_indicator::State::Idle) {
        return OverlayTextKind::NotRecording;
    }
    return OverlayTextKind::None;
}

inline bool ShouldPseudoOverlayBeVisible(const OverlayVisibilityInputs& in) {
    const bool showIndicator =
        ce::recording_indicator::IsVisible(in.recordingState) && in.mode != 2 && !IsStartupStatusDarkForCapture(in);
    return showIndicator || SelectPseudoOverlayText(in) != OverlayTextKind::None || in.ghostActive;
}

}
