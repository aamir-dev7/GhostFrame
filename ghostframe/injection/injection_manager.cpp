#include "injection_internal.h"
#include "common/platform/thread_label.h"
#include "common/platform/startup_launch_control.h"

void InjectionManager::RescanExistingProcesses() {
    ScanExistingProcesses();
}

bool InjectionManager::IsWhitelisted(DWORD pid, const std::string& processName) {
    std::lock_guard<std::mutex> configLock(configMutex);

    std::string processPath;
    if (config.hasProcessPathSelectors && pid != 0)
        processPath = GetProcessPathFromPID(pid);
    const ProcessTargetIdentity identity{processName, processPath};

    if (const ApplicationProfile* profile =
            FindApplicationProfileForProcessIdentity(config.applicationProfiles, identity)) {
        return profile->injectionMode != ApplicationInjectionMode::kNone;
    }

    if (config.gameWhitelist.empty() && config.overlayWhitelist.empty()) {
        return false;
    }

    for (const auto& entry : config.gameWhitelist) {
        if (!entry.HasProcess())
            continue;

        if (MatchesProcessTarget(entry, identity)) {
            LogInfo("[WMI] Whitelist match: %s path=%s matches %s", processName.c_str(),
                    processPath.empty() ? "<unknown>" : processPath.c_str(), entry.pattern.c_str());
            return true;
        }
    }

    for (const auto& entry : config.overlayWhitelist) {
        if (!entry.HasProcess())
            continue;

        if (MatchesProcessTarget(entry, identity)) {
            LogInfo("[WMI] Overlay target match: %s path=%s matches %s", processName.c_str(),
                    processPath.empty() ? "<unknown>" : processPath.c_str(), entry.pattern.c_str());
            return true;
        }
    }
    return false;
}

bool InjectionManager::IsAlreadyInjected(DWORD pid) {
    std::lock_guard<std::mutex> lock(injectMutex);
    return IsAlreadyInjectedLocked(pid);
}

bool InjectionManager::IsAlreadyInjectedLocked(DWORD pid) {

    for (const auto& p : injectedProcesses) {
        if (p.pid == pid)
            return true;
    }

    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
    if (!hProcess)
        return false;

    bool found = false;
    std::vector<HMODULE> hMods;
    const bool modulesEnumerated = ce::EnumerateProcessModules(hProcess, hMods);
    if (modulesEnumerated) {
        for (size_t i = 0; i < hMods.size(); i++) {
            char szModName[MAX_PATH];
            if (GetModuleFileNameExA(hProcess, hMods[i], szModName, sizeof(szModName))) {
                const char* baseName = strrchr(szModName, '\\');
                baseName = baseName ? baseName + 1 : szModName;
                if (_stricmp(baseName, "ghostframe_hook_x64.dll") == 0 ||
                    _stricmp(baseName, "ghostframe_hook_x86.dll") == 0) {
                    found = true;
                    break;
                }
            }
        }
    } else {
        wchar_t dormantEventName[64] = {};
        GenerateInjectDormantEventName(dormantEventName, _countof(dormantEventName), pid);
        HANDLE dormantEvent = OpenEventW(SYNCHRONIZE, FALSE, dormantEventName);
        if (dormantEvent) {
            found = true;
            CloseHandle(dormantEvent);
            LogInfo("[InjectLifecycle] Resident marker found for PID %lu after module enumeration failed",
                    static_cast<unsigned long>(pid));
        }
    }
    if (found) {
        char processPath[MAX_PATH] = {};
        DWORD processPathLength = _countof(processPath);
        std::string processName = "retained hook";
        if (QueryFullProcessImageNameA(hProcess, 0, processPath, &processPathLength)) {
            const char* base = strrchr(processPath, '\\');
            processName = base ? base + 1 : processPath;
        }
        InjectedProcess resident;
        resident.pid = pid;
        resident.creationOnly = ce::startup_launch::HasRole(pid);
        resident.name = processName;
        resident.hProcess = hProcess;
        resident.remoteMemory = nullptr;
        resident.injectionThread = nullptr;
        CreateTargetReactivationEvents(pid, true, true, &resident.reactivateEvent, &resident.vulkanReactivateEvent);
        injectedProcesses.push_back(resident);
        LogInfo("[InjectLifecycle] Adopted resident hook in %s (PID: %lu) for host reconnection",
                processName.c_str(), static_cast<unsigned long>(pid));
    } else {
        CloseHandle(hProcess);
    }
    return found;
}

