#pragma once

#include <windows.h>
#include <dbghelp.h>

#include <string>
#include <vector>

#include "common/crash/fault_neighborhood_policy.h"

class FaultNeighborhoodCollector {
public:
    FaultNeighborhoodCollector(HANDLE targetProcess, unsigned long long exceptionPointersAddress);

    bool Active() const {
        return active_;
    }

    bool ServeMemoryRange(PMINIDUMP_CALLBACK_OUTPUT output);

    size_t RangeCount() const {
        return budget_.Count();
    }
    unsigned long long RangeBytes() const {
        return static_cast<unsigned long long>(budget_.UsedBytes());
    }
    size_t CodeWindowCount() const {
        return codeWindows_;
    }
    size_t ReferenceWindowCount() const {
        return referenceWindows_;
    }
    size_t RegisterWindowCount() const {
        return registerWindows_;
    }

private:
    void Collect();
    void AddCodePointer(uint64_t address);
    void AddReference(uint64_t address);
    void AddRegisterValue(uint64_t value);
    void AddOwnModuleData();
    bool AddWindow(ce::fault_neighborhood::Range range, bool harvestCode);
    bool ReadTarget(uint64_t address, void* buffer, size_t bytes) const;

    HANDLE process_ = nullptr;
    unsigned long long exceptionPointersAddress_ = 0;
    bool active_ = false;
    bool collected_ = false;
    std::vector<ce::fault_neighborhood::Range> ranges_;
    std::vector<ce::fault_neighborhood::CodeReference> references_;
    size_t emitted_ = 0;
    size_t codeWindows_ = 0;
    size_t referenceWindows_ = 0;
    size_t registerWindows_ = 0;
    ce::fault_neighborhood::Budget budget_;
};
