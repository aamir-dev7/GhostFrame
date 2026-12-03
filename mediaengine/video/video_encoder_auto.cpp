#include "video_encoder_internal.h"

namespace {

bool EncodeAdapterLuid(ID3D11Device* encoderDevice, ID3D11Device* sharedDevice, int32_t luidLow, int32_t luidHigh,
                       LUID* luid) {
    if (encoderDevice)
        return ce::media::AdapterLuidOfDevice(encoderDevice, luid);
    if (luidLow != 0 || luidHigh != 0) {
        luid->LowPart = static_cast<DWORD>(luidLow);
        luid->HighPart = static_cast<LONG>(luidHigh);
        return true;
    }
    return ce::media::AdapterLuidOfDevice(sharedDevice, luid);
}

}

bool VideoEncoder::ResolveAutoEncoder(const char* site, bool retireCurrent) {
    if (autoEncoder.request.empty() || initDone)
        return !retireCurrent;
    LUID luid = {};
    if (!EncodeAdapterLuid(d3d11Device, instance.sharedDevice, luidLow, luidHigh, &luid))
        return !retireCurrent;

    if (autoEncoder.resolved && !ce::media::SameAdapterLuid(luid, autoEncoder.adapter)) {
        autoEncoder.excluded.clear();
        autoEncoder.resolved = false;
    }
    if (retireCurrent && !savedConfig.encoder.empty()) {
        bool alreadyExcluded = false;
        for (const std::string& excluded : autoEncoder.excluded) {
            if (excluded == savedConfig.encoder) {
                alreadyExcluded = true;
                break;
            }
        }
        if (!alreadyExcluded)
            autoEncoder.excluded.push_back(savedConfig.encoder);
        autoEncoder.resolved = false;
        DLL_Log("[EncoderAuto] %s: %s failed its real open; retrying with the next candidate (excluded=%zu)", site,
                savedConfig.encoder.c_str(), autoEncoder.excluded.size());
    }
    if (autoEncoder.resolved)
        return true;

    ce::media::AutoEncoderResolution resolution =
        ce::media::ResolveAutoEncoderForAdapter(autoEncoder.request, luid, savedConfig,
                                                instance.autoEncoderLastResolutions, autoEncoder.excluded);
    DLL_Log("%s site=%s", resolution.log.c_str(), site);

    // An AV1-only auto request that cannot get a usable AV1 encoder must not retry the same encoder on every
    // frame (the "av1_auto infinite open-failed loop"). Fall back to the HEVC hardware path exactly once and
    // keep that request sticky, so later per-frame re-inits resolve HEVC instead of AV1 again. H.264 is not a
    // candidate family, so a fallback can never select it.
    bool fellBackToHevc = false;
    std::vector<ce::encoder_auto::CodecFamily> requestedFamilies;
    if (resolution.encoder.empty() &&
        ce::encoder_auto::ParseAutoEncoderRequest(autoEncoder.request, &requestedFamilies) &&
        requestedFamilies.size() == 1 && requestedFamilies.front() == ce::encoder_auto::CodecFamily::kAv1) {
        DLL_Log("[EncoderAuto] %s: no usable AV1 hardware encoder; falling back to HEVC once (was request=%s). %s",
                site, autoEncoder.request.c_str(), resolution.log.c_str());
        autoEncoder.request = "hevc_auto";
        autoEncoder.excluded.clear();
        autoEncoder.resolved = false;
        fellBackToHevc = true;
        resolution = ce::media::ResolveAutoEncoderForAdapter(autoEncoder.request, luid, savedConfig,
                                                             instance.autoEncoderLastResolutions, autoEncoder.excluded);
        DLL_Log("%s site=%s", resolution.log.c_str(), site);
    }

    autoEncoder.adapter = luid;
    std::string chosen = resolution.encoder;
    if (!chosen.empty() && fellBackToHevc) {
        autoEncoderFallbackNote = "AV1 HW unusable -> Using " + chosen;
    } else if (!chosen.empty() && chosen.find("av1") == std::string::npos &&
               _stricmp(autoEncoder.request.c_str(), "auto") == 0) {
        autoEncoderFallbackNote = "AV1 HW unsupported on GPU -> Using " + chosen;
    } else if (chosen.empty()) {
        autoEncoderFallbackNote =
            fellBackToHevc ? "No usable AV1 or HEVC hardware encoder available"
                           : "No usable hardware encoder available for " + autoEncoder.request;
    } else {
        autoEncoderFallbackNote.clear();
    }
    autoEncoder.resolved = true;
    if (chosen.empty() && savedConfig.mfHwEncoding) {
        VideoConfig swConfig = savedConfig;
        swConfig.encoder = "h264_mf";
        swConfig.mfHwEncoding = false;
        swConfig.bitDepth = "8";
        if (avcodec_find_encoder_by_name("h264_mf") != nullptr) {
            DLL_Log("[EncoderAuto] %s: no usable hardware encoder on adapter %08lx:%08lx; falling back to "
                    "software h264_mf (8-bit)",
                    site, static_cast<unsigned long>(luid.HighPart), static_cast<unsigned long>(luid.LowPart));
            savedConfig.mfHwEncoding = false;
            savedConfig.bitDepth = "8";
            chosen = "h264_mf";
            autoEncoderFallbackNote = "No HW encoder -> Software H.264";
            autoEncoder.request.clear();
        }
    }
    if (chosen.empty()) {
        DLL_Log("[EncoderAuto] %s: exhausted all candidates for request=%s on adapter %08lx:%08lx (%s); stopping",
                site, autoEncoder.request.c_str(), static_cast<unsigned long>(luid.HighPart),
                static_cast<unsigned long>(luid.LowPart), autoEncoderFallbackNote.c_str());
        return false;
    }
    if (chosen == savedConfig.encoder)
        return !retireCurrent;

    const AVCodec* codec = avcodec_find_encoder_by_name(chosen.c_str());
    if (!codec)
        return false;
    DLL_Log("[EncoderAuto] %s: encoder %s -> %s", site, savedConfig.encoder.c_str(), chosen.c_str());
    savedConfig.encoder = chosen;
    if (!codecCtx)
        return true;
    avcodec_free_context(&codecCtx);
    ReleaseEncoderFramesContexts();
    codecCtx = avcodec_alloc_context3(codec);
    if (!codecCtx) {
        DLL_Log("[EncoderAuto] %s: failed to allocate the %s codec context", site, chosen.c_str());
        return false;
    }
    return true;
}

