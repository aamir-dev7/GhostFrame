#pragma once

#include <d3d11.h>
#include <d3d11_3.h>

#include <cstdint>

// Draws an NV12 camera frame into the RGBA overlay layer consumed by the
// retained-YUV camera patch. GPU only: the NV12 texture is sampled directly, no
// CPU readback. The shaders are compiled at runtime through the existing
// runtime shader compiler, so no build-time shader pipeline is involved.
class WebcamRenderer {
public:
    WebcamRenderer() = default;
    ~WebcamRenderer();
    WebcamRenderer(const WebcamRenderer&) = delete;
    WebcamRenderer& operator=(const WebcamRenderer&) = delete;

    bool Init(ID3D11Device* device, ID3D11DeviceContext* context);
    void Cleanup();

    bool Composite(ID3D11Texture2D* nv12Source, uint32_t sourceWidth, uint32_t sourceHeight,
                   ID3D11RenderTargetView* target, const RECT& targetRect, bool mirror);

private:
    ID3D11Device* device = nullptr;
    ID3D11Device3* device3 = nullptr;
    ID3D11DeviceContext* context = nullptr;
    ID3D11VertexShader* vertexShader = nullptr;
    ID3D11PixelShader* pixelShader = nullptr;
    ID3D11SamplerState* sampler = nullptr;
    ID3D11Buffer* constantBuffer = nullptr;
    bool resourcesCreated = false;
};

enum class WebcamCorner : int { kBottomRight = 0, kBottomLeft = 1, kTopRight = 2, kTopLeft = 3 };

// Pure placement policy: keeps the camera inside the frame, preserves the
// source aspect ratio, and rounds to even dimensions (NV12 friendly).
inline RECT ComputeWebcamRect(int frameWidth, int frameHeight, int sourceWidth, int sourceHeight,
                              int sizePercent, int corner, int margin) {
    RECT rect{};
    if (frameWidth <= 0 || frameHeight <= 0 || sourceWidth <= 0 || sourceHeight <= 0)
        return rect;
    const int percent = sizePercent < 5 ? 5 : (sizePercent > 100 ? 100 : sizePercent);
    int width = frameWidth * percent / 100;
    int height = static_cast<int>(static_cast<long long>(width) * sourceHeight / sourceWidth);
    if (height > frameHeight) {
        height = frameHeight;
        width = static_cast<int>(static_cast<long long>(height) * sourceWidth / sourceHeight);
    }
    width &= ~1;
    height &= ~1;
    if (width < 2 || height < 2)
        return rect;
    if (margin < 0)
        margin = 0;
    const bool leftEdge = corner == static_cast<int>(WebcamCorner::kBottomLeft) ||
                          corner == static_cast<int>(WebcamCorner::kTopLeft);
    const bool topEdge = corner == static_cast<int>(WebcamCorner::kTopRight) ||
                         corner == static_cast<int>(WebcamCorner::kTopLeft);
    int left = leftEdge ? margin : frameWidth - width - margin;
    int top = topEdge ? margin : frameHeight - height - margin;
    left = left < 0 ? 0 : (left + width > frameWidth ? frameWidth - width : left);
    top = top < 0 ? 0 : (top + height > frameHeight ? frameHeight - height : top);
    rect.left = left;
    rect.top = top;
    rect.right = left + width;
    rect.bottom = top + height;
    return rect;
}
