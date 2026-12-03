#pragma once

#include <cstdint>

namespace ce::config_reload {

struct FileIdentity {
    bool exists = false;
    uint64_t lastWriteTime = 0;
    uint64_t size = 0;

    bool operator==(const FileIdentity& other) const {
        return exists == other.exists && lastWriteTime == other.lastWriteTime && size == other.size;
    }
    bool operator!=(const FileIdentity& other) const {
        return !(*this == other);
    }
};

struct State {
    bool initialized = false;
    FileIdentity applied;
    bool pendingValid = false;
    FileIdentity pending;
};

enum class Decision : uint8_t {
    kNone,
    kWait,
    kReload,
};

constexpr uint32_t kIdleCheckIntervalMs = 1000;
constexpr uint32_t kPendingCheckIntervalMs = 250;

inline uint32_t CheckIntervalMs(const State& state) {
    return state.pendingValid ? kPendingCheckIntervalMs : kIdleCheckIntervalMs;
}

inline Decision Observe(State& state, const FileIdentity& now) {
    if (!state.initialized) {
        state.initialized = true;
        state.applied = now;
        state.pendingValid = false;
        return Decision::kNone;
    }
    if (now == state.applied) {
        state.pendingValid = false;
        return Decision::kNone;
    }
    if (!now.exists || now.size == 0) {
        state.pendingValid = false;
        return Decision::kWait;
    }
    if (state.pendingValid && state.pending == now) {
        return Decision::kReload;
    }
    state.pending = now;
    state.pendingValid = true;
    return Decision::kWait;
}

struct LoadEvidence {
    bool fileReadBeforeLoad = false;
    uint64_t readFailuresDuringLoad = 0;
    FileIdentity identityBeforeLoad;
    FileIdentity identityAfterLoad;
};

inline bool IsCoherentLoad(const LoadEvidence& evidence) {
    return evidence.fileReadBeforeLoad && evidence.readFailuresDuringLoad == 0 &&
           evidence.identityBeforeLoad.exists && evidence.identityBeforeLoad.size != 0 &&
           evidence.identityBeforeLoad == evidence.identityAfterLoad;
}

inline void CommitReload(State& state, const FileIdentity& loaded) {
    state.applied = loaded;
    state.pendingValid = false;
}

inline void DeferReload(State& state) {
    state.pendingValid = false;
}

}
