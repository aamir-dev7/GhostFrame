#pragma once

#include <windows.h>
#include <dbghelp.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

namespace ce::crash_dump_policy {

inline constexpr const char* kSymbolArchiveDirName = "symbols";
inline constexpr const char* kGhostFrameArchiveDirName = "ghostframe";
inline constexpr const char* kSymbolArchiveManifestFileName = "manifest.txt";
inline constexpr const char* kMirroredExternalDumpPrefix = "external_";
inline constexpr const char* kMirroredExternalDumpFallbackFileName = "external_dump.dmp";
inline constexpr const char* kSupplementalExternalCrashDumpPrefix = "crash_external_";
inline constexpr const char* kSupplementalExternalCrashDumpFallbackFileName = "crash_external_dump.dmp";
inline constexpr ULONGLONG kExternalDumpStormWindowMs = 30'000;
inline constexpr uint32_t kExternalDumpStormTerminateHitThreshold = 3;
inline constexpr DWORD kExternalDumpStormTerminationExitCode = 0xE000D00D;
inline constexpr DWORD kFailFastExceptionExitCode = 0xC0000409;
inline constexpr DWORD kBreakpointExceptionExitCode = EXCEPTION_BREAKPOINT;
// STATUS_PROCESS_IS_TERMINATING. NVIDIA's DLSS snippet worker calls
inline constexpr DWORD kProcessIsTerminatingExitCode = 0xC000004B;

inline constexpr MINIDUMP_TYPE kRichCrashDumpType = static_cast<MINIDUMP_TYPE>(
    MiniDumpWithDataSegs | MiniDumpWithHandleData | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
    MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithProcessThreadData | MiniDumpWithFullMemoryInfo |
    MiniDumpScanMemory | MiniDumpIgnoreInaccessibleMemory);

inline constexpr MINIDUMP_TYPE kCompatibilityCrashDumpType =
    static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithIndirectlyReferencedMemory);

inline constexpr MINIDUMP_TYPE kQuickAssertDumpType = static_cast<MINIDUMP_TYPE>(
    MiniDumpWithDataSegs | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules | MiniDumpWithProcessThreadData |
    MiniDumpWithFullMemoryInfo | MiniDumpIgnoreInaccessibleMemory);

inline constexpr uint32_t kQuickAssertDumpPerProcessLimit = 3;

inline bool ShouldWriteQuickAssertDump(uint32_t quickAssertDumpsAlreadyWritten) {
    return quickAssertDumpsAlreadyWritten < kQuickAssertDumpPerProcessLimit;
}

enum class ExternalDumpScope : uint8_t {
    kRich,
    kStacks,
    kFatalAssert,
};

inline constexpr ExternalDumpScope kExternalQuickAssertDumpScope = ExternalDumpScope::kFatalAssert;

inline constexpr MINIDUMP_TYPE kFatalAssertDumpType = static_cast<MINIDUMP_TYPE>(
    MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules | MiniDumpWithHandleData |
    MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithProcessThreadData | MiniDumpWithFullMemoryInfo |
    MiniDumpIgnoreInaccessibleMemory);

inline constexpr MINIDUMP_TYPE kRichFreezeDumpType = static_cast<MINIDUMP_TYPE>(
    MiniDumpWithDataSegs | MiniDumpWithHandleData | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
    MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithProcessThreadData | MiniDumpWithFullMemoryInfo |
    MiniDumpIgnoreInaccessibleMemory);

inline constexpr MINIDUMP_TYPE kCompatibilityFreezeDumpType =
    static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
                               MiniDumpWithIndirectlyReferencedMemory);

inline constexpr MINIDUMP_TYPE kStackOnlyDumpType =
    static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
                               MiniDumpIgnoreInaccessibleMemory);

inline constexpr MINIDUMP_TYPE kMinimalDumpType = MiniDumpNormal;

inline constexpr MINIDUMP_TYPE ExternalHelperDumpType(ExternalDumpScope scope) {
    switch (scope) {
        case ExternalDumpScope::kStacks:
            return kStackOnlyDumpType;
        case ExternalDumpScope::kFatalAssert:
            return kFatalAssertDumpType;
        case ExternalDumpScope::kRich:
        default:
            return kRichCrashDumpType;
    }
}

inline constexpr ExternalDumpScope PreTerminationDumpScope(bool crashLikeExit, bool followsFault = false,
                                                           bool armed = false) {
    return crashLikeExit || followsFault || armed ? ExternalDumpScope::kFatalAssert : ExternalDumpScope::kRich;
}