bool InjectionManager::IsAlreadyPendingLocked(DWORD pid) {
    return std::any_of(pendingInjections.begin(), pendingInjections.end(),
                       [pid](const PendingInjection& pending) { return pending.pid == pid; });
}

void InjectionManager::Update() {
    ServiceEtwFallback();
    ServiceWmiFallbackRequest();
    if (startupLaunchScanPending.exchange(false, std::memory_order_acq_rel)) ScanStartupLaunchHosts();
    ServiceStartupLaunchHosts();
    std::lock_guard<std::mutex> lock(injectMutex);

    for (auto it = injectedProcesses.begin(); it != injectedProcesses.end();) {
        const bool apc = it->apcLoad != nullptr;
        ce::loader_init_apc::LoadResult apcResult;
        if (apc)
            apcResult = it->apcLoad->ReadResult();
        if (apc ? apcResult.state == ce::loader_init_apc::LoadState::Pending
                : (!it->injectionThread || WaitForSingleObject(it->injectionThread, 0) != WAIT_OBJECT_0)) {
            ++it;
            continue;
        }

        DWORD loadResult = 0;
        const bool loaded = apc ? apcResult.state == ce::loader_init_apc::LoadState::Loaded
                                : GetExitCodeThread(it->injectionThread, &loadResult) && loadResult != 0;
        if (it->injectionThread)
            CloseHandle(it->injectionThread);
        it->injectionThread = nullptr;
        it->apcLoad.reset();
        if (it->remoteMemory) {
            VirtualFreeEx(it->hProcess, it->remoteMemory, 0, MEM_RELEASE);
            it->remoteMemory = nullptr;
        }
        if (loaded) {
            LogInfo("[Inject] Pending %s LoadLibrary completed for %s (PID: %lu)", apc ? "APC" : "remote", it->name.c_str(),
                    static_cast<unsigned long>(it->pid));
            ++it;
            continue;
        }

        LogError("[Inject] Pending %s LoadLibrary failed for %s (PID: %lu, result=0x%08lX error=%lu); clearing pending injection",
                 apc ? "APC" : "remote", it->name.c_str(), static_cast<unsigned long>(it->pid),
                 static_cast<unsigned long>(loadResult), static_cast<unsigned long>(apcResult.error));
        failedInjections.push_back({it->pid, GetTickCount64()});
        CloseTargetReactivationEvents(&it->reactivateEvent, &it->vulkanReactivateEvent);
        if (it->startupRole) CloseHandle(it->startupRole);
        if (it->startupActive) CloseHandle(it->startupActive);
        CloseHandle(it->hProcess);
        it = injectedProcesses.erase(it);
    }

    injectedProcesses.erase(
        std::remove_if(injectedProcesses.begin(), injectedProcesses.end(),
                       [this](const InjectedProcess& p) {
                           DWORD exitCode;
                           if (GetExitCodeProcess(p.hProcess, &exitCode) && exitCode != STILL_ACTIVE) {
                               NoteTrackedProcessExitLocked(p.pid, p.name, exitCode);
                               if (p.injectionThread)
                                   CloseHandle(p.injectionThread);
                               if (p.reactivateEvent)
                                   CloseHandle(p.reactivateEvent);
                               if (p.vulkanReactivateEvent)
                                   CloseHandle(p.vulkanReactivateEvent);
                               if (p.startupRole) CloseHandle(p.startupRole);
                               if (p.startupActive) CloseHandle(p.startupActive);
                               CloseHandle(p.hProcess);
                               return true;
                           }
                           return false;
                       }),
        injectedProcesses.end());

    uint64_t now = GetTickCount64();
    ServicePendingWerDumpAdoptionsLocked(now);
    failedInjections.erase(std::remove_if(failedInjections.begin(), failedInjections.end(),
                                          [now](const FailedInjection& f) { return (now - f.timestamp) > 30000; }),
                           failedInjections.end());

    ReapCompletedDelayedInjectionThreadsLocked();

    auto it = pendingInjections.begin();
    while (it != pendingInjections.end()) {
        if (now >= it->injectTime) {
            DWORD pid = it->pid;
            std::string name = it->name;

            if (!IsWhitelisted(pid, name)) {
                LogInfo("[%s] Skipping deferred injection for %s (PID: %lu) - no longer whitelisted",
                        it->source.c_str(), name.c_str(), (unsigned long)pid);
            } else if (ce::injection_policy::ShouldLaunchPendingInjection(true, IsAlreadyInjectedLocked(pid),
                                                                          IsRecentlyFailedLocked(pid))) {
                LogInfo("[%s] Launching deferred injection thread for %s (PID: %lu)", it->source.c_str(), name.c_str(),
                        (unsigned long)pid);
                LaunchDelayedInjectionThread(pid, name, it->source.c_str());
            }
            it = pendingInjections.erase(it);
        } else {
            ++it;
        }
    }
}

