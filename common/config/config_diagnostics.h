#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

enum class ConfigDiagnosticSeverity : uint8_t {
    kWarning = 1,
    kError = 2,
};

enum class ConfigDiagnosticKind : uint8_t {
    kInvalidValue,
    kProfile,
    kNotice,
    kUnknownKey,
    kUnknownSection,
};

struct ConfigDiagnostic {
    ConfigDiagnosticSeverity severity = ConfigDiagnosticSeverity::kWarning;
    ConfigDiagnosticKind kind = ConfigDiagnosticKind::kNotice;
    std::string section;
    std::string key;
    std::string message;
};

struct ConfigDiagnostics {
    static constexpr size_t kMaxEntries = 256;

    std::vector<ConfigDiagnostic> entries;
    size_t dropped = 0;

    bool trackUnknownKeys = true;

    void Add(ConfigDiagnostic diagnostic) {
        if (entries.size() >= kMaxEntries) {
            ++dropped;
            return;
        }
        entries.push_back(std::move(diagnostic));
    }

    size_t Count(ConfigDiagnosticKind kind) const {
        size_t count = 0;
        for (const ConfigDiagnostic& entry : entries) {
            if (entry.kind == kind)
                ++count;
        }
        return count;
    }
};
