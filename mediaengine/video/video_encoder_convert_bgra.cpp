#include "video_encoder_internal.h"
#include "encoder_pool_frame.h"

bool VideoEncoder::ConvertBGRAtoNV12(ID3D11Texture2D* bgraTexture, AVFrame* outputFrame, bool overlayCursor,
                                     bool allowDirectInputView, int captureOriginX, int captureOriginY,
                                     uint64_t keyedMutexAcquireKey) {
    if (!bgraTexture || !outputFrame || !d3d11FramesCtx) {
        DLL_Log("[VideoProcessor] Invalid RGB conversion input or output frame");
        return false;
    }
    D3D11_TEXTURE2D_DESC captureDesc = {};
    bgraTexture->GetDesc(&captureDesc);
    if (ce::video_format::IsRetainedYuvFormat(captureDesc.Format))
        return ConvertRetainedYuvFrame(bgraTexture, outputFrame, overlayCursor, captureOriginX, captureOriginY,
                                       keyedMutexAcquireKey);
    UpdateSdrWhiteLevelForCaptureArea(captureOriginX, captureOriginY, captureDesc.Width, captureDesc.Height);
    const bool outputIsHDR = ShouldEncodeHdrOutput();
    if (!videoProcessorInit && !InitVideoProcessor())
        return false;

    if (!outputFrame->buf[0]) {
        const int frameRet = ce::media::GetEncoderPoolFrame(d3d11FramesCtx, outputFrame);
        if (frameRet < 0 || !outputFrame->data[0]) {
            DLL_Log("[VideoProcessor] Failed to allocate AVHWFrame-owned output: %d", frameRet);
            return false;
        }
    }
    if (!outputFrame->data[0]) {
        DLL_Log("[VideoProcessor] AVHWFrame output is missing its D3D11 texture");
        return false;
    }

    ID3D11Texture2D* outputTexture = EncoderFrameTexture(outputFrame);
    if (!outputTexture)
        return false;
    const UINT outputArraySlice = static_cast<UINT>(reinterpret_cast<uintptr_t>(outputFrame->data[1]));
    if (!vpFirstCallLogged) {
        D3D11_TEXTURE2D_DESC srcDesc;
        bgraTexture->GetDesc(&srcDesc);
        DLL_Log("[VP DEBUG] Source tex: %dx%d fmt=%d bind=%x misc=%x", srcDesc.Width, srcDesc.Height, srcDesc.Format,
                srcDesc.BindFlags, srcDesc.MiscFlags);
    }

    {
        D3D11_TEXTURE2D_DESC srcDesc;
        bgraTexture->GetDesc(&srcDesc);
        const bool shouldUse10BitPipeline =
            ce::video_format::IsHighPrecisionRgbInputFormat(srcDesc.Format) && ShouldUse10BitOutput();
        if (shouldUse10BitPipeline != use10BitPipeline) {
            use10BitPipeline = shouldUse10BitPipeline;
            DLL_Log("[VP] Input fmt=%d, VP output pipeline=%s", srcDesc.Format, use10BitPipeline ? "P010" : "NV12");
        }
    }

    ScopedDxgiKeyedMutex keyedMutexGuard;
    HRESULT kmHr = S_OK;
    if (!keyedMutexGuard.Acquire(bgraTexture, keyedMutexAcquireKey, 0, 1000, &kmHr)) {
        if (diagnostics.keyedMutexAcquireFailLogCount++ < 5) {
            DLL_Log("[VideoProcessor] KeyedMutex AcquireSync failed: HR=%x", kmHr);
        }
        return false;
    }

    CursorSourceRestore cursorSourceRestore;
    ID3D11Texture2D* preparedCursorSource = bgraTexture;
    if (!PrepareVideoProcessorCursorInput(bgraTexture, overlayCursor, &cursorSourceRestore,
                                          &preparedCursorSource)) {
        return false;
    }

    vpFirstCallLogged = true;
    const bool converted =
        ConvertRgbWithShaders(preparedCursorSource, outputTexture, outputArraySlice, outputIsHDR);
    if (!converted) {
        DLL_Log("[VideoColor] Shader RGB->YUV conversion failed (hdr=%d)", outputIsHDR ? 1 : 0);
        return false;
    }
    return true;
}
