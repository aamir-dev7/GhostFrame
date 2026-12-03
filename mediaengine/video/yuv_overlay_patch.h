#pragma once

#include <d3d11.h>
#include <windows.h>
#include <array>
#include <cstdint>
#include <vector>

class YuvOverlayPatcher {
public:
    struct Layer {
        ID3D11ShaderResourceView* view = nullptr;
        RECT rect = {};
    };
    struct Params {
        bool hdr = false;
        bool eightBit = false;
        bool bt2020 = false;
        bool fullRange = false;
        float rgbLevels = 1023.0f;
    };

    YuvOverlayPatcher() = default;
    ~YuvOverlayPatcher();
    YuvOverlayPatcher(const YuvOverlayPatcher&) = delete;
    YuvOverlayPatcher& operator=(const YuvOverlayPatcher&) = delete;

    bool PrepareShaders();
    bool Init(ID3D11Device* device, ID3D11DeviceContext* context);
    void Release();
    bool Apply(ID3D11Texture2D* source, ID3D11RenderTargetView* lumaTarget, ID3D11RenderTargetView* chromaTarget,
               UINT width, UINT height, const Layer& camera, const Layer& cursor, const Params& params);

    static RECT ChromaFootprint(const RECT& lumaRect, UINT width, UINT height);
    static RECT ClipToFrame(const RECT& rect, UINT width, UINT height);

private:
    static constexpr size_t kShaderCount = 5;
    std::array<std::vector<uint8_t>, kShaderCount> bytecode_;
    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    ID3D11VertexShader* vertexShader_ = nullptr;
    ID3D11PixelShader* lumaShader_ = nullptr;
    ID3D11PixelShader* chromaShader_ = nullptr;
    ID3D11PixelShader* packedLumaShader_ = nullptr;
    ID3D11PixelShader* packedChromaShader_ = nullptr;
    ID3D11Buffer* copyConstants_ = nullptr;
    ID3D11Buffer* patchConstants_ = nullptr;
};
