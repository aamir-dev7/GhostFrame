#pragma once

#include "common/platform/runtime_process_identity.h"

namespace ce::injection_policy {

inline const char* RuntimeTargetRefusalReason(bool isInjectingProcess,
                                              ce::runtime_identity::Relation toRegisteredHost) {
    using ce::runtime_identity::Relation;
    if (isInjectingProcess)
        return "the injecting process itself";
    if (toRegisteredHost == Relation::Host)
        return "the process hosting this GhostFrame runtime";
    if (toRegisteredHost == Relation::Helper)
        return "a helper process of this GhostFrame runtime";
    return nullptr;
}

inline constexpr wchar_t kRealtimeProcessStartQuery[] =
    L"SELECT ProcessName, ProcessID FROM Win32_ProcessStartTrace";

inline const char* GraphicsProbeLabel(bool d3d12Loaded, bool modulesEnumerated, unsigned long enumError) {
    if (d3d12Loaded)
        return "D3D12 detected";
    if (modulesEnumerated)
        return "no D3D12 module loaded yet: DX11/DX9/Vulkan or D3D12 loaded later";
    if (enumError == 299 )
        return "graphics API not probed: module list still being built during loader init";
    return "graphics API not probed: module list unavailable";
}

inline bool ShouldInjectAfterGraphicsProbe(bool d3d12Loaded) {
    (void)d3d12Loaded;
    return true;
}

inline bool ShouldLaunchPendingInjection(bool whitelisted, bool alreadyInjected, bool recentlyFailed) {
    return whitelisted && !alreadyInjected && !recentlyFailed;
}

}
