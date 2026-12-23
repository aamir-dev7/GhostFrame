#include "hardware_summary.h"

#include <windows.h>
#include <winioctl.h>

#include <dxgi.h>

#include <cstdio>
#include <cstdint>
#include <cwchar>

namespace ce::setup {
namespace {

std::wstring CpuName() {
    wchar_t name[256] = {};
    DWORD bytes = sizeof(name);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, name, &bytes) != ERROR_SUCCESS) {
        return L"CPU";
    }
    std::wstring text(name);
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\t'))
        text.pop_back();
    return text;
}

uint64_t TotalRamBytes() {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
}

struct GpuInfo {
    std::wstring name;
    uint64_t vram = 0;
    uint32_t vendor = 0;
    bool valid = false;
};

GpuInfo BestGpu() {
    GpuInfo best;
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory) {
        return best;
    }
    for (UINT index = 0;; ++index) {
        IDXGIAdapter1* adapter = nullptr;
        if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (!adapter) {
            continue;
        }
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 &&
            (!best.valid || desc.DedicatedVideoMemory >= best.vram)) {
            best.name = desc.Description;
            best.vram = desc.DedicatedVideoMemory;
            best.vendor = desc.VendorId;
            best.valid = true;
        }
        adapter->Release();
    }
    factory->Release();
    return best;
}

std::wstring StorageKind(const std::wstring& directory) {
    std::wstring root = (directory.size() >= 2 && directory[1] == L':') ? directory.substr(0, 3) : L"C:\\";
    if (root.size() == 2) {
        root += L'\\';
    }
    HANDLE volume = CreateFileW(root.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (volume == INVALID_HANDLE_VALUE) {
        return {};
    }
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR penalty{};
    DWORD returned = 0;
    const bool ok = DeviceIoControl(volume, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &penalty,
                                    sizeof(penalty), &returned, nullptr) != FALSE;
    CloseHandle(volume);
    if (!ok) {
        return {};
    }
    return penalty.IncursSeekPenalty ? L"HDD" : L"SSD";
}

struct MonitorCount {
    int count = 0;
};

BOOL CALLBACK CountMonitor(HMONITOR, HDC, LPRECT, LPARAM data) {
    if (auto* counter = reinterpret_cast<MonitorCount*>(data)) {
        ++counter->count;
    }
    return TRUE;
}

std::wstring DisplaySummary() {
    MonitorCount counter;
    EnumDisplayMonitors(nullptr, nullptr, CountMonitor, reinterpret_cast<LPARAM>(&counter));
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    const DWORD hz = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) ? mode.dmDisplayFrequency : 0;
    wchar_t text[96];
    swprintf(text, 96, L"%d monitor%s \u00b7 %u Hz", counter.count, counter.count == 1 ? L"" : L"s",
             hz ? hz : 60u);
    return text;
}

std::wstring OsName() {
    typedef LONG(WINAPI * RtlGetVersionFn)(PRTL_OSVERSIONINFOW);
    RTL_OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto getVersion = ntdll ? reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
    if (!getVersion || getVersion(&info) != 0) {
        return L"Windows";
    }
    wchar_t text[64];
    swprintf(text, 64, L"Windows %lu.%lu (build %lu)", info.dwMajorVersion, info.dwMinorVersion,
             info.dwBuildNumber);
    return text;
}

std::wstring RecommendPreset(uint64_t ramBytes, const GpuInfo& gpu, const std::wstring& storage) {
    const uint64_t gb = 1024ull * 1024ull * 1024ull;
    if (ramBytes <= 8 * gb || !gpu.valid || gpu.vram <= 2 * gb || storage == L"HDD") {
        return L"Low-end: 720p30, fast preset";
    }
    if (ramBytes <= 16 * gb) {
        return L"Balanced: 1080p60, hardware encoder";
    }
    return L"High: native resolution, original quality";
}

std::wstring FormatGb(uint64_t bytes) {
    if (bytes == 0) {
        return L"?";
    }
    const uint64_t tenths = (bytes * 10ull + (1024ull * 1024ull * 1024ull) / 2) / (1024ull * 1024ull * 1024ull);
    wchar_t text[32];
    swprintf(text, 32, L"%llu.%llu", static_cast<unsigned long long>(tenths / 10),
             static_cast<unsigned long long>(tenths % 10));
    std::wstring value(text);
    if (value.size() > 2 && value.compare(value.size() - 2, 2, L".0") == 0) {
        value.resize(value.size() - 2);
    }
    return value;
}

}  // namespace

std::wstring DescribeHardwareSummary(const std::wstring& installDirectory) {
    const GpuInfo gpu = BestGpu();
    const uint64_t ram = TotalRamBytes();
    const std::wstring storage = StorageKind(installDirectory);

    std::wstring text = L"Your PC: " + CpuName() + L" \u00b7 " + FormatGb(ram) + L" GB RAM";
    if (gpu.valid) {
        text += L" \u00b7 " + gpu.name;
        if (gpu.vram > 0) {
            text += L" (" + FormatGb(gpu.vram) + L" GB VRAM)";
        }
    }
    text += L"\n" + OsName() + L" \u00b7 " + DisplaySummary();
    if (!storage.empty()) {
        text += L" \u00b7 " + storage;
    }
    text += L"\nRecommended: " + RecommendPreset(ram, gpu, storage);
    return text;
}

}  // namespace ce::setup
