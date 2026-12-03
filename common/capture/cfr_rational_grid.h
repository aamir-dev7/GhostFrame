#pragma once

#include <stdint.h>
#include <limits>

namespace ce::cfr_grid {

inline bool TryGetSlotOffsetQpc(uint64_t ticks, int64_t qpcFrequency, int fps, int64_t* offsetQpc) {
    if (!offsetQpc || qpcFrequency <= 0 || fps <= 0) {
        return false;
    }
    const uint64_t frequency = static_cast<uint64_t>(qpcFrequency);
    const uint64_t rate = static_cast<uint64_t>(fps);
    const uint64_t wholeSeconds = ticks / rate;
    const uint64_t remainderTicks = ticks % rate;
    const uint64_t maxOffset = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
    if (wholeSeconds > maxOffset / frequency) {
        return false;
    }
    const uint64_t wholeQpc = wholeSeconds * frequency;
    const uint64_t fractionQpc = (remainderTicks * frequency) / rate;
    if (wholeQpc > maxOffset - fractionQpc) {
        return false;
    }
    *offsetQpc = static_cast<int64_t>(wholeQpc + fractionQpc);
    return true;
}

inline int64_t GetSlotQpc(int64_t originQpc, uint64_t ticks, int64_t qpcFrequency, int fps, int64_t fallbackQpc) {
    int64_t offsetQpc = 0;
    if (!TryGetSlotOffsetQpc(ticks, qpcFrequency, fps, &offsetQpc) ||
        originQpc > std::numeric_limits<int64_t>::max() - offsetQpc) {
        return fallbackQpc;
    }
    return originQpc + offsetQpc;
}

inline uint64_t GetSlotIndexAtOrBefore(int64_t elapsedQpc, int64_t qpcFrequency, int fps) {
    if (elapsedQpc < 0 || qpcFrequency <= 0 || fps <= 0) {
        return 0;
    }
    const uint64_t frequency = static_cast<uint64_t>(qpcFrequency);
    const uint64_t rate = static_cast<uint64_t>(fps);
    const uint64_t shifted = static_cast<uint64_t>(elapsedQpc) + 1;
    const uint64_t wholeSeconds = shifted / frequency;
    const uint64_t remainderQpc = shifted % frequency;
    if (remainderQpc == 0) {
        return wholeSeconds * rate - 1;
    }
    return wholeSeconds * rate + (remainderQpc * rate - 1) / frequency;
}

inline int64_t NextSlotIntervalQpc(int64_t qpcFrequency, int fps, int64_t& remainder) {
    if (qpcFrequency <= 0 || fps <= 0) {
        remainder = 0;
        return 0;
    }
    int64_t interval = qpcFrequency / fps;
    remainder += qpcFrequency % fps;
    if (remainder >= fps) {
        remainder -= fps;
        ++interval;
    }
    return interval;
}

}
