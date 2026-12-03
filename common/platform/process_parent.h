#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace ce::process_parent {

namespace detail {

struct ProcessBasicInformationView {
    LONG exitStatus;
    PVOID pebBaseAddress;
    ULONG_PTR affinityMask;
    LONG basePriority;
    ULONG_PTR uniqueProcessId;
    ULONG_PTR inheritedFromUniqueProcessId;
};
static_assert(sizeof(ProcessBasicInformationView) == 6 * sizeof(void*), "PROCESS_BASIC_INFORMATION layout");

using PfnNtQueryInformationProcess = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
inline constexpr ULONG kProcessBasicInformationClass = 0;

}

inline bool QueryParentProcessId(HANDLE process, DWORD* parentPid) {
    if (!parentPid)
        return false;
    *parentPid = 0;
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto query = ntdll ? reinterpret_cast<detail::PfnNtQueryInformationProcess>(
                                   GetProcAddress(ntdll, "NtQueryInformationProcess"))
                             : nullptr;
    detail::ProcessBasicInformationView basic = {};
    ULONG returned = 0;
    if (!query || query(process, detail::kProcessBasicInformationClass, &basic, sizeof(basic), &returned) < 0)
        return false;
    *parentPid = static_cast<DWORD>(basic.inheritedFromUniqueProcessId);
    return true;
}

inline uint64_t CreationTime(HANDLE process) {
    FILETIME created = {};
    FILETIME exited = {};
    FILETIME kernel = {};
    FILETIME user = {};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user))
        return 0;
    return (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
}

inline bool ParentPredatesChild(uint64_t parentCreationTime, uint64_t childCreationTime) {
    return parentCreationTime != 0 && childCreationTime != 0 && parentCreationTime <= childCreationTime;
}

inline std::wstring ImagePath(HANDLE process) {
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &length) || length == 0 || length >= path.size())
        return {};
    path.resize(length);
    return path;
}

inline std::wstring ImageBaseName(HANDLE process) {
    std::wstring path = ImagePath(process);
    if (path.empty())
        return {};
    const size_t separator = path.find_last_of(L"\\/");
    return separator == std::wstring::npos ? path : path.substr(separator + 1);
}

}
