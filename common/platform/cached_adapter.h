#pragma once

#include <dxgi.h>
#include <dxgi1_6.h>
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>

namespace ce {

struct AdapterInfo {
    LUID luid;
    DXGI_ADAPTER_DESC desc;
    std::wstring description;
    UINT vendorId;
    UINT deviceId;
    UINT subSysId;
    UINT revision;
    SIZE_T dedicatedVideoMemory;
    SIZE_T dedicatedSystemMemory;
    SIZE_T sharedSystemMemory;
    bool valid = false;

    bool isNvidia = false;
    bool isAMD = false;
    bool isIntel = false;

    void UpdateDerivedInfo();
};

class CachedAdapterManager {
public:
    static CachedAdapterManager& Get();

    bool CacheAdapterFromDevice(IUnknown* device);

    bool CacheAdapterFromLUID(const LUID& luid);

    bool CachePrimaryAdapter();

    bool GetCachedInfo(AdapterInfo& out) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_cached.load(std::memory_order_acquire))
            return false;
        out = m_info;
        return true;
    }

    bool HasCachedInfo() const {
        return m_cached.load(std::memory_order_acquire);
    }

    void ClearCache();

    std::wstring GetAdapterDescription() const;

    UINT64 GetVRAM_MB() const;

    bool IsNvidia() const;
    bool IsAMD() const;
    bool IsIntel() const;

    LUID GetLUID() const;

private:
    CachedAdapterManager() = default;
    ~CachedAdapterManager() = default;

    CachedAdapterManager(const CachedAdapterManager&) = delete;
    CachedAdapterManager& operator=(const CachedAdapterManager&) = delete;

    mutable std::mutex m_mutex;
    AdapterInfo m_info;
    std::atomic<bool> m_cached{false};
};

#define ADAPTER_MGR ce::CachedAdapterManager::Get()

}
