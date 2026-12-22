#include "webcam_capture.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/implements.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwctype>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "mediaengine/engine/mediaengine.h"

// Async Media Foundation source reader: the callback runs on an MF worker
// thread, the encoder thread consumes frames. All shared data lives in State,
// which the callback owns through a shared_ptr, so tearing the capture down
// can never leave the callback with a dangling `this`.

struct WebcamCapture::State {
    std::mutex mutex;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IMFSourceReader* reader = nullptr;
    IMFDXGIDeviceManager* deviceManager = nullptr;
    ID3D11Texture2D* front = nullptr;
    ID3D11Texture2D* back = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t generation = 0;
    std::atomic<bool> active{false};
    std::atomic<bool> needsReopen{false};
    mutable std::mutex textMutex;
    std::string deviceName;
    std::string lastError;
};

namespace {

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty())
        return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                                          nullptr, nullptr);
    if (needed <= 0)
        return {};
    std::string utf8(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), needed, nullptr,
                        nullptr);
    return utf8;
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty())
        return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0)
        return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

std::wstring Lower(std::wstring text) {
    for (wchar_t& ch : text)
        ch = static_cast<wchar_t>(std::towlower(ch));
    return text;
}

std::string HrText(HRESULT hr) {
    char text[32];
    std::snprintf(text, sizeof(text), "0x%08lX", static_cast<unsigned long>(hr));
    return text;
}

void SetError(WebcamCapture::State& state, const std::string& text) {
    std::lock_guard<std::mutex> lock(state.textMutex);
    state.lastError = text;
}

void IngestSample(WebcamCapture::State& state, IMFSample* sample) {
    using Microsoft::WRL::ComPtr;

    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->GetBufferByIndex(0, buffer.GetAddressOf())) || !buffer)
        return;
    ComPtr<IMFDXGIBuffer> dxgiBuffer;
    if (FAILED(buffer.As(&dxgiBuffer)) || !dxgiBuffer)
        return;
    ComPtr<ID3D11Texture2D> source;
    if (FAILED(dxgiBuffer->GetResource(IID_PPV_ARGS(source.GetAddressOf()))) || !source)
        return;
    UINT subresource = 0;
    (void)dxgiBuffer->GetSubresourceIndex(&subresource);

    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);

    std::lock_guard<std::mutex> lock(state.mutex);
    if (!state.device || !state.context)
        return;
    if (!state.front || state.width != desc.Width || state.height != desc.Height) {
        D3D11_TEXTURE2D_DESC target = desc;
        target.ArraySize = 1;
        target.MipLevels = 1;
        target.Usage = D3D11_USAGE_DEFAULT;
        target.CPUAccessFlags = 0;
        target.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        target.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> front;
        ComPtr<ID3D11Texture2D> back;
        if (FAILED(state.device->CreateTexture2D(&target, nullptr, front.GetAddressOf())) ||
            FAILED(state.device->CreateTexture2D(&target, nullptr, back.GetAddressOf()))) {
            SetError(state, "could not allocate the camera frame textures");
            return;
        }
        if (state.front)
            state.front->Release();
        if (state.back)
            state.back->Release();
        state.front = front.Detach();
        state.back = back.Detach();
        state.width = desc.Width;
        state.height = desc.Height;
        DLL_Log("[Webcam] Frame size %ux%u format=%u", desc.Width, desc.Height, static_cast<unsigned>(desc.Format));
    }
    state.context->CopySubresourceRegion(state.back, 0, 0, 0, 0, source.Get(), subresource, nullptr);
    std::swap(state.front, state.back);
    ++state.generation;
}

}  // namespace

class WebcamSourceReaderCallback final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                         IMFSourceReaderCallback> {
public:
    explicit WebcamSourceReaderCallback(std::shared_ptr<WebcamCapture::State> state) : state_(std::move(state)) {}

    HRESULT STDMETHODCALLTYPE OnReadSample(HRESULT status, DWORD, DWORD streamFlags, LONGLONG,
                                           IMFSample* sample) override {
        const auto state = state_;
        if (!state || !state->active.load(std::memory_order_acquire))
            return S_OK;
        if (FAILED(status)) {
            SetError(*state, "ReadSample failed: " + HrText(status));
            state->needsReopen.store(true, std::memory_order_release);
            state->active.store(false, std::memory_order_release);
            return S_OK;
        }
        if (sample && (streamFlags & MF_SOURCE_READERF_ENDOFSTREAM) == 0)
            IngestSample(*state, sample);

        Microsoft::WRL::ComPtr<IMFSourceReader> reader;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->reader) {
                reader = state->reader;
            }
        }
        if (reader && state->active.load(std::memory_order_acquire))
            reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, nullptr, nullptr, nullptr);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnFlush(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

private:
    std::shared_ptr<WebcamCapture::State> state_;
};

