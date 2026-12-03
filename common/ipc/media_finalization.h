#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ce::media_result {

enum class Status : uint32_t {
    kNone = 0,
    kSaved = 1,
    kFailed = 2,
    kCanceled = 3,
    kLost = 4,
};

inline constexpr uint32_t kFlagVideoDegraded = 1u << 0;
inline constexpr uint32_t kFlagAudioDegraded = 1u << 1;
inline constexpr uint32_t kFlagLiveStream = 1u << 2;
inline constexpr uint32_t kFlagPathOmitted = 1u << 3;

inline const char* StatusName(Status status) {
    switch (status) {
        case Status::kNone:
            return "none";
        case Status::kSaved:
            return "saved";
        case Status::kFailed:
            return "failed";
        case Status::kCanceled:
            return "canceled";
        case Status::kLost:
            return "lost";
    }
    return "unknown";
}

struct Result {
    Status status = Status::kNone;
    uint32_t flags = 0;
    uint32_t finalizationCount = 0;
    std::vector<std::string> paths;
};

inline constexpr uint32_t kExitCodeInitFailed = 1u;
inline constexpr uint32_t kExitCodeMagic = 0x43450000u;
inline constexpr uint32_t kExitCodeMagicMask = 0xFFFF0000u;
inline constexpr uint32_t kExitCodeFlagsShift = 8;

enum class ExitKind : uint8_t {
    kClean,
    kResult,
    kAbnormal,
};

struct DecodedExit {
    ExitKind kind = ExitKind::kAbnormal;
    Status status = Status::kLost;
    uint32_t flags = 0;
};

inline uint32_t EncodeExitCode(Status status, uint32_t flags) {
    switch (status) {
        case Status::kNone:
            return 0u;
        case Status::kSaved:
        case Status::kFailed:
        case Status::kCanceled:
            return kExitCodeMagic | ((flags & 0xFFu) << kExitCodeFlagsShift) | static_cast<uint32_t>(status);
        case Status::kLost:
        default:
            return kExitCodeInitFailed;
    }
}

inline DecodedExit DecodeExitCode(uint32_t exitCode) {
    if (exitCode == 0u)
        return {ExitKind::kClean, Status::kNone, 0u};
    if ((exitCode & kExitCodeMagicMask) == kExitCodeMagic) {
        const uint32_t status = exitCode & 0xFFu;
        if (status >= static_cast<uint32_t>(Status::kSaved) && status <= static_cast<uint32_t>(Status::kCanceled))
            return {ExitKind::kResult, static_cast<Status>(status), (exitCode >> kExitCodeFlagsShift) & 0xFFu};
    }
    return {ExitKind::kAbnormal, Status::kLost, 0u};
}

inline uint32_t CopyOutputPath(const std::string& path, char* buffer, uint32_t capacity) {
    const uint32_t length = static_cast<uint32_t>(path.size() < 0xFFFFFFFFu ? path.size() : 0xFFFFFFFEu);
    if (buffer && capacity > length) {
        std::memcpy(buffer, path.data(), length);
        buffer[length] = '\0';
    }
    return length;
}

struct FinalizationInputs {
    bool canceled = false;
    bool outputSaved = false;
    bool liveStream = false;
    bool videoDegraded = false;
    bool audioDegraded = false;
    std::string outputPath;
};

inline Result BuildResult(const FinalizationInputs& inputs, uint32_t previousCount) {
    Result result;
    result.status = inputs.outputSaved ? Status::kSaved : (inputs.canceled ? Status::kCanceled : Status::kFailed);
    if (inputs.videoDegraded && inputs.outputSaved)
        result.flags |= kFlagVideoDegraded;
    if (inputs.audioDegraded && inputs.outputSaved)
        result.flags |= kFlagAudioDegraded;
    if (inputs.liveStream)
        result.flags |= kFlagLiveStream;
    if (inputs.outputSaved && !inputs.liveStream) {
        if (inputs.outputPath.empty())
            result.flags |= kFlagPathOmitted;
        else
            result.paths.push_back(inputs.outputPath);
    }
    result.finalizationCount = previousCount + 1;
    return result;
}

inline constexpr uint32_t kSlotMagic = 0x52464543;
inline constexpr uint32_t kSlotVersion = 1;
inline constexpr size_t kMaxPaths = 8;
inline constexpr size_t kPathCapacity = 4000;

struct Slot {
    uint32_t magic;
    uint32_t version;
    uint32_t structSize;
    uint32_t reserved0;
    std::atomic<uint64_t> sequence;
    uint32_t finalizationCount;
    uint32_t status;
    uint32_t flags;
    uint32_t pathCount;
    uint32_t pathBytes;
    uint32_t reserved1;
    char paths[kPathCapacity];
};

static_assert(std::atomic<uint64_t>::is_always_lock_free,
              "the result slot sequence must be lock-free to be shared across processes");
static_assert(sizeof(Slot) <= 4096, "the result slot must stay within one page");

