#pragma once

#include "crash_handler.h"

#include <atomic>
#include <mutex>
#include <string>

typedef BOOL(WINAPI* MINIDUMPWRITEDUMP)(HANDLE hProcess, DWORD ProcessId, HANDLE hFile, MINIDUMP_TYPE DumpType,
                                        PMINIDUMP_EXCEPTION_INFORMATION ExceptionParam,
                                        PMINIDUMP_USER_STREAM_INFORMATION UserStreamParam,
                                        PMINIDUMP_CALLBACK_INFORMATION CallbackParam);

extern std::mutex g_DumpDirMutex;
extern std::atomic<DWORD> g_DumpDirMutexOwnerThread;

class ExceptionSafeLock {
public:
    ExceptionSafeLock(std::mutex& mutex, std::atomic<DWORD>& owner) : mutex_(mutex), owner_(owner) {
        const DWORD self = GetCurrentThreadId();
        if (owner_.load(std::memory_order_acquire) == self) {
            return;
        }
        mutex_.lock();
        held_ = true;
        owner_.store(self, std::memory_order_release);
    }

    ~ExceptionSafeLock() {
        if (!held_) {
            return;
        }
        owner_.store(0, std::memory_order_release);
        mutex_.unlock();
    }

    ExceptionSafeLock(const ExceptionSafeLock&) = delete;
    ExceptionSafeLock& operator=(const ExceptionSafeLock&) = delete;

private:
    std::mutex& mutex_;
    std::atomic<DWORD>& owner_;
    bool held_ = false;
};
extern HMODULE g_hDbgHelp;
extern std::atomic<bool> g_DumpAttemptInProgress;
extern std::atomic<bool> g_DumpSuccessfullyWritten;
extern std::atomic<bool> g_ForceUnhandledDump;
extern std::atomic<int> g_VEHCallCount;
extern MINIDUMPWRITEDUMP g_pMiniDumpWriteDump;

std::string& CrashDumpDirectoryStorage();

LONG DispatchCrashExecutionFaultHandler(EXCEPTION_POINTERS* pExceptionPointers);

void NotifyCrashPreDump();

bool PromoteInProgressDumpFile(const char* tempDumpPath, const char* dumpPath, const char* traceContext,
                               bool* preservedTempDump);

void ActivateCrashTrace();
void RegisterWithWER();