namespace {

bool OpenReader(const std::shared_ptr<WebcamCapture::State>& state, const std::string& preferredDevice) {
    using Microsoft::WRL::ComPtr;

    ComPtr<IMFDXGIDeviceManager> manager;
    UINT resetToken = 0;
    if (FAILED(MFCreateDXGIDeviceManager(&resetToken, manager.GetAddressOf())) || !manager)
        return false;
    if (FAILED(manager->ResetDevice(state->device, resetToken)))
        return false;

    ComPtr<IMFAttributes> enumAttributes;
    if (FAILED(MFCreateAttributes(enumAttributes.GetAddressOf(), 1)))
        return false;
    enumAttributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);

    IMFActivate** devices = nullptr;
    UINT32 deviceCount = 0;
    if (FAILED(MFEnumDeviceSources(enumAttributes.Get(), &devices, &deviceCount)) || !devices)
        return false;

    const std::wstring preferred = Lower(Utf8ToWide(preferredDevice));
    ComPtr<IMFActivate> chosen;
    std::wstring chosenName;
    std::wstring firstName;
    for (UINT32 i = 0; i < deviceCount; ++i) {
        wchar_t* friendly = nullptr;
        UINT32 friendlyLength = 0;
        if (SUCCEEDED(devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &friendly, &friendlyLength)) &&
            friendly) {
            if (firstName.empty())
                firstName.assign(friendly, friendlyLength);
            if (!chosen && !preferred.empty() && Lower(std::wstring(friendly, friendlyLength)).find(preferred) !=
                                                      std::wstring::npos) {
                chosen = devices[i];
                chosenName.assign(friendly, friendlyLength);
            }
            CoTaskMemFree(friendly);
        }
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    if (!chosen && !firstName.empty()) {
        // The preferred camera is gone: fall back to the first one instead of
        // never capturing at all. NeedsReopen keeps retrying the preferred one
        // only after a real device-list change.
        ComPtr<IMFAttributes> firstAttributes;
        if (FAILED(MFCreateAttributes(firstAttributes.GetAddressOf(), 0)))
            return false;
        (void)firstAttributes;
        DLL_Log("[Webcam] Preferred camera not found (requested '%s'); using the first available camera '%s'",
                preferredDevice.c_str(), WideToUtf8(firstName).c_str());
        if (FAILED(MFEnumDeviceSources(enumAttributes.Get(), &devices, &deviceCount)) || !devices)
            return false;
        chosen = devices[0];
        chosenName = firstName;
        for (UINT32 i = 0; i < deviceCount; ++i)
            devices[i]->Release();
        CoTaskMemFree(devices);
    }
    if (!chosen)
        return false;
    Microsoft::WRL::ComPtr<IMFMediaSource> mediaSource;
    if (FAILED(chosen->ActivateObject(IID_PPV_ARGS(mediaSource.GetAddressOf()))) || !mediaSource)
        return false;
    {
        std::lock_guard<std::mutex> lock(state->textMutex);
        state->deviceName = WideToUtf8(chosenName);
    }

    auto callback = Microsoft::WRL::Make<WebcamSourceReaderCallback>(state);
    if (!callback)
        return false;

