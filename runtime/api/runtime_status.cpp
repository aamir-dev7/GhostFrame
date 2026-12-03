#include "include/ghostframe/ghostframe.h"

#include "runtime/api/runtime_handle.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace ce::capi {
namespace {

constexpr uint32_t kMinimumStatusExtent =
    static_cast<uint32_t>(offsetof(ce_status_info_t, runtime_state) + sizeof(int32_t));

template <class S, class T, class V>
void StoreWithin(S* out, uint32_t extent, T S::*field, V value) {
    const unsigned char* base = reinterpret_cast<const unsigned char*>(out);
    const size_t offset = static_cast<size_t>(reinterpret_cast<const unsigned char*>(&(out->*field)) - base);
    if (offset + sizeof(T) <= extent)
        out->*field = static_cast<T>(value);
}

constexpr uint32_t kMinimumSetupStatusExtent =
    static_cast<uint32_t>(offsetof(ce_setup_status_t, sensor_driver_installed) + sizeof(uint32_t));

constexpr uint32_t kMinimumReadinessExtent =
    static_cast<uint32_t>(offsetof(ce_readiness_info_t, state) + sizeof(int32_t));

template <class S, size_t N>
void StoreTextWithin(S* out, uint32_t extent, char (S::*field)[N], const std::string& text) {
    const unsigned char* base = reinterpret_cast<const unsigned char*>(out);
    const size_t offset = static_cast<size_t>(reinterpret_cast<const unsigned char*>(&(out->*field)) - base);
    if (offset + N > extent)
        return;
    char* dst = out->*field;
    const size_t len = (std::min)(text.size(), N - 1);
    if (len > 0)
        std::memcpy(dst, text.data(), len);
    dst[len] = '\0';
}

}
}

extern "C" ce_status_t ce_runtime_get_status(const ce_runtime_t* runtime, ce_status_info_t* out) {
    return ce::capi::RunGuarded("ce_runtime_get_status", [&]() -> ce_status_t {
        ce_runtime* live = ce::capi::ResolveRuntime(runtime, "ce_runtime_get_status");
        if (!live)
            return CE_E_INVALID_ARGUMENT;
        if (!out || out->struct_size < ce::capi::kMinimumStatusExtent)
            return CE_E_INVALID_ARGUMENT;
        const uint32_t extent = out->struct_size;
        const ce::engine::StatusSnapshot snapshot = live->engine->Status();
        ce::capi::StoreWithin(out, extent, &ce_status_info_t::runtime_state, snapshot.runtimeState);
        ce::capi::StoreWithin(out, extent, &ce_status_info_t::recording_state, snapshot.recordingState);
        ce::capi::StoreWithin(out, extent, &ce_status_info_t::recording_mode, snapshot.recordingMode);
        ce::capi::StoreWithin(out, extent, &ce_status_info_t::recording_id, snapshot.recordingId);
        ce::capi::StoreWithin(out, extent, &ce_status_info_t::helpers_ready, snapshot.helpersReady);
        ce::capi::StoreWithin(out, extent, &ce_status_info_t::finalizing_count, snapshot.finalizingCount);
        ce::capi::StoreWithin(out, extent, &ce_status_info_t::settings_revision, snapshot.settingsRevision);
        return CE_OK;
    });
}

extern "C" ce_status_t ce_runtime_get_readiness(const ce_runtime_t* runtime, ce_readiness_info_t* out) {
    return ce::capi::RunGuarded("ce_runtime_get_readiness", [&]() -> ce_status_t {
        ce_runtime* live = ce::capi::ResolveRuntime(runtime, "ce_runtime_get_readiness");
        if (!live)
            return CE_E_INVALID_ARGUMENT;
        if (!out || out->struct_size < ce::capi::kMinimumReadinessExtent)
            return CE_E_INVALID_ARGUMENT;
        const uint32_t extent = out->struct_size;
        const ce::engine::ReadinessSnapshot readiness = live->engine->Readiness();
        ce::capi::StoreWithin(out, extent, &ce_readiness_info_t::state, readiness.state);
        ce::capi::StoreWithin(out, extent, &ce_readiness_info_t::encoder_ready, readiness.encoderReady ? 1u : 0u);
        ce::capi::StoreWithin(out, extent, &ce_readiness_info_t::capture_ready, readiness.captureReady ? 1u : 0u);
        ce::capi::StoreTextWithin(out, extent, &ce_readiness_info_t::encoder_name, readiness.encoderName);
        ce::capi::StoreTextWithin(out, extent, &ce_readiness_info_t::detail, readiness.detail);
        ce::capi::StoreTextWithin(out, extent, &ce_readiness_info_t::capture_mode, readiness.captureMode);
        ce::capi::StoreTextWithin(out, extent, &ce_readiness_info_t::target_exe, readiness.targetExe);
        ce::capi::StoreWithin(out, extent, &ce_readiness_info_t::target_pid, readiness.targetPid);
        return CE_OK;
    });
}

extern "C" ce_status_t ce_setup_get_status(ce_runtime_t* runtime, ce_setup_status_t* out) {
    return ce::capi::RunGuarded("ce_setup_get_status", [&]() -> ce_status_t {
        ce_runtime* live = ce::capi::ResolveRuntime(runtime, "ce_setup_get_status");
        if (!live)
            return CE_E_INVALID_ARGUMENT;
        if (!out || out->struct_size < ce::capi::kMinimumSetupStatusExtent)
            return CE_E_INVALID_ARGUMENT;
        ce::runtime::SetupStatus status;
        if (!live->engine->SetupState(status))
            return CE_E_UNSUPPORTED;
        const uint32_t extent = out->struct_size;
        ce::capi::StoreWithin(out, extent, &ce_setup_status_t::sensor_driver_installed,
                              status.sensorDriverInstalled ? 1u : 0u);
        ce::capi::StoreWithin(out, extent, &ce_setup_status_t::elevation_service_state,
                              status.elevationServiceState);
        ce::capi::StoreWithin(out, extent, &ce_setup_status_t::client_autostart, status.clientAutostart ? 1u : 0u);
        ce::capi::StoreWithin(out, extent, &ce_setup_status_t::sensor_driver_offer, status.sensorDriverOffer ? 1u : 0u);
        ce::capi::StoreWithin(out, extent, &ce_setup_status_t::launch_elevated, status.launchElevated ? 1u : 0u);
        ce::capi::StoreWithin(out, extent, &ce_setup_status_t::elevation_service_preferred,
                              status.elevationServicePreferred ? 1u : 0u);
        return CE_OK;
    });
}
