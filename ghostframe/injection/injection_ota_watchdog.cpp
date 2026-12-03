#include "injection_internal.h"

#include <tlhelp32.h>

#include "common/config/config.h"
#include "common/logging/logging.h"
#include "common/platform/process_parent.h"
#include "common/platform/utf8.h"

namespace {

struct UpdaterParent {
    DWORD pid = 0;
    std::string name;
};

UpdaterParent QueryUpdaterParent(HANDLE updater) {
    UpdaterParent parent;
    if (!ce::process_parent::QueryParentProcessId(updater, &parent.pid) || parent.pid == 0)
        return parent;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent.pid);
    if (!process)
        return parent;
    if (ce::process_parent::ParentPredatesChild(ce::process_parent::CreationTime(process),
                                                ce::process_parent::CreationTime(updater))) {
        const std::wstring name = ce::process_parent::ImageBaseName(process);
        if (!name.empty())
            parent.name = ce::process_start::ExtractFileName(name.c_str());
    }
    CloseHandle(process);
    return parent;
}

}

void InjectionManager::SetNgxOtaModeQuery(NgxOtaModeQuery query) {
    std::lock_guard<std::mutex> lock(configMutex);
    ngxOtaModeQuery = std::move(query);
}

bool InjectionManager::IsNgxOtaDisabled() {
    return false;
}

bool InjectionManager::TerminateNgxUpdaterIfDisabled(DWORD, const std::string&, const char*) {
    return false;
}

void InjectionManager::SweepRunningNgxUpdatersIfDisabled(const char*) {}
