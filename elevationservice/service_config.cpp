#include "service_internal.h"
#include "common/setup/elevation_runtime_policy.h"

namespace ce::elevation {

DWORD RestoreConfig() {
    const std::filesystem::path folder = ce::startup::ApplicationFolderForServiceExecutable(ExecutablePath());
    if (folder.empty())
        return ERROR_BAD_PATHNAME;
    return CreateDefaultConfigInFolder(folder.wstring());
}

}
