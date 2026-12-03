#pragma once

#include "common/ipc/shared_defs.h"
#include "validation.h"

namespace ce {

inline void CheckRingBufferInvariants([[maybe_unused]] const FrameRingBuffer& rb) {
#ifdef _DEBUG
    if (!g_DebugLoggingEnabled)
        return;

    uint32_t write = rb.writeIndex.load(std::memory_order_relaxed);
    uint32_t read = rb.readIndex.load(std::memory_order_relaxed);

    uint32_t diff = write - read;
    CE_ASSERT_MSG(diff <= FRAME_RING_SIZE, "ring buffer overflow detected");

    CE_ASSERT_MSG((write % FRAME_RING_SIZE) < (uint32_t)FRAME_RING_SIZE, "write index out of bounds");
    CE_ASSERT_MSG((read % FRAME_RING_SIZE) < (uint32_t)FRAME_RING_SIZE, "read index out of bounds");
#endif
}

inline void CheckSharedMemoryInvariants([[maybe_unused]] const SharedMemoryLayout* shm) {
#ifdef _DEBUG
    if (!g_DebugLoggingEnabled || !shm)
        return;

    CE_ASSERT_MSG(ValidateSharedMemory(shm), "shared memory ABI validation failed");

    CheckRingBufferInvariants(shm->frameRing);
#endif
}

inline void CheckCaptureStateInvariants([[maybe_unused]] const CaptureState& state) {
#ifdef _DEBUG
    if (!g_DebugLoggingEnabled)
        return;

    if (state.isRecording.load(std::memory_order_relaxed)) {
        CE_ASSERT_MSG(state.recordingStartTime.load(std::memory_order_relaxed) > 0, "recording but start time not set");
    }
#endif
}

inline void PeriodicHealthCheck([[maybe_unused]] const SharedMemoryLayout* shm, [[maybe_unused]] uint64_t frameNumber) {
#ifdef _DEBUG
    if (!g_DebugLoggingEnabled)
        return;

    if ((frameNumber % 1000) != 0)
        return;

    if (shm) {
        CheckSharedMemoryInvariants(shm);
        CheckCaptureStateInvariants(shm->runtimeState);
    }

    CE_LOG_DEBUG("Health", "check passed frame=%llu", frameNumber);
#endif
}

inline bool ValidateTextureIndex(int32_t idx, const char* context = "texture") {
    if (idx < 0 || idx >= 8) {
        CE_LOG_ERROR("Bounds", "%s index %d out of range [0,8)", context, idx);
        return false;
    }
    return true;
}

inline bool ValidateFrameRingIndex(uint32_t idx) {
    if (idx >= (uint32_t)FRAME_RING_SIZE) {
        CE_LOG_ERROR("Bounds", "frame ring index %u >= %d", idx, FRAME_RING_SIZE);
        return false;
    }
    return true;
}

}
