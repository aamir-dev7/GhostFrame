#pragma once

#include <cstring>
#include <string>

namespace ce::privacy {

inline bool IsLogPathSeparator(char c) {
    return c == '\\' || c == '/';
}

inline bool MatchesUserDirectoryComponent(const char* text, size_t length, size_t i) {
    if (i + 7 > length || !IsLogPathSeparator(text[i]) || !IsLogPathSeparator(text[i + 6]))
        return false;
    static const char kUsers[5] = {'u', 's', 'e', 'r', 's'};
    for (size_t k = 0; k < 5; ++k) {
        const char c = text[i + 1 + k];
        if (c != kUsers[k] && c != static_cast<char>(kUsers[k] - 'a' + 'A'))
            return false;
    }
    return true;
}

inline size_t RedactUserAccountComponents(char* text, size_t length) {
    if (!text || length == 0)
        return length;
    constexpr size_t kMarkerLen = 7;

    size_t read = 0;
    while (read + kMarkerLen <= length) {
        if (MatchesUserDirectoryComponent(text, length, read)) {
            const size_t nameStart = read + kMarkerLen;
            size_t nameEnd = nameStart;
            while (nameEnd < length && !IsLogPathSeparator(text[nameEnd]))
                ++nameEnd;
            for (size_t i = nameStart; i < nameEnd; ++i)
                text[i] = '*';
            if (nameEnd == length)
                break;
        }
        ++read;
    }
    return length;
}

inline size_t RedactUserAccountComponents(char* text) {
    if (!text)
        return 0;
    return RedactUserAccountComponents(text, strlen(text));
}

inline std::string RedactUserAccountComponents(const std::string& text) {
    std::string buffer = text;
    RedactUserAccountComponents(buffer.data(), buffer.size());
    return buffer;
}

inline size_t PathRootPrefixLength(const char* text, size_t length, bool& hasRoot) {
    hasRoot = false;
    if (length >= 4 && IsLogPathSeparator(text[0]) && IsLogPathSeparator(text[1]) && text[2] == '?' &&
        IsLogPathSeparator(text[3])) {
        const size_t inner = PathRootPrefixLength(text + 4, length - 4, hasRoot);
        return inner == 0 ? 4 : 4 + inner;
    }
    if (length >= 3 && text[1] == ':' && IsLogPathSeparator(text[2])) {
        hasRoot = true;
        return 3;
    }
    if (length >= 2 && IsLogPathSeparator(text[0]) && IsLogPathSeparator(text[1])) {
        hasRoot = true;
        return 2;
    }
    return 0;
}

inline std::string CollapsePathForLog(const std::string& path) {
    const size_t length = path.size();
    if (length == 0)
        return path;
    const char* text = path.c_str();
    bool hasRoot = false;
    size_t root = PathRootPrefixLength(text, length, hasRoot);

    size_t lastSeparator = std::string::npos;
    for (size_t i = length; i-- > root;) {
        if (IsLogPathSeparator(text[i])) {
            lastSeparator = i;
            break;
        }
    }
    if (!hasRoot && lastSeparator == std::string::npos)
        return path;
    if (lastSeparator == std::string::npos || lastSeparator + 1 >= length) {
        return hasRoot ? path.substr(0, root) + "..." : "...";
    }
    const char* joiner = IsLogPathSeparator(text[lastSeparator]) ? (text[lastSeparator] == '/' ? "/" : "\\") : "\\";
    return path.substr(0, root) + "..." + joiner + path.substr(lastSeparator + 1);
}

inline std::string RedactStreamEndpointsForLog(const std::string& message) {
    static constexpr const char* kSchemes[] = {"rtmps://", "rtmp://"};
    std::string result = message;
    for (const char* scheme : kSchemes) {
        const size_t schemeLength = std::strlen(scheme);
        size_t search = 0;
        for (;;) {
            size_t start = std::string::npos;
            for (size_t i = search; i + schemeLength <= result.size(); ++i) {
                size_t k = 0;
                for (; k < schemeLength; ++k) {
                    const char left = result[i + k];
                    const char right = scheme[k];
                    const char lowered =
                        (left >= 'A' && left <= 'Z') ? static_cast<char>(left - 'A' + 'a') : left;
                    if (lowered != right)
                        break;
                }
                if (k == schemeLength) {
                    start = i;
                    break;
                }
            }
            if (start == std::string::npos)
                break;

            size_t end = start + schemeLength;
            while (end < result.size()) {
                const unsigned char c = static_cast<unsigned char>(result[end]);
                if (c <= 0x20 || c == '"' || c == '\'' || c == 0x7f)
                    break;
                ++end;
            }
            const size_t pathSeparator = result.find('/', start + schemeLength);
            if (pathSeparator == std::string::npos || pathSeparator >= end) {
                search = end;
                continue;
            }
            static constexpr const char kMask[] = "<redacted>";
            result.replace(pathSeparator + 1, end - (pathSeparator + 1), kMask);
            search = pathSeparator + 1 + (sizeof(kMask) - 1);
        }
    }
    return result;
}

}
