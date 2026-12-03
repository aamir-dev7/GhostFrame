#pragma once

#include <windows.h>

#include <cstddef>

#include "crash_stack_overflow_summary.h"

namespace ce::crash_stack {

inline constexpr size_t kMaxOverflowWalkFrames = 262144;

bool WalkStack(const CONTEXT& context, size_t maxFrames, uintptr_t ownImageBase, OverflowFrameSummary* summary,
               bool* complete);

void FormatOverflowAttribution(const OverflowFrameSummary& summary, bool complete, char* out, size_t outSize);

}
