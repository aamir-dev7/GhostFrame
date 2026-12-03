#include "screenshot.h"

#include "common/platform/ffmpeg_runtime_names.h"
#include "common/logging/log_privacy.h"
#include "common/logging/logging.h"
#include "common/platform/monitor_selection.h"
#include "common/platform/raii_helpers.h"
#include "common/capture/reserved_capture_output.h"
#include "common/platform/ansi_path.h"
#include "common/platform/secure_dll_loading.h"
#include "common/ipc/shared_defs.h"
#include "screenshot_encoding.h"
#include "wgc_capture.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>

#include <atomic>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

HWND GetMainWindowForProcess(DWORD pid);

namespace {

using ce::screenshot::kMaximumScreenshotDimension;
using ce::screenshot::MakeRawScreenshot;
using ce::screenshot::RawScreenshot;
using ce::screenshot::ReadRawScreenshot;
using ce::screenshot::SaveRawScreenshot;
using ce::screenshot::ScreenshotOutputColorSpace;
using ce::screenshot::PublishedScreenshotPaths;
using ce::screenshot::ScreenshotPublication;

constexpr DWORD kHookScreenshotTimeoutMs = 15000;

std::atomic<uint64_t> g_screenshotRequestSequence{1};
std::mutex g_screenshotMutex;

template <typename T>
void SafeRelease(T*& object) {
    if (object) {
        object->Release();
        object = nullptr;
    }
}

class HandleGuard {
public:
    HandleGuard() = default;
    explicit HandleGuard(HANDLE handle) : handle_(handle) {}
    ~HandleGuard() {
        if (handle_ && handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
    }
    HandleGuard(const HandleGuard&) = delete;
    HandleGuard& operator=(const HandleGuard&) = delete;
    HANDLE Get() const {
        return handle_;
    }

private:
    HANDLE handle_ = nullptr;
};

class MappedViewGuard {
public:
    explicit MappedViewGuard(void* view) : view_(view) {}
    ~MappedViewGuard() {
        if (view_)
            UnmapViewOfFile(view_);
    }

private:
    void* view_ = nullptr;
};

class ComInitializer {
public:
    ComInitializer() : result_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComInitializer() {
        if (SUCCEEDED(result_))
            CoUninitialize();
    }
    bool IsUsable() const {
        return SUCCEEDED(result_) || result_ == RPC_E_CHANGED_MODE;
    }

private:
    HRESULT result_ = E_FAIL;
};

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty())
        return {};
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (length <= 0)
        return {};
    std::string result(static_cast<size_t>(length), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), result.data(),
                            length, nullptr, nullptr) != length) {
        return {};
    }
    return result;
}

