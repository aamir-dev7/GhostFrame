#pragma once

#include <d3d11_4.h>
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

#include "common/capture/recording_memory.h"
#include "common/ipc/shared_defs.h"
#include "common/logging/log_meter.h"
#include "common/platform/raii_helpers.h"

namespace ce::media {

struct EncoderTextureRequest {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t format = 0;
    int32_t luidLow = 0;
    int32_t luidHigh = 0;

    bool operator==(const EncoderTextureRequest&) const = default;
};

class EncoderTextureExport {
public:
    explicit EncoderTextureExport(RecordingMemory& route);
    ~EncoderTextureExport();
    EncoderTextureExport(const EncoderTextureExport&) = delete;
    EncoderTextureExport& operator=(const EncoderTextureExport&) = delete;

    bool Ensure(const EncoderTextureRequest& request, SharedMemoryLayout* binding);

    bool Release(const char* reason);

    bool Exported() const { return exported_.load(std::memory_order_acquire); }
    uint64_t Generation() const { return generation_.load(std::memory_order_acquire); }

    struct Handles {
        uint64_t generation = 0;
        HANDLE kmt[ENCODER_TEXTURE_SLOT_COUNT] = {};
    };
    Handles Snapshot() const;

    ID3D11Texture2D* OpenOn(ID3D11Device* device, uint64_t generation, int slot) const;

    uint64_t GpuBytes() const;

private:
    struct Set;

    ID3D11Device* DeviceFor(const EncoderTextureRequest& request, const char** failedStage, HRESULT* hr);
    void Withdraw();
    void Publish(const Set& set, uint64_t generation, bool fresh);
    void LogFailure(const EncoderTextureRequest& request, const char* stage, HRESULT hr);

    RecordingMemory& route_;
    std::mutex serialize_;
    mutable std::mutex state_;
    ComGuard<ID3D11Device> device_;
    int32_t deviceLuidLow_ = 0;
    int32_t deviceLuidHigh_ = 0;
    std::shared_ptr<const Set> set_;
    std::atomic<uint64_t> generation_{0};
    std::atomic<bool> exported_{false};
    log_meter::ChangeGate failureGate_;
    mutable log_meter::ChangeGate openFailureGate_;
};

class ExportedTextureViews {
public:
    ExportedTextureViews() = default;
    ~ExportedTextureViews() { Reset(); }
    ExportedTextureViews(const ExportedTextureViews&) = delete;
    ExportedTextureViews& operator=(const ExportedTextureViews&) = delete;

    ID3D11Texture2D* Acquire(const EncoderTextureExport& source, ID3D11Device* device, HANDLE kmtHandle,
                             int* slot = nullptr);
    ID3D11Texture2D* AcquireSlot(const EncoderTextureExport& source, ID3D11Device* device, int slot);
    void Reset();
    bool HasViews() const;

private:
    void Refresh(const EncoderTextureExport& source, ID3D11Device* device);
    ID3D11Texture2D* View(const EncoderTextureExport& source, int slot);

    uint64_t generation_ = 0;
    ID3D11Device* device_ = nullptr;
    HANDLE handles_[ENCODER_TEXTURE_SLOT_COUNT] = {};
    ID3D11Texture2D* views_[ENCODER_TEXTURE_SLOT_COUNT] = {};
    bool unopenable_[ENCODER_TEXTURE_SLOT_COUNT] = {};
};

}
