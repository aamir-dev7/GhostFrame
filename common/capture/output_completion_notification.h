#pragma once

#include <cstdint>

#include "common/ipc/shared_defs.h"

namespace ce::output_completion {

struct CompletionText {
    const char* text = nullptr;
    bool warning = false;
};

inline CompletionText DescribeOutputCompletion(OverlayNotificationType type) {
    switch (type) {
        case OverlayNotificationType::RecordingSaved:
            return {"Recording saved", false};
        case OverlayNotificationType::RecordingSavedDegraded:
            return {"Recording saved - video degraded", true};
        case OverlayNotificationType::RecordingSavedAudioDegraded:
            return {"Recording saved - audio degraded", true};
        case OverlayNotificationType::RecordingSavedAudioVideoDegraded:
            return {"Recording saved - audio and video degraded", true};
        case OverlayNotificationType::RecordingCanceled:
            return {"Recording canceled", false};
        case OverlayNotificationType::RecordingFailed:
            return {"Recording failed", true};
        case OverlayNotificationType::StreamingEnded:
            return {"Stream ended", false};
        case OverlayNotificationType::StreamingEndedDegraded:
            return {"Stream ended - video degraded", true};
        case OverlayNotificationType::StreamingEndedAudioDegraded:
            return {"Stream ended - audio degraded", true};
        case OverlayNotificationType::StreamingEndedAudioVideoDegraded:
            return {"Stream ended - audio and video degraded", true};
        case OverlayNotificationType::StreamingFailed:
            return {"Stream failed", true};
        default:
            return {};
    }
}

inline bool IsRecordingFinalizationNotification(uint32_t type) {
    const auto notification = static_cast<OverlayNotificationType>(type);
    return notification == OverlayNotificationType::RecordingFinalizing ||
           DescribeOutputCompletion(notification).text != nullptr;
}

inline constexpr OverlayNotificationType kOutputCompletionNotificationTypes[] = {
    OverlayNotificationType::RecordingSaved,
    OverlayNotificationType::RecordingSavedDegraded,
    OverlayNotificationType::RecordingSavedAudioDegraded,
    OverlayNotificationType::RecordingSavedAudioVideoDegraded,
    OverlayNotificationType::RecordingCanceled,
    OverlayNotificationType::RecordingFailed,
    OverlayNotificationType::StreamingEnded,
    OverlayNotificationType::StreamingEndedDegraded,
    OverlayNotificationType::StreamingEndedAudioDegraded,
    OverlayNotificationType::StreamingEndedAudioVideoDegraded,
    OverlayNotificationType::StreamingFailed,
};

}
