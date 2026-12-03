#pragma once

#include <windows.h>

#include <string>

namespace ce::ansi_path {

inline bool TryNarrowAcpExactly(const std::wstring& wide, std::string* narrow) {
    narrow->clear();
    if (wide.empty()) {
        return true;
    }
    const bool utf8 = GetACP() == CP_UTF8;
    const DWORD flags = utf8 ? 0 : WC_NO_BEST_FIT_CHARS;
    BOOL usedDefault = FALSE;
    const int needed = WideCharToMultiByte(CP_ACP, flags, wide.c_str(), static_cast<int>(wide.size()), nullptr, 0,
                                           nullptr, utf8 ? nullptr : &usedDefault);
    if (needed <= 0) {
        return false;
    }
    narrow->assign(static_cast<size_t>(needed), '\0');
    usedDefault = FALSE;
    WideCharToMultiByte(CP_ACP, flags, wide.c_str(), static_cast<int>(wide.size()), narrow->data(), needed, nullptr,
                        utf8 ? nullptr : &usedDefault);
    return usedDefault == FALSE;
}

inline std::string CompatiblePath(const std::wstring& widePath, bool* exact = nullptr) {
    std::string narrow;
    if (TryNarrowAcpExactly(widePath, &narrow)) {
        if (exact) {
            *exact = true;
        }
        return narrow;
    }
    const DWORD shortLength = GetShortPathNameW(widePath.c_str(), nullptr, 0);
    if (shortLength > 0) {
        std::wstring shortPath(static_cast<size_t>(shortLength), L'\0');
        const DWORD written = GetShortPathNameW(widePath.c_str(), shortPath.data(), shortLength);
        if (written > 0 && written < shortLength) {
            shortPath.resize(written);
            std::string shortNarrow;
            if (TryNarrowAcpExactly(shortPath, &shortNarrow)) {
                if (exact) {
                    *exact = true;
                }
                return shortNarrow;
            }
        }
    }
    if (exact) {
        *exact = false;
    }
    const int needed =
        WideCharToMultiByte(CP_ACP, 0, widePath.c_str(), static_cast<int>(widePath.size()), nullptr, 0, nullptr, nullptr);
    if (needed > 0) {
        narrow.assign(static_cast<size_t>(needed), '\0');
        WideCharToMultiByte(CP_ACP, 0, widePath.c_str(), static_cast<int>(widePath.size()), narrow.data(), needed,
                            nullptr, nullptr);
    }
    return narrow;
}

inline std::wstring ModulePathW(HMODULE module) {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) {
            return {};
        }
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        if (path.size() >= 32768) {
            return {};
        }
        path.resize(path.size() * 2);
    }
}

inline std::wstring ParentDirectoryW(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

inline DWORD ModuleFileNameAnsi(HMODULE module, char* out, DWORD size, bool* exact = nullptr) {
    if (!out || size == 0) {
        return 0;
    }
    out[0] = '\0';
    const std::wstring wide = ModulePathW(module);
    if (wide.empty()) {
        return 0;
    }
    const std::string narrow = CompatiblePath(wide, exact);
    if (narrow.empty() || narrow.size() >= size) {
        return 0;
    }
    narrow.copy(out, narrow.size());
    out[narrow.size()] = '\0';
    return static_cast<DWORD>(narrow.size());
}

inline std::string ModuleDirectoryAnsi(HMODULE module, bool* exact = nullptr) {
    const std::wstring directory = ParentDirectoryW(ModulePathW(module));
    if (directory.empty()) {
        if (exact) {
            *exact = false;
        }
        return {};
    }
    return CompatiblePath(directory, exact);
}

inline std::wstring AnsiToWide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_ACP, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), needed);
    return wide;
}

}