bool CaptureD3D11Texture(ID3D11Texture2D* texture, bool isHdrPresentation, RawScreenshot& screenshot) {
    if (!texture)
        return false;

    struct KeyedMutexReadGuard {
        IDXGIKeyedMutex* mutex = nullptr;
        bool acquired = false;

        ~KeyedMutexReadGuard() {
            if (!mutex)
                return;
            if (acquired) {
                const HRESULT releaseResult = mutex->ReleaseSync(0);
                if (FAILED(releaseResult))
                    LogError("[Screenshot] WGC keyed mutex ReleaseSync(0) failed: 0x%08X",
                             static_cast<unsigned>(releaseResult));
            }
            mutex->Release();
        }
    } keyedMutex;
    const HRESULT mutexQueryResult = texture->QueryInterface(IID_PPV_ARGS(&keyedMutex.mutex));
    if (FAILED(mutexQueryResult) && mutexQueryResult != E_NOINTERFACE) {
        LogError("[Screenshot] WGC keyed mutex query failed: 0x%08X",
                 static_cast<unsigned>(mutexQueryResult));
        return false;
    }
    if (keyedMutex.mutex) {
        const HRESULT acquireResult = keyedMutex.mutex->AcquireSync(1, 1000);
        if (acquireResult != S_OK) {
            LogError("[Screenshot] WGC keyed mutex AcquireSync(1) failed: 0x%08X",
                     static_cast<unsigned>(acquireResult));
            return false;
        }
        keyedMutex.acquired = true;
    }

    ce::ComGuard<ID3D11Device> textureDevice;
    ce::ComGuard<ID3D11DeviceContext> textureContext;
    texture->GetDevice(textureDevice.addressof());
    if (!textureDevice)
        return false;
    textureDevice->GetImmediateContext(textureContext.addressof());
    if (!textureContext)
        return false;

    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    ScreenshotPixelFormat format{};
    ScreenshotColorEncoding encoding{};
    switch (description.Format) {
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            format = ScreenshotPixelFormat::BGRA8;
            encoding = ScreenshotColorEncoding::SRGB;
            break;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            format = ScreenshotPixelFormat::RGBA8;
            encoding = ScreenshotColorEncoding::SRGB;
            break;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
            format = ScreenshotPixelFormat::R10G10B10A2;
            encoding = isHdrPresentation ? ScreenshotColorEncoding::BT2020_PQ
                                         : ScreenshotColorEncoding::BT709_G22;
            break;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            format = ScreenshotPixelFormat::RGBA16F;
            encoding = isHdrPresentation ? ScreenshotColorEncoding::LinearScRGB
                                         : ScreenshotColorEncoding::LinearScRGBSdr;
            break;
        default:
            return false;
    }

    D3D11_TEXTURE2D_DESC stagingDescription = description;
    stagingDescription.Usage = D3D11_USAGE_STAGING;
    stagingDescription.BindFlags = 0;
    stagingDescription.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    stagingDescription.MiscFlags = 0;
    ce::ComGuard<ID3D11Texture2D> staging;
    if (FAILED(textureDevice->CreateTexture2D(&stagingDescription, nullptr, staging.addressof())))
        return false;
    textureContext->CopyResource(staging.get(), texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT mapResult = textureContext->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped);
    bool copied = false;
    if (SUCCEEDED(mapResult)) {
        copied = MakeRawScreenshot(static_cast<const uint8_t*>(mapped.pData), description.Width, description.Height,
                                   mapped.RowPitch, format, encoding, screenshot);
        textureContext->Unmap(staging.get(), 0);
    }
    LogInfo("[Screenshot] Texture-owned D3D11 readback: %ux%u format=%u hdr=%s keyed_mutex=%s result=%s",
            description.Width, description.Height, static_cast<unsigned>(description.Format),
            isHdrPresentation ? "yes" : "no", keyedMutex.mutex ? "acquired" : "none",
            copied ? "ok" : "failed");
    return copied;
}

std::filesystem::path ReadyPathForPart(const std::filesystem::path& partPath) {
    std::wstring ready = partPath.wstring();
    if (ready.size() <= 5 || ready.compare(ready.size() - 5, 5, L".part") != 0)
        return {};
    ready.resize(ready.size() - 5);
    ready += L".ready";
    return ready;
}

void CleanupHookPayload(const std::filesystem::path& partPath) {
    DeleteFileW(partPath.c_str());
    const std::filesystem::path readyPath = ReadyPathForPart(partPath);
    if (!readyPath.empty())
        DeleteFileW(readyPath.c_str());
}

bool IsSourceProcessAlive(uint32_t processId) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process)
        return GetLastError() == ERROR_ACCESS_DENIED;
    DWORD exitCode = 0;
    const bool alive = GetExitCodeProcess(process, &exitCode) && exitCode == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
}

void ResetScreenshotRequestState(SharedMemoryLayout* sharedMemory) {
    if (!sharedMemory)
        return;
    sharedMemory->runtimeState.screenshotRequestId.store(0, std::memory_order_release);
    sharedMemory->runtimeState.screenshotCompletedRequestId.store(0, std::memory_order_release);
    sharedMemory->runtimeState.screenshotStatus.store(static_cast<uint32_t>(ScreenshotRequestStatus::Idle),
                                                      std::memory_order_release);
    sharedMemory->runtimeState.screenshotError.store(ERROR_SUCCESS, std::memory_order_relaxed);
    sharedMemory->runtimeState.screenshotPayloadKind.store(static_cast<uint32_t>(ScreenshotPayloadKind::None),
                                                           std::memory_order_relaxed);
    memset(sharedMemory->runtimeState.screenshotPath, 0, sizeof(sharedMemory->runtimeState.screenshotPath));
    memset(sharedMemory->runtimeState.screenshotCompletionEventName, 0,
           sizeof(sharedMemory->runtimeState.screenshotCompletionEventName));
}

