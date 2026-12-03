#pragma once

#include <d3d11.h>
#include <cstdint>

#include "rgb_yuv_draw.h"
#include "video_format_policy.h"

class RetainedYuvConverter {
public:
    struct Request {
        ID3D11ShaderResourceView* source = nullptr;
        UINT width = 0;
        UINT height = 0;
        ID3D11RenderTargetView* lumaTarget = nullptr;
        ID3D11RenderTargetView* chromaTarget = nullptr;
        ID3D11RenderTargetView* packedTarget = nullptr;
        bool eightBit = false;
        ce::video_format::RgbColorTransform normalize = ce::video_format::RgbColorTransform::kNone;
        bool hdrOutput = false;
        bool bt2020 = false;
        bool fullRange = false;
    };

    RetainedYuvConverter() = default;
    ~RetainedYuvConverter();
    RetainedYuvConverter(const RetainedYuvConverter&) = delete;
    RetainedYuvConverter& operator=(const RetainedYuvConverter&) = delete;

    bool EnsureKernels(ID3D11Device* device);
    const ce::video_color::RgbYuvDrawKernels& Kernels() const { return kernels_; }
    bool Convert(ID3D11DeviceContext* context, const Request& request);
    void Release();
    uint64_t ConversionCount() const { return conversions_; }
    uint64_t PackedConversionCount() const { return packedConversions_; }

private:
    bool EnsureIntermediate(UINT width, UINT height);
    void ReleaseIntermediate();
    bool EnsureChromaScratch(UINT width, UINT height);
    void ReleaseChromaScratch();

    ID3D11Device* device_ = nullptr;
    ce::video_color::RgbYuvDrawKernels kernels_;
    ID3D11Texture2D* intermediate_ = nullptr;
    ID3D11RenderTargetView* intermediateRtv_ = nullptr;
    ID3D11ShaderResourceView* intermediateSrv_ = nullptr;
    UINT intermediateWidth_ = 0;
    UINT intermediateHeight_ = 0;
    ID3D11Texture2D* chromaScratch_ = nullptr;
    ID3D11RenderTargetView* chromaScratchRtv_ = nullptr;
    ID3D11ShaderResourceView* chromaScratchSrv_ = nullptr;
    UINT chromaScratchWidth_ = 0;
    UINT chromaScratchHeight_ = 0;
    uint64_t conversions_ = 0;
    uint64_t packedConversions_ = 0;
};