void InjectionManager::HandlePolledProcessStart(DWORD pid, const std::string& imageName) {
    if (AttachStartupLaunchHost(pid, imageName)) return;
    if (TerminateNgxUpdaterIfDisabled(pid, imageName, "ProcessPoll")) {
        return;
    }
    if (!IsWhitelisted(pid, imageName)) {
        return;
    }
    LogInfo("[ProcessPoll] Process start received for %s (PID: %lu)", imageName.c_str(),
            static_cast<unsigned long>(pid));
    LaunchDelayedInjectionThread(pid, imageName, "ProcessPoll");
}

HRESULT InjectionManager::StartPolledWmiFallback(HRESULT reason, const char* failurePhase) {
    LogWarn(
        "[Inject] Event-driven Win32_ProcessStartTrace subscription failed %s (hr=0x%08lX); falling back to the "
        "native process-start poll (CE is not elevated, which is the usual cause)",
        failurePhase ? failurePhase : "", static_cast<unsigned long>(reason));

    if (processStartPoller.IsRunning()) {
        return S_OK;
    }
    const bool started = processStartPoller.Start(
        [this](DWORD pid, const std::string& imageName) { HandlePolledProcessStart(pid, imageName); },
        ce::process_start::kDefaultPollIntervalMs);
    if (!started) {
        LogError("[Inject] Native process-start poll could not start; no process-start notifications are active");
        return E_FAIL;
    }
    return S_OK;
}

bool InjectionManager::RequestWmiFallback(HRESULT reason) {
    wmiFallbackReason.store(reason, std::memory_order_relaxed);
    WmiSubscriptionState state = wmiSubscriptionState.load(std::memory_order_acquire);
    while (state == WmiSubscriptionState::kRealtimeSubscribing ||
           state == WmiSubscriptionState::kRealtimeActive) {
        if (wmiSubscriptionState.compare_exchange_weak(state, WmiSubscriptionState::kFallbackRequested,
                                                       std::memory_order_release,
                                                       std::memory_order_acquire)) {
            return true;
        }
    }
    return false;
}

void InjectionManager::ServiceWmiFallbackRequest() {
    WmiSubscriptionState expected = WmiSubscriptionState::kFallbackRequested;
    if (!wmiSubscriptionState.compare_exchange_strong(expected, WmiSubscriptionState::kFallbackActive,
                                                      std::memory_order_acq_rel,
                                                      std::memory_order_acquire)) {
        return;
    }
    if (IsShuttingDown()) {
        wmiSubscriptionState.store(WmiSubscriptionState::kStopped, std::memory_order_release);
        return;
    }
    const HRESULT reason = wmiFallbackReason.load(std::memory_order_relaxed);
    const HRESULT fallbackHr = StartPolledWmiFallback(reason, "asynchronously");
    if (FAILED(fallbackHr)) {
        wmiSubscriptionState.store(WmiSubscriptionState::kStopped, std::memory_order_release);
        LogError("[Inject] Asynchronous WMI process-start fallback failed (hr=0x%08lX)",
                 static_cast<unsigned long>(fallbackHr));
        return;
    }

    ScanExistingProcesses();
}