inline constexpr const char* ExternalDumpScopeArgument(ExternalDumpScope scope) {
    switch (scope) {
        case ExternalDumpScope::kStacks:
            return "stacks";
        case ExternalDumpScope::kFatalAssert:
            return "assert";
        case ExternalDumpScope::kRich:
        default:
            return nullptr;
    }
}

inline ExternalDumpScope ParseExternalDumpScopeArgument(const wchar_t* value) {
    if (value && wcscmp(value, L"stacks") == 0) {
        return ExternalDumpScope::kStacks;
    }
    if (value && wcscmp(value, L"assert") == 0) {
        return ExternalDumpScope::kFatalAssert;
    }
    return ExternalDumpScope::kRich;
}

inline constexpr char ToLowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

inline bool EndsWithAsciiInsensitive(const char* value, const char* suffix) {
    if (!value || !suffix) {
        return false;
    }
    const size_t valueLength = std::strlen(value);
    const size_t suffixLength = std::strlen(suffix);
    if (valueLength < suffixLength) {
        return false;
    }
    const size_t start = valueLength - suffixLength;
    for (size_t i = 0; i < suffixLength; ++i) {
        if (ToLowerAscii(value[start + i]) != ToLowerAscii(suffix[i])) {
            return false;
        }
    }
    return true;
}

inline bool EqualsAsciiInsensitive(const char* value, const char* other) {
    if (!value || !other) {
        return false;
    }
    size_t i = 0;
    for (; value[i] != '\0' && other[i] != '\0'; ++i) {
        if (ToLowerAscii(value[i]) != ToLowerAscii(other[i])) {
            return false;
        }
    }
    return value[i] == '\0' && other[i] == '\0';
}

