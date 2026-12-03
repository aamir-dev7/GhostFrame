#pragma once

#include <d3d11_4.h>

namespace ce::capture_policy {

inline bool DeviceSharesPlanarFormat(ID3D11Device* device, DXGI_FORMAT format) {
    if (!device) {
        return false;
    }
    D3D11_FEATURE_DATA_FORMAT_SUPPORT2 support = {};
    support.InFormat = format;
    if (FAILED(device->CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2, &support, sizeof(support))) ||
        (support.OutFormatSupport2 & D3D11_FORMAT_SUPPORT2_SHAREABLE) == 0) {
        return false;
    }
    if (format != DXGI_FORMAT_NV12) {
        return true;
    }
    D3D11_FEATURE_DATA_D3D11_OPTIONS4 options4 = {};
    return SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS4, &options4, sizeof(options4))) &&
           options4.ExtendedNV12SharedTextureSupported;
}

}
