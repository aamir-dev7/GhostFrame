#pragma once

#include "common/config/config.h"
#include "common/config/config_diagnostics.h"
#include "common/config/config_ini_reader.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ce::runtime {

struct SettingsEdit {
    std::string section;
    std::string key;
    std::optional<std::string> value;
};

enum class CommitStatus { Committed, Invalid, Conflict, IoError };

struct CommitResult {
    CommitStatus status = CommitStatus::IoError;
    ConfigDiagnostics diagnostics;
    uint64_t revision = 0;
};

class SettingsStore {
public:
    SettingsStore(std::wstring path, uint64_t (*nowMs)() noexcept = nullptr,
                  std::function<unsigned long()> restoreMissingFile = {});
    ~SettingsStore();
    SettingsStore(const SettingsStore&) = delete;
    SettingsStore& operator=(const SettingsStore&) = delete;

    std::shared_ptr<const AppConfig> Current() const;
    uint64_t Revision() const;
    std::optional<std::string> Value(std::string_view section, std::string_view key) const;

    bool Poll();
    uint32_t NextPollDelayMs() const;
    std::optional<std::string> TakeRejection();

    static ConfigDiagnostics Validate(const ce::config_text::IniDocument& candidate);

    CommitResult Commit(const std::vector<SettingsEdit>& edits, uint64_t baseRevision);
    CommitResult CommitLatest(const std::vector<SettingsEdit>& edits);
    CommitResult Check(const std::vector<SettingsEdit>& edits, uint64_t baseRevision) const;
    CommitResult UpdateManualGame(std::string_view exeNameOrPath, bool add, bool* outChanged = nullptr);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}
