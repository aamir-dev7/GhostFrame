#pragma once

#include <stdint.h>

#include "shared_defs.h"

namespace ce {

struct InjectTransportSnapshot {
    uint64_t sharedHandle = 0;
    uint64_t fenceHandle = 0;
    uint64_t generation = 0;
    bool consistent = false;
};

inline bool IsInjectTransportSnapshotConsistent(uint64_t generationBefore, uint64_t generationAfter,
                                                uint32_t frameGeneration) {
    return generationBefore == generationAfter && static_cast<uint32_t>(generationBefore) == frameGeneration;
}

inline bool InjectFenceUsesEncoderTextureSlot(const SharedMemoryLayout& sharedMem) {
    return sharedMem.useEncoderTextures.load(std::memory_order_acquire);
}

inline bool PublishInjectFenceHandle(SharedMemoryLayout& sharedMem, uint64_t fenceHandle) {
    const bool encoderTextureSlot = InjectFenceUsesEncoderTextureSlot(sharedMem);
    if (encoderTextureSlot) {
        sharedMem.encoderTextures.SetFenceHandle(fenceHandle);
    } else {
        sharedMem.SetFenceShareHandle(fenceHandle);
    }
    return encoderTextureSlot;
}

enum class EncoderKmtOffer { Pending, Matches, Withdrawn };

inline EncoderKmtOffer ValidateEncoderKmtOffer(SharedMemoryLayout& sharedMem, uint32_t width, uint32_t height,
                                               uint32_t format, uint64_t adapterKey) {
    auto& offer = sharedMem.encoderTextures;
    if (!offer.kmtReady.load(std::memory_order_acquire))
        return EncoderKmtOffer::Pending;
    if (offer.GetKmtAdapterKey() == adapterKey && offer.GetWidth() == width &&
        offer.GetHeight() == height && offer.GetFormat() == format)
        return EncoderKmtOffer::Matches;

    sharedMem.useEncoderTextures.store(false, std::memory_order_release);
    offer.kmtReady.store(false, std::memory_order_release);
    return EncoderKmtOffer::Withdrawn;
}

inline constexpr uint32_t kEncoderKmtImportAttempts = 4;
inline constexpr uint64_t kEncoderKmtImportRetryFrames = 60;

enum class EncoderKmtImportFailure { Retry, GiveUp };

struct EncoderKmtImportRetry {
    uint32_t failures = 0;
    uint64_t nextFrame = 0;

    bool Due(uint64_t frame) const { return frame >= nextFrame; }
    void Defer(uint64_t frame) { nextFrame = frame + kEncoderKmtImportRetryFrames; }
    EncoderKmtImportFailure NoteFailure(uint64_t frame) {
        ++failures;
        Defer(frame);
        return failures < kEncoderKmtImportAttempts ? EncoderKmtImportFailure::Retry : EncoderKmtImportFailure::GiveUp;
    }
};

inline void AdoptEncoderTexturesWithFence(SharedMemoryLayout& sharedMem, uint64_t fenceHandle) {
    sharedMem.encoderTextures.SetFenceHandle(fenceHandle);
    sharedMem.useEncoderTextures.store(true, std::memory_order_release);
}

inline bool ShouldBeginInjectTransportGeneration(bool captureInitialized, bool sameMappingAsLastPublish,
                                                 uint64_t mappingGeneration, uint32_t lastPublishedGeneration) {
    return !captureInitialized || !sameMappingAsLastPublish ||
           static_cast<uint32_t>(mappingGeneration) != lastPublishedGeneration;
}

inline InjectTransportSnapshot ReadInjectTransportSnapshot(const SharedMemoryLayout& sharedMem, int textureIndex,
                                                           bool useEncoderTextureFence, uint32_t frameGeneration) {
    InjectTransportSnapshot snapshot;
    const uint64_t generationBefore = sharedMem.GetTransportGeneration();
    snapshot.sharedHandle = sharedMem.GetSharedHandle(textureIndex);
    snapshot.fenceHandle = useEncoderTextureFence ? sharedMem.encoderTextures.GetFenceHandle()
                                                  : sharedMem.GetFenceShareHandle();
    const uint64_t generationAfter = sharedMem.GetTransportGeneration();
    snapshot.generation = generationAfter;
    snapshot.consistent = IsInjectTransportSnapshotConsistent(generationBefore, generationAfter, frameGeneration);
    return snapshot;
}

}
