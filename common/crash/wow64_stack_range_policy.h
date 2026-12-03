
#pragma once

#include <cstddef>
#include <cstdint>

namespace ce::wow64_stack_ranges {

inline constexpr uint64_t kMaxRangeBytesPerThread = 1ull << 20;
inline constexpr uint64_t kMaxTotalRangeBytes = 64ull << 20;
inline constexpr size_t kMaxRanges = 512;

inline constexpr uint64_t kWow64AddressLimit = 1ull << 32;

struct Region {
    uint64_t base = 0;
    uint64_t size = 0;
    uint64_t allocationBase = 0;
    bool committed = false;
    bool valid = false;
};

struct Range {
    uint64_t start = 0;
    uint64_t size = 0;
};

template <typename QueryFn>
inline bool ResolveStackRange(uint64_t stackPointer, QueryFn&& query, Range& out) {
    out = {};
    if (stackPointer == 0 || stackPointer >= kWow64AddressLimit) {
        return false;
    }

    const Region first = query(stackPointer);
    if (!first.valid || !first.committed || first.size == 0) {
        return false;
    }
    if (stackPointer < first.base || stackPointer >= first.base + first.size) {
        return false;
    }

    uint64_t end = first.base + first.size;
    for (size_t step = 0; step < kMaxRanges; ++step) {
        if (end >= kWow64AddressLimit) {
            break;
        }
        const Region next = query(end);
        if (!next.valid || !next.committed || next.size == 0) {
            break;
        }
        if (next.allocationBase != first.allocationBase || next.base != end) {
            break;
        }
        end = next.base + next.size;
    }

    if (end <= stackPointer) {
        return false;
    }
    uint64_t size = end - stackPointer;
    if (size > kMaxRangeBytesPerThread) {
        size = kMaxRangeBytesPerThread;
    }
    out.start = stackPointer;
    out.size = size;
    return true;
}

class RangeBudget {
public:
    bool Admit(Range& range) {
        if (range.size == 0 || count_ >= kMaxRanges || usedBytes_ >= kMaxTotalRangeBytes) {
            return false;
        }
        const uint64_t remaining = kMaxTotalRangeBytes - usedBytes_;
        if (range.size > remaining) {
            range.size = remaining;
        }
        usedBytes_ += range.size;
        ++count_;
        return true;
    }

    size_t Count() const {
        return count_;
    }
    uint64_t UsedBytes() const {
        return usedBytes_;
    }

private:
    size_t count_ = 0;
    uint64_t usedBytes_ = 0;
};

}
