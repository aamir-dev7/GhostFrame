#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "include/ghostframe/ghostframe.hpp"

namespace ce::ui {

class WebViewHost;

// One picker row's cached shell icon (PNG data URI).
struct ProcessIconEntry {
    uint32_t pid = 0;
    std::string exe;
    std::string dataUri;
};

class GhostFrameUi {
public:
    struct Callbacks {
        std::function<void()> onOpenCapturesFolder;
        std::function<void()> onOpenConfig;
        std::function<void()> onExitRequested;
        std::function<void(const std::string&)> onToast;
        // Update status for the overlay badge (the controller owns the
        // updater). False/empty when no verified update is waiting.
        std::function<bool()> updateReady;
        std::function<std::string()> updateVersion;
        std::function<void()> onInstallUpdate;
        std::function<void()> onCheckUpdate;
    };

    GhostFrameUi(HINSTANCE hInstance, ghostframe::Runtime& runtime, Callbacks callbacks,
                 std::wstring settingsPath = {});
    ~GhostFrameUi();

    GhostFrameUi(const GhostFrameUi&) = delete;
    GhostFrameUi& operator=(const GhostFrameUi&) = delete;

    bool Initialize(bool showOverlayInitially);
    void Shutdown();

    void ShowSideOverlay();
    void HideSideOverlay();
    void ToggleSideOverlay();
    void StartRegionSnip();

    void SyncFromRuntime(const char* optionalToast = nullptr);
    void HandleHotkey(int32_t hotkeyAction);
    void HandleFinalized(const char* outputPath, bool ok, const char* message = nullptr);
    void HandleScreenshot(bool ok, const char* pathUtf8);

    bool IsOverlayVisible() const noexcept;

private:
    struct RecentClip {
        std::string name;
        std::string sizeText;
    };

    // One [Profile.*] section of config.ini, as shown by the profile editor.
    struct ProfileView {
        std::string section;
        std::string name;
        std::string process;
        std::string windowTitle;
        std::string videoCapture = "inherit";
        std::string monitor = "inherit";
        std::string dllInjection = "auto";
        bool audioEnabled = false;
        int audioVolume = 100;
        bool audioMuted = false;
    };

    bool RegisterWindowClasses();
    bool CreateSideOverlayWindow();

    void FinishHideSideOverlay();
    void RefreshRecentRecordings();
    void HandleWebCommand(const std::string& jsonUtf8);
    void ApplySettingsEdits(const std::vector<std::tuple<std::string, std::string, std::string>>& edits,
                            const char* successToast);
    // Same commit path, but a nullopt value removes the key (used by the
    // profile editor to restore "inherit" and to delete a profile).
    void ApplySettingsChanges(const std::string& section,
                              const std::vector<std::pair<std::string, std::optional<std::string>>>& edits,
                              const char* successToast);
    void RefreshProfileCache();
    std::string BuildStateJson(const char* optionalToast);

    static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK SnipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    HINSTANCE hInstance_ = nullptr;
    ghostframe::Runtime& runtime_;
    Callbacks callbacks_;

    HWND overlayHwnd_ = nullptr;
    HWND previousForeground_ = nullptr;

    std::unique_ptr<WebViewHost> overlayWebView_;

    bool shuttingDown_ = false;
    bool animClosing_ = false;
    bool outsideMouseWasDown_ = false;
    uint64_t overlayShownAtMs_ = 0;
    // Fast drawer refresh deadline (ms, GetTickCount64) set when a start is
    // fired so the LIVE transition is reflected immediately.
    uint64_t fastPollUntilMs_ = 0;
    uint64_t liveSinceMs_ = 0;
    int32_t lastRecordingState_ = CE_RECORDING_IDLE;
    std::string gpuName_;
    std::vector<RecentClip> recentClips_;
    // Last successful target-window preview (JPEG data URI), refreshed at most
    // every 1s while the drawer is visible. Empty = no preview available.
    std::string previewDataUri_;
    uint32_t previewPid_ = 0;
    uint64_t lastPreviewMs_ = 0;

    // Process/games scan cache: the enumeration opens and probes the modules
    // of every windowed process, far too slow to run on the UI thread for
    // every state push (it was stalling the Alt+Z slide-out). Refreshed at
    // most every 2.5s; show + the 1s timer reuse the cached scan.
    std::vector<ce_game_info_t> gamesCache_;
    std::vector<ce_game_info_t> processesCache_;
    uint64_t lastProcessScanMs_ = 0;

    // Application profiles parsed from config.ini for the profile editor.
    std::wstring settingsPath_;
    std::vector<ProfileView> profilesCache_;
    uint64_t profilesCacheMs_ = 0;

    void RefreshScanCaches();
    // Shell icons (PNG data URIs) for the process picker, keyed by pid + exe so
    // unchanged processes never pay for extraction twice.
    std::vector<ProcessIconEntry> processIconCache_;
};

}
