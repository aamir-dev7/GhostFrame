#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common/config/config_ini_reader.h"

class ConfigLookupTracker;

struct ConfigPresentKey {
    std::wstring section;
    std::wstring key;
};

class ConfigSource {
public:
    static ConfigSource ForPath(std::string path);
    static ConfigSource ForDocument(const ce::config_text::IniDocument& document);

    std::string ReadValue(const char* section, const char* key, const char* defaultValue) const;
    std::string ReadValueUtf8(const char* section, const char* key, const char* defaultValue) const;
    std::vector<std::string> SectionNames() const;
    bool SectionLines(const std::string& section, std::vector<std::string>* lines) const;
    bool RawText(std::string* text) const;

    void TrackWith(ConfigLookupTracker* tracker) { tracker_ = tracker; }
    void Note(const char* section, const char* key) const;
    void Declare(const char* section, const char* key) const { Note(section, key); }
    void DeclareAnySection(const char* key) const;
    std::vector<ConfigPresentKey> PresentKeys() const;

private:
    ConfigSource() = default;

    std::string path_;
    const ce::config_text::IniDocument* document_ = nullptr;
    mutable std::shared_ptr<const ce::config_text::IniDocument> utf8OrAsciiDocument_;
    mutable bool utf8OrAsciiDocumentAttempted_ = false;
    ConfigLookupTracker* tracker_ = nullptr;
};
