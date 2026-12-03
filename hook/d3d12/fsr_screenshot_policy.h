#pragma once

#include <windows.h>
#include <cstdint>

namespace ce::fsr_screenshot {
// A failed queue Signal cannot prove that submitted commands are no longer using their objects.
class GpuCompletion {
public:
    static constexpr uint64_t kFenceValue = 1;
    void RecordSignal(HRESULT result) { signaled_ = SUCCEEDED(result); }
    bool Complete(uint64_t completed) const {
        return completed == UINT64_MAX || (signaled_ && completed >= kFenceValue);
    }
private:
    bool signaled_ = false;
};
}  // namespace ce::fsr_screenshot
