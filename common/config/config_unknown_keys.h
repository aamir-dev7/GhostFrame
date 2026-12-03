#pragma once

#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "config.h"

class ConfigSource;

class ConfigLookupTracker {
public:
    void Note(const char* section, const char* key);
    void NoteAnySection(const char* key);

    bool Knows(const std::wstring& section, const std::wstring& key) const;
    bool KnowsSection(const std::wstring& section) const;
    bool KnowsAnySection(const std::wstring& key) const;
    bool KnowsAsProfileOverride(const std::wstring& key) const;

private:
    std::set<std::pair<std::wstring, std::wstring>> pairs_;
    std::set<std::wstring> sections_;
    std::set<std::wstring> anySectionKeys_;
    mutable std::set<std::wstring> overrideKeys_;
    mutable bool overrideKeysBuilt_ = false;
};

std::wstring CanonicalConfigName(std::wstring_view name);

bool IsProfileSectionName(const std::wstring& canonicalSection);

void ReportUnknownConfigKeys(const ConfigSource& source, const ConfigLookupTracker& tracker, const AppConfig& config);
