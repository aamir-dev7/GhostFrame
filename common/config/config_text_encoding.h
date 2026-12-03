#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "config_ini_reader.h"

namespace ce::config_text {

bool HasUtf8Bom(std::string_view bytes);
bool ContainsNonAscii(std::string_view bytes);
bool IsValidUtf8(std::string_view bytes);
bool IsUtf8ConfigText(std::string_view fileBytes);

std::string Utf8ToCodePage(std::string_view utf8, unsigned codePage, bool* lossy = nullptr);

inline constexpr uint64_t kRacyFileTimestampWindow100ns = 25'000'000;
bool IsRacyFileTimestamp(uint64_t lastWrite100ns, uint64_t now100ns);

std::string ReadIniValue(const std::string& path, const char* section, const char* key, const char* defaultValue,
                         bool* lossy = nullptr);
std::string ReadIniValueForCodePage(const std::string& path, const char* section, const char* key,
                                    const char* defaultValue, unsigned codePage, bool* lossy = nullptr);
std::string ReadIniValueFromDocument(const IniDocument& document, const char* section, const char* key,
                                     const char* defaultValue, unsigned codePage, bool* lossy = nullptr);
uint64_t ConfigReadFailureCount();
bool PrimeConfigDocument(const std::string& path);
std::shared_ptr<const IniDocument> ReadUtf8ConfigDocument(const std::string& path);
std::vector<std::string> ReadIniSectionNames(const std::string& path);
bool ReadIniSectionLines(const std::string& path, const std::string& section, std::vector<std::string>* lines);

}
