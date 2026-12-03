#pragma once

#include <windows.h>

#include <filesystem>
#include <string>
#include <vector>

namespace ce::security {

bool EnsureSecureDllSearchDirectory(const std::filesystem::path& directory, DWORD* error = nullptr);

HMODULE LoadLibraryFromSecurePath(const std::filesystem::path& path, DWORD* error = nullptr);

HMODULE LoadSystemLibrary(const wchar_t* moduleName, DWORD* error = nullptr);

class ScopedDllDirectory {
public:
    explicit ScopedDllDirectory(const std::filesystem::path& directory, DWORD* error = nullptr);
    ~ScopedDllDirectory();
    ScopedDllDirectory(const ScopedDllDirectory&) = delete;
    ScopedDllDirectory& operator=(const ScopedDllDirectory&) = delete;

    explicit operator bool() const {
        return cookie_ != nullptr;
    }

private:
    DLL_DIRECTORY_COOKIE cookie_ = nullptr;
};

HMODULE LoadLibraryFromScopedDirectory(const std::filesystem::path& path, const std::filesystem::path& directory,
                                       DWORD* error = nullptr);

bool PreloadScopedRuntimeDlls(const std::filesystem::path& directory, const std::vector<std::wstring>& prefixes,
                              DWORD* error = nullptr);

}
