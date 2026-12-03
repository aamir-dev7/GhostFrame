#pragma once

#include <windows.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ce::vulkan_layer_host_directory {

inline constexpr const wchar_t* kPointerFileName = L"VK_LAYER_GhostFrame_host_directory.txt";

inline constexpr size_t kMaxPointerFileBytes = 4096;

inline bool IsSeparator(wchar_t ch) {
    return ch == L'\\' || ch == L'/';
}

inline bool IsAsciiLetter(wchar_t ch) {
    return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

inline bool IsFullyQualifiedPath(std::wstring_view path) {
    if (path.find(L'\0') != std::wstring_view::npos)
        return false;
    if (path.size() >= 3 && IsAsciiLetter(path[0]) && path[1] == L':' && IsSeparator(path[2]))
        return true;
    if (path.size() >= 3 && IsSeparator(path[0]) && IsSeparator(path[1]) && !IsSeparator(path[2])) {
        return !(path[2] == L'.' && (path.size() == 3 || IsSeparator(path[3])));
    }
    return false;
}

inline bool HasParentSegment(std::wstring_view path) {
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = start;
        while (end < path.size() && !IsSeparator(path[end]))
            ++end;
        if (path.substr(start, end - start) == L"..")
            return true;
        start = end + 1;
    }
    return false;
}

inline std::wstring_view TrimTrailingSeparators(std::wstring_view path) {
    while (path.size() > 3 && IsSeparator(path.back()))
        path.remove_suffix(1);
    return path;
}

inline bool IsUsableHostDirectory(std::wstring_view directory) {
    if (!IsFullyQualifiedPath(directory) || HasParentSegment(directory))
        return false;
    for (const wchar_t ch : directory) {
        if (ch < 0x20)
            return false;
    }
    return true;
}

inline std::string Serialize(std::wstring_view directory) {
    directory = TrimTrailingSeparators(directory);
    if (!IsUsableHostDirectory(directory))
        return {};
    const int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, directory.data(),
                                           static_cast<int>(directory.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0 || static_cast<size_t>(needed) > kMaxPointerFileBytes)
        return {};
    std::string utf8(static_cast<size_t>(needed), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, directory.data(), static_cast<int>(directory.size()),
                            utf8.data(), needed, nullptr, nullptr) != needed) {
        return {};
    }
    return utf8;
}

inline std::wstring Parse(std::string_view contents) {
    if (contents.size() > kMaxPointerFileBytes)
        return {};
    if (contents.size() >= 3 && contents.substr(0, 3) == "\xEF\xBB\xBF")
        contents.remove_prefix(3);
    while (!contents.empty() && (contents.back() == '\r' || contents.back() == '\n' || contents.back() == ' ' ||
                                 contents.back() == '\t' || contents.back() == '\0')) {
        contents.remove_suffix(1);
    }
    if (contents.empty() || contents.find_first_of(std::string_view("\r\n\0", 3)) != std::string_view::npos)
        return {};
    const int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, contents.data(),
                                           static_cast<int>(contents.size()), nullptr, 0);
    if (needed <= 0)
        return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, contents.data(), static_cast<int>(contents.size()),
                            wide.data(), needed) != needed) {
        return {};
    }
    const std::wstring_view trimmed = TrimTrailingSeparators(wide);
    if (!IsUsableHostDirectory(trimmed))
        return {};
    return std::wstring(trimmed);
}

inline bool EqualsIgnoreCaseAscii(std::wstring_view left, std::wstring_view right) {
    if (left.size() != right.size())
        return false;
    for (size_t i = 0; i < left.size(); ++i) {
        wchar_t a = left[i];
        wchar_t b = right[i];
        if (a >= L'A' && a <= L'Z')
            a = static_cast<wchar_t>(a - L'A' + L'a');
        if (b >= L'A' && b <= L'Z')
            b = static_cast<wchar_t>(b - L'A' + L'a');
        if (a != b)
            return false;
    }
    return true;
}

inline std::vector<std::wstring> HookLoadCandidates(std::wstring_view hostDirectory,
                                                    std::wstring_view layerDirectory,
                                                    std::wstring_view hookName) {
    std::vector<std::wstring> candidates;
    if (hookName.empty() || hookName.find_first_of(L"\\/:") != std::wstring_view::npos)
        return candidates;
    for (std::wstring_view directory : {hostDirectory, layerDirectory}) {
        directory = TrimTrailingSeparators(directory);
        if (!IsUsableHostDirectory(directory))
            continue;
        std::wstring path(directory);
        if (!IsSeparator(path.back()))
            path += L'\\';
        path += hookName;
        bool duplicate = false;
        for (const std::wstring& existing : candidates)
            duplicate = duplicate || EqualsIgnoreCaseAscii(existing, path);
        if (!duplicate)
            candidates.push_back(std::move(path));
    }
    return candidates;
}

}