HMONITOR ResolveDesktopCaptureMonitor() {
    POINT cursor{};
    if (GetCursorPos(&cursor)) {
        if (HMONITOR m = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST))
            return m;
    }
    if (HWND fg = GetForegroundWindow()) {
        if (HMONITOR m = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST))
            return m;
    }
    return MonitorFromWindow(GetDesktopWindow(), MONITOR_DEFAULTTOPRIMARY);
}

HMONITOR ResolveHookSourceMonitor(uint32_t sourcePid) {
    if (sourcePid == 0)
        return nullptr;
    HWND sourceWindow = GetMainWindowForProcess(sourcePid);
    return sourceWindow ? MonitorFromWindow(sourceWindow, MONITOR_DEFAULTTONEAREST) : nullptr;
}

bool IsHdrMonitor(HMONITOR monitor) {
    DXGI_OUTPUT_DESC1 description{};
    return WGCCapture::QueryOutputDesc1ForMonitor(monitor, description) &&
           WGCCapture::IsHdrOutputColorSpace(description.ColorSpace);
}

bool TryHookScreenshot(const std::filesystem::path& outputDirectory, RawScreenshot& screenshot,
                       HMONITOR& sourceMonitor) {
    sourceMonitor = nullptr;
    HandleGuard discovery(OpenFileMappingW(FILE_MAP_READ, FALSE, SHARED_MEM_DISCOVERY));
    if (!discovery.Get())
        return false;
    auto* discoveryInfo =
        static_cast<DiscoveryInfo*>(MapViewOfFile(discovery.Get(), FILE_MAP_READ, 0, 0, sizeof(DiscoveryInfo)));
    if (!discoveryInfo)
        return false;
    MappedViewGuard discoveryView(discoveryInfo);
    if (!ValidateDiscoveryInfo(discoveryInfo) || discoveryInfo->GetInjectPid() == 0)
        return false;

    wchar_t sharedMemoryName[64]{};
    GenerateSharedMemName(sharedMemoryName, std::size(sharedMemoryName), discoveryInfo->GetInjectPid());
    HandleGuard mapping(OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, sharedMemoryName));
    if (!mapping.Get())
        return false;
    auto* sharedMemory = static_cast<SharedMemoryLayout*>(
        MapViewOfFile(mapping.Get(), FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(SharedMemoryLayout)));
    if (!sharedMemory)
        return false;
    MappedViewGuard sharedMemoryView(sharedMemory);
    if (!ValidateSharedMemory(sharedMemory) || sharedMemory->GetVersion() != SHARED_MEMORY_VERSION)
        return false;
    const uint32_t sourcePid = sharedMemory->GetSourcePid();
    if (sourcePid == 0) {
        LogInfo("[Screenshot] No active injected source; selecting desktop capture without a hook wait");
        return false;
    }
    if (!IsSourceProcessAlive(sourcePid)) {
        LogInfo("[Screenshot] Injected source PID %lu is gone; selecting desktop capture without a hook wait",
                static_cast<unsigned long>(sourcePid));
        ResetScreenshotRequestState(sharedMemory);
        return false;
    }
    sourceMonitor = ResolveHookSourceMonitor(sourcePid);

    const auto currentStatus = static_cast<ScreenshotRequestStatus>(
        sharedMemory->runtimeState.screenshotStatus.load(std::memory_order_acquire));
    if (currentStatus == ScreenshotRequestStatus::Pending || currentStatus == ScreenshotRequestStatus::Writing)
        return false;

    const uint32_t processId = GetCurrentProcessId();
    for (uint32_t attempt = 0; attempt < 16; ++attempt) {
        const uint64_t requestId = g_screenshotRequestSequence.fetch_add(1, std::memory_order_relaxed);
        wchar_t rawName[160]{};
        _snwprintf_s(rawName, std::size(rawName), _TRUNCATE, L"._ce_screenshot_p%08X_r%016llX.raw.part", processId,
                     static_cast<unsigned long long>(requestId));
        const std::filesystem::path partPath = outputDirectory / rawName;
        if (GetFileAttributesW(partPath.c_str()) != INVALID_FILE_ATTRIBUTES)
            continue;
        const std::string partPathUtf8 = WideToUtf8(partPath.wstring());
        if (partPathUtf8.empty() || partPathUtf8.size() >= sizeof(sharedMemory->runtimeState.screenshotPath))
            return false;

        char eventName[128]{};
        snprintf(eventName, sizeof(eventName), "Local\\CE_Screenshot_%08X_%016llX", processId,
                 static_cast<unsigned long long>(requestId));
        HandleGuard completionEvent(CreateEventA(nullptr, FALSE, FALSE, eventName));
        if (!completionEvent.Get() || GetLastError() == ERROR_ALREADY_EXISTS)
            continue;

        sharedMemory->runtimeState.screenshotRequestId.store(0, std::memory_order_release);
        memset(sharedMemory->runtimeState.screenshotPath, 0, sizeof(sharedMemory->runtimeState.screenshotPath));
        memcpy(sharedMemory->runtimeState.screenshotPath, partPathUtf8.data(), partPathUtf8.size());
        memset(sharedMemory->runtimeState.screenshotCompletionEventName, 0,
               sizeof(sharedMemory->runtimeState.screenshotCompletionEventName));
        memcpy(sharedMemory->runtimeState.screenshotCompletionEventName, eventName, strlen(eventName));
        sharedMemory->runtimeState.screenshotError.store(ERROR_SUCCESS, std::memory_order_relaxed);
        sharedMemory->runtimeState.screenshotPayloadKind.store(static_cast<uint32_t>(ScreenshotPayloadKind::None),
                                                               std::memory_order_relaxed);
        sharedMemory->runtimeState.screenshotStatus.store(static_cast<uint32_t>(ScreenshotRequestStatus::Pending),
                                                          std::memory_order_release);
        sharedMemory->runtimeState.screenshotRequestId.store(requestId, std::memory_order_release);

        const DWORD waitResult = WaitForSingleObject(completionEvent.Get(), kHookScreenshotTimeoutMs);
        const bool completed =
            waitResult == WAIT_OBJECT_0 &&
            sharedMemory->runtimeState.screenshotCompletedRequestId.load(std::memory_order_acquire) == requestId;
        const auto status = static_cast<ScreenshotRequestStatus>(
            sharedMemory->runtimeState.screenshotStatus.load(std::memory_order_acquire));
        const auto payloadKind = static_cast<ScreenshotPayloadKind>(
            sharedMemory->runtimeState.screenshotPayloadKind.load(std::memory_order_acquire));
        const uint32_t error = sharedMemory->runtimeState.screenshotError.load(std::memory_order_acquire);
        const bool requestStillOurs =
            sharedMemory->runtimeState.screenshotRequestId.load(std::memory_order_acquire) == requestId;
        if (requestStillOurs)
            sharedMemory->runtimeState.screenshotRequestId.store(0, std::memory_order_release);

        if (!completed || status != ScreenshotRequestStatus::Succeeded || payloadKind != ScreenshotPayloadKind::RawV2) {
            LogWarn("[Screenshot] Hook request %llu failed (wait=%lu status=%u error=%u)",
                    static_cast<unsigned long long>(requestId), waitResult, static_cast<unsigned>(status), error);
            CleanupHookPayload(partPath);
            if (requestStillOurs)
                ResetScreenshotRequestState(sharedMemory);
            return false;
        }

        const std::filesystem::path readyPath = ReadyPathForPart(partPath);
        if (!readyPath.empty() && ReadRawScreenshot(readyPath, requestId, screenshot)) {
            DeleteFileW(readyPath.c_str());
            return true;
        }
        LogError("[Screenshot] Hook published a truncated or invalid raw payload");
        CleanupHookPayload(partPath);
        return false;
    }
    return false;
}

