#include "display_timing_session_reclaim.h"
#include "display_timing_session_reclaim_environment.h"

#include <windows.h>
#include <evntrace.h>

#include <algorithm>
#include <cstddef>
#include <vector>

#include "common/platform/display_timing_etw.h"

#include "common/logging/logging.h"
#include "common/logging/log_meter.h"

using display_timing_etw::MakeProperties;

namespace ce::display_timing_reclaim {

int ReclaimLeakedSessions(uint32_t startStatus, const wchar_t* openingName) {
    const ReclaimEnvironment env{
        &QueryAllTracesW,
        [](uint32_t pid) { return OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); },
        &GetExitCodeProcess,
        [](HANDLE owner) { CloseHandle(owner); },
        [](const wchar_t* name) {
            auto properties = MakeProperties(name);
            return ControlTraceW(0, name, properties.Get(), EVENT_TRACE_CONTROL_STOP);
        }};
    return ReclaimLeakedSessions(startStatus, openingName, env);
}

int ReclaimLeakedSessions(uint32_t startStatus, const wchar_t* openingName, const ReclaimEnvironment& env) {
    constexpr ULONG kMaxSessions = 64;
    constexpr ULONG kNameCapacityBytes = MAX_PATH * sizeof(wchar_t);
    constexpr ULONG kSessionBufferBytes =
        static_cast<ULONG>(sizeof(EVENT_TRACE_PROPERTIES)) + 2 * kNameCapacityBytes;
    std::vector<std::byte> storage(static_cast<size_t>(kMaxSessions) * kSessionBufferBytes);
    std::vector<EVENT_TRACE_PROPERTIES*> sessions(kMaxSessions);
    for (ULONG i = 0; i < kMaxSessions; ++i) {
        auto* properties = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(storage.data() +
                                                                     static_cast<size_t>(i) * kSessionBufferBytes);
        properties->Wnode.BufferSize = kSessionBufferBytes;
        properties->LoggerNameOffset = static_cast<ULONG>(sizeof(EVENT_TRACE_PROPERTIES));
        properties->LogFileNameOffset = static_cast<ULONG>(sizeof(EVENT_TRACE_PROPERTIES)) + kNameCapacityBytes;
        sessions[i] = properties;
    }
    ULONG sessionCount = 0;
    const ULONG queryStatus = env.query(sessions.data(), kMaxSessions, &sessionCount);
    if (queryStatus != ERROR_SUCCESS && queryStatus != ERROR_MORE_DATA) {
        LogWarn("[DisplayTiming] Could not enumerate trace sessions to reclaim leaked ones: %lu (start status %lu)",
                queryStatus, static_cast<unsigned long>(startStatus));
        return 0;
    }
    const ULONG returnedSessions = std::min(sessionCount, kMaxSessions);
    if (sessionCount > kMaxSessions) {
        static ce::log_meter::ChangeGate s_partialEnumeration;
        if (const auto verdict = s_partialEnumeration.Observe(sessionCount)) {
            LogWarn("[DisplayTiming] Trace enumeration returned %lu of %lu sessions; reclaiming only populated entries%s",
                    returnedSessions, sessionCount, ce::log_meter::SuppressedNote(verdict.suppressed).c_str());
        }
    }

    const uint32_t currentPid = static_cast<uint32_t>(GetCurrentProcessId());
    int reclaimed = 0;
    for (ULONG i = 0; i < returnedSessions; ++i) {
        auto* properties = sessions[i];
        if (!properties || properties->LoggerNameOffset < sizeof(EVENT_TRACE_PROPERTIES) ||
            properties->LoggerNameOffset >= kSessionBufferBytes - sizeof(wchar_t) ||
            (properties->LoggerNameOffset % sizeof(wchar_t)) != 0) {
            continue;
        }
        const auto* name = reinterpret_cast<const wchar_t*>(reinterpret_cast<const std::byte*>(properties) +
                                                            properties->LoggerNameOffset);
        const size_t maxChars = (kSessionBufferBytes - properties->LoggerNameOffset) / sizeof(wchar_t);
        bool hasNull = false;
        for (size_t ch = 0; ch < maxChars; ++ch) {
            if (name[ch] == L'\0') {
                hasNull = true;
                break;
            }
        }
        if (!hasNull)
            continue;
        const uint32_t ownerPid = ce::display_timing_reclaim::ParseSessionOwnerPid(name);
        if (ownerPid == 0) {
            continue;
        }
        bool ownerAlive = true;
        if (ownerPid != currentPid) {
            DWORD ownerError = ERROR_SUCCESS;
            SetLastError(ERROR_SUCCESS);
            HANDLE owner = env.openOwner(ownerPid);
            if (owner) {
                DWORD exitCode = 0;
                SetLastError(ERROR_SUCCESS);
                if (env.queryOwnerExit(owner, &exitCode)) {
                    ownerAlive = exitCode == STILL_ACTIVE;
                } else {
                    ownerError = GetLastError();
                }
                env.closeOwner(owner);
            } else {
                ownerError = GetLastError();
                ownerAlive = ownerError != ERROR_INVALID_PARAMETER;
            }
            if (ownerAlive && ownerError != ERROR_SUCCESS) {
                static ce::log_meter::StreamChangeGate<16> s_unknownOwners;
                if (const auto verdict = s_unknownOwners.Observe(ownerPid, ownerError)) {
                    LogWarn("[DisplayTiming] Keeping trace session for unconfirmed owner pid %lu (error=%lu)%s",
                            static_cast<unsigned long>(ownerPid), ownerError,
                            ce::log_meter::SuppressedNote(verdict.suppressed).c_str());
                }
            }
        }
        const bool isTheSessionBeingOpened = openingName && (wcscmp(name, openingName) == 0);
        if (!ce::display_timing_reclaim::ShouldStopSession(ownerPid, currentPid, ownerAlive, isTheSessionBeingOpened)) {
            continue;
        }
        const ULONG stopStatus = env.stop(name);
        if (stopStatus == ERROR_SUCCESS) {
            ++reclaimed;
        } else {
            LogWarn("[DisplayTiming] Could not stop leaked trace session owned by dead pid %lu: %lu",
                    static_cast<unsigned long>(ownerPid), stopStatus);
        }
    }
    return reclaimed;
}

