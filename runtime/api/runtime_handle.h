#pragma once

#include "include/ghostframe/ghostframe.h"
#include "common/logging/logging.h"
#include "runtime/api/handle_registry.h"
#include "runtime/core/core.h"

#include <memory>
#include <new>
#include <string>
#include <utility>

struct ce_runtime {
    std::unique_ptr<ce::engine::Runtime> engine;
    std::string clientName;
};

namespace ce::capi {

template <class Body>
ce_status_t RunGuarded(const char* entryPoint, Body&& body) noexcept {
    try {
        return body();
    } catch (const std::bad_alloc&) {
        LogWarn("[CApi] %s: out of memory", entryPoint);
        return CE_E_NO_MEMORY;
    } catch (...) {
        LogError("[CApi] %s: unexpected exception", entryPoint);
        return CE_E_INTERNAL;
    }
}

}