bool IsHdrDesktop() {
    return IsHdrMonitor(ResolveDesktopCaptureMonitor());
}

float QuerySdrWhiteNits(HMONITOR monitor) {
    constexpr float kFallbackNits = 203.0f;
    MONITORINFOEXW monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!monitor || !GetMonitorInfoW(monitor, &monitorInfo)) {
        LogWarn("[Screenshot] Windows SDR white-level query unavailable; using %.1f-nit fallback", kFallbackNits);
        return kFallbackNits;
    }

    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT32 pathCount = 0;
        UINT32 modeCount = 0;
        LONG result = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
        if (result != ERROR_SUCCESS || pathCount == 0)
            break;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
        if (result == ERROR_INSUFFICIENT_BUFFER)
            continue;
        if (result != ERROR_SUCCESS)
            break;
        paths.resize(pathCount);
        for (const DISPLAYCONFIG_PATH_INFO& path : paths) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME sourceName{};
            sourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            sourceName.header.size = sizeof(sourceName);
            sourceName.header.adapterId = path.sourceInfo.adapterId;
            sourceName.header.id = path.sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&sourceName.header) != ERROR_SUCCESS ||
                !ce::monitor_selection::GdiDeviceNamesMatch(sourceName.viewGdiDeviceName, monitorInfo.szDevice)) {
                continue;
            }
            DISPLAYCONFIG_SDR_WHITE_LEVEL whiteLevel{};
            whiteLevel.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
            whiteLevel.header.size = sizeof(whiteLevel);
            whiteLevel.header.adapterId = path.targetInfo.adapterId;
            whiteLevel.header.id = path.targetInfo.id;
            if (DisplayConfigGetDeviceInfo(&whiteLevel.header) == ERROR_SUCCESS && whiteLevel.SDRWhiteLevel != 0) {
                const float nits = ce::monitor_selection::SdrWhiteNitsFromLevel(whiteLevel.SDRWhiteLevel);
                LogInfo("[Screenshot] Windows SDR white level: raw=%lu nits=%.1f monitor=%s",
                        static_cast<unsigned long>(whiteLevel.SDRWhiteLevel), nits,
                        WideToUtf8(monitorInfo.szDevice).c_str());
                return nits;
            }
            break;
        }
        break;
    }
    LogWarn("[Screenshot] Windows SDR white-level query unavailable; using %.1f-nit fallback", kFallbackNits);
    return kFallbackNits;
}