bool InjectionManager::InitializeWMI() {
    HRESULT hres;
    const int64_t initStartUs = Log_GetQpcUs();
    int64_t coInitUs = 0;
    int64_t securityUs = 0;
    int64_t locatorUs = 0;
    int64_t connectUs = 0;
    int64_t proxyBlanketUs = 0;
    int64_t sinkSetupUs = 0;
    int64_t notificationUs = 0;

    int64_t phaseStartUs = Log_GetQpcUs();
    hres = CoInitializeEx(0, COINIT_MULTITHREADED);
    coInitUs = Log_GetQpcUs() - phaseStartUs;
    if (FAILED(hres)) {
        LogInfo("[StartupPerf] InitializeWMI failed at CoInitializeEx after %.3f ms (hr=0x%lX)", QpcDeltaToMs(coInitUs),
                (unsigned long)hres);
        LogError("Failed to initialize COM library. Error code = 0x%lX", hres);
        return false;
    }
    wmiCoInitNeedsUninitialize = true;

    phaseStartUs = Log_GetQpcUs();
    hres = ownsProcess_ ? CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
                                               RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL)
                        : S_OK;
    securityUs = Log_GetQpcUs() - phaseStartUs;

    if (FAILED(hres) && hres != RPC_E_TOO_LATE) {
        LogInfo("[StartupPerf] InitializeWMI failed at CoInitializeSecurity after %.3f ms (hr=0x%lX)",
                QpcDeltaToMs(securityUs), (unsigned long)hres);
        LogError("Failed to initialize security. Error code = 0x%lX", hres);
        return false;
    }

    phaseStartUs = Log_GetQpcUs();
    hres = CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (LPVOID*)&pLoc);
    locatorUs = Log_GetQpcUs() - phaseStartUs;

    if (FAILED(hres)) {
        LogInfo("[StartupPerf] InitializeWMI failed at CoCreateInstance after %.3f ms (hr=0x%lX)",
                QpcDeltaToMs(locatorUs), (unsigned long)hres);
        LogError("Failed to create IWbemLocator object. Err: 0x%lX", hres);
        return false;
    }

    phaseStartUs = Log_GetQpcUs();
    const BstrGuard namespaceName(L"ROOT\\CIMV2");
    if (!namespaceName.valid()) {
        LogError("Failed to allocate WMI namespace BSTR");
        pLoc->Release();
        pLoc = nullptr;
        return false;
    }

    hres = pLoc->ConnectServer(namespaceName,
                               NULL,
                               NULL,
                               0,
                               NULL,
                               0,
                               0,
                               &pSvc
    );
    connectUs = Log_GetQpcUs() - phaseStartUs;

    if (FAILED(hres)) {
        LogInfo("[StartupPerf] InitializeWMI failed at ConnectServer after %.3f ms (hr=0x%lX)", QpcDeltaToMs(connectUs),
                (unsigned long)hres);
        LogError("Could not connect. Error code = 0x%lX", hres);
        pLoc->Release();
        pLoc = nullptr;
        return false;
    }

    phaseStartUs = Log_GetQpcUs();
    hres = CoSetProxyBlanket(pSvc,
                             RPC_C_AUTHN_WINNT,
                             RPC_C_AUTHZ_NONE,
                             NULL,
                             RPC_C_AUTHN_LEVEL_CALL,
                             RPC_C_IMP_LEVEL_IMPERSONATE,
                             NULL,
                             EOAC_NONE
    );
    proxyBlanketUs = Log_GetQpcUs() - phaseStartUs;

    if (FAILED(hres)) {
        LogInfo("[StartupPerf] InitializeWMI failed at CoSetProxyBlanket after %.3f ms (hr=0x%lX)",
                QpcDeltaToMs(proxyBlanketUs), (unsigned long)hres);
        LogError("Could not set proxy blanket. Error code = 0x%lX", hres);
        pSvc->Release();
        pSvc = nullptr;
        pLoc->Release();
        pLoc = nullptr;
        return false;
    }

    phaseStartUs = Log_GetQpcUs();
    hres = CoCreateInstance(CLSID_UnsecuredApartment, NULL, CLSCTX_LOCAL_SERVER, IID_IUnsecuredApartment,
                            (void**)&pUnsecApp);
    if (FAILED(hres)) {
        LogError("Failed to create UnsecuredApartment: 0x%lX", hres);
    }

    pSink = new ProcessEventSink(this);
    pSink->AddRef();

    if (pUnsecApp) {
        hres = pUnsecApp->CreateObjectStub(pSink, (IUnknown**)&pStubSink);
        if (FAILED(hres)) {
            LogError("CreateObjectStub failed: 0x%lX", hres);
            pStubSink = pSink;
            pStubSink->AddRef();
        }
    } else {
        pStubSink = pSink;
        pStubSink->AddRef();
    }
    sinkSetupUs = Log_GetQpcUs() - phaseStartUs;

    phaseStartUs = Log_GetQpcUs();
    const BstrGuard queryLanguage(L"WQL");
    const BstrGuard realtimeQuery(ce::injection_policy::kRealtimeProcessStartQuery);
    if (!queryLanguage.valid() || !realtimeQuery.valid()) {
        LogError("Failed to allocate WMI query BSTR");
        return false;
    }

    wmiSubscriptionState.store(WmiSubscriptionState::kRealtimeSubscribing, std::memory_order_release);
    const HRESULT realtimeHr =
        pSvc->ExecNotificationQueryAsync(queryLanguage, realtimeQuery, WBEM_FLAG_SEND_STATUS, NULL, pStubSink);
    hres = realtimeHr;
    const char* notificationMode = "Win32_ProcessStartTrace";
    bool startFallbackNow = false;
    HRESULT fallbackReason = realtimeHr;
    if (FAILED(realtimeHr)) {
        wmiFallbackReason.store(realtimeHr, std::memory_order_relaxed);
        WmiSubscriptionState state = wmiSubscriptionState.load(std::memory_order_acquire);
        while (state == WmiSubscriptionState::kRealtimeSubscribing ||
               state == WmiSubscriptionState::kFallbackRequested) {
            if (wmiSubscriptionState.compare_exchange_weak(state, WmiSubscriptionState::kFallbackActive,
                                                           std::memory_order_acq_rel,
                                                           std::memory_order_acquire)) {
                startFallbackNow = true;
                break;
            }
        }
    } else {
        WmiSubscriptionState expected = WmiSubscriptionState::kRealtimeSubscribing;
        if (!wmiSubscriptionState.compare_exchange_strong(expected, WmiSubscriptionState::kRealtimeActive,
                                                          std::memory_order_acq_rel,
                                                          std::memory_order_acquire) &&
            expected == WmiSubscriptionState::kFallbackRequested) {
            fallbackReason = wmiFallbackReason.load(std::memory_order_relaxed);
            WmiSubscriptionState pending = WmiSubscriptionState::kFallbackRequested;
            startFallbackNow = wmiSubscriptionState.compare_exchange_strong(
                pending, WmiSubscriptionState::kFallbackActive, std::memory_order_acq_rel,
                std::memory_order_acquire);
        }
    }
    if (startFallbackNow) {
        hres = StartPolledWmiFallback(fallbackReason, "immediately");
        notificationMode = "__InstanceCreationEvent fallback";
        if (FAILED(hres)) {
            wmiSubscriptionState.store(WmiSubscriptionState::kStopped, std::memory_order_release);
        }
    }
    notificationUs = Log_GetQpcUs() - phaseStartUs;

    if (FAILED(hres)) {
        LogInfo("[StartupPerf] InitializeWMI failed at ExecNotificationQueryAsync after %.3f ms (hr=0x%lX)",
                QpcDeltaToMs(notificationUs), (unsigned long)hres);
        LogError("ExecNotificationQueryAsync failed. Error code = 0x%lX", hres);
        return false;
    }

    LogInfo(
        "[StartupPerf] InitializeWMI: CoInitializeEx=%.3f ms, CoInitializeSecurity=%.3f ms, "
        "CoCreateInstance=%.3f ms, ConnectServer=%.3f ms, CoSetProxyBlanket=%.3f ms, SinkSetup=%.3f ms, "
        "NotificationQuery=%.3f ms, mode=%s, total=%.3f ms",
        QpcDeltaToMs(coInitUs), QpcDeltaToMs(securityUs), QpcDeltaToMs(locatorUs), QpcDeltaToMs(connectUs),
        QpcDeltaToMs(proxyBlanketUs), QpcDeltaToMs(sinkSetupUs), QpcDeltaToMs(notificationUs),
        notificationMode,
        QpcDeltaToMs(Log_GetQpcUs() - initStartUs));
    LogInfo("WMI Event Sink Initialized (%s)", notificationMode);
    return true;
}

