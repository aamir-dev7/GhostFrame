#pragma once

#include <cstdint>

struct MediaEngineRetainedFrameQuery {
    uint32_t size = sizeof(MediaEngineRetainedFrameQuery);
    uint32_t sourceFormat = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool sourceIsHdr = false;
    bool sameDevice = false;
    bool splitShareNv12 = false;
    bool splitShareP010 = false;
    bool splitSharePackedP010 = false;
    bool allowPackedP010 = false;
};

struct MediaEngineRetainedFrameRoute {
    uint32_t size = sizeof(MediaEngineRetainedFrameRoute);
    uint32_t yuvFormat = 0;
    uint32_t normalizeTransform = 0;
    uint32_t rgbLevels = 0;
    bool hdrOutput = false;
    bool bt2020 = false;
    bool fullRange = false;
    char reason[48] = {};
};

struct MediaEngineRetainedFrameConversion {
    uint32_t size = sizeof(MediaEngineRetainedFrameConversion);
    void* sourceView = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    void* lumaTarget = nullptr;
    void* chromaTarget = nullptr;
    void* packedTarget = nullptr;
    MediaEngineRetainedFrameRoute route;
};
