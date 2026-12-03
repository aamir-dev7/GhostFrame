#include "video_encoder_internal.h"

bool VideoEncoder::InitVideoProcessor() {
    if (videoProcessorInit)
        return true;

    if (!d3d11Device) {
        DLL_Log("[VideoProcessor] D3D11 device not available");
        return false;
    }

    const bool outputIsHDR = ShouldEncodeHdrOutput();

    inputWidth = width;
    inputHeight = height;

    if (savedConfig.scaling.enabled && savedConfig.scaling.outputWidth > 0 && savedConfig.scaling.outputHeight > 0) {
        outputWidth = savedConfig.scaling.outputWidth;
        outputHeight = savedConfig.scaling.outputHeight;
    } else {
        outputWidth = width;
        outputHeight = height;
    }

    outputWidth = outputWidth & ~1u;
    outputHeight = outputHeight & ~1u;
    if (outputWidth == 0 || outputHeight == 0) {
        DLL_Log("[VideoProcessor] Dimensions too small after NV12 alignment");
        return false;
    }

    scalingEnabled = (inputWidth != outputWidth || inputHeight != outputHeight);

    if (scalingEnabled) {
        const ce::video_scale::KernelSpec kernel =
            ce::video_scale::KernelSpecFromConfig(savedConfig.scaling.quality, savedConfig.scaling.sharpness);
        DLL_Log("[VideoScaling] Shader scaler configured: %dx%d -> %dx%d %s kernel=%s quality=%s sharpness=%d "
                "sideLobes=%.2f antiring=1",
                inputWidth, inputHeight, outputWidth, outputHeight, outputIsHDR ? "HDR" : "SDR",
                ce::video_scale::DescribeKernel(kernel), savedConfig.scaling.quality.c_str(),
                savedConfig.scaling.sharpness, static_cast<double>(kernel.sideLobeGain));
    } else {
        DLL_Log("[VideoScaling] Scaling disabled (input matches output: %dx%d)", inputWidth, inputHeight);
    }

    const OutputRangeMode outputRange = GetEffectiveOutputRange(savedConfig.colorRange, outputIsHDR);
    const bool use10BitOutput = ShouldUse10BitOutput();
    DLL_Log("[VideoProcessor] Using AVHWFrame-owned %s output textures at %dx%d", use10BitOutput ? "P010" : "NV12",
            outputWidth, outputHeight);

    videoProcessorInit = true;

    if (outputIsHDR) {
        DLL_Log("[HDR P010] Initialized direct shader target for %dx%d -> %dx%d RGB10/PQ -> %s P010", inputWidth,
                inputHeight, outputWidth, outputHeight, DescribeOutputRange(outputRange));
    } else {
        DLL_Log("[VideoProcessor] Conversion geometry ready for %dx%d -> %dx%d RGB->%s; VideoProcessor objects are "
                "created only after a shader failure",
                inputWidth, inputHeight, outputWidth, outputHeight, use10BitOutput ? "P010" : "NV12");
    }
    return true;
}

void VideoEncoder::CleanupCursorCompositionResources() {
    if (cursorRestoreTexture) {
        cursorRestoreTexture->Release();
        cursorRestoreTexture = nullptr;
    }
    if (cursorCompositeTexture) {
        cursorCompositeTexture->Release();
        cursorCompositeTexture = nullptr;
    }
}

