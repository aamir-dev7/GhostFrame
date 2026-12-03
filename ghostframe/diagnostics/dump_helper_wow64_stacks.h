#pragma once

#include <windows.h>
#include <dbghelp.h>

#include <vector>

#include "common/crash/wow64_stack_range_policy.h"

class Wow64StackCollector {
public:
    Wow64StackCollector(HANDLE targetProcess, DWORD targetProcessId);

    bool Active() const {
        return active_;
    }

    MINIDUMP_CALLBACK_INFORMATION CallbackInformation();

    size_t RangeCount() const {
        return budget_.Count();
    }
    unsigned long long RangeBytes() const {
        return static_cast<unsigned long long>(budget_.UsedBytes());
    }

    static BOOL CALLBACK MinidumpCallback(PVOID param, const PMINIDUMP_CALLBACK_INPUT input,
                                          PMINIDUMP_CALLBACK_OUTPUT output);

private:
    void CollectThreadStack(HANDLE thread);
    void CollectEveryThreadStackOnce();
    bool NextRange(ce::wow64_stack_ranges::Range& range);

    HANDLE process_ = nullptr;
    DWORD processId_ = 0;
    bool active_ = false;
    bool threadSweepDone_ = false;
    bool collected_ = false;
    std::vector<ce::wow64_stack_ranges::Range> ranges_;
    size_t emitted_ = 0;
    ce::wow64_stack_ranges::RangeBudget budget_;
};