bool VideoEncoder::ReinitWithSavedConfig(int frameWidth, int frameHeight) {
    const ce::media::AutoEncoderBinding binding = autoEncoder;
    const bool ok =
        Init(savedConfig, frameWidth, frameHeight, savedConfig.fps ? savedConfig.fps : 60, onPacket);
    autoEncoder = binding;
    if (!autoEncoder.request.empty())
        DLL_Log("[EncoderAuto] reinit: request=%s kept with encoder=%s resolved=%d excluded=%zu ok=%d",
                autoEncoder.request.c_str(), savedConfig.encoder.c_str(), autoEncoder.resolved ? 1 : 0,
                autoEncoder.excluded.size(), ok ? 1 : 0);
    return ok;
}

bool VideoEncoder::PrewarmStartupAutoEncoder() {
    startupEncoderUnavailable = false;
    if (recordingRequested || initDone) {
        PublishEncoderSelectionState();
        return true;
    }
    if (codecOpenPermanentlyFailed) {
        startupEncoderUnavailable = true;
        PublishEncoderSelectionState(true);
        return false;
    }
    if (!d3d11Device && !instance.sharedDevice && luidLow == 0 && luidHigh == 0) {
        instance.GetSharedDevice();
    }
    if (!autoEncoder.request.empty()) {
        const bool resolved = ResolveAutoEncoder("startup-probe");
        if (!resolved) {
            startupEncoderUnavailable = true;
            PublishEncoderSelectionState(true);
            return false;
        }
        DLL_Log("[EncoderAuto] Startup prewarm selected encoder=%s fallback='%s'", savedConfig.encoder.c_str(),
                autoEncoderFallbackNote.c_str());
        PublishEncoderSelectionState();
        return true;
    }
    const bool codecExists = !savedConfig.encoder.empty() &&
                             avcodec_find_encoder_by_name(savedConfig.encoder.c_str()) != nullptr;
    startupEncoderUnavailable = !codecExists;
    PublishEncoderSelectionState(!codecExists);
    return codecExists;
}

bool VideoEncoder::EnsureDevice() {
    if (codecOpenPermanentlyFailed) {
        return false;
    }
    for (;;) {
        if (EnsureDeviceOnce())
            return true;
        if (!codecOpenFailed || stream || !ResolveAutoEncoder("open-failed", true)) {
            if (codecOpenFailed) {
                codecOpenPermanentlyFailed = true;
            }
            return false;
        }
        codecOpenFailed = false;
    }
}
