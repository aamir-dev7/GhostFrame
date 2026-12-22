#pragma once

// NV12 -> RGBA conversion for the webcam overlay layer. The vertex shader
// generates a fullscreen triangle from SV_VertexID, so no vertex buffer or
// input layout is needed.
inline constexpr const char* kWebcamCompositeShaderSource = R"(
struct VSOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut VS_Main(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}

cbuffer WebcamConstants : register(b0) {
    float mirror;
    float3 pad;
};

Texture2D<float> camLuma : register(t0);
Texture2D<float2> camChroma : register(t1);
SamplerState camSampler : register(s0);

float4 PS_Main(VSOut i) : SV_Target {
    float2 uv = i.uv;
    if (mirror > 0.5) uv.x = 1.0 - uv.x;
    float y = camLuma.Sample(camSampler, uv).r;
    float2 c = camChroma.Sample(camSampler, uv).rg;
    // BT.709 limited range, the usual UVC camera contract.
    y = (y - 16.0 / 255.0) * (255.0 / 219.0);
    c = (c - 128.0 / 255.0) * (255.0 / 224.0);
    float r = y + 1.5748 * c.y;
    float g = y - 0.1873 * c.x - 0.4681 * c.y;
    float b = y + 1.8556 * c.x;
    return float4(saturate(float3(r, g, b)), 1.0);
}
)";
