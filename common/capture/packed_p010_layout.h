#pragma once

#include <dxgiformat.h>
#include <cstdint>

namespace ce::packed_p010 {

inline constexpr DXGI_FORMAT kSlotFormat = DXGI_FORMAT_R16_UINT;
inline constexpr uint32_t kBitsPerPixel = 16;
inline constexpr uint32_t kCodeMask = 0x3FFu;
inline constexpr uint32_t kNeutralChroma = 512u;
inline constexpr uint32_t kPieceBits = 5;
inline constexpr uint32_t kPieceMask = (1u << kPieceBits) - 1u;

inline bool IsSlotFormat(DXGI_FORMAT format) {
    return format == kSlotFormat;
}

inline uint32_t PieceIndex(uint32_t x, uint32_t y) {
    return (x & 1u) | ((y & 1u) << 1);
}

inline uint32_t BlockWord(uint32_t cb, uint32_t cr) {
    return ((cb & kCodeMask) ^ kNeutralChroma) | (((cr & kCodeMask) ^ kNeutralChroma) << 10);
}

inline uint16_t PackTexel(uint32_t luma, uint32_t blockWord, uint32_t piece) {
    const uint32_t bits = (blockWord >> (kPieceBits * (piece & 3u))) & kPieceMask;
    return static_cast<uint16_t>((luma & kCodeMask) | (bits << 10));
}

inline uint32_t LumaCode(uint16_t texel) {
    return texel & kCodeMask;
}

inline void ChromaCodes(const uint16_t (&blockTexels)[4], uint32_t* cb, uint32_t* cr) {
    uint32_t word = 0;
    for (uint32_t piece = 0; piece < 4; ++piece)
        word |= ((static_cast<uint32_t>(blockTexels[piece]) >> 10) & kPieceMask) << (kPieceBits * piece);
    *cb = (word & kCodeMask) ^ kNeutralChroma;
    *cr = ((word >> 10) & kCodeMask) ^ kNeutralChroma;
}

inline uint16_t NeutralTexel(uint32_t luma) {
    return static_cast<uint16_t>(luma & kCodeMask);
}

}
