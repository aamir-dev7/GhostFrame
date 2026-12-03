#pragma once

#include <dxgiformat.h>
#include <cstdint>

#include "video_format_policy.h"

namespace ce::video_format {

struct RetainedFrameRouteInputs {
    DXGI_FORMAT sourceFormat = DXGI_FORMAT_UNKNOWN;
    uint32_t width = 0;
    uint32_t height = 0;
    bool sourceIsHdr = false;
    bool hdrOutput = false;
    bool use10BitOutput = false;
    bool formatResolved = false;
    bool encoderUsesYuvInput = false;
    bool scaling = false;
    bool sameDevice = false;
    bool splitShareNv12 = false;
    bool splitShareP010 = false;
    bool splitSharePackedP010 = false;
    bool allowPackedP010 = false;
    bool packedP010Ready = false;
    bool enabled = false;
    bool geometryMismatch = false;
};

struct RetainedFrameRouteDecision {
    bool yuv = false;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    RgbColorTransform normalizeTransform = RgbColorTransform::kNone;
    uint32_t rgbLevels = 0;
    const char* reason = "";
    const char* packing = "";
};

inline uint32_t RetainedSourceRgbLevels(DXGI_FORMAT format) {
    switch (format) {
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            return 255u;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
        case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_TYPELESS:
            return 1023u;
        default:
            return 0u;
    }
}

inline RetainedFrameRouteDecision DecideRetainedFrameRoute(const RetainedFrameRouteInputs& in) {
    RetainedFrameRouteDecision out;
    if (!in.enabled) {
        out.reason = "disabled";
    } else if (in.scaling) {
        out.reason = "output scaling";
    } else if (in.width == 0 || in.height == 0 || (in.width & 1u) != 0 || (in.height & 1u) != 0) {
        out.reason = "odd frame size";
    } else if (in.geometryMismatch) {
        out.reason = "encoder geometry locked to another size";
    } else if (!in.formatResolved) {
        out.reason = "encoder format unresolved";
    } else if (!in.encoderUsesYuvInput) {
        out.reason = "direct RGB encoder input";
    } else if (RetainedSourceRgbLevels(in.sourceFormat) == 0u) {
        out.reason = "source format";
    } else if (in.sourceIsHdr && !in.hdrOutput) {
        out.reason = "HDR-to-SDR tone map";
    } else if (in.hdrOutput && (!IsFp16RgbInputFormat(in.sourceFormat) || !in.use10BitOutput)) {
        out.reason = "HDR source is not FP16 scRGB";
    } else {
        const bool packedShareable = in.sameDevice || in.splitSharePackedP010;
        const bool packed = in.use10BitOutput && in.allowPackedP010 && in.packedP010Ready && packedShareable;
        if (!in.use10BitOutput) {
            out.packing = "8-bit";
        } else if (!in.allowPackedP010) {
            out.packing = "disabled by wgc_retained_packed_p010=false";
        } else if (!in.packedP010Ready) {
            out.packing = "unpack shaders unavailable";
        } else if (!packedShareable) {
            out.packing = "split capture device cannot share R16_UINT";
        } else {
            out.packing = "packed";
        }
        if (!packed && !in.sameDevice && !(in.use10BitOutput ? in.splitShareP010 : in.splitShareNv12)) {
            out.reason = in.use10BitOutput ? "split capture device cannot share P010"
                                           : "split capture device cannot share NV12";
            return out;
        }
        out.yuv = true;
        out.format = packed ? ce::packed_p010::kSlotFormat
                            : (in.use10BitOutput ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12);
        out.normalizeTransform = GetRgbColorTransform(in.sourceFormat, in.sourceIsHdr, in.hdrOutput);
        out.rgbLevels = RetainedSourceRgbLevels(in.sourceFormat);
        if (in.hdrOutput)
            out.reason = packed ? "yuv (scRGB to PQ, packed P010)" : "yuv (scRGB to PQ P010)";
        else
            out.reason = packed ? "yuv (packed P010)" : "yuv";
    }
    return out;
}

}