void InjectionManager::ShutdownWMI() {
    processStartPoller.Stop();

    wmiSubscriptionState.store(WmiSubscriptionState::kStopped, std::memory_order_release);
    if (pSink) {
        pSink->MarkDoneAndDrain();
    }

    if (pSvc) {
        if (pStubSink) {
            const HRESULT cancelHr = pSvc->CancelAsyncCall(pStubSink);
            if (FAILED(cancelHr) && cancelHr != static_cast<HRESULT>(WBEM_E_NOT_FOUND)) {
                LogWarn("[Inject] WMI CancelAsyncCall failed during shutdown: 0x%08lX",
                        static_cast<unsigned long>(cancelHr));
            }
        }
        pSvc->Release();
        pSvc = nullptr;
    }
    if (pStubSink) {
        pStubSink->Release();
        pStubSink = nullptr;
    }
    if (pSink) {
        pSink->Release();
        pSink = nullptr;
    }
    if (pUnsecApp) {
        pUnsecApp->Release();
        pUnsecApp = nullptr;
    }
    if (pLoc) {
        pLoc->Release();
        pLoc = nullptr;
    }
    if (wmiCoInitNeedsUninitialize) {
        CoUninitialize();
        wmiCoInitNeedsUninitialize = false;
    }
}

bool InjectionManager::IsRecentlyFailed(DWORD pid) {
    std::lock_guard<std::mutex> lock(injectMutex);
    return IsRecentlyFailedLocked(pid);
}

