#pragma once

#include "runtime/settings/settings_store.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ce::engine {

class SettingsReader {
public:
    explicit SettingsReader(std::shared_ptr<ce::runtime::SettingsStore> store);

    std::optional<std::string> Value(std::string_view section, std::string_view key) const;
    std::shared_ptr<const AppConfig> ConfigSnapshot() const;
    uint64_t Revision() const;
    ce::runtime::CommitResult Check(const std::vector<ce::runtime::SettingsEdit>& edits, uint64_t baseRevision) const;

private:
    std::shared_ptr<ce::runtime::SettingsStore> store_;
};

}
