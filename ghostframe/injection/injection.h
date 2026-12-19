#pragma once

#include <windows.h>

#include "common/config/config.h"
#include "common/logging/logging.h"
#include "process_start_poll.h"
#include "process_start_etw.h"
#include "common/platform/loader_init_apc_load.h"
#include <wbemidl.h>
#include <atomic>
#include <comdef.h>
#include <condition_variable>
#include <functional>
#include <list>
#include <map>
#include <thread>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

struct InjectionEnvironment {
  std::wstring packageDir;
  bool ownsProcess = true;
};

class InjectionManager {
public:
  InjectionManager(const AppConfig &config);
  InjectionManager(const AppConfig &config, InjectionEnvironment environment);
  ~InjectionManager();

  bool StartMonitoring();

  void Update();

  void UpdateConfig(const AppConfig &newConfig);
  void RescanExistingProcesses();

  bool InitializeWMI();
  void ShutdownWMI();

  void Eject(DWORD pid);

  void EjectAll();

  bool HasActiveInjections() const;
  bool HasPendingInjections();

  bool Inject(DWORD pid, const std::string &processName);

  bool InjectEarly(DWORD pid, HANDLE hMainThread);

  void SetOnInjectCallback(std::function<void(DWORD, const std::string &)> callback);

  using NgxOtaModeQuery = std::function<uint8_t()>;
  void SetNgxOtaModeQuery(NgxOtaModeQuery query);
  bool IsNgxOtaDisabled();
  bool TerminateNgxUpdaterIfDisabled(DWORD pid, const std::string &imageName,
                                    const char *sourceTag);
  void SweepRunningNgxUpdatersIfDisabled(const char *reason);

  bool ValidateDllSecurity(const std::wstring &dllPath);
  // True when the DLL byte-matches the SHA-256 the installer recorded in
  // GhostFrame_install.manifest. Used to accept unsigned payload DLLs in
  // production builds instead of disabling injection entirely.
  bool VerifyInstalledDllDigest(const std::wstring &dllPath);
  bool VerifyDLLSignature(
      const std::wstring &dllPath,
      bool logFailures = true);

  class ProcessEventSink : public IWbemObjectSink {
    LONG m_lRef;
    bool bDone;
    uint32_t activeCallbacks;
    std::mutex callbackMutex;
    std::condition_variable callbacksDrained;
    InjectionManager *pManager;
    std::shared_ptr<ce::log::Sink> logSink;

  public:
    ProcessEventSink(InjectionManager *manager)
        : m_lRef(0), bDone(false), activeCallbacks(0), pManager(manager), logSink(ce::log::CurrentSink()) {}
    virtual ~ProcessEventSink() { MarkDoneAndDrain(); }

    bool EnterCallback();
    void LeaveCallback();
    void MarkDoneAndDrain();

    virtual ULONG STDMETHODCALLTYPE AddRef();
    virtual ULONG STDMETHODCALLTYPE Release();
    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv);
    virtual HRESULT STDMETHODCALLTYPE Indicate(LONG lObjectCount,
                                               IWbemClassObject __RPC_FAR *
                                                   __RPC_FAR * apObjArray);
    virtual HRESULT STDMETHODCALLTYPE
    SetStatus(LONG lFlags, HRESULT hResult, BSTR strParam,
              IWbemClassObject __RPC_FAR *pObjParam);
  };

