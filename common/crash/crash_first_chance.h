#pragma once

#include <windows.h>

#include <cstdint>

namespace ce::crash_first_chance {

void RecordFault(const EXCEPTION_POINTERS* pointers);

void ClearFaultForCurrentThread();

bool CopyFaultForCurrentThread(EXCEPTION_RECORD* record, CONTEXT* context);

bool IsCurrentThreadInsideExceptionDispatch();

void Install();

bool IsAddressInHandlerModule(const void* address);

struct Statistics {
    uint64_t recorded = 0;
    uint64_t resolvedByContinue = 0;
    uint64_t dropped = 0;
};
Statistics GetStatistics();

struct FaultCandidate {
    DWORD threadId = 0;
    DWORD exceptionCode = 0;
    uintptr_t instructionAddress = 0;
    uint64_t sequence = 0;
    bool onTerminatingThread = false;
};

void SetDiagnosticArmEnabled(bool enabled);
bool IsDiagnosticArmEnabled();
inline constexpr size_t kFaultCandidateHistoryCapacity = 16;
size_t CopyFaultCandidates(FaultCandidate* outCandidates, size_t maxCandidates);
bool FindBestFaultCandidate(FaultCandidate* outCandidate, DWORD terminatingThreadId, DWORD exitCode);

#ifdef CE_UNIT_TESTS
void ResetForTesting();
bool IsAddressInDispatcherForTesting(const void* address);
void SetBeforeClearForTesting(void (*hook)());
bool TakeOverCurrentFaultForTesting(DWORD newOwner);
bool HasFaultOwnerForTesting(DWORD owner);
#endif

}
