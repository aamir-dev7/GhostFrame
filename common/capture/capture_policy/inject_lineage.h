#pragma once

#include <stddef.h>
#include <stdint.h>
#include <array>

namespace ce::capture_policy {

struct InjectLineageObservation {
    bool generationReset = false;
    uint32_t previousGeneration = 0;
    uint32_t previousGenerationLastFrame = 0;
    uint32_t generationResetCount = 0;

    bool lineageRegression = false;
    uint32_t previousFrameIndex = 0;

    bool textureReuse = false;
    uint32_t previousTextureFrame = 0;
};

inline bool ShouldLogInjectLineageGenerationReset(uint32_t generationResetCount) {
    return generationResetCount != 0 && (generationResetCount <= 16 || generationResetCount % 256 == 0);
}

template <size_t kTextureSlotCount>
class InjectLineageTracker {
public:
    InjectLineageObservation Observe(uint32_t transportGeneration, uint32_t frameIndex, int32_t textureIndex) {
        InjectLineageObservation observation;
        const bool textureValid = textureIndex >= 0 && static_cast<size_t>(textureIndex) < kTextureSlotCount;
        if (frameIndex == 0 && !textureValid) {
            return observation;
        }

        if (hasGeneration_ && transportGeneration != generation_) {
            observation.generationReset = true;
            observation.previousGeneration = generation_;
            observation.previousGenerationLastFrame = lastFrameIndex_;
            observation.generationResetCount = ++generationResetCount_;
            lastFrameIndex_ = 0;
            lastFrameByTexture_ = {};
        }
        hasGeneration_ = true;
        generation_ = transportGeneration;

        if (frameIndex != 0) {
            if (lastFrameIndex_ != 0 && frameIndex < lastFrameIndex_) {
                observation.lineageRegression = true;
                observation.previousFrameIndex = lastFrameIndex_;
            }
            lastFrameIndex_ = frameIndex;
        }
        if (textureValid) {
            uint32_t& lastTextureFrame = lastFrameByTexture_[static_cast<size_t>(textureIndex)];
            if (lastTextureFrame != 0 && frameIndex != 0 && frameIndex <= lastTextureFrame) {
                observation.textureReuse = true;
                observation.previousTextureFrame = lastTextureFrame;
            }
            lastTextureFrame = frameIndex;
        }
        return observation;
    }

    void Reset() {
        *this = InjectLineageTracker{};
    }

    uint32_t LastFrameIndex() const {
        return lastFrameIndex_;
    }

private:
    bool hasGeneration_ = false;
    uint32_t generation_ = 0;
    uint32_t lastFrameIndex_ = 0;
    uint32_t generationResetCount_ = 0;
    std::array<uint32_t, kTextureSlotCount> lastFrameByTexture_{};
};

}
