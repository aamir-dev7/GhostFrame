#include "streamline_ota_preferences.h"

namespace ce::streamline_ota {

void InstallSlInitRouteIfConfigured() {}
bool WasSlInitObserved() { return false; }
bool WasSlInitRouteInstalled() { return false; }
void RetargetOriginalSlInit(void*) {}
uint64_t ForwardSlInit2x(void* target, const void* preferences, uint64_t sdkVersion) {
    if (!target) return 0x80004005u;
    using Fn = uint64_t (*)(const void*, uint64_t);
    return reinterpret_cast<Fn>(target)(preferences, sdkVersion);
}

}  // namespace ce::streamline_ota
