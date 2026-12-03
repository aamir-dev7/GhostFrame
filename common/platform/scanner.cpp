#include "scanner.h"
#include <psapi.h>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace Scanner {

std::vector<int> ParsePattern(const char* pattern) {
    std::vector<int> bytes;
    std::stringstream ss(pattern);
    std::string segment;
    while (std::getline(ss, segment, ' ')) {
        if (segment == "?" || segment == "??") {
            bytes.push_back(-1);
        } else {
            try {
                bytes.push_back(std::stoi(segment, nullptr, 16));
            } catch (...) {
                bytes.push_back(-1);
            }
        }
    }
    return bytes;
}

uintptr_t Scan(HMODULE module, const char* pattern) {
    if (!module)
        return 0;

    MODULEINFO moduleInfo;
    if (!GetModuleInformation(GetCurrentProcess(), module, &moduleInfo, sizeof(moduleInfo))) {
        return 0;
    }

    uint8_t* start = (uint8_t*)moduleInfo.lpBaseOfDll;
    size_t size = moduleInfo.SizeOfImage;
    std::vector<int> patternBytes = ParsePattern(pattern);

    if (patternBytes.size() > size)
        return 0;

    for (size_t i = 0; i <= size - patternBytes.size(); ++i) {
        bool found = true;
        for (size_t j = 0; j < patternBytes.size(); ++j) {
            if (patternBytes[j] != -1 && start[i + j] != (uint8_t)patternBytes[j]) {
                found = false;
                break;
            }
        }
        if (found) {
            return (uintptr_t)(start + i);
        }
    }
    return 0;
}

uintptr_t ScanBase(const char* moduleName, const char* pattern) {
    HMODULE hMod = GetModuleHandleA(moduleName);
    return Scan(hMod, pattern);
}

uintptr_t ScanForStringRef(HMODULE module, const char* string) {
    if (!module || !string)
        return 0;

    MODULEINFO moduleInfo;
    if (!GetModuleInformation(GetCurrentProcess(), module, &moduleInfo, sizeof(moduleInfo))) {
        return 0;
    }

    uint8_t* base = (uint8_t*)moduleInfo.lpBaseOfDll;
    size_t size = moduleInfo.SizeOfImage;

    std::vector<int> stringBytes;
    for (size_t i = 0; string[i]; i++)
        stringBytes.push_back(string[i]);
    stringBytes.push_back(0);

    uintptr_t stringAddr = 0;

    if (stringBytes.size() > size)
        return 0;

    for (size_t i = 0; i <= size - stringBytes.size(); ++i) {
        bool found = true;
        for (size_t j = 0; j < stringBytes.size(); ++j) {
            if (base[i + j] != (uint8_t)stringBytes[j]) {
                found = false;
                break;
            }
        }
        if (found) {
            stringAddr = (uintptr_t)(base + i);
            break;
        }
    }

    if (!stringAddr)
        return 0;

    uint8_t* p = base;
    uint8_t* end = base + size - 7;

    if (size < 7)
        return 0;

    for (; p < end; p++) {

        int32_t disp;
        memcpy(&disp, p + 3, sizeof(disp));
        if ((uintptr_t)(p + 7 + disp) == stringAddr) {
            if (p[0] == 0x48 || p[0] == 0x4C) {
                if (p[1] == 0x8D) {
                    return (uintptr_t)p;
                }
            }
        }
    }

    return 0;
}

std::vector<uintptr_t> ScanForPointer(HMODULE module, uintptr_t target) {
    std::vector<uintptr_t> results;
    if (!module || !target)
        return results;

    MODULEINFO moduleInfo;
    if (!GetModuleInformation(GetCurrentProcess(), module, &moduleInfo, sizeof(moduleInfo))) {
        return results;
    }

    uint8_t* start = (uint8_t*)moduleInfo.lpBaseOfDll;
    size_t size = moduleInfo.SizeOfImage;

    uintptr_t* pStart = (uintptr_t*)start;
    uintptr_t* pEnd = (uintptr_t*)(start + size - 8);

    for (uintptr_t* p = pStart; p <= pEnd; p++) {
        if (*p == target) {
            results.push_back((uintptr_t)p);
        }
    }

    return results;
}
}
