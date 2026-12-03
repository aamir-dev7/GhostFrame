#pragma once

#include <cstdint>

struct EncoderPacketStats {
    int64_t keyframeBytes = 0;
    int keyframeCount = 0;
    int64_t refBytes = 0;
    int refCount = 0;
    int64_t sefBytes = 0;
    int sefCount = 0;
    int64_t bframeBytes = 0;
    int bframeCount = 0;
    int totalPackets = 0;

    void Reset() {
        *this = {};
    }
};
