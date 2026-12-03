#pragma once

#include <cstddef>
#include <cstdint>

namespace ce::media::av1 {

inline constexpr int kNumRefFrames = 8;
inline constexpr int kMaxOperatingPoints = 32;
inline constexpr uint8_t kSelectScreenContentTools = 2;
inline constexpr uint8_t kSelectIntegerMv = 2;
inline constexpr size_t kMaxShowExistingUnitBytes = 16;

enum class FrameType : uint8_t { Key = 0, Inter = 1, IntraOnly = 2, Switch = 3 };

enum class ParseStatus : uint8_t {
    Ok,
    Truncated,
    NoSequence,
    Unsupported,
};

struct SequenceHeader {
    bool valid = false;
    uint8_t profile = 0;
    bool reducedStillPicture = false;
    bool timingInfoPresent = false;
    bool equalPictureInterval = false;
    bool decoderModelInfoPresent = false;
    uint8_t bufferRemovalTimeLength = 0;
    uint8_t framePresentationTimeLength = 0;
    uint8_t operatingPointCount = 0;
    uint16_t operatingPointIdc[kMaxOperatingPoints] = {};
    bool decoderModelPresentForOp[kMaxOperatingPoints] = {};
    bool frameIdNumbersPresent = false;
    uint8_t frameIdLength = 0;
    uint8_t forceScreenContentTools = 0;
    uint8_t forceIntegerMv = 0;
    uint8_t orderHintBits = 0;
};

struct FrameHeader {
    bool showExistingFrame = false;
    uint8_t frameToShowMapIdx = 0;
    FrameType frameType = FrameType::Key;
    bool showFrame = false;
    bool showableFrame = false;
    uint8_t refreshFrameFlags = 0;
    uint32_t currentFrameId = 0;
};

struct TemporalUnitInfo {
    bool sequenceHeaderSeen = false;
    bool extensionSeen = false;
    int frameHeaders = 0;
    FrameHeader frame;
};

struct ParseResult {
    ParseStatus status = ParseStatus::Ok;
    const char* reason = "";
};

ParseResult ParseSequenceHeaderObu(const uint8_t* payload, size_t size, SequenceHeader* out);

ParseResult ParseTemporalUnit(const uint8_t* data, size_t size, SequenceHeader* sequence, TemporalUnitInfo* out);

ParseResult CanWriteShowExisting(const SequenceHeader& sequence);

size_t WriteShowExistingTemporalUnit(const SequenceHeader& sequence, uint8_t mapIdx, uint32_t displayFrameId,
                                     uint8_t* out, size_t capacity);

}
