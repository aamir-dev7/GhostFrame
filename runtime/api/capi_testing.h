#pragma once

#ifdef CE_UNIT_TESTS

#include "runtime/core/core.h"

#include <functional>
#include <memory>
#include <utility>

namespace ce::capi::testing {

using EngineFactory =
    std::function<std::unique_ptr<ce::engine::Runtime>(const ce::engine::RuntimeOptions&, ce_status_t*)>;

inline EngineFactory& RuntimeFactorySlot() {
    static EngineFactory slot;
    return slot;
}

inline void SetRuntimeFactory(EngineFactory factory) {
    RuntimeFactorySlot() = std::move(factory);
}

}

#endif
