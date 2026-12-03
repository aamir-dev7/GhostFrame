#pragma once

#include <d3d11.h>
#include <cstdint>

#include "video_format_policy.h"

namespace ce::video_color {

struct RgbYuvDrawKernels {
    ID3D11VertexShader* vertexShader = nullptr;
    ID3D11PixelShader* normalizeShader = nullptr;
    ID3D11PixelShader* p010LumaShader = nullptr;
    ID3D11PixelShader* p010ChromaShader = nullptr;
    ID3D11PixelShader* yuvLumaShader = nullptr;
    ID3D11PixelShader* yuvChromaShader = nullptr;
    ID3D11PixelShader* sdrPackShader = nullptr;
    ID3D11PixelShader* hdrPackShader = nullptr;
    ID3D11SamplerState* pointSampler = nullptr;
    ID3D11SamplerState* linearSampler = nullptr;
    ID3D11Buffer* constants = nullptr;
};

enum class ChromaLayout : uint32_t { k420 = 0, k422 = 1, k444 = 2 };

UINT ChromaPlaneWidth(ChromaLayout layout, UINT lumaWidth);
UINT ChromaPlaneHeight(ChromaLayout layout, UINT lumaHeight);

struct YuvPlaneTargets {
    ID3D11RenderTargetView* luma = nullptr;
    ID3D11RenderTargetView* chroma = nullptr;
    UINT width = 0;
    UINT height = 0;
    ChromaLayout layout = ChromaLayout::k420;
};

struct PackedP010Targets {
    ID3D11RenderTargetView* packed = nullptr;
    ID3D11RenderTargetView* chromaScratch = nullptr;
    ID3D11ShaderResourceView* chromaScratchView = nullptr;
    UINT width = 0;
    UINT height = 0;
};

uint32_t SdrYuvFlags(bool eightBit, bool bt2020, bool fullRange);

bool DrawRgbNormalize(ID3D11DeviceContext* context, const RgbYuvDrawKernels& kernels, ID3D11ShaderResourceView* input,
                      ID3D11RenderTargetView* target, UINT width, UINT height,
                      ce::video_format::RgbColorTransform transform, float sdrWhiteNits);

bool DrawSdrRgbToYuv(ID3D11DeviceContext* context, const RgbYuvDrawKernels& kernels, ID3D11ShaderResourceView* input,
                     const YuvPlaneTargets& targets, uint32_t yuvFlags);

bool DrawHdrRgb10ToP010(ID3D11DeviceContext* context, const RgbYuvDrawKernels& kernels,
                        ID3D11ShaderResourceView* input, const YuvPlaneTargets& targets, bool fullRange);

bool DrawSdrRgbToPackedP010(ID3D11DeviceContext* context, const RgbYuvDrawKernels& kernels,
                            ID3D11ShaderResourceView* input, const PackedP010Targets& targets, uint32_t yuvFlags);
bool DrawHdrRgb10ToPackedP010(ID3D11DeviceContext* context, const RgbYuvDrawKernels& kernels,
                              ID3D11ShaderResourceView* input, const PackedP010Targets& targets, bool fullRange);

}
