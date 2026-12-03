#pragma once

#include <windows.h>

#include <string>

namespace ce::frontend {

bool IsProcessElevated();

struct OpenResult {
    bool opened = false;
    std::string description;
};

OpenResult OpenForDesktopUser(const std::wstring& path);

}
