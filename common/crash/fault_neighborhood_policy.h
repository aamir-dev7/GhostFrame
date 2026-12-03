
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ce::fault_neighborhood {

inline constexpr uint64_t kStackBytes = 1ull << 20;
inline constexpr uint64_t kCodeWindowBeforeBytes = 1024;
inline constexpr uint64_t kCodeWindowAfterBytes = 3072;
inline constexpr uint64_t kRegisterWindowBytes = 4096;
inline constexpr uint64_t kReferenceWindowBytes = 1024;

inline constexpr size_t kMaxCodeWindows = 32;
inline constexpr size_t kMaxRegisterWindows = 16;
inline constexpr size_t kMaxReferenceWindows = 96;
inline constexpr size_t kMaxHarvestedRefsPerWindow = 64;
inline constexpr size_t kMaxRanges = 256;
inline constexpr uint64_t kMaxTotalBytes = 24ull << 20;

struct Range {
    uint64_t start = 0;
    uint64_t size = 0;
};

struct Region {
    uint64_t base = 0;
    uint64_t size = 0;
    uint64_t allocationBase = 0;
    bool committed = false;
    bool readable = false;
    bool executable = false;
    bool valid = false;
};

inline uint64_t RangeEnd(uint64_t start, uint64_t size) {
    return size > UINT64_MAX - start ? UINT64_MAX : start + size;
}

inline bool RangesOverlap(const Range& a, const Range& b) {
    return a.size != 0 && b.size != 0 && a.start < RangeEnd(b.start, b.size) &&
           b.start < RangeEnd(a.start, a.size);
}

inline Range CodeWindow(uint64_t address) {
    Range range;
    range.start = address > kCodeWindowBeforeBytes ? address - kCodeWindowBeforeBytes : 0;
    range.size = kCodeWindowBeforeBytes + kCodeWindowAfterBytes;
    range.size = std::min(range.size, UINT64_MAX - range.start);
    return range;
}

inline Range ReferenceWindow(uint64_t address, uint64_t bytes = kReferenceWindowBytes) {
    Range range;
    range.start = address & ~uint64_t{15};
    range.size = std::min(RangeEnd(bytes, address - range.start), UINT64_MAX - range.start);
    return range;
}

class Budget {
public:
    bool Admit(Range& range) {
        range.size = std::min(range.size, UINT64_MAX - range.start);
        if (range.size == 0 || count_ >= kMaxRanges || usedBytes_ >= kMaxTotalBytes) {
            return false;
        }
        const uint64_t remaining = kMaxTotalBytes - usedBytes_;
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

template <typename QueryFn>
inline bool ResolveCommittedSpanAbove(uint64_t address, uint64_t maxBytes, QueryFn&& query, Range& out) {
    out = {};
    if (address == 0 || maxBytes == 0) {
        return false;
    }

    const Region first = query(address);
    if (!first.valid || !first.committed || first.size == 0) {
        return false;
    }
    if (address < first.base || address >= RangeEnd(first.base, first.size)) {
        return false;
    }

    uint64_t end = RangeEnd(first.base, first.size);
    for (size_t step = 0; step < kMaxRanges; ++step) {
        if (end - address >= maxBytes) {
            break;
        }
        const Region next = query(end);
        if (!next.valid || !next.committed || next.size == 0) {
            break;
        }
        if (next.allocationBase != first.allocationBase || next.base != end) {
            break;
        }
        const uint64_t nextEnd = RangeEnd(next.base, next.size);
        if (nextEnd <= end) break;
        end = nextEnd;
    }

    if (end <= address) {
        return false;
    }
    out.start = address;
    out.size = end - address > maxBytes ? maxBytes : end - address;
    return true;
}

template <typename QueryFn>
inline void ResolveReadableSubranges(Range window, QueryFn&& query, std::vector<Range>& out) {
    if (window.start == 0 || window.size == 0) {
        return;
    }
    const uint64_t windowEnd =
        window.size > UINT64_MAX - window.start ? UINT64_MAX : window.start + window.size;
    uint64_t cursor = window.start;
    for (size_t step = 0; step < kMaxRanges && cursor < windowEnd; ++step) {
        const Region region = query(cursor);
        if (!region.valid || region.size == 0 || region.base > cursor ||
            region.size <= cursor - region.base) {
            break;
        }
        const uint64_t regionEnd =
            region.size > UINT64_MAX - region.base ? UINT64_MAX : region.base + region.size;
        const uint64_t clipEnd = regionEnd < windowEnd ? regionEnd : windowEnd;
        if (clipEnd <= cursor) {
            break;
        }
        if (region.committed && region.readable) {
            const uint64_t subSize = clipEnd - cursor;
            if (!out.empty() && RangeEnd(out.back().start, out.back().size) == cursor) {
                out.back().size = clipEnd - out.back().start;
            } else {
                out.push_back({cursor, subSize});
            }
        }
        cursor = clipEnd;
    }
}

inline void SubtractExistingRanges(Range candidate, const std::vector<Range>& existing,
                                   std::vector<Range>& out) {
    if (candidate.start == 0 || candidate.size == 0) {
        return;
    }
    std::vector<Range> pieces = {candidate};
    std::vector<Range> nextPieces;
    for (const Range& ex : existing) {
        if (ex.size == 0) {
            continue;
        }
        const uint64_t exEnd = ex.size > UINT64_MAX - ex.start ? UINT64_MAX : ex.start + ex.size;
        nextPieces.clear();
        for (const Range& piece : pieces) {
            if (!RangesOverlap(piece, ex)) {
                nextPieces.push_back(piece);
                continue;
            }
            const uint64_t pieceEnd =
                piece.size > UINT64_MAX - piece.start ? UINT64_MAX : piece.start + piece.size;
            if (piece.start < ex.start) {
                nextPieces.push_back({piece.start, ex.start - piece.start});
            }
            if (pieceEnd > exEnd) {
                nextPieces.push_back({exEnd, pieceEnd - exEnd});
            }
        }
        pieces.swap(nextPieces);
        if (pieces.empty()) {
            return;
        }
    }
    out.insert(out.end(), pieces.begin(), pieces.end());
}

struct CodeReference {
    uint64_t address = 0;
    bool code = false;
};

inline uint64_t CodeRelativeTarget(uint64_t address, size_t instructionEnd, int32_t displacement) {
    if (instructionEnd > UINT64_MAX - address) return 0;
    const uint64_t end = address + instructionEnd;
    if (displacement < 0) {
        const uint64_t distance = static_cast<uint64_t>(-static_cast<int64_t>(displacement));
        return distance > end ? 0 : end - distance;
    }
    const auto distance = static_cast<uint64_t>(displacement);
    return distance > UINT64_MAX - end ? 0 : end + distance;
}

inline void HarvestCodeReferences(const uint8_t* code, size_t size, uint64_t codeAddress, size_t maxRefs,
                                  std::vector<CodeReference>& out) {
    if (!code || size < 5 || maxRefs == 0) {
        return;
    }
    const size_t initial = out.size();
    auto append = [&](uint64_t target, bool isCode) {
        if (!target) return;
        for (size_t i = initial; i < out.size(); ++i) {
            if (out[i].address == target) {
                return;
            }
        }
        if (out.size() - initial >= maxRefs) {
            return;
        }
        out.push_back({target, isCode});
    };

    for (size_t i = 0; i + 5 <= size; ++i) {
        const uint8_t* at = code + i;
        if (at[0] == 0xE8) {
            int32_t relative = 0;
            std::memcpy(&relative, at + 1, sizeof(relative));
            append(CodeRelativeTarget(codeAddress, i + 5, relative), true);
            continue;
        }
        if (i + 7 > size) {
            continue;
        }
        const bool rex = at[0] == 0x48 || at[0] == 0x49 || at[0] == 0x4C || at[0] == 0x4D;
        if (!rex || (at[1] != 0x8B && at[1] != 0x8D)) {
            continue;
        }
        const uint8_t modrm = at[2];
        const bool ripRelative = (modrm & 0xC7) == 0x05;
        if (!ripRelative) {
            continue;
        }
        int32_t displacement = 0;
        std::memcpy(&displacement, at + 3, sizeof(displacement));
        append(CodeRelativeTarget(codeAddress, i + 7, displacement), false);
    }
}

struct SectionRange {
    uint64_t rva = 0;
    uint64_t size = 0;
};

inline bool HarvestWritableDataSections(const uint8_t* headers, size_t size, std::vector<SectionRange>& out) {
    constexpr uint32_t kScnMemExecute = 0x20000000;
    constexpr uint32_t kScnMemWrite = 0x80000000;
    constexpr size_t kDosHeaderSize = 0x40;
    constexpr size_t kSectionHeaderSize = 40;

    if (!headers || size < kDosHeaderSize) {
        return false;
    }
    uint32_t lfanew = 0;
    std::memcpy(&lfanew, headers + 0x3C, sizeof(lfanew));
    if (lfanew > size || size - lfanew < 24) {
        return false;
    }
    const uint8_t* nt = headers + lfanew;
    if (nt[0] != 'P' || nt[1] != 'E' || nt[2] != 0 || nt[3] != 0) {
        return false;
    }
    uint16_t sectionCount = 0;
    uint16_t optionalHeaderSize = 0;
    std::memcpy(&sectionCount, nt + 4 + 2, sizeof(sectionCount));
    std::memcpy(&optionalHeaderSize, nt + 4 + 16, sizeof(optionalHeaderSize));

    const size_t sectionTable = static_cast<size_t>(lfanew) + 4 + 20 + optionalHeaderSize;
    if (sectionTable > size || sectionCount * kSectionHeaderSize > size - sectionTable) {
        return false;
    }
    for (uint16_t i = 0; i < sectionCount; ++i) {
        const uint8_t* section = headers + sectionTable + i * kSectionHeaderSize;
        uint32_t virtualSize = 0;
        uint32_t virtualAddress = 0;
        uint32_t rawSize = 0;
        uint32_t characteristics = 0;
        std::memcpy(&virtualSize, section + 8, sizeof(virtualSize));
        std::memcpy(&virtualAddress, section + 12, sizeof(virtualAddress));
        std::memcpy(&rawSize, section + 16, sizeof(rawSize));
        std::memcpy(&characteristics, section + 36, sizeof(characteristics));
        if ((characteristics & kScnMemWrite) == 0 || (characteristics & kScnMemExecute) != 0) {
            continue;
        }
        const uint64_t span = virtualSize > rawSize ? virtualSize : rawSize;
        if (span == 0) {
            continue;
        }
        out.push_back({virtualAddress, span});
    }
    return true;
}

}
