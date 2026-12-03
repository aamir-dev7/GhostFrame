#pragma once

#include <stdint.h>

typedef void (*LogCallback)(const char* msg);

typedef uintptr_t MediaEngineHandle;

typedef void (*MediaEngineLogFn)(void* context, const char* msg);

struct MediaEngineCreateDesc {
    uint32_t structSize;
    MediaEngineLogFn logCallback;
    void* logContext;
    const wchar_t* roleHostPath;
};

namespace ce::media {
enum class RecoveryOutcome : int {
    kRecovered = 0,
    kDiscardedEmpty = 1,
    kKeptIncomplete = 2,
    kWriterAlive = 3,
    kMissing = 4,
    kFailed = 5,
};

inline bool RecoveryIsTerminal(RecoveryOutcome outcome) {
    return outcome != RecoveryOutcome::kWriterAlive && outcome != RecoveryOutcome::kFailed;
}
}