bool TryWgcScreenshot(RawScreenshot& screenshot, HMONITOR targetMonitor, HMONITOR& capturedMonitor) {
    capturedMonitor = nullptr;
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    D3D_FEATURE_LEVEL featureLevel{};
    const HRESULT createResult =
        D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                          D3D11_SDK_VERSION, &device, &featureLevel, &context);
    if (FAILED(createResult) || !device || !context) {
        SafeRelease(context);
        SafeRelease(device);
        return false;
    }

    bool captured = false;
    WGCCapture wgc;
    const bool initialized = targetMonitor ? wgc.InitForMonitor(device, targetMonitor) : wgc.Init(device);
    if (initialized && wgc.StartCapture()) {
        HWND targetWindow = nullptr;
        wgc.GetTargetIdentity(&targetWindow, &capturedMonitor);
        HANDLE event = wgc.GetFrameArrivedEvent();
        if (event && WaitForSingleObject(event, 2000) == WAIT_OBJECT_0) {
            WGCCapturedFrame frame;
            if (wgc.GetNextFrame(frame) && frame.texture) {
                captured = CaptureD3D11Texture(frame.texture, frame.isHDR, screenshot);
                frame.texture->Release();
            }
        }
        wgc.StopCapture();
    }
    context->Release();
    device->Release();
    return captured;
}

ScreenshotOutputColorSpace ResolveOutputColorSpace(const std::string& colorSpace) {
    if (colorSpace == "bt709")
        return ScreenshotOutputColorSpace::Bt709;
    if (colorSpace == "auto")
        return ScreenshotOutputColorSpace::PreserveSource;
    return ScreenshotOutputColorSpace::SourceAndBt709;
}

const char* DescribeOutputColorSpace(ScreenshotOutputColorSpace outputColorSpace) {
    switch (outputColorSpace) {
        case ScreenshotOutputColorSpace::Bt709:
            return "BT.709 SDR PNG";
        case ScreenshotOutputColorSpace::SourceAndBt709:
            return "HDR AVIF plus BT.709 SDR PNG";
        default:
            return "preserve source";
    }
}

