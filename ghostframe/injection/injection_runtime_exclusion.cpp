#include "injection_internal.h"

#include "common/logging/log_meter.h"
#include "common/platform/runtime_process_identity.h"

bool InjectionManager::RefuseRuntimeProcess(DWORD pid, const std::string& name, const char* stage) {
    namespace ri = ce::runtime_identity;
    const char* reason = ce::injection_policy::RuntimeTargetRefusalReason(pid == GetCurrentProcessId(),
                                                                          ri::ClassifyAgainstRegisteredHost(pid));
    if (!reason)
        return false;
    static ce::log_meter::ChangeGate refusalLog;
    if (const auto verdict = refusalLog.Observe(pid)) {
        LogWarn("[Inject] Refusing to inject into %s (PID: %lu) at %s: it is %s%s", name.c_str(),
                static_cast<unsigned long>(pid), stage ? stage : "?", reason,
                verdict.suppressed != 0 ? " (repeat refusals suppressed)" : "");
    }
    return true;
}
