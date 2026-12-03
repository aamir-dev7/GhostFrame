#pragma once

#include <filesystem>
#include <string_view>

namespace ce::startup {

inline std::filesystem::path ServiceDirectoryForExecutable(const std::filesystem::path& executable) {
    if (!executable.is_absolute() || executable.filename().empty())
        return {};
    return executable.parent_path() / L"ElevationService";
}

inline std::filesystem::path RegisteredServiceRuntime(std::wstring_view binary) {
    if (binary.size() < 3 || binary.front() != L'"' || binary.back() != L'"')
        return {};
    const auto pathText = binary.substr(1, binary.size() - 2);
    if (pathText.find(L'"') != std::wstring_view::npos)
        return {};
    const std::filesystem::path executable(pathText);
    if (!executable.is_absolute() || executable.filename() != L"ghostframe_elevation_service.exe")
        return {};
    for (const auto& component : executable)
        if (component == L"." || component == L"..")
            return {};
    auto runtime = executable.parent_path();
    const auto directory = runtime.parent_path();
    const std::wstring leaf = runtime.filename().wstring();
    if (directory.filename() != L"ElevationService" || leaf.size() != 40 || leaf.substr(0, 8) != L"runtime-")
        return {};
    for (wchar_t character : leaf.substr(8))
        if (!((character >= L'0' && character <= L'9') || (character >= L'a' && character <= L'f')))
            return {};
    return runtime;
}

inline std::filesystem::path ApplicationFolderForServiceExecutable(const std::filesystem::path& executable) {
    const std::filesystem::path runtime = RegisteredServiceRuntime(L"\"" + executable.wstring() + L"\"");
    return runtime.empty() ? std::filesystem::path{} : runtime.parent_path().parent_path();
}

}
