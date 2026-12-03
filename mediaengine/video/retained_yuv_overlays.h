#pragma once

#include <d3d11.h>
#include <atomic>
#include <cstdint>

#include "packed_p010_unpacker.h"
#include "yuv_overlay_patch.h"

struct RetainedYuvOverlayLayer {
    ID3D11Texture2D* texture = nullptr;
    ID3D11RenderTargetView* renderTarget = nullptr;
    ID3D11ShaderResourceView* view = nullptr;
    UINT width = 0;
    UINT height = 0;
    bool Prepare(ID3D11Device* device, ID3D11DeviceContext* context, const RECT& rect);
    void Release();
};

struct RetainedYuvOverlays {
    PackedP010Unpacker unpacker;
    YuvOverlayPatcher patcher;
    RetainedYuvOverlayLayer camera;
    RetainedYuvOverlayLayer cursor;
    std::atomic<uint32_t> rgbLevels{1023u};
    uint64_t frames = 0;
    uint64_t patchedFrames = 0;
    uint64_t patchFailures = 0;
    uint64_t layerFailures = 0;
    uint64_t packedUnpacks = 0;
    uint64_t unpackFailures = 0;
    uint64_t lastSummaryTick = 0;
    bool firstFrameLogged = false;
    bool sharedSlotLogged = false;

    void Release();
};
