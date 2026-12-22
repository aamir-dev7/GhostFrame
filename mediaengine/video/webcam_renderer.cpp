#include "webcam_renderer.h"

#include <cstring>

#include "mediaengine/engine/mediaengine.h"
#include "mediaengine/video/runtime_shader_compiler.h"
#include "webcam_composite_shader.h"

namespace {
struct WebcamConstants {
    float mirror = 0.0f;
    float pad[3] = {0.0f, 0.0f, 0.0f};
};
}  // namespace

WebcamRenderer::~WebcamRenderer() {
    Cleanup();
}

void WebcamRenderer::Cleanup() {
    if (vertexShader) {
        vertexShader->Release();
        vertexShader = nullptr;
    }
    if (pixelShader) {
        pixelShader->Release();
        pixelShader = nullptr;
    }
    if (sampler) {
        sampler->Release();
        sampler = nullptr;
    }
    if (constantBuffer) {
        constantBuffer->Release();
        constantBuffer = nullptr;
    }
    if (device3) {
        device3->Release();
        device3 = nullptr;
    }
    resourcesCreated = false;
    device = nullptr;
    context = nullptr;
}

bool WebcamRenderer::Init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    if (!dev || !ctx)
        return false;
    if (resourcesCreated && device == dev && context == ctx)
        return true;
    Cleanup();
    device = dev;
    context = ctx;
    if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&device3))) || !device3) {
        DLL_Log("[WebcamRender] ID3D11Device3 is unavailable; webcam overlay disabled");
        Cleanup();
        return false;
    }

    const char* source = kWebcamCompositeShaderSource;
    const ce::video_color::RuntimeShaderEntry entries[] = {
        {"VS_Main", "vs_4_0", 0},
        {"PS_Main", "ps_4_0", 0},
    };
    const bool prepared = ce::video_color::PrepareShaderBytecode(
        source, std::strlen(source), entries, 2, "WebcamRender",
        [&](const ce::video_color::ShaderBytecodeView* shaders) {
            if (!shaders || !shaders[0].data || !shaders[1].data)
                return false;
            HRESULT hr = device->CreateVertexShader(shaders[0].data, shaders[0].size, nullptr, &vertexShader);
            if (FAILED(hr)) {
                DLL_Log("[WebcamRender] Vertex shader creation failed: 0x%08lX", static_cast<unsigned long>(hr));
                return false;
            }
            hr = device->CreatePixelShader(shaders[1].data, shaders[1].size, nullptr, &pixelShader);
            if (FAILED(hr)) {
                DLL_Log("[WebcamRender] Pixel shader creation failed: 0x%08lX", static_cast<unsigned long>(hr));
                return false;
            }
            D3D11_SAMPLER_DESC sampDesc{};
            sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
            sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
            sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
            sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
            hr = device->CreateSamplerState(&sampDesc, &sampler);
            if (FAILED(hr))
                return false;
            D3D11_BUFFER_DESC cbDesc{};
            cbDesc.ByteWidth = sizeof(WebcamConstants);
            cbDesc.Usage = D3D11_USAGE_DYNAMIC;
            cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            hr = device->CreateBuffer(&cbDesc, nullptr, &constantBuffer);
            return SUCCEEDED(hr);
        });
    resourcesCreated = prepared;
    if (!prepared) {
        DLL_Log("[WebcamRender] Shader preparation failed; webcam overlay disabled");
        Cleanup();
    }
    return prepared;
}

bool WebcamRenderer::Composite(ID3D11Texture2D* nv12Source, uint32_t sourceWidth, uint32_t sourceHeight,
                               ID3D11RenderTargetView* target, const RECT& targetRect, bool mirror) {
    if (!resourcesCreated || !nv12Source || !target || !device || !context)
        return false;
    const UINT width = static_cast<UINT>(targetRect.right - targetRect.left);
    const UINT height = static_cast<UINT>(targetRect.bottom - targetRect.top);
    if (width == 0 || height == 0)
        return false;

    D3D11_TEXTURE2D_DESC sourceDesc{};
    nv12Source->GetDesc(&sourceDesc);
    if (sourceDesc.Format != DXGI_FORMAT_NV12) {
        DLL_Log("[WebcamRender] Unsupported camera format %u (only NV12 is composed)",
                static_cast<unsigned>(sourceDesc.Format));
        return false;
    }
    if (sourceDesc.Width != sourceWidth || sourceDesc.Height != sourceHeight) {
        DLL_Log("[WebcamRender] Camera size mismatch (texture %ux%u, reported %ux%u)", sourceDesc.Width,
                sourceDesc.Height, sourceWidth, sourceHeight);
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC1 lumaDesc{};
    lumaDesc.Format = DXGI_FORMAT_R8_UNORM;
    lumaDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    lumaDesc.Texture2D.MipLevels = 1;
    lumaDesc.Texture2D.PlaneSlice = 0;
    ID3D11ShaderResourceView1* luma = nullptr;
    if (FAILED(device3->CreateShaderResourceView1(nv12Source, &lumaDesc, &luma)) || !luma)
        return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC1 chromaDesc = lumaDesc;
    chromaDesc.Format = DXGI_FORMAT_R8G8_UNORM;
    chromaDesc.Texture2D.PlaneSlice = 1;
    ID3D11ShaderResourceView1* chroma = nullptr;
    if (FAILED(device3->CreateShaderResourceView1(nv12Source, &chromaDesc, &chroma)) || !chroma) {
        luma->Release();
        return false;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(constantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        luma->Release();
        chroma->Release();
        return false;
    }
    auto* constants = static_cast<WebcamConstants*>(mapped.pData);
    constants->mirror = mirror ? 1.0f : 0.0f;
    context->Unmap(constantBuffer, 0);

    ID3D11RenderTargetView* oldRTV = nullptr;
    ID3D11DepthStencilView* oldDSV = nullptr;
    context->OMGetRenderTargets(1, &oldRTV, &oldDSV);
    D3D11_VIEWPORT oldViewport{};
    UINT viewportCount = 1;
    context->RSGetViewports(&viewportCount, &oldViewport);

    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(width);
    viewport.Height = static_cast<float>(height);
    viewport.MaxDepth = 1.0f;

    context->OMSetRenderTargets(1, &target, nullptr);
    context->RSSetViewports(1, &viewport);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertexShader, nullptr, 0);
    context->PSSetShader(pixelShader, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &constantBuffer);
    ID3D11ShaderResourceView* views[2] = {luma, chroma};
    context->PSSetShaderResources(0, 2, views);
    context->PSSetSamplers(0, 1, &sampler);
    context->Draw(3, 0);

    ID3D11ShaderResourceView* nullViews[2] = {nullptr, nullptr};
    context->PSSetShaderResources(0, 2, nullViews);
    context->OMSetRenderTargets(1, &oldRTV, oldDSV);
    if (viewportCount > 0)
        context->RSSetViewports(1, &oldViewport);

    if (oldRTV)
        oldRTV->Release();
    if (oldDSV)
        oldDSV->Release();
    luma->Release();
    chroma->Release();
    return true;
}
