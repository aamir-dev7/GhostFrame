#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ce::vulkan_layer {

enum class RegistrationMode {
    Auto,
    CurrentUser,
    AllUsers,
};

enum class RegistryRoot {
    CurrentUser,
    LocalMachine,
};

enum class RegistryView {
    Default,
    Registry32,
    Registry64,
};

struct LayerManifest {
    std::filesystem::path manifestPath;
    std::filesystem::path libraryPath;
    std::filesystem::path gatePath;
    std::filesystem::path sourceManifestPath;
    std::filesystem::path sourceLibraryPath;
    std::filesystem::path sourceGatePath;
    std::wstring layerName;
    bool is32Bit = false;
    bool manifestExists = false;
    bool libraryExists = false;
    bool gateExists = false;

    bool IsUsable() const {
        return manifestExists && libraryExists && gateExists;
    }
};

struct RegistryTarget {
    RegistryRoot root = RegistryRoot::CurrentUser;
    RegistryView view = RegistryView::Default;
    std::vector<LayerManifest> manifests;
};

struct RegistrationPlan {
    std::filesystem::path baseDir;
    std::filesystem::path stagingDir;
    RegistrationMode requestedMode = RegistrationMode::Auto;
    RegistrationMode effectiveMode = RegistrationMode::CurrentUser;
    bool processElevated = false;
    std::vector<LayerManifest> manifests;
    std::vector<RegistryTarget> installTargets;
};

const char* ToString(RegistrationMode mode);
const char* ToString(RegistryRoot root);
const char* ToString(RegistryView view);

bool IsCurrentProcessElevated();
bool GetCurrentExecutableDirectory(std::filesystem::path* outDir);
bool ResolveDefaultStagingDirectory(RegistrationMode mode, std::filesystem::path* outDir);

RegistrationPlan BuildRegistrationPlan(const std::filesystem::path& baseDir, RegistrationMode requestedMode,
                                       bool processElevated,
                                       const std::filesystem::path& explicitStagingDir = {});

std::string PathToUtf8ForLogging(const std::filesystem::path& path);

void LogRegistrationPlan(const RegistrationPlan& plan);

std::vector<std::wstring> SelectStaleOwnedEntries(const std::vector<std::wstring>& existingValueNames,
                                                  const std::vector<std::wstring>& retainedValueNames);

struct RepairScope {
    RegistryRoot root = RegistryRoot::CurrentUser;
    RegistryView view = RegistryView::Default;
    std::vector<std::wstring> retainedValueNames;
};

std::vector<RepairScope> BuildRepairScopes(const RegistrationPlan& plan);

bool RepairOwnedRegistrations(const RegistrationPlan& plan);
bool ApplyRegistrationPlan(const RegistrationPlan& plan, bool install);
bool CleanupStaleStagingDirectories(const RegistrationPlan& plan);
bool IsRegistrationActive(const RegistrationPlan& plan);

}