void LogPublication(const char* source, const ScreenshotPublication& published) {
    if (!published.hdrPath.empty()) {
        LogInfo("[Screenshot] Saved (%s HDR): %s", source,
                ce::privacy::CollapsePathForLog(WideToUtf8(published.hdrPath.wstring())).c_str());
    }
    if (!published.sdrPath.empty()) {
        LogInfo("[Screenshot] Saved (%s SDR): %s", source,
                ce::privacy::CollapsePathForLog(WideToUtf8(published.sdrPath.wstring())).c_str());
    }
}

bool TakeGdiRectScreenshot(int left, int top, int width, int height, RawScreenshot& screenshot) {
    if (width <= 0 || height <= 0 || width > static_cast<int>(kMaximumScreenshotDimension) ||
        height > static_cast<int>(kMaximumScreenshotDimension)) {
        return false;
    }

    HDC screen = GetDC(nullptr);
    HDC memory = screen ? CreateCompatibleDC(screen) : nullptr;
    HBITMAP bitmap = memory ? CreateCompatibleBitmap(screen, width, height) : nullptr;
    if (!screen || !memory || !bitmap) {
        if (bitmap)
            DeleteObject(bitmap);
        if (memory)
            DeleteDC(memory);
        if (screen)
            ReleaseDC(nullptr, screen);
        return false;
    }
    HGDIOBJ previous = SelectObject(memory, bitmap);
    const BOOL copied = BitBlt(memory, 0, 0, width, height, screen, left, top, SRCCOPY | CAPTUREBLT);

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    const uint32_t rowPitch = static_cast<uint32_t>(width) * 4;
    std::vector<uint8_t> pixels(static_cast<size_t>(rowPitch) * height);
    const int rows = copied ? GetDIBits(memory, bitmap, 0, height, pixels.data(), &info, DIB_RGB_COLORS) : 0;

    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return rows == height &&
           MakeRawScreenshot(pixels.data(), static_cast<uint32_t>(width), static_cast<uint32_t>(height), rowPitch,
                             ScreenshotPixelFormat::BGRA8, ScreenshotColorEncoding::SRGB, screenshot);
}

bool TakeGdiScreenshot(RawScreenshot& screenshot, HMONITOR targetMonitor) {
    if (targetMonitor) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(targetMonitor, &mi)) {
            return TakeGdiRectScreenshot(mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                                         mi.rcMonitor.bottom - mi.rcMonitor.top, screenshot);
        }
    }
    return TakeGdiRectScreenshot(0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), screenshot);
}

bool CropRawScreenshot(const RawScreenshot& src, uint32_t cropX, uint32_t cropY, uint32_t cropW, uint32_t cropH,
                       RawScreenshot& dst) {
    if (cropW == 0 || cropH == 0 || cropX + cropW > src.header.width || cropY + cropH > src.header.height) {
        return false;
    }
    const auto fmt = static_cast<ScreenshotPixelFormat>(src.header.pixelFormat);
    const auto enc = static_cast<ScreenshotColorEncoding>(src.header.colorEncoding);
    const uint32_t bpp = ce::screenshot::BytesPerPixel(fmt);
    if (bpp == 0)
        return false;
    const uint32_t dstPitch = cropW * bpp;
    std::vector<uint8_t> croppedPixels(static_cast<size_t>(dstPitch) * cropH);
    for (uint32_t y = 0; y < cropH; ++y) {
        const uint8_t* srcRow =
            src.pixels.data() + static_cast<size_t>(cropY + y) * src.header.rowPitch + static_cast<size_t>(cropX) * bpp;
        memcpy(croppedPixels.data() + static_cast<size_t>(y) * dstPitch, srcRow, dstPitch);
    }
    return MakeRawScreenshot(croppedPixels.data(), cropW, cropH, dstPitch, fmt, enc, dst);
}

std::filesystem::path CodeModuleDirectory() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&CodeModuleDirectory), &module);
    return std::filesystem::path(ce::ansi_path::ModulePathW(module)).parent_path();
}

}

