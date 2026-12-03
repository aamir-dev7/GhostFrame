#pragma once

#include "common/logging/logging.h"

#include <windows.h>

namespace ce::engine {

class BlockTimer {
public:
    explicit BlockTimer(const char* label) : label_(label), startMs_(GetTickCount64()) {}
    BlockTimer(const BlockTimer&) = delete;
    BlockTimer& operator=(const BlockTimer&) = delete;
    ~BlockTimer() {
        const ULONGLONG elapsedMs = GetTickCount64() - startMs_;
        if (elapsedMs >= 250) {
            LogWarn("[Controller] Main-thread blocked %llums in %s — tray + global hotkeys were unresponsive this long",
                    static_cast<unsigned long long>(elapsedMs), label_);
        }
    }

private:
    const char* label_;
    ULONGLONG startMs_;
};

}
