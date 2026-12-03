#pragma once

#include <cstdint>
#include <cwchar>

namespace ce::display_timing_reclaim {

inline constexpr wchar_t kSessionNamePrefix[] = L"CE_DisplayTiming_";
inline constexpr size_t kSessionNamePrefixLength = 17;
inline constexpr wchar_t kPresentProgressSessionPrefix[] = L"CE_PresentProgress_";
inline constexpr size_t kPresentProgressSessionPrefixLength = 19;

inline uint32_t ParseSessionOwnerPid(const wchar_t* sessionName) {
    if (!sessionName) {
        return 0;
    }
    const wchar_t* suffix = nullptr;
    if (std::wcsncmp(sessionName, kSessionNamePrefix, kSessionNamePrefixLength) == 0) {
        suffix = sessionName + kSessionNamePrefixLength;
    } else if (std::wcsncmp(sessionName, kPresentProgressSessionPrefix, kPresentProgressSessionPrefixLength) == 0) {
        suffix = sessionName + kPresentProgressSessionPrefixLength;
    } else {
        return 0;
    }
    uint32_t pid = 0;
    size_t digits = 0;
    for (; suffix[digits] != L'\0'; ++digits) {
        if (digits >= 8) {
            return 0;
        }
        const wchar_t c = suffix[digits];
        uint32_t value = 0;
        if (c >= L'0' && c <= L'9') {
            value = static_cast<uint32_t>(c - L'0');
        } else if (c >= L'A' && c <= L'F') {
            value = static_cast<uint32_t>(c - L'A') + 10;
        } else {
            return 0;
        }
        pid = (pid << 4) | value;
    }
    if (digits != 8 || pid == 0) {
        return 0;
    }
    return pid;
}

inline bool ShouldReclaimAfterStartFailure(uint32_t startStatus) {
    constexpr uint32_t kErrorNoSystemResources = 1450;
    constexpr uint32_t kErrorAlreadyExists = 183;
    return startStatus == kErrorNoSystemResources || startStatus == kErrorAlreadyExists;
}

inline bool ShouldStopSession(uint32_t owner, uint32_t current, bool ownerAlive, bool isTheSessionBeingOpened) {
    if (owner == 0) return false;
    if (owner == current) return isTheSessionBeingOpened;
    return !ownerAlive;
}

int ReclaimLeakedSessions(uint32_t startStatus, const wchar_t* openingName);

uint32_t OpenSessionWithReclaim(uint64_t* sessionHandle, const wchar_t* sessionName, uint32_t flushTimerMs = 1);

}