uint32_t OpenSessionWithReclaim(uint64_t* sessionHandle, const wchar_t* sessionName, uint32_t flushTimerMs) {
    if (!sessionHandle || !sessionName || !sessionName[0] ||
        std::wcslen(sessionName) >= display_timing_etw::kTraceSessionNameCapacity) {
        return ERROR_INVALID_PARAMETER;
    }
    const int reclaimedBeforeStart = ReclaimLeakedSessions(0, sessionName);
    if (reclaimedBeforeStart > 0) {
        LogInfo("[DisplayTiming] Reclaimed %d leaked GhostFrame trace session(s) left by earlier "
                "GhostFrame processes that did not shut down",
                reclaimedBeforeStart);
    }

    auto properties = MakeProperties(sessionName, flushTimerMs);
    ULONG status = StartTraceW(sessionHandle, sessionName, properties.Get());
    if (status != ERROR_SUCCESS && ShouldReclaimAfterStartFailure(status)) {
        const int reclaimed = ReclaimLeakedSessions(status, sessionName);
        if (reclaimed > 0) {
            auto retryProperties = MakeProperties(sessionName, flushTimerMs);
            const ULONG retryStatus = StartTraceW(sessionHandle, sessionName, retryProperties.Get());
            LogInfo("[DisplayTiming] Reclaimed %d more leaked trace session(s) after status %lu; restart status %lu",
                    reclaimed, status, retryStatus);
            status = retryStatus;
        }
    }
    return static_cast<uint32_t>(status);
}

}
