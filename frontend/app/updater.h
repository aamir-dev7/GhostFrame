#pragma once

// Semi-silent updater for installed GhostFrame copies.
//
// Behaviour (background thread, never on a capture/hot path):
//   1. About a minute after launch, then at most every 12 hours (or on
//      demand from the tray), fetch latest.json from the fixed GitHub
//      releases URL (common/update/update_policy.h).
//   2. If a newer release exists, download GhostFrameSetup.exe to %TEMP%,
//      verify its size, SHA-256 and embedded payload (--verify-payload).
//   3. Notify through the tray ("update ready"). Nothing is installed yet.
//   4. When the user clicks the tray item, launch the downloaded setup
//      silently (`/S --launch`). That is the only step that can prompt:
//      Windows UAC for writing to Program Files. The setup itself closes
//      this app gracefully, replaces files transactionally (config.ini and
//      user data untouched), re-registers service/autostart, and relaunches
//      GhostFrame - so no installer UI is ever shown.
//
// Portable copies (no GhostFrame_install.manifest beside the exe, which only
// the installer writes) never auto-check: there is nothing installed to
// update in place. Recording in progress blocks step 4 (check/download are
// harmless; replacing binaries under a running recording is not).

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "common/update/update_policy.h"

namespace ce::frontend {

class Updater {
public:
    struct Callbacks {
        // (level, message-utf8); level uses the CE_LOG_* values.
        std::function<void(int32_t level, const char* message)> log;
        // Balloon notification through the tray icon.
        std::function<void(const std::string& title, const std::string& text)> notify;
        // True while a recording is starting/live (install must wait).
        std::function<bool()> isRecording;
        // Called after the silent setup has been launched successfully;
        // the app should quit so setup can replace its files.
        std::function<void()> onInstallLaunched;
    };

    Updater(std::wstring installDirectory, Callbacks callbacks);
    ~Updater();

    Updater(const Updater&) = delete;
    Updater& operator=(const Updater&) = delete;

    void Start();
    void Stop();

    // Manual tray actions, called on the UI thread.
    void CheckNow();
    void ToggleAuto();
    void ToggleChannel();
    void ToggleAutoInstall();
    void InstallReady();

    bool AutoEnabled() const;
    bool BetaChannel() const;
    bool AutoInstallEnabled() const;
    bool Busy() const;
    bool UpdateReady() const;
    std::string ReadyVersion() const;

private:
    void ThreadMain();
    void WaitSeconds(int seconds);
    bool DoCheck(bool manual);
    bool VerifyDownload(const ce::update::ReleaseInfo& release, const std::wstring& path);
    void NotifyReady(bool force);
    void Log(int32_t level, const std::string& message) const;

    std::string ManifestUrl() const;
    bool AllowLoopback() const;
    std::wstring DownloadPath() const;
    bool IsInstalled() const;

    // Registry persistence (HKCU\Software\GhostFrame\Updater).
    bool ReadAutoEnabled() const;
    void WriteAutoEnabled(bool enabled) const;
    bool ReadBetaChannel() const;
    void WriteBetaChannel(bool enabled) const;
    bool ReadAutoInstall() const;
    void WriteAutoInstall(bool enabled) const;
    int64_t ReadLastCheck() const;
    void WriteLastCheck(int64_t unixSeconds) const;

    std::wstring installDirectory_;
    Callbacks callbacks_;

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stopRequested_ = false;
    bool manualCheckRequested_ = false;

    std::atomic<bool> busy_{false};
    mutable std::mutex readyMutex_;
    bool ready_ = false;
    ce::update::ReleaseInfo readyRelease_;
    std::string notifiedVersion_;
};

} // namespace ce::frontend