inline bool ContainsAsciiInsensitive(const char* value, const char* needle) {
    if (!value || !needle) {
        return false;
    }
    const size_t valueLength = std::strlen(value);
    const size_t needleLength = std::strlen(needle);
    if (needleLength == 0) {
        return true;
    }
    if (valueLength < needleLength) {
        return false;
    }
    for (size_t offset = 0; offset + needleLength <= valueLength; ++offset) {
        bool match = true;
        for (size_t i = 0; i < needleLength; ++i) {
            if (ToLowerAscii(value[offset + i]) != ToLowerAscii(needle[i])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

inline uint64_t StablePathHashAsciiInsensitive(const char* value) {
    uint64_t hash = 1469598103934665603ULL;
    if (!value) {
        return hash;
    }

    for (const char* current = value; *current != '\0'; ++current) {
        char c = *current;
        if (c == '\\' || c == '/') {
            c = '\\';
        } else {
            c = ToLowerAscii(c);
        }
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

inline std::string ShortHashSuffix(const char* value) {
    char buffer[16] = {};
    snprintf(buffer, sizeof(buffer), "%08llx",
             static_cast<unsigned long long>(StablePathHashAsciiInsensitive(value) & 0xffffffffULL));
    return buffer;
}

inline std::string AppendShortHashBeforeDumpExtension(std::string fileName, const char* hashSource) {
    if (fileName.empty()) {
        fileName = "dump.dmp";
    }

    const std::string suffix = "_" + ShortHashSuffix(hashSource);
    if (EndsWithAsciiInsensitive(fileName.c_str(), ".dmp")) {
        fileName.insert(fileName.size() - 4, suffix);
    } else {
        fileName += suffix;
        fileName += ".dmp";
    }
    return fileName;
}

inline bool ShouldArchiveInstalledCrashArtifactFileName(const char* fileName) {
    return !ContainsAsciiInsensitive(fileName, ".old.") &&
           (EndsWithAsciiInsensitive(fileName, ".exe") || EndsWithAsciiInsensitive(fileName, ".dll") ||
            EndsWithAsciiInsensitive(fileName, ".pdb"));
}

inline bool IsPathSeparator(char c) {
    return c == '\\' || c == '/';
}

inline size_t TrimTrailingPathSeparators(const char* value, size_t length) {
    while (length > 0 && IsPathSeparator(value[length - 1])) {
        --length;
    }
    return length;
}

inline bool PathEqualsOrHasDirectoryPrefixAsciiInsensitive(const char* path, const char* directory) {
    if (!path || !directory) {
        return false;
    }

    const size_t pathLength = std::strlen(path);
    const size_t directoryLength = TrimTrailingPathSeparators(directory, std::strlen(directory));
    if (directoryLength == 0 || pathLength < directoryLength) {
        return false;
    }

    for (size_t i = 0; i < directoryLength; ++i) {
        char pathChar = path[i];
        char directoryChar = directory[i];
        if (IsPathSeparator(pathChar)) {
            pathChar = '\\';
        } else {
            pathChar = ToLowerAscii(pathChar);
        }
        if (IsPathSeparator(directoryChar)) {
            directoryChar = '\\';
        } else {
            directoryChar = ToLowerAscii(directoryChar);
        }
        if (pathChar != directoryChar) {
            return false;
        }
    }

    return pathLength == directoryLength || IsPathSeparator(path[directoryLength]);
}

inline bool ShouldMirrorExternalDumpToSessionDirectory(const char* sourcePath, const char* sessionDirectory) {
    if (!sessionDirectory || sessionDirectory[0] == '\0') {
        return false;
    }
    if (!sourcePath || sourcePath[0] == '\0') {
        return true;
    }
    return !PathEqualsOrHasDirectoryPrefixAsciiInsensitive(sourcePath, sessionDirectory);
}

inline bool ShouldUseInProcessMiniDumpFallbackAfterExternalHelperFailure(bool foreignOverlayLoaded) {
    return !foreignOverlayLoaded;
}

inline const char* GetPathFileName(const char* path) {
    if (!path || path[0] == '\0') {
        return nullptr;
    }

    const char* fileName = path;
    for (const char* current = path; *current != '\0'; ++current) {
        if (IsPathSeparator(*current)) {
            fileName = current + 1;
        }
    }
    return fileName;
}

inline std::string BuildMirroredExternalDumpFileName(const char* sourcePathOrFileName) {
    const char* fileName = GetPathFileName(sourcePathOrFileName);
    if (!fileName || fileName[0] == '\0') {
        return kMirroredExternalDumpFallbackFileName;
    }

    std::string mirroredName = kMirroredExternalDumpPrefix;
    mirroredName += fileName;
    return AppendShortHashBeforeDumpExtension(mirroredName, sourcePathOrFileName);
}

inline std::string BuildSupplementalCrashDumpFileNameFromExternalSource(const char* sourcePathOrFileName) {
    const char* fileName = GetPathFileName(sourcePathOrFileName);
    if (!fileName || fileName[0] == '\0') {
        return kSupplementalExternalCrashDumpFallbackFileName;
    }

    std::string crashName = kSupplementalExternalCrashDumpPrefix;
    crashName += fileName;
    return AppendShortHashBeforeDumpExtension(crashName, sourcePathOrFileName);
}

inline std::string BuildInProgressDumpFileName(const char* finalDumpFileName) {
    if (!finalDumpFileName || finalDumpFileName[0] == '\0') {
        return "dump.dmp.inprogress";
    }

    std::string inProgressName = finalDumpFileName;
    inProgressName += ".inprogress";
    return inProgressName;
}

inline bool IsStaleEmptyInProgressDumpArtifact(const char* fileName, uint64_t fileSizeBytes) {
    return fileSizeBytes == 0 && EndsWithAsciiInsensitive(fileName, ".dmp.inprogress");
}

struct ExternalDumpSignature {
    DWORD processId = 0;
    std::string dumpBaseName;
    DWORD exceptionCode = 0;
    uintptr_t exceptionAddress = 0;
    DWORD exceptionThreadId = 0;
    bool hasExceptionInfo = false;
};

inline bool IsStrongExternalDumpSignature(const ExternalDumpSignature& signature) {
    return signature.processId != 0 && !signature.dumpBaseName.empty() && signature.hasExceptionInfo &&
           signature.exceptionCode != 0 && signature.exceptionAddress != 0;
}

inline std::string BuildExternalDumpSignatureKey(const ExternalDumpSignature& signature) {
    char buffer[256] = {};
    snprintf(buffer, sizeof(buffer), "pid=%lu;file=%s;code=%08lx;addr=%p;tid=%lu;strong=%d", signature.processId,
             signature.dumpBaseName.c_str(), signature.exceptionCode,
             reinterpret_cast<void*>(signature.exceptionAddress), signature.exceptionThreadId,
             IsStrongExternalDumpSignature(signature) ? 1 : 0);
    return buffer;
}

inline bool ShouldSuppressDuplicateExternalDumpArtifacts(uint32_t signatureHitCount, bool artifactAlreadyCaptured) {
    return artifactAlreadyCaptured && signatureHitCount > 1;
}

inline bool ShouldTerminateAfterExternalDumpStorm(bool strongSignature, uint32_t signatureHitCount,
                                                  ULONGLONG firstHitMs, ULONGLONG currentHitMs,
                                                  bool supplementalDumpCaptured, bool terminationAlreadyRequested) {
    if (!strongSignature || !supplementalDumpCaptured || terminationAlreadyRequested) {
        return false;
    }
    if (signatureHitCount < kExternalDumpStormTerminateHitThreshold) {
        return false;
    }
    return currentHitMs >= firstHitMs && (currentHitMs - firstHitMs) <= kExternalDumpStormWindowMs;
}

inline bool IsSmallNegativeApplicationExitCode(DWORD exitCode) {
    const int32_t signedCode = static_cast<int32_t>(exitCode);
    return signedCode < 0 && signedCode >= -0xFFFF;
}

inline bool IsCrashLikeProcessExitCode(DWORD exitCode) {
    if (exitCode == kExternalDumpStormTerminationExitCode ||
        exitCode == kProcessIsTerminatingExitCode || IsSmallNegativeApplicationExitCode(exitCode)) {
        return false;
    }
    if (exitCode == kFailFastExceptionExitCode || exitCode == kBreakpointExceptionExitCode ||
        exitCode == EXCEPTION_ACCESS_VIOLATION || exitCode == EXCEPTION_ILLEGAL_INSTRUCTION ||
        exitCode == EXCEPTION_STACK_OVERFLOW) {
        return true;
    }

    return (exitCode & 0xC0000000UL) == 0xC0000000UL;
}

enum class TerminationOrigin : uint8_t {
    kUnknown = 0,
    kPrimaryModule,
    kLoadedModule,
};

inline constexpr const char* kTerminationPlumbingModuleNames[] = {
    "ntdll.dll",     "kernel32.dll", "kernelbase.dll",   "ucrtbase.dll",
    "ucrtbased.dll", "msvcrt.dll",   "vcruntime140.dll", "vcruntime140d.dll",
};

inline constexpr size_t kTerminationPlumbingModuleCount =
    sizeof(kTerminationPlumbingModuleNames) / sizeof(kTerminationPlumbingModuleNames[0]);

inline bool IsTerminationPlumbingModuleName(const char* moduleBaseName) {
    if (!moduleBaseName || moduleBaseName[0] == '\0') {
        return false;
    }
    for (size_t i = 0; i < kTerminationPlumbingModuleCount; ++i) {
        if (EqualsAsciiInsensitive(moduleBaseName, kTerminationPlumbingModuleNames[i])) {
            return true;
        }
    }
    return false;
}

enum class TerminationFrameKind : uint8_t {
    kUnresolved = 0,
    kGhostFrame,
    kTerminationPlumbing,
    kPrimaryModule,
    kOtherModule,
};

inline TerminationOrigin ResolveTerminationOriginFromFrames(const TerminationFrameKind* frames, size_t frameCount,
                                                            size_t* requesterFrameIndex = nullptr) {
    if (requesterFrameIndex) {
        *requesterFrameIndex = frameCount;
    }
    if (!frames) {
        return TerminationOrigin::kUnknown;
    }

    for (size_t i = 0; i < frameCount; ++i) {
        if (frames[i] == TerminationFrameKind::kGhostFrame ||
            frames[i] == TerminationFrameKind::kTerminationPlumbing) {
            continue;
        }
        if (frames[i] == TerminationFrameKind::kUnresolved) {
            return TerminationOrigin::kUnknown;
        }
        if (requesterFrameIndex) {
            *requesterFrameIndex = i;
        }
        return frames[i] == TerminationFrameKind::kPrimaryModule ? TerminationOrigin::kPrimaryModule
                                                                 : TerminationOrigin::kLoadedModule;
    }
    return TerminationOrigin::kUnknown;
}

inline bool IsTerminationFollowingUnresolvedFault(DWORD exitCode, bool insideExceptionDispatch,
                                                  bool ) {
    return exitCode != 0 && insideExceptionDispatch;
}

inline bool ShouldDumpWithRecordedFault(DWORD exitCode, bool insideExceptionDispatch, bool faultRecorded,
                                        DWORD recordedCode) {
    if (!faultRecorded || exitCode == 0) {
        return false;
    }
    return insideExceptionDispatch || (IsCrashLikeProcessExitCode(exitCode) && recordedCode == exitCode);
}

inline bool ShouldCapturePreTerminationDump(bool targetIsCurrentProcess, DWORD exitCode, bool alreadyAttempted,
                                            bool frameGenerationRuntimeActiveOrRecent = false,
                                            TerminationOrigin origin = TerminationOrigin::kUnknown,
                                            bool terminationFollowsUnresolvedFault = false,
                                            bool terminationFollowsApplicationErrorDialog = false,
                                            bool diagnosticArmActive = false) {
    if (!targetIsCurrentProcess || alreadyAttempted || exitCode == kExternalDumpStormTerminationExitCode ||
        exitCode == kProcessIsTerminatingExitCode) {
        return false;
    }
    if (diagnosticArmActive && exitCode != 0) {
        return true;
    }
    if (IsCrashLikeProcessExitCode(exitCode) || terminationFollowsUnresolvedFault ||
        terminationFollowsApplicationErrorDialog) {
        return true;
    }
    if (!frameGenerationRuntimeActiveOrRecent || exitCode == 0) {
        return false;
    }

    return origin != TerminationOrigin::kPrimaryModule;
}

inline constexpr DWORD kUe5AssertExceptionCode = 0x00004000;

inline constexpr bool IsErrorSeverityExceptionCode(DWORD code) {
    return (code & 0xC0000000UL) == 0xC0000000UL;
}

inline constexpr bool IsApplicationDefinedExceptionCode(DWORD code) {
    return (code & 0x20000000UL) != 0;
}

inline constexpr bool IsInherentlyFatalExceptionCode(DWORD code) {
    switch (code) {
        case static_cast<DWORD>(EXCEPTION_STACK_OVERFLOW):
        case kFailFastExceptionExitCode:
        case 0xC0000374UL:
        case 0xC000041DUL:
        case 0xC0000602UL:
        case 0xC0000420UL:
            return true;
        default:
            return false;
    }
}

enum class FirstChanceAction : uint8_t {
    kIgnore,
    kRecordFault,
    kDumpNow,
    kQuickAssertDump,
};

inline FirstChanceAction ClassifyFirstChanceException(DWORD code, bool forceDump, bool debuggerPresent,
                                                      bool faultInGhostFrame = false) {
    if (forceDump) {
        return FirstChanceAction::kDumpNow;
    }
    if (faultInGhostFrame && !debuggerPresent &&
        (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR ||
         code == EXCEPTION_ILLEGAL_INSTRUCTION || code == EXCEPTION_PRIV_INSTRUCTION ||
         code == EXCEPTION_INT_DIVIDE_BY_ZERO))
        return FirstChanceAction::kDumpNow;
    switch (code) {
        case 0x406D1388UL:
        case 0x40010006UL:
        case 0x4001000AUL:
        case 0x4000001FUL:
        case 0xE06D7363UL:
        case 0x20474343UL:
            return FirstChanceAction::kIgnore;
        case kUe5AssertExceptionCode:
            return FirstChanceAction::kQuickAssertDump;
        case static_cast<DWORD>(EXCEPTION_BREAKPOINT):
            if (debuggerPresent) {
                return FirstChanceAction::kIgnore;
            }
            return FirstChanceAction::kRecordFault;
        default:
            break;
    }
    if (IsInherentlyFatalExceptionCode(code)) {
        return FirstChanceAction::kDumpNow;
    }
    if (IsErrorSeverityExceptionCode(code) && !IsApplicationDefinedExceptionCode(code)) {
        return FirstChanceAction::kRecordFault;
    }
    return FirstChanceAction::kIgnore;
}

inline bool ShouldPreferExternalCrashDumpHelper(bool foreignOverlayLoaded, bool externalHelperAvailable) {
    return foreignOverlayLoaded && externalHelperAvailable;
}

inline bool IsInProcessHandlerBypassingExitCode(DWORD exitCode) {
    return exitCode == kFailFastExceptionExitCode;
}

inline const char* DescribeProcessExitCodeClass(DWORD exitCode) {
    if (IsInProcessHandlerBypassingExitCode(exitCode)) {
        return "__fastfail/STATUS_STACK_BUFFER_OVERRUN - bypasses VEH, SEH and the unhandled filter, so no "
               "in-process CE handler can run";
    }
    if (exitCode == kBreakpointExceptionExitCode) {
        return "STATUS_BREAKPOINT";
    }
    if (exitCode == EXCEPTION_ACCESS_VIOLATION) {
        return "STATUS_ACCESS_VIOLATION";
    }
    if (exitCode == EXCEPTION_STACK_OVERFLOW) {
        return "STATUS_STACK_OVERFLOW";
    }
    if (exitCode == EXCEPTION_ILLEGAL_INSTRUCTION) {
        return "STATUS_ILLEGAL_INSTRUCTION";
    }
    if (IsCrashLikeProcessExitCode(exitCode)) {
        return "NTSTATUS error-severity exit";
    }
    return "normal exit";
}

}

#include "crash_dump_wer_policy.h"
