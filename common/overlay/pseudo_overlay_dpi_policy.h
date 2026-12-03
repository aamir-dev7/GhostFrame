#pragma once

#include <cstdint>

namespace ce::pseudo_overlay {

inline uint32_t ResolveOverlayDpi(uint32_t monitorDpi, uint32_t systemDpi) {
    if (monitorDpi != 0) {
        return monitorDpi;
    }
    return systemDpi != 0 ? systemDpi : 96u;
}

}
