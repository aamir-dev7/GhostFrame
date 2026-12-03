#pragma once

#include <windows.h>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace ce::startup_imports {

enum class Status { Unchanged, Redirected, InvalidImage, UnsupportedImage, Failed, RollbackFailed };

struct Import {
    DWORD descriptorRva = 0;
    IMAGE_IMPORT_DESCRIPTOR descriptor{};
    std::string name;
};

struct Image {
    WORD machine = 0;
    DWORD size = 0;
    DWORD boundDirectoryRva = 0;
    IMAGE_DATA_DIRECTORY boundDirectory{};
    std::vector<Import> imports;
};

using Reader = std::function<bool(DWORD, std::span<std::byte>)>;
Status Inspect(const Reader& read, Image& image);

struct Result {
    Status status = Status::Unchanged;
    DWORD error = ERROR_SUCCESS;
    WORD machine = 0;
    unsigned redirected = 0;
};

Result Redirect(HANDLE process, const std::string& module, const std::string& absolutePath);

}
