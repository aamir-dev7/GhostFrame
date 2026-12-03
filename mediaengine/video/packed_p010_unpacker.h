#pragma once

#include <d3d11.h>
#include <cstdint>

class PackedP010Unpacker {
public:
    PackedP010Unpacker() = default;
    ~PackedP010Unpacker();
    PackedP010Unpacker(const PackedP010Unpacker&) = delete;
    PackedP010Unpacker& operator=(const PackedP010Unpacker&) = delete;

    static bool PrepareShaders();
    bool Init(ID3D11Device* device);
    void Release();

    bool Unpack(ID3D11DeviceContext* context, ID3D11ShaderResourceView* packed, ID3D11RenderTargetView* luma,
                ID3D11RenderTargetView* chroma, UINT width, UINT height);

private:
    ID3D11Device* device_ = nullptr;
    ID3D11VertexShader* vertexShader_ = nullptr;
    ID3D11PixelShader* lumaShader_ = nullptr;
    ID3D11PixelShader* chromaShader_ = nullptr;
};