private:
  AppConfig config;
  mutable std::mutex configMutex;
  std::wstring packageDir_;
  bool ownsProcess_ = true;
  std::wstring hookDllPathX64W;
  std::wstring hookDllPathX86W;
  std::string hookDllPathX64;
  std::string hookDllPathX86;

  struct InjectedProcess {
    DWORD pid = 0;
    std::string name;
    HANDLE hProcess = nullptr;
    LPVOID remoteMemory = nullptr;
    HANDLE injectionThread = nullptr;
    std::shared_ptr<ce::loader_init_apc::LoadRequest> apcLoad;
    HANDLE reactivateEvent = nullptr;
    HANDLE vulkanReactivateEvent = nullptr;
    bool creationOnly = false;
    HANDLE startupRole = nullptr;
    HANDLE startupActive = nullptr;
  };

  mutable std::vector<InjectedProcess> injectedProcesses;

  bool InjectImpl(DWORD pid, const std::string& processName, bool creationOnly);
  void ScanStartupLaunchHosts();
  bool AttachStartupLaunchHost(DWORD pid, const std::string& name);
  void ServiceStartupLaunchHosts();
  void DetachStartupLaunchHosts(const char* reason);
  std::map<DWORD, std::string> pendingStartupLaunchHosts;

  struct FailedInjection {
    DWORD pid;
    uint64_t timestamp;
  };

  struct PendingInjection {
    DWORD pid;
    std::string name;
    std::string source;
    uint64_t injectTime;
  };

  struct PendingWerDumpAdoption {
    DWORD pid = 0;
    std::string name;
    DWORD exitCode = 0;
    uint64_t firstAttemptMs = 0;
  };

  std::vector<FailedInjection> failedInjections;
  std::vector<PendingInjection> pendingInjections;
  std::vector<PendingWerDumpAdoption> pendingWerDumpAdoptions;

  enum class WmiSubscriptionState : uint8_t {
    kInactive,
    kRealtimeSubscribing,
    kRealtimeActive,
    kFallbackRequested,
    kFallbackActive,
    kStopped,
  };

  IWbemServices *pSvc = nullptr;
  IWbemLocator *pLoc = nullptr;
  IUnsecuredApartment *pUnsecApp = nullptr;
  ProcessEventSink *pSink = nullptr;
  IWbemObjectSink *pStubSink = nullptr;
  bool wmiCoInitNeedsUninitialize = false;
  std::atomic<WmiSubscriptionState> wmiSubscriptionState{
      WmiSubscriptionState::kInactive};
  std::atomic<HRESULT> wmiFallbackReason{S_OK};
  ce::process_start::EtwMonitor processStartEtwMonitor;
  bool etwMonitoringSelected = false;
  ce::process_start::Poller processStartPoller;
  std::mutex monitoringMutex;
  bool monitoringStarted = false;
  bool monitoringInitialized = false;
  std::atomic<bool> startupLaunchScanPending{false};

  void ScanExistingProcesses();
  HRESULT StartPolledWmiFallback(HRESULT reason, const char *failurePhase);
  void HandlePolledProcessStart(DWORD pid, const std::string &imageName);
  void HandleEtwProcessStart(DWORD pid, const std::string &imageName);
  bool RequestWmiFallback(HRESULT reason);
  void ServiceWmiFallbackRequest();
  void ServiceEtwFallback();
  void EjectWithDeadline(DWORD pid, ULONGLONG deadline);
  void LaunchDelayedInjectionThread(DWORD pid, const std::string &name,
                                    const char *sourceTag);
  void ReapCompletedDelayedInjectionThreadsLocked();
  bool IsWhitelisted(DWORD pid, const std::string &processName);
  bool RefuseRuntimeProcess(DWORD pid, const std::string &name,
                            const char *stage);
  bool IsAlreadyInjected(DWORD pid);
  bool IsAlreadyInjectedLocked(DWORD pid);
  bool IsAlreadyPendingLocked(DWORD pid);
  bool IsRecentlyFailed(DWORD pid);
  bool IsRecentlyFailedLocked(DWORD pid);
  void NoteTrackedProcessExitLocked(DWORD pid, const std::string &name,
                                    DWORD exitCode);
  void ServicePendingWerDumpAdoptionsLocked(uint64_t nowMs);

  std::atomic<bool> shuttingDown{false};

  std::list<std::thread> delayedInjectionThreads;
  std::unordered_set<DWORD> delayedInjectionPids;
  std::mutex threadListMutex;

  std::mutex injectCallbackMutex;
  std::function<void(DWORD, const std::string &)> onInjectCallback;
  NgxOtaModeQuery ngxOtaModeQuery;

public:
  mutable std::mutex injectMutex;
  void RequestShutdown() { shuttingDown = true; }
  bool IsShuttingDown() const { return shuttingDown; }
  
  void WaitForInjectionThreads(int timeoutMs = 5000);
};
