#pragma once

#include <windows.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "common/config/process_selector.h"

namespace ce::vulkan_layer_targets {

inline constexpr const wchar_t* kProductRegistryKey = L"Software\\GhostFrame";
#if defined(CE_UNIT_TESTS)
inline constexpr const wchar_t* kRegistryKey = L"Software\\GhostFrame_UT";
#else
inline constexpr const wchar_t* kRegistryKey = L"Software\\GhostFrame";
#endif
inline constexpr const wchar_t* kRegistryValue = L"VulkanLayerTargets";

inline std::wstring ToLowerAscii(std::wstring_view text) {
    std::wstring lower(text);
    for (wchar_t& ch : lower) {
        if (ch >= L'A' && ch <= L'Z')
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return lower;
}

inline std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty())
        return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0)
        return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

inline ce::config::ProcessSelectorVerdict EvaluateProcessSelectorsUtf8(
    std::string_view list, std::wstring_view processName, std::wstring_view processPath) {
    if (processName.empty())
        return ce::config::ProcessSelectorVerdict::kNoMatch;
    ce::config::ProcessSelectorEvaluation best;
    size_t start = 0;
    while (start < list.size()) {
        size_t end = list.find('\0', start);
        if (end == std::string_view::npos)
            end = list.size();
        if (end == start)
            break;
        const std::wstring selector = Utf8ToWide(list.substr(start, end - start));
        if (!selector.empty()) {
            const ce::config::ProcessSelectorEvaluation evaluation =
                ce::config::EvaluateProcessSelector(std::wstring_view(selector), processName, processPath);
            if (evaluation.verdict != ce::config::ProcessSelectorVerdict::kNoMatch &&
                (best.verdict == ce::config::ProcessSelectorVerdict::kNoMatch ||
                 evaluation.specificity >= best.specificity)) {
                best = evaluation;
            }
        }
        start = end + 1;
    }
    return best.verdict;
}

inline bool IsProcessSelectorListedUtf8(std::string_view list, std::wstring_view processName,
                                        std::wstring_view processPath) {
    return EvaluateProcessSelectorsUtf8(list, processName, processPath) == ce::config::ProcessSelectorVerdict::kAllow;
}

inline bool IsProcessNameListedUtf8(std::string_view list, std::wstring_view processName) {
    return IsProcessSelectorListedUtf8(list, processName, {});
}

inline std::wstring SerializeTargetList(const std::vector<std::wstring>& names) {
    std::vector<std::wstring> unique;
    for (const std::wstring& name : names) {
        if (name.empty() || name.find(L'\0') != std::wstring::npos)
            continue;
        const std::wstring lower = ToLowerAscii(name);
        const auto existing = std::find(unique.begin(), unique.end(), lower);
        if (existing != unique.end())
            unique.erase(existing);
        unique.push_back(lower);
    }
    std::wstring contents;
    for (const std::wstring& name : unique) {
        contents += name;
        contents += L'\0';
    }
    contents += L'\0';
    return contents;
}

inline bool IsProcessSelectorListed(std::wstring_view list, std::wstring_view processName,
                                    std::wstring_view processPath) {
    if (processName.empty())
        return false;
    ce::config::ProcessSelectorEvaluation best;
    size_t start = 0;
    while (start < list.size()) {
        size_t end = list.find(L'\0', start);
        if (end == std::wstring_view::npos)
            end = list.size();
        if (end == start)
            break;
        const ce::config::ProcessSelectorEvaluation evaluation =
            ce::config::EvaluateProcessSelector(list.substr(start, end - start), processName, processPath);
        if (evaluation.verdict != ce::config::ProcessSelectorVerdict::kNoMatch &&
            (best.verdict == ce::config::ProcessSelectorVerdict::kNoMatch ||
             evaluation.specificity >= best.specificity)) {
            best = evaluation;
        }
        start = end + 1;
    }
    return best.verdict == ce::config::ProcessSelectorVerdict::kAllow;
}

inline bool IsProcessNameListed(std::wstring_view list, std::wstring_view processName) {
    return IsProcessSelectorListed(list, processName, {});
}

inline bool ShouldLayerParticipate(bool compatibleHostPublished, bool eligibleByHost, bool listedAsTarget,
                                   bool explicitlyDeniedByHost = false) {
    return !(compatibleHostPublished && explicitlyDeniedByHost) &&
           ((compatibleHostPublished && eligibleByHost) || listedAsTarget);
}

inline bool ReadPersistedTargetList(std::wstring* outList, const wchar_t* valueName = kRegistryValue) {
    outList->clear();
    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD bytes = 0;
        LONG status =
            RegGetValueW(HKEY_CURRENT_USER, kRegistryKey, valueName, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &bytes);
        if (status != ERROR_SUCCESS)
            return false;
        std::wstring data(bytes / sizeof(wchar_t) + 1, L'\0');
        DWORD size = static_cast<DWORD>(data.size() * sizeof(wchar_t));
        status = RegGetValueW(HKEY_CURRENT_USER, kRegistryKey, valueName, RRF_RT_REG_MULTI_SZ, nullptr, data.data(),
                              &size);
        if (status == ERROR_MORE_DATA)
            continue;
        if (status != ERROR_SUCCESS)
            return false;
        data.resize(size / sizeof(wchar_t));
        *outList = std::move(data);
        return true;
    }
    return false;
}

inline LONG WritePersistedTargetList(const std::wstring& list, const wchar_t* valueName = kRegistryValue) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, kRegistryKey, valueName, REG_MULTI_SZ, list.data(),
                           static_cast<DWORD>(list.size() * sizeof(wchar_t)));
}

inline LONG DeletePersistedTargetList(const wchar_t* valueName = kRegistryValue) {
    const LONG status = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRegistryKey, valueName);
    return status == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : status;
}

}
