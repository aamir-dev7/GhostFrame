#pragma once

#include <d3d11.h>
#include <windows.h>
#include <array>
#include <cstdint>
#include <memory>
#include "common/capture/cursor_capture_state.h"
#include "common/logging/log_meter.h"

enum class CursorColorMode : uint32_t {
    Sdr = 0,
    ScRgb = 1,
    Hdr10Pq = 2,
};

struct CursorBitmapData {
    std::unique_ptr<uint8_t[]> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    int32_t hotspotX = 0;
    int32_t hotspotY = 0;
    bool isMonochrome = false;
};

std::unique_ptr<uint8_t[]> ScaleBitmapNearestNeighbor(const uint8_t* src, uint32_t srcW, uint32_t srcH, uint32_t dstW,
                                                      uint32_t dstH);

class CursorRenderer {
public:
    CursorRenderer();
    ~CursorRenderer();

    bool Init(ID3D11Device* device, ID3D11DeviceContext* context);

    void Cleanup();

    bool CompositeOntoFrame(ID3D11Texture2D* targetTexture, int frameWidth, int frameHeight,
                            const ce::cursor::CaptureState& state, CursorColorMode colorMode,
                            float paperWhiteNits, int viewportOriginX = 0, int viewportOriginY = 0);

    bool GetCursorFrameRect(int frameWidth, int frameHeight, const ce::cursor::CaptureState& state, RECT* result);

    bool LoadCursorBitmap(HCURSOR cursor, uint32_t requestedWidth, uint32_t requestedHeight, CursorBitmapData* result);

private:
    bool ExtractCursorBitmap(HICON icon, uint8_t** outBitmap, uint32_t* outWidth, uint32_t* outHeight,
                             bool* outIsMonochrome);

    bool UpdateCursorTexture(const ce::cursor::CaptureState& state);

    bool CreateRenderingResources();
    ID3D11RenderTargetView* GetTargetRenderView(ID3D11Texture2D* targetTexture, const D3D11_TEXTURE2D_DESC& targetDesc);
    void LogTargetViewRefused(const D3D11_TEXTURE2D_DESC& targetDesc, HRESULT hr);
    void ClearTargetRenderViewCache();

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    ID3D11Texture2D* cursorTexture = nullptr;
    ID3D11ShaderResourceView* cursorSRV = nullptr;
    ID3D11VertexShader* vertexShader = nullptr;
    ID3D11PixelShader* pixelShader = nullptr;
    ID3D11Buffer* vertexBuffer = nullptr;
    ID3D11Buffer* constantBuffer = nullptr;
    ID3D11SamplerState* sampler = nullptr;
    ID3D11BlendState* blendState = nullptr;
    ID3D11RasterizerState* rasterizerState = nullptr;

    HCURSOR lastCursor = nullptr;
    uint32_t lastRequestedWidth = 0;
    uint32_t lastRequestedHeight = 0;
    int hotspotX = 0;
    int hotspotY = 0;
    uint32_t cursorWidth = 0;
    uint32_t cursorHeight = 0;
    bool isMonochrome = false;
    bool resourcesCreated = false;
    CursorColorMode lastLoggedColorMode = CursorColorMode::Sdr;
    float lastLoggedPaperWhiteNits = -1.0f;
    DXGI_FORMAT lastLoggedTargetFormat = DXGI_FORMAT_UNKNOWN;

    static constexpr std::size_t kTargetRtvCacheSize = 64;
    struct TargetRtvCacheEntry {
        ID3D11Texture2D* texture = nullptr;
        ID3D11RenderTargetView* view = nullptr;
        uint64_t lastUsed = 0;
    };
    std::array<TargetRtvCacheEntry, kTargetRtvCacheSize> targetRtvCache{};
    uint64_t targetRtvUseCounter = 0;
    uint32_t targetRtvWidth = 0;
    uint32_t targetRtvHeight = 0;
    uint32_t targetRtvArraySize = 0;
    DXGI_FORMAT targetRtvFormat = DXGI_FORMAT_UNKNOWN;
    DXGI_SAMPLE_DESC targetRtvSampleDesc = {};
    ce::log_meter::ChangeGate targetViewRefusedLog{30000};

    struct CursorConstants {
        float cursorX;
        float cursorY;
        float cursorWidth;
        float cursorHeight;
        float colorMode;
        float paperWhiteNits;
        float padding0;
        float padding1;
    };
};