ScreenshotResult TakeScreenshot(const std::string& screenshotDirectory, const std::string& colorSpace) {
    std::lock_guard<std::mutex> lock(g_screenshotMutex);
    const std::filesystem::path executableDirectory = ce::capture_output::GetPackageDirectory();
    const std::filesystem::path ffmpegDirectory = CodeModuleDirectory() / L"ffmpeg";
    std::error_code fsEc;
    if (std::filesystem::is_directory(ffmpegDirectory, fsEc)) {
        DWORD dllSearchError = ERROR_SUCCESS;
        const std::vector<std::wstring> ffmpegRuntimePrefixes{
            ce::ffmpeg_runtime::kAvutilPrefix, ce::ffmpeg_runtime::kAvcodecPrefix, ce::ffmpeg_runtime::kAvformatPrefix};
        if (!ce::security::PreloadScopedRuntimeDlls(ffmpegDirectory, ffmpegRuntimePrefixes, &dllSearchError)) {
            LogError("[Screenshot] Failed to load the FFmpeg runtime: error %lu", dllSearchError);
            return {};
        }
    }
    const std::filesystem::path outputDirectory =
        ce::capture_output::ResolveCaptureDirectory(screenshotDirectory, executableDirectory);

    ComInitializer com;
    if (!com.IsUsable()) {
        LogError("[Screenshot] COM initialization failed");
        return {};
    }

    RawScreenshot screenshot;
    ScreenshotPublication published;
    const ScreenshotOutputColorSpace outputColorSpace = ResolveOutputColorSpace(colorSpace);
    const HMONITOR desktopMonitor = ResolveDesktopCaptureMonitor();
    constexpr float kPreservedSourcePaperWhiteNits = 203.0f;
    const bool toneMap = outputColorSpace != ScreenshotOutputColorSpace::PreserveSource;
    LogInfo("[Screenshot] Output color policy: requested=%s resolved=%s", colorSpace.c_str(),
            DescribeOutputColorSpace(outputColorSpace));
    HMONITOR hookSourceMonitor = nullptr;
    if (TryHookScreenshot(outputDirectory, screenshot, hookSourceMonitor)) {
        const float sdrWhiteNits = toneMap ? QuerySdrWhiteNits(hookSourceMonitor ? hookSourceMonitor : desktopMonitor)
                                           : kPreservedSourcePaperWhiteNits;
        if (SaveRawScreenshot(outputDirectory, screenshot, published, outputColorSpace, sdrWhiteNits)) {
            LogPublication("hook", published);
            return {true, PublishedScreenshotPaths(published)};
        }
        LogPublication("hook", published);
        LogError("[Screenshot] Hook capture encoding failed%s",
                 (!published.hdrPath.empty() || !published.sdrPath.empty()) ? "" : "; no partial output was published");
        return {false, PublishedScreenshotPaths(published)};
    }

    if (IsHdrMonitor(desktopMonitor) || IsHdrDesktop()) {
        LogInfo("[Screenshot] HDR desktop detected; using WGC readback");
        HMONITOR wgcMonitor = nullptr;
        if (TryWgcScreenshot(screenshot, desktopMonitor, wgcMonitor)) {
            const float sdrWhiteNits = toneMap ? QuerySdrWhiteNits(wgcMonitor ? wgcMonitor : desktopMonitor)
                                               : kPreservedSourcePaperWhiteNits;
            if (SaveRawScreenshot(outputDirectory, screenshot, published, outputColorSpace, sdrWhiteNits)) {
                LogPublication("WGC", published);
                return {true, PublishedScreenshotPaths(published)};
            }
        }
        LogPublication("WGC", published);
        LogError("[Screenshot] HDR WGC capture failed; refusing to publish a clipped SDR fallback");
        return {false, PublishedScreenshotPaths(published)};
    }

    const float sdrWhiteNits = toneMap ? QuerySdrWhiteNits(desktopMonitor) : kPreservedSourcePaperWhiteNits;
    if (!TakeGdiScreenshot(screenshot, desktopMonitor) ||
        !SaveRawScreenshot(outputDirectory, screenshot, published, outputColorSpace, sdrWhiteNits)) {
        LogPublication("GDI", published);
        LogError("[Screenshot] GDI capture failed%s",
                 (!published.hdrPath.empty() || !published.sdrPath.empty()) ? "" : "; no partial output was published");
        return {false, PublishedScreenshotPaths(published)};
    }
    LogPublication("GDI", published);
    return {true, PublishedScreenshotPaths(published)};
}

