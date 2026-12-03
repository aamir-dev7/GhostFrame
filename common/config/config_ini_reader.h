#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ce::config_text {

struct IniLine {
    std::wstring key;
    std::wstring value;
    bool hasEquals = false;
};

struct IniSection {
    std::wstring name;
    std::vector<IniLine> lines;
};

struct IniSourceLine {
    std::string text;
    std::string eol;
};

struct IniDocument {
    std::vector<IniSection> sections;
    bool hasBom = false;
    std::vector<IniSourceLine> sourceLines;
};

IniDocument ParseUtf8Ini(std::string_view bytes);

std::string SerializeIni(const IniDocument& document);

void RebuildIniSections(IniDocument* document);

bool LookupIniValue(const IniDocument& document, std::string_view section, std::string_view key,
                    unsigned codePage, std::string* value, bool* lossy = nullptr);
bool LookupIniValueWide(const IniDocument& document, std::wstring_view section, std::wstring_view key,
                        unsigned valueCodePage, std::string* value, bool* lossy = nullptr);

std::vector<std::string> IniSectionNames(const IniDocument& document, unsigned codePage);

bool IniSectionLines(const IniDocument& document, std::string_view section, unsigned codePage,
                     std::vector<std::string>* lines);

std::wstring CodePageToWide(std::string_view text, unsigned codePage);
std::string WideToCodePage(std::wstring_view text, unsigned codePage, bool* lossy = nullptr);

}
