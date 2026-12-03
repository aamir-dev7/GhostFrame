#pragma once

#include "common/ipc/shared_defs.h"

#include <atomic>

namespace ce::detached_live_state {

namespace detail {
template <typename T>
inline void Copy(const std::atomic<T>& from, std::atomic<T>& to) noexcept {
    to.store(from.load(std::memory_order_acquire), std::memory_order_relaxed);
}
}

inline void CopyForDetachedSession(const SharedMemoryLayout& live, SharedMemoryLayout& detached) noexcept {
    using detail::Copy;
    detached.SetVersion(live.GetVersion());
    Copy(live.structSize, detached.structSize);
    Copy(live.abiSignature, detached.abiSignature);
    detached.SetHostPID(live.GetHostPID());
    detached.SetSourcePid(live.GetSourcePid());
    detached.SetWidth(live.GetWidth());
    detached.SetHeight(live.GetHeight());
    detached.SetFormat(live.GetFormat());
    detached.SetIsHDR(live.GetIsHDR());
    detached.SetLuidLowPart(live.GetLuidLowPart());
    detached.SetLuidHighPart(live.GetLuidHighPart());
    detached.SetLuidSourcePid(live.GetLuidSourcePid());
    detached.SetShmemMappingCreated(live.GetShmemMappingCreated());
    detached.SetShmemMappingSize(live.GetShmemMappingSize());

    const auto& from = live.encoderTextures;
    auto& to = detached.encoderTextures;
    for (int slot = 0; slot < ENCODER_TEXTURE_SLOT_COUNT; ++slot) {
        to.SetTextureHandle(slot, from.GetTextureHandle(slot));
        to.SetKmtTextureHandle(slot, from.GetKmtTextureHandle(slot));
    }
    to.SetFenceHandle(from.GetFenceHandle());
    to.SetKmtAdapterKey(from.GetKmtAdapterKey());
    to.SetWidth(from.GetWidth());
    to.SetHeight(from.GetHeight());
    to.SetFormat(from.GetFormat());
    Copy(from.ready, to.ready);
    Copy(from.kmtReady, to.kmtReady);
    Copy(live.useEncoderTextures, detached.useEncoderTextures);
    Copy(live.throttleCapture, detached.throttleCapture);
    Copy(live.encoderQueueDepth, detached.encoderQueueDepth);

    const CaptureState& state = live.runtimeState;
    CaptureState& own = detached.runtimeState;
    Copy(state.capturePhase, own.capturePhase);
    Copy(state.liveFramesEncoded, own.liveFramesEncoded);
    Copy(state.drainFramesEncoded, own.drainFramesEncoded);
    Copy(state.framesEncoded, own.framesEncoded);
    Copy(state.framesQueued, own.framesQueued);
    Copy(state.sourceFramesReceived, own.sourceFramesReceived);
    Copy(state.duplicateFrames, own.duplicateFrames);
    Copy(state.lateFrames, own.lateFrames);
    Copy(state.hostDroppedFrames, own.hostDroppedFrames);
    Copy(state.encoderOverloadFlags, own.encoderOverloadFlags);
    Copy(state.encoderSustainFpsX100, own.encoderSustainFpsX100);
    Copy(state.encoderBottlenecked, own.encoderBottlenecked);
    Copy(state.muxQueueBytes, own.muxQueueBytes);
    Copy(state.muxQueuePackets, own.muxQueuePackets);
    Copy(state.muxQueuePeakBytes, own.muxQueuePeakBytes);
    Copy(state.muxQueuePeakPackets, own.muxQueuePeakPackets);
    Copy(state.muxBackpressureCount, own.muxBackpressureCount);
    Copy(state.muxBackpressureWaitUs, own.muxBackpressureWaitUs);
    Copy(state.muxBackpressureMaxWaitUs, own.muxBackpressureMaxWaitUs);
    Copy(state.wgcAudioLeadExcessSamples, own.wgcAudioLeadExcessSamples);
    Copy(state.recordingHealthFlags, own.recordingHealthFlags);
    Copy(state.recordingTimelineDebtMs, own.recordingTimelineDebtMs);
    Copy(state.recordingPeakTimelineDebtMs, own.recordingPeakTimelineDebtMs);
    Copy(state.recordingStartTime, own.recordingStartTime);
    Copy(state.isRecording, own.isRecording);
    Copy(state.audioOnly, own.audioOnly);
    Copy(state.captureRequested, own.captureRequested);
    Copy(state.runtimeFlags, own.runtimeFlags);
    Copy(state.recordingFailureCode, own.recordingFailureCode);
    Copy(state.mediaEndedRecording, own.mediaEndedRecording);
    Copy(state.cmdStartRecording, own.cmdStartRecording);
    Copy(state.cmdStopRecording, own.cmdStopRecording);
    detached.SetMagic(live.GetMagic());
}

}
