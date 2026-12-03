#include "video_encoder_internal.h"
#include "common/logging/log_meter.h"

#include <utility>

bool VideoEncoder::PrepareSourceReadCompletion() {
    if (!d3d11Device || !d3d11Context)
        return false;

    D3D11ScopedLock lock(instance.d3d11Mutex);
    if (sourceReadQueryDevice && sourceReadQueryDevice != d3d11Device && sourceReadQuery) {
        sourceReadQuery->Release();
        sourceReadQuery = nullptr;
    }
    sourceReadQueryDevice = d3d11Device;
    if (!sourceReadQuery) {
        const D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT, 0};
        const HRESULT hr = d3d11Device->CreateQuery(&desc, &sourceReadQuery);
        if (FAILED(hr)) {
            sourceReadQuery = nullptr;
                    const auto log = diagnostics.sourceReadQueryFailureLog.Observe(ce::log_meter::FieldKey(hr), GetTickCount64());
            if (log)
                DLL_Log("[VideoEncoder] Source-read query allocation failed HR=%x; no source read submitted%s",
                        static_cast<unsigned>(hr), ce::log_meter::SuppressedNote(log.suppressed).c_str());
            return false;
        }
    }
    if (!sourceReadMarkerLogged) {
        sourceReadMarkerLogged = true;
        DLL_Log("[VideoEncoder] Source-read completion marker: event query after the last read, polled on the "
                "encoder thread after encoder submits and show-existing repeats; inject slot release waits for the "
                "encoder's GPU read");
    }
    return true;
}

void VideoEncoder::SignalSourceReadCompletion() {
    D3D11ScopedLock lock(instance.d3d11Mutex);
    if (!sourceReadQuery)
        return;
    d3d11Context->End(sourceReadQuery);
    ce::media::SourceReadMarker marker;
    marker.sequence = instance.injectSourceReads.Issue();
    marker.query = std::exchange(sourceReadQuery, nullptr);
    marker.context = d3d11Context;
    marker.context->AddRef();
    pendingSourceReadSequence = marker.sequence;
    outstandingSourceReads.push_back(marker);
}

void VideoEncoder::PollSourceReadCompletion() {
    if (outstandingSourceReads.empty())
        return;
    D3D11ScopedLock lock(instance.d3d11Mutex);
    ce::media::PollSourceReadMarkers(outstandingSourceReads, instance.injectSourceReads);
}

bool VideoEncoder::TakeSourceReadToken(uint64_t* sequence) {
    if (!sequence)
        return false;
    *sequence = std::exchange(pendingSourceReadSequence, 0);
    return *sequence != 0;
}

bool VideoEncoder::FinishSourceReads(DWORD timeoutMs) {
    if (outstandingSourceReads.empty())
        return true;
    const size_t outstanding = outstandingSourceReads.size();
    const bool finished = ce::media::FinishSourceReadMarkers(outstandingSourceReads, instance.injectSourceReads,
                                                             timeoutMs, instance.d3d11Mutex);
    if (!finished) {
        DLL_Log("[VideoEncoder] Source-read teardown: %zu of %zu GPU read(s) still pending after %lu ms; their "
                "slots stay held",
                outstandingSourceReads.size(), outstanding, static_cast<unsigned long>(timeoutMs));
    }
    return finished;
}

void VideoEncoder::ReleaseSourceReadQueries() {
    FinishSourceReads(kSourceReadTeardownTimeoutMs);
    D3D11ScopedLock lock(instance.d3d11Mutex);
    if (sourceReadQuery) {
        sourceReadQuery->Release();
        sourceReadQuery = nullptr;
    }
    pendingSourceReadSequence = 0;
    sourceReadQueryDevice = nullptr;
    sourceReadMarkerLogged = false;
}