ScreenshotResult TakeRegionScreenshot(const std::string& screenshotDirectory, const std::string& colorSpace,
                                      int32_t vx, int32_t vy, int32_t vw, int32_t vh) {
    if (vw <= 0 || vh <= 0) {
        return {};
    }
    std::lock_guard<std::mutex> lock(g_screenshotMutex);
    const std::filesystem::path executableDirectory = ce::capture_output::GetPackageDirectory();
    const std::filesystem::path ffmpegDirectory = CodeModuleDirectory() / L"ffmpeg";
    std::error_code fsEc;
    if (std::filesystem::is_directory(ffmpegDirectory, fsEc)) {
        DWORD dllSearchError = ERROR_SUCCESS;
        const std::vector<std::wstring> ffmpegRuntimePrefixes{
            ce::ffmpeg_runtime::kAvutilPrefix, ce::ffmpeg_runtime::kAvcodecPrefix, ce::ffmpeg_runtime::kAvformatPrefix};
        if (!ce::security::PreloadScopedRuntimeDlls(ffmpegDirectory, ffmpegRuntimePrefixes, &dllSearchError)) {
            LogError("[Screenshot] Failed to load the FFmpeg runtime: error %lu", dllSearchError);
            return {};
        }
    }
    const std::filesystem::path outputDirectory =
        ce::capture_output::ResolveCaptureDirectory(screenshotDirectory, executableDirectory);
    ComInitializer com;
    if (!com.IsUsable()) {
        LogError("[Screenshot] COM initialization failed");
        return {};
    }

    const ScreenshotOutputColorSpace outputColorSpace = ResolveOutputColorSpace(colorSpace);
    const bool toneMap = outputColorSpace != ScreenshotOutputColorSpace::PreserveSource;
    constexpr float kPreservedSourcePaperWhiteNits = 203.0f;

    POINT center{vx + vw / 2, vy + vh / 2};
    HMONITOR targetMon = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const bool haveMonInfo = targetMon && GetMonitorInfoW(targetMon, &mi);
    const bool containedInSingleMonitor =
        haveMonInfo && vx >= mi.rcMonitor.left && vy >= mi.rcMonitor.top &&
        (vx + vw) <= mi.rcMonitor.right && (vy + vh) <= mi.rcMonitor.bottom;

    RawScreenshot screenshot;
    ScreenshotPublication published;
    const float sdrWhiteNits = toneMap ? QuerySdrWhiteNits(targetMon) : kPreservedSourcePaperWhiteNits;

    if (containedInSingleMonitor && IsHdrMonitor(targetMon)) {
        RawScreenshot fullMon;
        HMONITOR capturedMon = nullptr;
        if (TryWgcScreenshot(fullMon, targetMon, capturedMon) &&
            CropRawScreenshot(fullMon, static_cast<uint32_t>(vx - mi.rcMonitor.left),
                              static_cast<uint32_t>(vy - mi.rcMonitor.top), static_cast<uint32_t>(vw),
                              static_cast<uint32_t>(vh), screenshot) &&
            SaveRawScreenshot(outputDirectory, screenshot, published, outputColorSpace, sdrWhiteNits)) {
            LogPublication("WGC-Region", published);
            return {true, PublishedScreenshotPaths(published)};
        }
    }

    if (TakeGdiRectScreenshot(vx, vy, vw, vh, screenshot) &&
        SaveRawScreenshot(outputDirectory, screenshot, published, outputColorSpace, sdrWhiteNits)) {
        LogPublication("GDI-Region", published);
        return {true, PublishedScreenshotPaths(published)};
    }
    LogPublication("Region", published);
    LogError("[Screenshot] Region capture %dx%d failed", vw, vh);
    return {false, PublishedScreenshotPaths(published)};
}
