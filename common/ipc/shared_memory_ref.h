#pragma once

#include "common/capture/recording_memory.h"

struct SharedMemoryLayout;

namespace ce {

class SharedMemoryRef {
public:
    SharedMemoryRef() = default;
    SharedMemoryRef(const SharedMemoryRef&) = delete;
    SharedMemoryRef& operator=(const SharedMemoryRef&) = delete;

    SharedMemoryRef& operator=(SharedMemoryLayout* layout) noexcept {
        memory_.Retarget(layout, nullptr);
        return *this;
    }
    SharedMemoryLayout* get() const noexcept {
        return const_cast<SharedMemoryLayout*>(memory_.get());
    }
    SharedMemoryLayout* operator->() const noexcept { return get(); }
    operator SharedMemoryLayout*() const noexcept { return get(); }

    template <typename CopyState>
    uint64_t Detach(const SharedMemoryLayout& fallbackLive, SharedMemoryLayout& detached, CopyState&& copyState) {
        return memory_.Detach(fallbackLive, detached, copyState);
    }
    RecordingMemory::Publication Publish() { return memory_.Publish(); }

private:
    RecordingMemory memory_;
};

}
