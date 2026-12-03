#include "include/ghostframe/ghostframe.h"

#include "common/platform/build_identity.h"

extern "C" {

const char* ce_version_string(void) {
    return GetCaptureVersion();
}

}
