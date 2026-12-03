#pragma once

#include "include/ghostframe/ghostframe.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace ce::capi {

inline constexpr size_t kMaxReasonBytes = 1024;
inline constexpr size_t kMaxCommandLineBytes = 98304;
inline constexpr size_t kMaxLogMessageBytes = 1024;

ce_status_t ReadClientText(const char* text, size_t maxBytes, std::string& out);

std::string_view TruncateUtf8(std::string_view text, size_t maxBytes);

std::string SanitizeLogText(std::string_view text);

bool Utf8ToWideStrict(std::string_view text, std::wstring& out);

}