    ComPtr<IMFAttributes> readerAttributes;
    if (FAILED(MFCreateAttributes(readerAttributes.GetAddressOf(), 4)))
        return false;
    readerAttributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager.Get());
    readerAttributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback.Get());
    readerAttributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);

    ComPtr<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromMediaSource(mediaSource.Get(), readerAttributes.Get(), reader.GetAddressOf())))
        return false;

    (void)reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    (void)reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    ComPtr<IMFMediaType> nativeType;
    UINT32 width = 0;
    UINT32 height = 0;
    if (SUCCEEDED(reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nativeType.GetAddressOf())) &&
        nativeType) {
        MFGetAttributeSize(nativeType.Get(), MF_MT_FRAME_SIZE, &width, &height);
    }

    ComPtr<IMFMediaType> outputType;
    if (FAILED(MFCreateMediaType(outputType.GetAddressOf())))
        return false;
    outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    if (width > 0 && height > 0)
        MFSetAttributeSize(outputType.Get(), MF_MT_FRAME_SIZE, width, height);
    outputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeRatio(outputType.Get(), MF_MT_FRAME_RATE, 30, 1);
    const HRESULT typeResult =
        reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, outputType.Get());
    if (FAILED(typeResult)) {
        SetError(*state, "the camera has no NV12 output: " + HrText(typeResult));
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->reader = reader.Get();
        state->reader->AddRef();
        state->deviceManager = manager.Get();
        state->deviceManager->AddRef();
        state->needsReopen.store(false, std::memory_order_release);
        state->active.store(true, std::memory_order_release);
    }
    const HRESULT readResult = reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, nullptr, nullptr, nullptr);
    if (FAILED(readResult)) {
        SetError(*state, "ReadSample could not start: " + HrText(readResult));
        return false;
    }
    return true;
}

}  // namespace

WebcamCapture::WebcamCapture() = default;
WebcamCapture::~WebcamCapture() {
    Stop();
    if (reopenDevice_) {
        reopenDevice_->Release();
        reopenDevice_ = nullptr;
    }
}

bool WebcamCapture::Start(ID3D11Device* device, const std::string& preferredDevice) {
    Stop();
    if (!device)
        return false;
    preferredDevice_ = preferredDevice;
    if (reopenDevice_ != device) {
        if (reopenDevice_)
            reopenDevice_->Release();
        reopenDevice_ = device;
        reopenDevice_->AddRef();
    }
    static std::once_flag mfOnce;
    std::call_once(mfOnce, []() { (void)MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET); });

    auto state = std::make_shared<State>();
    device->AddRef();
    state->device = device;
    device->GetImmediateContext(&state->context);
    if (!state->context) {
        device->Release();
        state->device = nullptr;
        return false;
    }
    state_ = state;
    if (!OpenReader(state, preferredDevice)) {
        Stop();
        return false;
    }
    DLL_Log("[Webcam] Capture started: device='%s'", DeviceName().c_str());
    return true;
}

void WebcamCapture::Stop() {
    const auto state = state_;
    if (!state)
        return;
    state_ = nullptr;
    state->active.store(false, std::memory_order_release);

    Microsoft::WRL::ComPtr<IMFSourceReader> reader;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> manager;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->reader) {
            reader.Attach(state->reader);
            state->reader = nullptr;
        }
        if (state->deviceManager) {
            manager.Attach(state->deviceManager);
            state->deviceManager = nullptr;
        }
        if (state->front) {
            state->front->Release();
            state->front = nullptr;
        }
        if (state->back) {
            state->back->Release();
            state->back = nullptr;
        }
        if (state->context) {
            state->context->Release();
            state->context = nullptr;
        }
        if (state->device) {
            state->device->Release();
            state->device = nullptr;
        }
    }
    // Released outside the lock: closing may wait for an in-flight callback,
    // which itself takes the frame lock.
    reader.Reset();
    manager.Reset();
}

bool WebcamCapture::Reopen() {
    if (!reopenDevice_)
        return false;
    Microsoft::WRL::ComPtr<ID3D11Device> device = reopenDevice_;
    const std::string preferred = preferredDevice_;
    Stop();
    return Start(device.Get(), preferred);
}

bool WebcamCapture::Active() const {
    const auto state = state_;
    return state && state->active.load(std::memory_order_acquire);
}

bool WebcamCapture::NeedsReopen() const {
    const auto state = state_;
    return state && state->needsReopen.load(std::memory_order_acquire);
}

bool WebcamCapture::WithLatestFrame(
    const std::function<bool(ID3D11Texture2D*, uint32_t, uint32_t, uint64_t)>& consume) {
    const auto state = state_;
    if (!state || !consume)
        return false;
    std::lock_guard<std::mutex> lock(state->mutex);
    if (!state->front)
        return false;
    return consume(state->front, state->width, state->height, state->generation);
}

std::string WebcamCapture::DeviceName() const {
    const auto state = state_;
    if (!state)
        return {};
    std::lock_guard<std::mutex> lock(state->textMutex);
    return state->deviceName;
}

std::string WebcamCapture::LastError() const {
    const auto state = state_;
    if (!state)
        return {};
    std::lock_guard<std::mutex> lock(state->textMutex);
    return state->lastError;
}
