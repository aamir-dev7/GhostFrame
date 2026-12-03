#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <type_traits>

namespace ce::log_meter {

inline bool ShouldLogCadence(uint32_t callIndex, uint32_t firstBurstCount, uint32_t stride) {
    if (stride == 0) {
        return true;
    }
    return callIndex <= firstBurstCount || (callIndex % stride) == 0;
}

template <typename Field>
inline void MixFieldBytes(uint64_t& hash, const Field& field) noexcept {
    static_assert(std::is_trivially_copyable_v<Field>, "FieldKey hashes raw field bytes");
    unsigned char bytes[sizeof(Field)];
    std::memcpy(bytes, static_cast<const void*>(std::addressof(field)), sizeof(Field));
    for (unsigned char byte : bytes) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
}

template <typename... Fields>
inline uint64_t FieldKey(const Fields&... fields) noexcept {
    uint64_t hash = 14695981039346656037ull;
    (MixFieldBytes(hash, fields), ...);
    return hash == UINT64_MAX ? hash - 1 : hash;
}

class ChangeGate {
public:
    struct Verdict {
        bool log = false;
        uint64_t suppressed = 0;
        explicit operator bool() const { return log; }
    };

    constexpr ChangeGate() = default;
    explicit constexpr ChangeGate(uint64_t heartbeatMs) : heartbeatMs_(heartbeatMs) {}

    Verdict Observe(uint64_t key, uint64_t nowMs = 0) noexcept { return Decide(key, nowMs, false); }

    Verdict Force(uint64_t key, uint64_t nowMs = 0) noexcept { return Decide(key, nowMs, true); }

    Verdict ObserveOrEvery(uint64_t key, uint32_t callIndex, uint32_t stride) noexcept {
        return Decide(key, 0, stride != 0 && callIndex % stride == 0);
    }

    void Reset() noexcept {
        lastKey_.store(UINT64_MAX, std::memory_order_release);
        suppressed_.store(0, std::memory_order_release);
    }

private:
    Verdict Decide(uint64_t key, uint64_t nowMs, bool force) noexcept {
        const uint64_t previous = lastKey_.exchange(key, std::memory_order_acq_rel);
        const bool heartbeat =
            heartbeatMs_ != 0 && nowMs - lastLogMs_.load(std::memory_order_relaxed) >= heartbeatMs_;
        if (previous == key && !heartbeat && !force) {
            suppressed_.fetch_add(1, std::memory_order_relaxed);
            return {};
        }
        lastLogMs_.store(nowMs, std::memory_order_relaxed);
        return {true, suppressed_.exchange(0, std::memory_order_acq_rel)};
    }

    std::atomic<uint64_t> lastKey_{UINT64_MAX};
    std::atomic<uint64_t> lastLogMs_{0};
    std::atomic<uint64_t> suppressed_{0};
    uint64_t heartbeatMs_ = 0;
};

struct SuppressedNote {
    char text[40] = {};
    explicit SuppressedNote(uint64_t suppressed) noexcept {
        if (suppressed != 0)
            std::snprintf(text, sizeof(text), " (+%llu unchanged)", static_cast<unsigned long long>(suppressed));
    }
    const char* c_str() const noexcept { return text; }
};

template <size_t Capacity>
class StreamChangeGate {
    static_assert(Capacity > 0, "StreamChangeGate needs at least one slot");

public:
    ChangeGate::Verdict Observe(uint64_t stream, uint64_t key, uint64_t nowMs = 0) noexcept {
        Slot* slot = SlotFor(stream);
        return slot ? slot->gate.Observe(key, nowMs) : ChangeGate::Verdict{true, 0};
    }

    ChangeGate::Verdict ObserveOrEvery(uint64_t stream, uint64_t key, uint32_t callIndex, uint32_t stride) noexcept {
        Slot* slot = SlotFor(stream);
        return slot ? slot->gate.ObserveOrEvery(key, callIndex, stride) : ChangeGate::Verdict{true, 0};
    }

    ChangeGate::Verdict ObserveOrEveryPerStream(uint64_t stream, uint64_t key, uint32_t stride) noexcept {
        Slot* slot = SlotFor(stream);
        if (!slot)
            return {true, 0};
        const uint32_t callIndex = slot->calls.fetch_add(1, std::memory_order_relaxed) + 1;
        return slot->gate.ObserveOrEvery(key, callIndex, stride);
    }

private:
    struct Slot {
        std::atomic<uint64_t> owner{UINT64_MAX};
        std::atomic<uint32_t> calls{0};
        ChangeGate gate;
    };

    Slot* SlotFor(uint64_t stream) noexcept {
        if (stream == UINT64_MAX)
            return nullptr;
        const size_t idx0 = ((stream * 0x9E3779B97F4A7C15ull) >> 32) % Capacity;
        for (size_t probe = 0; probe < Capacity; ++probe) {
            Slot& slot = slots_[(idx0 + probe) % Capacity];
            uint64_t owner = slot.owner.load(std::memory_order_acquire);
            if (owner == stream) {
                return &slot;
            }
            if (owner == UINT64_MAX &&
                (slot.owner.compare_exchange_strong(owner, stream, std::memory_order_acq_rel) || owner == stream)) {
                return &slot;
            }
        }
        return nullptr;
    }

    Slot slots_[Capacity];
};

template <size_t Capacity>
class KeyedOnce {
public:
    bool FirstTime(uint64_t key) noexcept {
        const uint64_t stored = key == 0 ? 1 : key;
        for (auto& slot : slots_) {
            uint64_t current = slot.load(std::memory_order_acquire);
            if (current == stored)
                return false;
            if (current == 0 && slot.compare_exchange_strong(current, stored, std::memory_order_acq_rel))
                return true;
            if (current == stored)
                return false;
        }
        return true;
    }

private:
    std::atomic<uint64_t> slots_[Capacity] = {};
};

}
