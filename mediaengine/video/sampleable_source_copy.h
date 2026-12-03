#pragma once

#include <d3d11.h>

#include "common/platform/raii_helpers.h"

class SampleableSourceCopy {
public:
    ID3D11Texture2D* Prepare(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* source);
    ID3D11Texture2D* Texture() const { return copy_.get(); }
    void Reset();

private:
    ce::ComGuard<ID3D11Texture2D> copy_;
    UINT width_ = 0;
    UINT height_ = 0;
    DXGI_FORMAT format_ = DXGI_FORMAT_UNKNOWN;
};
