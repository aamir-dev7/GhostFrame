#pragma once

#include "common/platform/ansi_path.h"

#include <windows.h>

#include <mutex>
#include <string>

namespace ce::package {

inline HMODULE PackageModule() {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&PackageModule), &module))
        module = nullptr;
    return module;
}

inline std::wstring PackageModulePath() {
    return ce::ansi_path::ModulePathW(PackageModule());
}

inline std::wstring PackageDirectory() {
    return ce::ansi_path::ParentDirectoryW(PackageModulePath());
}

namespace detail {
inline std::mutex& RoleHostMutex() {
    static std::mutex mutex;
    return mutex;
}
inline std::wstring& RoleHostPathStorage() {
    static std::wstring path;
    return path;
}
}

inline void SetRoleHostExecutable(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(detail::RoleHostMutex());
    detail::RoleHostPathStorage() = path;
}

inline std::wstring RoleHostExecutable() {
    {
        std::lock_guard<std::mutex> lock(detail::RoleHostMutex());
        if (!detail::RoleHostPathStorage().empty())
            return detail::RoleHostPathStorage();
    }
    return ce::ansi_path::ModulePathW(nullptr);
}

}
