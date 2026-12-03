#pragma once

#include "runtime/core/settings_source.h"
#include "runtime/settings/settings_store.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace ce::engine {

class StoreSettingsSource final : public SettingsSource {
public:
    explicit StoreSettingsSource(std::shared_ptr<ce::runtime::SettingsStore> store);
    const AppConfig& Current() const override { return *current_; }
    std::optional<AppConfig> Poll() override;
    uint32_t WaitMs() const override;
    uint64_t Revision() const override;
    std::optional<std::string> TakeRejection() override;
    ce::runtime::CommitResult Commit(const std::vector<ce::runtime::SettingsEdit>& edits, uint64_t baseRevision,
                                     std::optional<AppConfig>& previous) override;
    ce::runtime::CommitResult CommitLatest(const std::vector<ce::runtime::SettingsEdit>& edits,
                                           std::optional<AppConfig>& previous) override;
    ce::runtime::CommitResult UpdateManualGame(std::string_view exeNameOrPath, bool add, bool* outChanged,
                                               std::optional<AppConfig>& previous) override;

private:
    std::shared_ptr<ce::runtime::SettingsStore> store_;
    std::shared_ptr<const AppConfig> current_;
};

std::unique_ptr<SettingsSource> MakeStoreSettings(std::shared_ptr<ce::runtime::SettingsStore> store);

}