bool VideoEncoder::PrepareVideoProcessorCursorInput(ID3D11Texture2D* source, bool overlayCursor,
                                                    CursorSourceRestore* restore, ID3D11Texture2D** preparedSource) {
    if (!source || !restore || !preparedSource || !d3d11Device || !d3d11Context) {
        return false;
    }
    *preparedSource = source;
    if (!overlayCursor || !cursorRenderer || !cursorCaptureState.IsVisible()) {
        return true;
    }

    if (!cursorRenderer->Init(d3d11Device, d3d11Context)) {
        if (cursorPrecompositionFailureLogs++ < 5) {
            DLL_Log(
                "[Cursor] Failed to initialize RGB cursor renderer; video conversion continues without this "
                "separate cursor draw");
        }
        return true;
    }

    D3D11_TEXTURE2D_DESC sourceDesc = {};
    source->GetDesc(&sourceDesc);
    RECT cursorRect = {};
    if (!cursorRenderer->GetCursorFrameRect(static_cast<int>(sourceDesc.Width), static_cast<int>(sourceDesc.Height),
                                            cursorCaptureState, &cursorRect)) {
        if (cursorPrecompositionFailureLogs++ < 5) {

            DLL_Log(
                "[Cursor] Failed to resolve cursor bitmap/rectangle; video conversion continues without this "
                "separate cursor draw");
        }
        return true;
    }

    const LONG clippedLeft = std::clamp<LONG>(cursorRect.left, 0, static_cast<LONG>(sourceDesc.Width));
    const LONG clippedTop = std::clamp<LONG>(cursorRect.top, 0, static_cast<LONG>(sourceDesc.Height));
    const LONG clippedRight = std::clamp<LONG>(cursorRect.right, 0, static_cast<LONG>(sourceDesc.Width));
    const LONG clippedBottom = std::clamp<LONG>(cursorRect.bottom, 0, static_cast<LONG>(sourceDesc.Height));
    if (clippedLeft >= clippedRight || clippedTop >= clippedBottom) {
        return true;
    }

    const UINT regionWidth = static_cast<UINT>(clippedRight - clippedLeft);
    const UINT regionHeight = static_cast<UINT>(clippedBottom - clippedTop);
    ID3D11Texture2D* compositionTarget = source;
    bool useSmallRestore = (sourceDesc.BindFlags & D3D11_BIND_RENDER_TARGET) != 0 && sourceDesc.SampleDesc.Count == 1;

    if (useSmallRestore) {
        bool recreateRestore = cursorRestoreTexture == nullptr;
        if (cursorRestoreTexture) {
            D3D11_TEXTURE2D_DESC existing = {};
            cursorRestoreTexture->GetDesc(&existing);
            recreateRestore =
                existing.Format != sourceDesc.Format || existing.Width < regionWidth || existing.Height < regionHeight;
        }
        if (recreateRestore) {
            if (cursorRestoreTexture) {
                cursorRestoreTexture->Release();
                cursorRestoreTexture = nullptr;
            }
            D3D11_TEXTURE2D_DESC restoreDesc = {};
            restoreDesc.Width = regionWidth;
            restoreDesc.Height = regionHeight;
            restoreDesc.MipLevels = 1;
            restoreDesc.ArraySize = 1;
            restoreDesc.Format = sourceDesc.Format;
            restoreDesc.SampleDesc.Count = 1;
            restoreDesc.Usage = D3D11_USAGE_DEFAULT;
            const HRESULT restoreHr = d3d11Device->CreateTexture2D(&restoreDesc, nullptr, &cursorRestoreTexture);
            if (FAILED(restoreHr)) {
                useSmallRestore = false;
                if (cursorPrecompositionFailureLogs++ < 5) {
                    DLL_Log("[Cursor] Small RGB restore texture creation failed: fmt=%d %ux%u HR=%x", sourceDesc.Format,
                            regionWidth, regionHeight, restoreHr);
                }
            }
        }
    }

    if (useSmallRestore) {
        const D3D11_BOX sourceBox = {
            static_cast<UINT>(clippedLeft),  static_cast<UINT>(clippedTop),    0,
            static_cast<UINT>(clippedRight), static_cast<UINT>(clippedBottom), 1,
        };
        d3d11Context->CopySubresourceRegion(cursorRestoreTexture, 0, 0, 0, 0, source, 0, &sourceBox);
        restore->context = d3d11Context;
        restore->target = source;
        restore->backup = cursorRestoreTexture;
        restore->destinationX = static_cast<UINT>(clippedLeft);
        restore->destinationY = static_cast<UINT>(clippedTop);
        restore->width = regionWidth;
        restore->height = regionHeight;
        restore->active = true;
    } else {
        bool recreateComposite = cursorCompositeTexture == nullptr;
        if (cursorCompositeTexture) {
            D3D11_TEXTURE2D_DESC existing = {};
            cursorCompositeTexture->GetDesc(&existing);
            recreateComposite = existing.Width != sourceDesc.Width || existing.Height != sourceDesc.Height ||
                                existing.MipLevels != sourceDesc.MipLevels ||
                                existing.ArraySize != sourceDesc.ArraySize || existing.Format != sourceDesc.Format ||
                                existing.SampleDesc.Count != sourceDesc.SampleDesc.Count ||
                                existing.SampleDesc.Quality != sourceDesc.SampleDesc.Quality;
        }
        if (recreateComposite) {
            if (cursorCompositeTexture) {
                cursorCompositeTexture->Release();
                cursorCompositeTexture = nullptr;
            }
            D3D11_TEXTURE2D_DESC compositeDesc = sourceDesc;
            compositeDesc.Usage = D3D11_USAGE_DEFAULT;
            compositeDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
            compositeDesc.CPUAccessFlags = 0;
            compositeDesc.MiscFlags = 0;
            const HRESULT compositeHr = d3d11Device->CreateTexture2D(&compositeDesc, nullptr, &cursorCompositeTexture);
            if (FAILED(compositeHr)) {
                if (cursorPrecompositionFailureLogs++ < 5) {
                    DLL_Log(
                        "[Cursor] RGB cursor fallback texture creation failed; video conversion continues without "
                        "this separate cursor draw: fmt=%d bind=%x HR=%x",
                        sourceDesc.Format, sourceDesc.BindFlags, compositeHr);
                }
                return true;
            }
        }
        d3d11Context->CopyResource(cursorCompositeTexture, source);
        compositionTarget = cursorCompositeTexture;
        *preparedSource = cursorCompositeTexture;
        if (!cursorFullCopyFallbackLogged) {
            DLL_Log("[Cursor] RGB precomposition fallback uses a full-frame GPU copy: fmt=%d bind=%x samples=%u",
                    sourceDesc.Format, sourceDesc.BindFlags, sourceDesc.SampleDesc.Count);
            cursorFullCopyFallbackLogged = true;
        }
    }

    const CursorColorMode colorMode = ce::video_format::IsFp16RgbInputFormat(sourceDesc.Format)
                                          ? CursorColorMode::ScRgb
                                          : (currentIsHDR ? CursorColorMode::Hdr10Pq : CursorColorMode::Sdr);
    const float cursorPaperWhiteNits = currentIsHDR ? sdrWhiteNits : 80.0f;
    if (!cursorRenderer->CompositeOntoFrame(compositionTarget, static_cast<int>(sourceDesc.Width),
                                            static_cast<int>(sourceDesc.Height), cursorCaptureState, colorMode,
                                            cursorPaperWhiteNits)) {
        if (cursorPrecompositionFailureLogs++ < 5) {
            DLL_Log(
                "[Cursor] Point-sampled RGB cursor draw failed; video conversion continues without this separate "
                "cursor draw: fmt=%d bind=%x",
                sourceDesc.Format, sourceDesc.BindFlags);
        }
        return true;
    }

    d3d11Context->OMSetRenderTargets(0, nullptr, nullptr);
    if (!cursorPrecompositionLogged) {
        DLL_Log(
            "[Cursor] Point RGB precomposition before VP active: fmt=%d bind=%x region=%ux%u smallRestore=%d "
            "(separate and Windows-embedded cursors now share the main conversion stream)",
            sourceDesc.Format, sourceDesc.BindFlags, regionWidth, regionHeight, useSmallRestore ? 1 : 0);
        cursorPrecompositionLogged = true;
    }
    return true;
}

