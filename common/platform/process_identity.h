#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ce::process {

struct ProcessIdentityResult {
    std::string imageName;
    std::string imagePath;
    unsigned long error = 0;

    explicit operator bool() const {
        return !imageName.empty();
    }
};

std::wstring TranslateNtDevicePathToWin32(
    std::wstring_view ntPath, const std::vector<std::pair<std::wstring, std::wstring>>& driveMappings);

ProcessIdentityResult QueryProcessIdentityBySystemProcessId(uint32_t processId);

ProcessIdentityResult QueryProcessIdentity(uint32_t processId);

}
