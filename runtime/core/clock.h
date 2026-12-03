#pragma once

#include <cstdint>

namespace ce::engine {

struct Clock {
    uint64_t (*nowMs)() noexcept = nullptr;
    int64_t (*nowUs)() noexcept = nullptr;
};

Clock SystemClock() noexcept;

}