inline void InitSlot(Slot& slot) {
    std::memset(slot.paths, 0, sizeof(slot.paths));
    slot.magic = kSlotMagic;
    slot.version = kSlotVersion;
    slot.structSize = static_cast<uint32_t>(sizeof(Slot));
    slot.reserved0 = 0;
    slot.finalizationCount = 0;
    slot.status = static_cast<uint32_t>(Status::kNone);
    slot.flags = 0;
    slot.pathCount = 0;
    slot.pathBytes = 0;
    slot.reserved1 = 0;
    slot.sequence.store(0, std::memory_order_release);
}

inline bool IsSlotCompatible(const Slot& slot) {
    return slot.magic == kSlotMagic && slot.version == kSlotVersion &&
           slot.structSize == static_cast<uint32_t>(sizeof(Slot));
}

inline bool PublishResult(Slot& slot, const Result& result) {
    if (!IsSlotCompatible(slot))
        return false;

    bool intact = result.paths.size() <= kMaxPaths;
    size_t bytes = 0;
    for (const std::string& path : result.paths) {
        if (path.empty() || path.find('\0') != std::string::npos) {
            intact = false;
            break;
        }
        bytes += path.size() + 1;
    }
    intact = intact && bytes <= kPathCapacity;

    uint32_t flags = result.flags;
    if (!intact)
        flags |= kFlagPathOmitted;

    slot.sequence.fetch_add(1, std::memory_order_acq_rel);
    std::atomic_thread_fence(std::memory_order_release);
    std::memset(slot.paths, 0, sizeof(slot.paths));
    uint32_t pathCount = 0;
    size_t offset = 0;
    if (intact) {
        for (const std::string& path : result.paths) {
            std::memcpy(slot.paths + offset, path.data(), path.size());
            offset += path.size() + 1;
            ++pathCount;
        }
    }
    slot.status = static_cast<uint32_t>(result.status);
    slot.flags = flags;
    slot.pathCount = pathCount;
    slot.pathBytes = static_cast<uint32_t>(intact ? offset : 0);
    slot.finalizationCount = result.finalizationCount;
    std::atomic_thread_fence(std::memory_order_release);
    slot.sequence.fetch_add(1, std::memory_order_acq_rel);
    return intact;
}

inline bool ReadResult(const Slot& slot, Result& out) {
    const uint64_t before = slot.sequence.load(std::memory_order_acquire);
    if ((before & 1ULL) != 0ULL || !IsSlotCompatible(slot))
        return false;

    Result copy;
    copy.finalizationCount = slot.finalizationCount;
    const uint32_t status = slot.status;
    copy.flags = slot.flags;
    const uint32_t pathCount = slot.pathCount;
    const uint32_t pathBytes = slot.pathBytes;
    char paths[kPathCapacity];
    std::memcpy(paths, slot.paths, sizeof(paths));
    std::atomic_thread_fence(std::memory_order_acquire);
    if (slot.sequence.load(std::memory_order_acquire) != before)
        return false;

    if (copy.finalizationCount == 0)
        return false;
    if (status < static_cast<uint32_t>(Status::kNone) || status > static_cast<uint32_t>(Status::kCanceled))
        return false;
    copy.status = static_cast<Status>(status);
    if (pathCount > kMaxPaths || pathBytes > kPathCapacity)
        return false;

    size_t offset = 0;
    for (uint32_t i = 0; i < pathCount; ++i) {
        if (offset >= pathBytes)
            return false;
        const void* end = std::memchr(paths + offset, '\0', pathBytes - offset);
        if (!end)
            return false;
        const size_t length = static_cast<size_t>(static_cast<const char*>(end) - (paths + offset));
        if (length == 0)
            return false;
        copy.paths.emplace_back(paths + offset, length);
        offset += length + 1;
    }
    if (offset != pathBytes)
        return false;
    out = std::move(copy);
    return true;
}

struct Resolution {
    Result result;
    bool fromSlot = false;
    bool abnormalExit = false;
    bool statusDisagreed = false;
};

inline Resolution Resolve(uint32_t exitCode, const Result* slotResult) {
    Resolution resolution;
    const DecodedExit exit = DecodeExitCode(exitCode);
    resolution.abnormalExit = exit.kind == ExitKind::kAbnormal;

    if (slotResult && slotResult->finalizationCount > 0) {
        resolution.result = *slotResult;
        resolution.fromSlot = true;
        resolution.statusDisagreed = exit.kind == ExitKind::kResult && exit.status != slotResult->status;
        return resolution;
    }

    resolution.result.status = exit.status;
    resolution.result.flags = exit.flags;
    if (exit.kind == ExitKind::kResult && exit.status == Status::kSaved &&
        (exit.flags & kFlagLiveStream) == 0)
        resolution.result.flags |= kFlagPathOmitted;
    return resolution;
}

class ResultSlot {
public:
    static std::unique_ptr<ResultSlot> Create();
    ~ResultSlot();
    ResultSlot(const ResultSlot&) = delete;
    ResultSlot& operator=(const ResultSlot&) = delete;

    void* ChildHandle() const;
    bool Read(Result& out) const;

private:
    ResultSlot() = default;
    void* mapping_ = nullptr;
    Slot* slot_ = nullptr;
};

Slot* MapInheritedSlot(void* inheritedHandle);
void UnmapInheritedSlot(Slot* slot);

}
