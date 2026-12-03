#pragma once
#include <windows.h>
#include <optional>
#include <string>
#include <vector>

namespace Scanner {
uintptr_t Scan(HMODULE module, const char* pattern);

uintptr_t ScanBase(const char* moduleName, const char* pattern);

uintptr_t ScanForStringRef(HMODULE module, const char* string);

std::vector<uintptr_t> ScanForPointer(HMODULE module, uintptr_t target);
}
