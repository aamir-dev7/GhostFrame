#pragma once

#include <windows.h>
#include <dbghelp.h>
#include <string>

#include "crash_dump_policy.h"

void InstallCrashHandler();

void SetCrashDumpDirectory(const std::string& dir, bool archiveInstalledSymbols = true);

void SetCrashSymbolStoreRoot(const std::string& logsRoot);

void PruneCrashSymbolStore();

std::string GetCrashDumpDirectory();

void SetCrashProcessName(const char* name);

void TraceCrash(const char* msg);

void ActivateCrashTrace();

using CrashExecutionFaultHandler = LONG (*)(EXCEPTION_POINTERS* pExceptionPointers, ULONG_PTR accessType,
                                            ULONG_PTR faultAddr);
void RegisterCrashExecutionFaultHandler(CrashExecutionFaultHandler handler);

using CrashPreDumpCallback = void (*)();
void RegisterCrashPreDumpCallback(CrashPreDumpCallback callback);
void UnregisterCrashPreDumpCallback(CrashPreDumpCallback callback);

struct ExternalDumpException {
    const EXCEPTION_POINTERS* pointers = nullptr;
    DWORD threadId = 0;
};

struct CrashDumpEnvironmentHooks {
    bool (*captureWithExternalHelper)(const char* dumpFileNameHint, ce::crash_dump_policy::ExternalDumpScope scope,
                                      const ExternalDumpException* exception) = nullptr;
    bool (*foreignOverlayLoaded)() = nullptr;
};
void RegisterCrashDumpEnvironmentHooks(const CrashDumpEnvironmentHooks& hooks);

bool HasExternalCrashDumpCapture();
bool CaptureCrashDumpWithExternalHelper(
    const char* dumpFileNameHint,
    ce::crash_dump_policy::ExternalDumpScope scope = ce::crash_dump_policy::ExternalDumpScope::kRich,
    const ExternalDumpException* exception = nullptr);
bool IsForeignOverlayLoadedForCrashDump();

bool WriteSupplementalCrashDump(const char* fileNameHint, HANDLE hProcess, DWORD processId,
                                MINIDUMP_TYPE preferredDumpType,
                                PMINIDUMP_EXCEPTION_INFORMATION exceptionParam = nullptr,
                                PMINIDUMP_USER_STREAM_INFORMATION userStreamParam = nullptr,
                                PMINIDUMP_CALLBACK_INFORMATION callbackParam = nullptr);

#ifdef CE_UNIT_TESTS
LONG DispatchCrashExecutionFaultHandlerForTesting(EXCEPTION_POINTERS* pExceptionPointers);
void NotifyCrashPreDumpForTesting();
#endif
