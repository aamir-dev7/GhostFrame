#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ce::runtime {
enum class ConfigurationArgumentStatus { Missing, Supplied, Invalid };
struct ConfigurationArgument {
    ConfigurationArgumentStatus status = ConfigurationArgumentStatus::Missing;
    std::wstring path;
};

ConfigurationArgument ReadConfigurationArgument(const std::vector<std::wstring>& arguments);
ConfigurationArgument ReadProcessConfigurationArgument();

enum class PackagePathError { None, ModuleUnavailable, InvalidExecutable, InvalidConfiguration };

class RuntimePackagePaths {
public:
    static std::optional<RuntimePackagePaths> FromExecutable(const std::wstring& executable,
                                                             const ConfigurationArgument& configuration,
                                                             PackagePathError& error);
    static std::optional<RuntimePackagePaths> FromModule(HMODULE module, const ConfigurationArgument& configuration,
                                                         PackagePathError& error);

    const std::wstring& Executable() const {
        return executable_;
    }
    const std::wstring& ConfigurationWide() const {
        return configurationWide_;
    }
    const std::string& Configuration() const {
        return configuration_;
    }
    const std::string& Directory() const {
        return directory_;
    }
    bool EncodingExact() const {
        return encodingExact_;
    }

private:
    RuntimePackagePaths() = default;
    std::wstring executable_;
    std::wstring configurationWide_;
    std::string configuration_;
    std::string directory_;
    bool encodingExact_ = false;
};

std::wstring ActiveCodePagePathToWide(std::string_view path);
}
