#pragma once

#include <d3d11_4.h>
#include <windows.h>

#include "encoder_gpu_stage_probe.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct AVFrame;

namespace ce::media {

inline constexpr UINT kEncoderBridgePoolMiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;

bool EncoderUsesSeparateDevice(const char* encoderName);

inline constexpr int kDeferredSubmitBudgetMs = 33;
inline constexpr size_t kDeferredSubmitMaxDepth = 8;
size_t DeferredSubmitDepth(int fps);

enum class SubmitGateAction : uint8_t {
    Hold,
    Send,
    WaitThenSend,
};
SubmitGateAction NextSubmitGateAction(size_t pending, size_t depth, bool frontComplete, bool drainAll);

struct PendingEncoderSubmit {
    AVFrame* frame = nullptr;
    uint64_t fenceValue = 0;
    gpu_stage::Path path = gpu_stage::Path::Fresh;
    const char* label = "";
    bool logPacketDebug = false;
};

struct SubmitGateStats {
    uint64_t waits = 0;
    uint64_t waitAccumUs = 0;
    uint64_t waitMaxUs = 0;
    size_t pendingPeak = 0;
    void Reset(size_t pendingNow) {
        *this = {};
        pendingPeak = pendingNow;
    }
};

class EncoderDeviceBridge {
public:
    EncoderDeviceBridge() = default;
    ~EncoderDeviceBridge();
    EncoderDeviceBridge(const EncoderDeviceBridge&) = delete;
    EncoderDeviceBridge& operator=(const EncoderDeviceBridge&) = delete;

    bool Create(ID3D11Device* workDevice, std::string* error);
    void Reset();
    bool Active() const { return encoderDevice_ != nullptr; }
    unsigned long DeviceReferencesLeftAtRelease() const { return deviceReferencesLeftAtRelease_; }
    ID3D11Device* EncoderDevice() const { return encoderDevice_; }

    ID3D11Texture2D* WorkTexture(ID3D11Texture2D* encoderTexture);
    size_t CachedTextureCount() const { return aliases_.size(); }

    uint64_t SignalWorkDone(ID3D11DeviceContext* workContext);
    bool IsComplete(uint64_t value) const;
    enum class WaitResult : uint8_t { Complete, Timeout, DeviceLost, Failed };
    WaitResult Wait(uint64_t value, DWORD timeoutMs);

private:
    struct Alias {
        ID3D11Texture2D* encoderTexture = nullptr;
        ID3D11Texture2D* workTexture = nullptr;
    };
    ID3D11Texture2D* OpenOnWorkDevice(ID3D11Texture2D* encoderTexture, HRESULT* hr);

    ID3D11Device* encoderDevice_ = nullptr;
    ID3D11Device1* workDevice1_ = nullptr;
    ID3D11Fence* fence_ = nullptr;
    HANDLE event_ = nullptr;
    uint64_t signaled_ = 0;
    unsigned long deviceReferencesLeftAtRelease_ = 0;
    std::vector<Alias> aliases_;
};

}