void InjectionManager::ReapCompletedDelayedInjectionThreadsLocked() {
    std::lock_guard<std::mutex> threadLock(threadListMutex);
    for (auto it = delayedInjectionThreads.begin(); it != delayedInjectionThreads.end();) {
        if (!it->joinable()) {
            it = delayedInjectionThreads.erase(it);
            continue;
        }

        HANDLE existingThreadHandle = ce::Win32ThreadHandle(*it);
        if (WaitForSingleObject(existingThreadHandle, 0) == WAIT_OBJECT_0) {
            it->join();
            it = delayedInjectionThreads.erase(it);
        } else {
            ++it;
        }
    }
}

void InjectionManager::LaunchDelayedInjectionThread(DWORD pid, const std::string& name, const char* sourceTag) {
    std::string source = sourceTag ? sourceTag : "Inject";
    if (RefuseRuntimeProcess(pid, name, source.c_str())) {
        return;
    }
    std::lock_guard<std::mutex> threadLock(threadListMutex);
    if (IsShuttingDown()) {
        LogInfo("[%s] Skipping delayed injection launch during shutdown for %s (PID: %lu)", source.c_str(),
                name.c_str(), static_cast<unsigned long>(pid));
        return;
    }
    if (!delayedInjectionPids.insert(pid).second) {
        LogInfo("[%s] Injection worker already active for %s (PID: %lu); coalescing duplicate discovery",
                source.c_str(), name.c_str(), static_cast<unsigned long>(pid));
        return;
    }
    SweepRunningNgxUpdatersIfDisabled("TargetLaunchSweep");

    try {
        delayedInjectionThreads.emplace_back([this, pid, name, source, logSink = ce::log::CurrentSink()]() {
            ce::log::SinkScope threadLog(logSink);
            ce::platform::NameCurrentThread("CE inject delayed");
            CE_SCOPE_EXIT({
                std::lock_guard<std::mutex> completedLock(threadListMutex);
                delayedInjectionPids.erase(pid);
            });
            try {
                LogInfo("[%s] %s (PID: %lu) - Waiting for graphics API initialization before injection...",
                        source.c_str(), name.c_str(), (unsigned long)pid);

                bool ready = false;
                bool d3d12Loaded = false;
                bool modulesEnumerated = false;
                unsigned long moduleEnumError = 0;
                bool loggedModuleEnumFailure = false;
                int waitMs = 0;
                for (int i = 0; i < 300 && !ready; i++) {
                    if (IsShuttingDown()) {
                        LogInfo("[%s] %s (PID: %lu) - Shutdown requested, aborting delayed injection", source.c_str(),
                                name.c_str(), (unsigned long)pid);
                        return;
                    }

                    HANDLE hProcess =
                        OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
                    if (!hProcess) {
                        LogInfo("[%s] %s (PID: %lu) - Process exited before injection (OpenProcess failed, error=%lu)",
                                source.c_str(), name.c_str(), (unsigned long)pid, (unsigned long)GetLastError());
                        return;
                    }

                    DWORD exitCode = 0;
                    if (GetExitCodeProcess(hProcess, &exitCode) && exitCode != STILL_ACTIVE) {
                        CloseHandle(hProcess);
                        LogInfo("[%s] %s (PID: %lu) - Process exited before injection (exit code=%lu)", source.c_str(),
                                name.c_str(), (unsigned long)pid, (unsigned long)exitCode);
                        return;
                    }

                    if (!d3d12Loaded) {
                        std::vector<HMODULE> hMods;
                        if (ce::EnumerateProcessModules(hProcess, hMods)) {
                            modulesEnumerated = true;
                            for (size_t j = 0; j < hMods.size(); j++) {
                                char szModName[MAX_PATH];
                                if (GetModuleFileNameExA(hProcess, hMods[j], szModName, sizeof(szModName))) {
                                    if (strstr(szModName, "d3d12.dll")) {
                                        d3d12Loaded = true;
                                        LogInfo(
                                            "[%s] %s (PID: %lu) - D3D12.dll detected, injecting without fixed delay...",
                                            source.c_str(), name.c_str(), (unsigned long)pid);
                                        break;
                                    }
                                }
                            }
                        } else {
                            DWORD err = GetLastError();
                            moduleEnumError = err;
                            if (err == ERROR_PARTIAL_COPY) {
                                ready = true;
                            } else if (err == ERROR_ACCESS_DENIED && i < 3) {
                                CloseHandle(hProcess);
                                Sleep(20);
                                waitMs += 20;
                                continue;
                            }
                            if (!loggedModuleEnumFailure) {
                                LogInfo(
                                    "[%s] %s (PID: %lu) - EnumProcessModules returned error=%lu; %s",
                                    source.c_str(), name.c_str(), (unsigned long)pid, (unsigned long)err,
                                    ready ? "injecting immediately during early loader init"
                                          : "injecting anyway, with no D3D12 evidence recorded");
                                loggedModuleEnumFailure = true;
                            }
                        }
                    }
                    CloseHandle(hProcess);

                    if (ce::injection_policy::ShouldInjectAfterGraphicsProbe(d3d12Loaded)) {
                        ready = true;
                    }

                    if (!ready) {
                        Sleep(100);
                        waitMs += 100;
                    }
                }

                LogInfo("[%s] %s (PID: %lu) - Wait loop exited (ready=%d, d3d12=%d, waitMs=%d), attempting injection",
                        source.c_str(), name.c_str(), (unsigned long)pid, (int)ready, (int)d3d12Loaded, waitMs);

                std::lock_guard<std::mutex> lock(injectMutex);
                if (!IsWhitelisted(pid, name)) {
                    LogInfo("[%s] %s (PID: %lu) - No longer whitelisted, skipping injection", source.c_str(),
                            name.c_str(), (unsigned long)pid);
                } else if (!IsAlreadyInjectedLocked(pid) && !IsRecentlyFailedLocked(pid)) {
                    LogInfo("[%s] %s (PID: %lu) - Injecting (%s, waited %d ms)", source.c_str(), name.c_str(),
                            (unsigned long)pid,
                            ce::injection_policy::GraphicsProbeLabel(d3d12Loaded, modulesEnumerated, moduleEnumError),
                            waitMs);
                    if (Inject(pid, name)) {
                        LogInfo("[%s] Injection request accepted.", source.c_str());
                    } else {
                        LogError("[%s] Injection failed.", source.c_str());
                        if (failedInjections.size() >= 1024) {
                            failedInjections.erase(failedInjections.begin());
                        }
                        failedInjections.push_back({pid, GetTickCount64()});
                    }
                } else {
                    LogInfo("[%s] %s (PID: %lu) - Already injected or recently failed, skipping", source.c_str(),
                            name.c_str(), (unsigned long)pid);
                }
            } catch (const std::exception& e) {
                LogError("[%s] Delayed injection thread exception for PID %lu: %s", source.c_str(), (unsigned long)pid,
                         e.what());
            } catch (...) {
                LogError("[%s] Delayed injection thread unknown exception for PID %lu", source.c_str(),
                         (unsigned long)pid);
            }
        });
    } catch (const std::system_error& error) {
        delayedInjectionPids.erase(pid);
        LogError("[%s] Failed to create delayed injection thread for %s (PID: %lu): %s", source.c_str(), name.c_str(),
                 static_cast<unsigned long>(pid), error.what());
    }
}

bool InjectionManager::IsRecentlyFailedLocked(DWORD pid) {
    for (const auto& fail : failedInjections) {
        if (fail.pid == pid)
            return true;
    }
    return false;
}
