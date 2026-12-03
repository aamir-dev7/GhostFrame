#pragma once

#include "crash_dump_policy.h"

namespace ce::crash_dump_policy {

inline constexpr const char* kWerLocalDumpsDefaultRelativeDir = "CrashDumps";
inline constexpr const char* kAdoptedWerCrashDumpPrefix = "crash_wer_";
inline constexpr uint64_t kWerDumpAdoptionWindowMs = 60'000;

inline std::string BuildWerLocalDumpFileName(const char* imageFileName, DWORD processId) {
    const char* baseName = GetPathFileName(imageFileName);
    if (!baseName || baseName[0] == '\0') {
        return {};
    }
    char buffer[MAX_PATH] = {};
    snprintf(buffer, sizeof(buffer), "%s.%lu.dmp", baseName, processId);
    return buffer;
}

inline std::string BuildAdoptedWerCrashDumpFileName(const char* imageFileName, DWORD processId) {
    const char* baseName = GetPathFileName(imageFileName);
    if (!baseName || baseName[0] == '\0') {
        baseName = "process";
    }
    char buffer[MAX_PATH] = {};
    snprintf(buffer, sizeof(buffer), "%s%s_pid%lu.dmp", kAdoptedWerCrashDumpPrefix, baseName, processId);
    return buffer;
}

// CE only claims a WER dump for an exit it would have wanted a dump for and did
// not produce one itself. A clean exit leaves WER's store alone, and a session
inline bool ShouldAdoptWerDumpForTrackedProcessExit(DWORD exitCode, bool sessionDumpAlreadyPresent) {
    return IsCrashLikeProcessExitCode(exitCode) && !sessionDumpAlreadyPresent;
}

inline bool HasWerDumpAdoptionWindowExpired(uint64_t firstAttemptMs, uint64_t nowMs) {
    return nowMs >= firstAttemptMs && (nowMs - firstAttemptMs) > kWerDumpAdoptionWindowMs;
}

inline constexpr const wchar_t* kWerLocalDumpsKeyPath =
    L"SOFTWARE\\Microsoft\\Windows\\Windows Error Reporting\\LocalDumps";

inline bool IsGhostFrameWrittenLocalDumpsSubkey(const char* dumpFolderValue, const char* ghostFrameLogsRoot) {
    if (!dumpFolderValue || dumpFolderValue[0] == '\0' || !ghostFrameLogsRoot || ghostFrameLogsRoot[0] == '\0') {
        return false;
    }
    return ContainsAsciiInsensitive(dumpFolderValue, ghostFrameLogsRoot);
}

}
