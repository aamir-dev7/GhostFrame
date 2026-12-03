#pragma once

#include <windows.h>

#include <cstdint>

#include "common/capture/frame_queue.h"
#include "common/capture/inject_source_read_release.h"
#include "mediaengine/engine/mediaengine_abi.h"

namespace ce::media { struct FrameSubmissionResultV1; }

class InjectSourceReadToken final {
public:
    using IsCompleteFn = bool (*)(MediaEngineHandle engine, uint64_t sequence);
    using SetWakeEventFn = void (*)(MediaEngineHandle engine, HANDLE event);
    InjectSourceReadToken() = default;
    InjectSourceReadToken(MediaEngineHandle engine, uint64_t sequence, IsCompleteFn isComplete,
                          SetWakeEventFn setWakeEvent) noexcept
        : engine_(engine), sequence_(sequence), isComplete_(isComplete), setWakeEvent_(setWakeEvent) {}

    bool Completed() const { return sequence_ != 0 && isComplete_ && isComplete_(engine_, sequence_); }
    bool ArmEvent(HANDLE event) const {
        if (!setWakeEvent_)
            return false;
        setWakeEvent_(engine_, event);
        return true;
    }
    uint64_t Value() const { return sequence_; }

private:
    MediaEngineHandle engine_ = 0;
    uint64_t sequence_ = 0;
    IsCompleteFn isComplete_ = nullptr;
    SetWakeEventFn setWakeEvent_ = nullptr;
};

using InjectSourceReadReleaseQueue = ce::SourceReadReleaseQueue<InjectSourceReadToken>;

void DeferInjectLeaseUntilSourceRead(QueuedFrame& frame, const ce::media::FrameSubmissionResultV1& submission,
                                     const char* site);

void ReleaseCompletedInjectSourceReads();

void LogInjectSourceReadWindow(int64_t qpcFrequency);
void LogInjectSourceReadSummary(int64_t qpcFrequency);
