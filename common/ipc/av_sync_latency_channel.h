#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace ce::av_sync {

inline constexpr uint32_t kLatencyChannelMagic = 0x43415641;
inline constexpr uint32_t kLatencyChannelVersion = 1;
inline constexpr size_t kLatencyChannelKeyCapacity = 256;
inline constexpr size_t kLatencyChannelMaxEntries = 4;

struct LatencyChannelEntry {
    char key[kLatencyChannelKeyCapacity];
    double latencyMs;
};

struct LatencyChannelBlock {
    uint32_t magic;
    uint32_t version;
    uint32_t structSize;
    uint32_t entryCount;
    std::atomic<uint64_t> sequence;
    LatencyChannelEntry entries[kLatencyChannelMaxEntries];
};

static_assert(std::atomic<uint64_t>::is_always_lock_free,
              "the latency channel sequence must be lock-free to be shared across processes");

inline void InitLatencyChannel(LatencyChannelBlock& block) {
    std::memset(block.entries, 0, sizeof(block.entries));
    block.magic = kLatencyChannelMagic;
    block.version = kLatencyChannelVersion;
    block.structSize = static_cast<uint32_t>(sizeof(LatencyChannelBlock));
    block.entryCount = 0;
    block.sequence.store(0, std::memory_order_release);
}

inline bool IsLatencyChannelCompatible(const LatencyChannelBlock& block) {
    return block.magic == kLatencyChannelMagic && block.version == kLatencyChannelVersion &&
           block.structSize == static_cast<uint32_t>(sizeof(LatencyChannelBlock)) &&
           block.entryCount <= kLatencyChannelMaxEntries;
}

inline bool LatencyChannelKeyFits(const std::string& key) {
    return !key.empty() && key.size() < kLatencyChannelKeyCapacity;
}

inline bool LookupLatencyChannel(const LatencyChannelBlock& block, const std::string& key, double* outMs) {
    if (!LatencyChannelKeyFits(key)) {
        return false;
    }
    const uint64_t before = block.sequence.load(std::memory_order_acquire);
    if ((before & 1ULL) != 0ULL || !IsLatencyChannelCompatible(block)) {
        return false;
    }
    double found = 0.0;
    bool hit = false;
    for (uint32_t i = 0; i < block.entryCount && i < kLatencyChannelMaxEntries; ++i) {
        const LatencyChannelEntry& entry = block.entries[i];
        if (entry.key[kLatencyChannelKeyCapacity - 1] != '\0') {
            continue;
        }
        if (key == entry.key) {
            found = entry.latencyMs;
            hit = true;
            break;
        }
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    if (block.sequence.load(std::memory_order_acquire) != before) {
        return false;
    }
    if (hit && outMs) {
        *outMs = found;
    }
    return hit;
}

inline bool UpsertLatencyChannel(LatencyChannelBlock& block, const std::string& key, double latencyMs) {
    if (!LatencyChannelKeyFits(key) || !IsLatencyChannelCompatible(block)) {
        return false;
    }
    block.sequence.fetch_add(1, std::memory_order_acq_rel);
    std::atomic_thread_fence(std::memory_order_release);

    uint32_t slot = kLatencyChannelMaxEntries;
    for (uint32_t i = 0; i < block.entryCount && i < kLatencyChannelMaxEntries; ++i) {
        if (block.entries[i].key[kLatencyChannelKeyCapacity - 1] != '\0') {
            continue;
        }
        if (key == block.entries[i].key) {
            slot = i;
            break;
        }
    }
    if (slot == kLatencyChannelMaxEntries) {
        if (block.entryCount < kLatencyChannelMaxEntries) {
            slot = block.entryCount;
            ++block.entryCount;
        } else {
            std::memmove(&block.entries[0], &block.entries[1],
                         sizeof(LatencyChannelEntry) * (kLatencyChannelMaxEntries - 1));
            slot = kLatencyChannelMaxEntries - 1;
        }
    }

    std::memset(block.entries[slot].key, 0, kLatencyChannelKeyCapacity);
    std::memcpy(block.entries[slot].key, key.c_str(), key.size());
    block.entries[slot].latencyMs = latencyMs;

    std::atomic_thread_fence(std::memory_order_release);
    block.sequence.fetch_add(1, std::memory_order_acq_rel);
    return true;
}

void* GetSessionLatencyChannelChildHandle();

void ReleaseSessionLatencyChannel();

LatencyChannelBlock* MapInheritedLatencyChannel(void* inheritedHandle);
void UnmapInheritedLatencyChannel(LatencyChannelBlock* block);

}
