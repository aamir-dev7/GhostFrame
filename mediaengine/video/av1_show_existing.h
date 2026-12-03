#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "av1_obu.h"
#include "common/capture/cursor_capture_state.h"

namespace ce::media {

struct Av1RepeatOverlayState {
    bool known = false;
    bool cursorDrawn = false;
    ce::cursor::CaptureState cursor;
};

inline bool RepeatSlotChangesOverlayPixels(bool recomposing,
                                           const Av1RepeatOverlayState& submitted, const Av1RepeatOverlayState& slot) {
    if (!recomposing)
        return false;
    if (!submitted.known || !slot.known)
        return true;
    const bool submittedVisible = submitted.cursorDrawn && submitted.cursor.IsVisible();
    const bool slotVisible = slot.cursorDrawn && slot.cursor.IsVisible();
    if (submittedVisible != slotVisible)
        return true;
    if (!slotVisible)
        return false;
    const auto& a = submitted.cursor;
    const auto& b = slot.cursor;
    return a.handle != b.handle || a.screenX != b.screenX || a.screenY != b.screenY || a.captureLeft != b.captureLeft ||
           a.captureTop != b.captureTop || a.captureWidth != b.captureWidth || a.captureHeight != b.captureHeight ||
           a.requestedWidth != b.requestedWidth || a.requestedHeight != b.requestedHeight || a.dpi != b.dpi ||
           a.PositionIsShapeTopLeft() != b.PositionIsShapeTopLeft();
}

enum class Av1RepeatReencodeReason : uint8_t {
    Disabled,
    NotArmed,
    Disarmed,
    Overlay,
    KeyframeDue,
    AfterKeyframe,
    NoPriorFrame,
    LedgerBound,
    Count,
};

const char* Av1RepeatReencodeReasonName(Av1RepeatReencodeReason reason);

struct Av1ShowExistingConfig {
    bool enabled = false;
    const char* disabledReason = "not_configured";
    uint32_t armAfterInterFrames = 0;
    uint32_t maxPendingShowExisting = 0;
};

struct Av1SyntheticPacket {
    int64_t pts = 0;
    uint8_t size = 0;
    std::array<uint8_t, av1::kMaxShowExistingUnitBytes> bytes = {};
};

struct Av1PacketPlan {
    int64_t holdSlots = 0;
    std::vector<Av1SyntheticPacket> after;
    const char* violation = nullptr;
};

inline int64_t Av1HeldPacketDuration(int64_t encoderDuration, int64_t holdSlots) {
    return holdSlots > 0 ? (encoderDuration > 1 ? encoderDuration : 1) + holdSlots : encoderDuration;
}

struct Av1ShowExistingStats {
    uint64_t written = 0;
    uint64_t reencoded[static_cast<size_t>(Av1RepeatReencodeReason::Count)] = {};
    uint64_t holdSlots = 0;
    uint64_t violations = 0;
    uint64_t packetsVerified = 0;
    uint32_t pendingPeak = 0;
};

class Av1ShowExistingRepeats {
public:
    void Reset(const Av1ShowExistingConfig& config);
    bool Enabled() const {
        return config_.enabled;
    }
    bool Armed() const {
        return armed_;
    }
    const char* DisabledReason() const {
        return disabledReason_;
    }

    bool ObserveExtradata(const uint8_t* data, size_t size);

    bool TryCommitShowExisting(int64_t pts, bool pixelsDiffer, bool keyframeDue, Av1PacketPlan* plan,
                               Av1RepeatReencodeReason* reason);

    void OnFrameSubmitted(int64_t pts, bool key);
    void Disarm(const char* reason) {
        Disarm(reason, nullptr);
    }
    void OnFrameDropped(int64_t pts);

    Av1PacketPlan OnEncoderPacket(int64_t pts, const uint8_t* data, size_t size);

    uint32_t PendingShowExisting() const {
        return pendingShowExisting_;
    }
    const Av1ShowExistingStats& Stats() const {
        return stats_;
    }
    const av1::SequenceHeader& Sequence() const {
        return sequence_;
    }

private:
    struct Entry {
        int64_t pts = 0;
        bool showExisting = false;
        bool key = false;
    };

    void Disarm(const char* reason, Av1PacketPlan* plan);
    void Disable(const char* reason);
    bool WriteUnit(int64_t pts, Av1PacketPlan* plan);
    void HoldSlot(const char* reason, Av1PacketPlan* plan);
    void ReleaseFollowingEntries(Av1PacketPlan* plan);

    Av1ShowExistingConfig config_;
    const char* disabledReason_ = "not_configured";
    av1::SequenceHeader sequence_;
    std::deque<Entry> ledger_;
    uint32_t pendingShowExisting_ = 0;
    bool armed_ = false;
    bool disarmed_ = false;
    bool firstSubmitSeen_ = false;
    bool keySeen_ = false;
    uint32_t verifiedInterFrames_ = 0;
    bool lastSubmittedKnown_ = false;
    bool lastSubmittedKey_ = false;
    bool lastWrittenShowable_ = false;
    uint8_t lastWrittenSlot_ = 0;
    std::array<uint32_t, av1::kNumRefFrames> refFrameId_ = {};
    Av1ShowExistingStats stats_;
};

}
