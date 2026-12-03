#pragma once

#include <algorithm>
#include <cstdint>

extern "C" {
#include <libavutil/mathematics.h>
}

namespace ce::mux {

inline int64_t CfrVideoPacketDurationCeilingSlots(int64_t heldSlots) {
    return 2 + std::max<int64_t>(0, heldSlots);
}

inline int64_t ClampCfrVideoPacketDuration(int64_t duration, int64_t heldSlots, AVRational codecTimeBase,
                                           AVRational streamTimeBase) {
    const int64_t ceiling = std::max<int64_t>(
        2, av_rescale_q(CfrVideoPacketDurationCeilingSlots(heldSlots), codecTimeBase, streamTimeBase));
    return std::min(duration, ceiling);
}

}
