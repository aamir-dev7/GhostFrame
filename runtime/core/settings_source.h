#pragma once

#include "common/config/config.h"
#include "runtime/settings/settings_store.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ce::engine {

class SettingsSource {
public:
    virtual ~SettingsSource() = default;
    virtual const AppConfig& Current() const = 0;
    virtual std::optional<AppConfig> Poll() = 0;
    virtual uint32_t WaitMs() const = 0;
    virtual uint64_t Revision() const { return 0; }
    virtual std::optional<std::string> TakeRejection() { return std::nullopt; }
    virtual ce::runtime::CommitResult Commit(const std::vector<ce::runtime::SettingsEdit>& edits,
                                             uint64_t baseRevision, std::optional<AppConfig>& previous) {
        (void)edits;
        (void)baseRevision;
        (void)previous;
        return ce::runtime::CommitResult{};
    }
    virtual ce::runtime::CommitResult CommitLatest(const std::vector<ce::runtime::SettingsEdit>& edits,
                                                   std::optional<AppConfig>& previous) {
        (void)edits;
        (void)previous;
        return ce::runtime::CommitResult{};
    }
    virtual ce::runtime::CommitResult UpdateManualGame(std::string_view exeNameOrPath, bool add, bool* outChanged,
                                                       std::optional<AppConfig>& previous) {
        (void)exeNameOrPath;
        (void)add;
        if (outChanged)
            *outChanged = false;
        (void)previous;
        return ce::runtime::CommitResult{};
    }
};

}
