#pragma once

#include <windows.h>

#include <cstdint>

namespace ce::loader_init_apc {

enum class Phase {
    NotStarted,
    Initializing,
    Complete,
    Unsupported,
    Unreadable,
};

const char* PhaseName(Phase phase);

Phase ClassifyPhase(uint64_t pebLdr, uint32_t crossProcessFlags);

Phase ReadPhase(HANDLE process, DWORD* error = nullptr);

bool RunsBeforeEntryPoint(Phase phase);

struct Result {
    bool queued = false;
    Phase phase = Phase::Unreadable;
    DWORD initialThreadId = 0;
    DWORD error = ERROR_SUCCESS;
};

Result QueueBeforeEntryPoint(HANDLE process, DWORD pid, PAPCFUNC routine, ULONG_PTR argument);

}