void VideoEncoder::ReleaseHdrP010OutputViews() {
    for (auto& cached : hdrP010OutputViewCache) {
        if (cached.lumaView) {
            cached.lumaView->Release();
            cached.lumaView = nullptr;
        }
        if (cached.chromaView) {
            cached.chromaView->Release();
            cached.chromaView = nullptr;
        }
    }
    hdrP010OutputViewCache.clear();
}

void VideoEncoder::CleanupVideoProcessor() {
    ReleaseHdrP010OutputViews();

    CleanupCursorCompositionResources();
    CleanupRetainedYuvResources();

    videoProcessorInit = false;
    use10BitPipeline = false;

    if (swapRBTextureRTV) {
        swapRBTextureRTV->Release();
        swapRBTextureRTV = nullptr;
    }
    ReleaseGeometryFitResources();
    if (swapRBTexture) {
        swapRBTexture->Release();
        swapRBTexture = nullptr;
    }
    if (rgb10IntermediateRTV) {
        rgb10IntermediateRTV->Release();
        rgb10IntermediateRTV = nullptr;
    }
    if (rgb10IntermediateTexture) {
        rgb10IntermediateTexture->Release();
        rgb10IntermediateTexture = nullptr;
    }
    if (swapRBSampler) {
        swapRBSampler->Release();
        swapRBSampler = nullptr;
    }
    if (hdrP010Sampler) {
        hdrP010Sampler->Release();
        hdrP010Sampler = nullptr;
    }
    if (swapRBShaderCB) {
        swapRBShaderCB->Release();
        swapRBShaderCB = nullptr;
    }
    if (swapRBShaderPS) {
        swapRBShaderPS->Release();
        swapRBShaderPS = nullptr;
    }
    if (hdrP010LumaPS) {
        hdrP010LumaPS->Release();
        hdrP010LumaPS = nullptr;
    }
    if (hdrP010ChromaPS) {
        hdrP010ChromaPS->Release();
        hdrP010ChromaPS = nullptr;
    }
    if (sdrYuvLumaPS) {
        sdrYuvLumaPS->Release();
        sdrYuvLumaPS = nullptr;
    }
    if (sdrYuvChromaPS) {
        sdrYuvChromaPS->Release();
        sdrYuvChromaPS = nullptr;
    }
    sdrYuvShaderLogged = false;
    frameScaler.Reset();
    sampleableSourceCopy.Reset();
    shaderRouteRefusalLog.Reset();
    if (swapRBShaderVS) {
        swapRBShaderVS->Release();
        swapRBShaderVS = nullptr;
    }
    swapRBShaderCreated = false;
    swapRBTexWidth = 0;
    swapRBTexHeight = 0;
    rgb10IntermediateWidth = 0;
    rgb10IntermediateHeight = 0;

    vpFirstCallLogged = false;
    hdrP010DirectLogged = false;
    hdrToSdrLogged = false;
    sdrWhiteMonitor = nullptr;
    sdrWhiteNits = 203.0f;
    cursorPrecompositionLogged = false;
    cursorFullCopyFallbackLogged = false;
    cursorPrecompositionFailureLogs = 0;
}
