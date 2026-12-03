#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ce::crash_diagnostics {

inline std::string ExtractPrintableMessage(const uint8_t* bytes, size_t size) {
    if (!bytes || size == 0) {
        return {};
    }
    size_t bestStart = SIZE_MAX;
    size_t bestLength = 0;
    size_t runStart = SIZE_MAX;
    size_t runLength = 0;
    for (size_t index = 0; index < size; ++index) {
        const bool printable = bytes[index] >= 0x20 && bytes[index] <= 0x7E;
        if (printable) {
            if (runStart == SIZE_MAX) {
                runStart = index;
                runLength = 0;
            }
            ++runLength;
        } else {
            if (runLength >= 8 && runLength > bestLength) {
                bestStart = runStart;
                bestLength = runLength;
            }
            runStart = SIZE_MAX;
            runLength = 0;
        }
    }
    if (runLength >= 8 && runLength > bestLength) {
        bestStart = runStart;
        bestLength = runLength;
    }
    if (bestStart == SIZE_MAX) {
        return {};
    }
    std::string result(reinterpret_cast<const char*>(bytes + bestStart), bestLength);
    while (!result.empty() && (result.back() == ' ' || result.back() == '\t')) {
        result.pop_back();
    }
    return result;
}

void LogCppExceptionDiagnostics(const void* exceptionRecord);

}
