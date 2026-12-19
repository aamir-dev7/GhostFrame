#pragma once

#include <intrin.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>

#include "common/platform/build_identity.h"

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

#include "capture_state.h"

#pragma pack(push, 8)

enum SharedFrameCaptureFlags : uint32_t {
    SHARED_FRAME_CAPTURE_NONE = 0,
    SHARED_FRAME_CAPTURE_FINAL_PRESENTED_OUTPUT = 1u << 0,
    SHARED_FRAME_CAPTURE_DISPLAY_TIMING_WATERMARK = 1u << 1,
    SHARED_FRAME_CAPTURE_DISPLAY_TIMING_RESOLVED = 1u << 2,
};

struct FrameCaptureMetadata {
    int64_t timestampQpc = 0;
    uint64_t displayTimingSequence = 0;
    uint32_t displayTimingGeneration = 0;
    uint32_t captureFlags = SHARED_FRAME_CAPTURE_NONE;
};

struct alignas(8) FrameSlot {
    uint64_t fenceValue;
    int64_t timestamp;
    uint64_t displayTimingSequence;
    uint32_t frameIndex;
    int32_t textureIndex;
    uint32_t sourcePid;
    uint32_t captureFlags;
    uint32_t displayTimingGeneration;
    uint32_t transportGeneration;
    std::atomic<uint32_t> valid{0};
};

struct FrameRingBuffer {
    FrameSlot slots[FRAME_RING_SIZE]{};

    alignas(64) std::atomic<uint32_t> writeIndex{0};

    alignas(64) std::atomic<uint32_t> readIndex{0};

    alignas(64) std::atomic<uint32_t> ingestIndex{0};

    std::atomic<uint32_t> droppedFrames{0};

    uint32_t load_write_index_acquire() const {
        return writeIndex.load(std::memory_order_acquire);
    }
    uint32_t load_read_index_acquire() const {
        return readIndex.load(std::memory_order_acquire);
    }
    uint32_t load_ingest_index_acquire() const {
        return ingestIndex.load(std::memory_order_acquire);
    }
    uint32_t load_write_index_relaxed() const {
        return writeIndex.load(std::memory_order_relaxed);
    }
    uint32_t load_read_index_relaxed() const {
        return readIndex.load(std::memory_order_relaxed);
    }

    void store_write_index_release(uint32_t idx) {
        writeIndex.store(idx, std::memory_order_release);
    }
    void store_read_index_release(uint32_t idx) {
        readIndex.store(idx, std::memory_order_release);
    }
    void store_ingest_index_release(uint32_t idx) {
        ingestIndex.store(idx, std::memory_order_release);
    }
};

struct ShmemBuffer {
    static const int SLOT_COUNT = 2;

    std::atomic<int> writeSlot{0};
    std::atomic<bool> slotReady[SLOT_COUNT];
    struct Geometry {
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t pitch = 0;
    };
    Geometry geometry[SLOT_COUNT]{};
    uint32_t max_width{0};
    uint32_t max_height{0};
    uint32_t slot_size{0};

    ShmemBuffer() {
        writeSlot.store(0);
        for (int i = 0; i < SLOT_COUNT; ++i) {
            slotReady[i].store(false);
        }
    }

    void mark_ready(int slot) {
        if (slot >= 0 && slot < SLOT_COUNT) {
            slotReady[slot].store(true, std::memory_order_release);
        }
    }

    bool check_ready(int slot) const {
        if (slot >= 0 && slot < SLOT_COUNT) {
            return slotReady[slot].load(std::memory_order_acquire);
        }
        return false;
    }

    Geometry ReadGeometry(int slot, size_t mappedBytes) const {
        if (!check_ready(slot))
            return {};
        constexpr size_t headerBytes = (sizeof(ShmemBuffer) + 15) & ~size_t{15};
        if (mappedBytes < headerBytes || slot_size > (mappedBytes - headerBytes) / SLOT_COUNT)
            return {};
        const Geometry value = geometry[slot];
        if (!value.width || !value.height || value.width > max_width || value.height > max_height ||
            value.pitch < static_cast<uint64_t>(value.width) * 4 ||
            static_cast<uint64_t>(value.pitch) * value.height > slot_size)
            return {};
        return value;
    }

    void reset_ready(int slot) {
        if (slot >= 0 && slot < SLOT_COUNT) {
            slotReady[slot].store(false, std::memory_order_relaxed);
        }
    }

    uint8_t* GetData(int slot) {
        if (slot < 0 || slot >= SLOT_COUNT || slot_size == 0)
            return nullptr;
        constexpr size_t headerSize = (sizeof(ShmemBuffer) + 15) & ~size_t{15};
        // slot_size and the max geometry are shared state: cap the stride so
        // corrupt values cannot make this pointer arithmetic leave the region.
        const uint64_t maxSlotSize = static_cast<uint64_t>(max_width) * static_cast<uint64_t>(max_height) * 4u;
        if (maxSlotSize != 0 && slot_size > maxSlotSize)
            return nullptr;
        const uint64_t offset = static_cast<uint64_t>(static_cast<uint32_t>(slot)) * static_cast<uint64_t>(slot_size);
        if (offset > SIZE_MAX - headerSize)
            return nullptr;
        return reinterpret_cast<uint8_t*>(this) + headerSize + static_cast<size_t>(offset);
    }

    static constexpr size_t CalculateSize(uint32_t width, uint32_t height) {
        constexpr size_t headerSize = (sizeof(ShmemBuffer) + 15) & ~size_t{15};
        return headerSize + static_cast<size_t>(SLOT_COUNT) * static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    }
};

enum SharedSystemMetricsValidity : uint32_t {
    SYSTEM_METRIC_GPU_USAGE_VALID = 1u << 0,
    SYSTEM_METRIC_VRAM_USAGE_VALID = 1u << 1,
    SYSTEM_METRIC_VRAM_TOTAL_VALID = 1u << 2,
    SYSTEM_METRIC_CPU_TEMPERATURE_VALID = 1u << 3,
    SYSTEM_METRIC_GPU_TEMPERATURE_VALID = 1u << 4,
    SYSTEM_METRIC_CPU_PACKAGE_POWER_VALID = 1u << 5,
    SYSTEM_METRIC_GPU_PACKAGE_POWER_VALID = 1u << 6,
    SYSTEM_METRIC_GPU_FAN_VALID = 1u << 7,
    SYSTEM_METRIC_CPU_CORE_CLOCK_VALID = 1u << 8,
    SYSTEM_METRIC_GPU_CORE_CLOCK_VALID = 1u << 9,
    SYSTEM_METRIC_GPU_MEMORY_CLOCK_VALID = 1u << 10,
    SYSTEM_METRIC_GPU_VOLTAGE_VALID = 1u << 11,
    SYSTEM_METRIC_CPU_MAX_CORE_CLOCK_VALID = 1u << 12,
};

enum SharedSystemMetricsAdapterSource : uint32_t {
    SYSTEM_METRICS_ADAPTER_UNAVAILABLE = 0,
    SYSTEM_METRICS_ADAPTER_HOOK_LUID = 1,
    SYSTEM_METRICS_ADAPTER_PROCESS_ENGINE = 2,
    SYSTEM_METRICS_ADAPTER_RETAINED_PROCESS_ENGINE = 3,
    SYSTEM_METRICS_ADAPTER_CAPTURE_DEVICE = 4,
};

#pragma pack(pop)
