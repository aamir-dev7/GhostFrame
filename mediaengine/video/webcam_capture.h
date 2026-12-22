#pragma once

#include <d3d11.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

// Media Foundation webcam capture into persistent D3D11 NV12 textures.
//
// Universal by construction: every camera Media Foundation exposes (USB, IR,
// Bluetooth, virtual) works without a vendor driver. Frames stay on the GPU
// (IMFDXGIDeviceManager + MF_SOURCE_READER_D3D_MANAGER); there is no CPU
// readback. Device loss (unplug, driver reset, sleep) sets NeedsReopen(); the
// owner calls Stop()/Start() again with a backoff.
//
// Start() must receive a device with D3D11 multithread protection enabled,
// because the Media Foundation callback thread copies on the same immediate
// context the encoder thread uses.
class WebcamCapture {
public:
    WebcamCapture();
    ~WebcamCapture();
    WebcamCapture(const WebcamCapture&) = delete;
    WebcamCapture& operator=(const WebcamCapture&) = delete;

    bool Start(ID3D11Device* device, const std::string& preferredDevice);
    // Stops and restarts with the device/name of the last Start(), for hotplug
    // recovery after NeedsReopen().
    bool Reopen();
    void Stop();

    bool Active() const;
    bool NeedsReopen() const;

    // Runs `consume` under the frame lock with the newest complete NV12 frame,
    // so the capture callback cannot recycle it meanwhile. `consume` must not
    // block for long. Returns false when no frame is available yet.
    bool WithLatestFrame(const std::function<bool(ID3D11Texture2D*, uint32_t, uint32_t, uint64_t)>& consume);

    std::string DeviceName() const;
    std::string LastError() const;

    // Implementation detail, public only so the callback and helpers in the
    // translation unit can share it.
    struct State;

private:
    std::shared_ptr<State> state_;
    // Kept across Stop() so Reopen() can restart the same device/selection.
    ID3D11Device* reopenDevice_ = nullptr;
    std::string preferredDevice_;
};
