#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "include/ghostframe/ghostframe.hpp"

namespace ce::ui {

class WebViewHost;

class GhostFrameUi {
public:
    struct Callbacks {
        std::function<void()> onOpenCapturesFolder;
        std::function<void()> onOpenConfig;
        std::function<void()> onExitRequested;
        std::function<void(const std::string&)> onToast;
    };

    GhostFrameUi(HINSTANCE hInstance, ghostframe::Runtime& runtime, Callbacks callbacks);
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
    void HandleFinalized(const char* outputPath, bool ok);
    void HandleScreenshot(bool ok, const char* pathUtf8);

    bool IsOverlayVisible() const noexcept;

private:
    struct RecentClip {
        std::string name;
        std::string sizeText;
    };

    bool RegisterWindowClasses();
    bool CreateSideOverlayWindow();

    void FinishHideSideOverlay();
    void RefreshRecentRecordings();
    void HandleWebCommand(const std::string& jsonUtf8);
    void ApplySettingsEdits(const std::vector<std::tuple<std::string, std::string, std::string>>& edits,
                            const char* successToast);
    std::string BuildStateJson(const char* optionalToast) const;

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
    uint64_t liveSinceMs_ = 0;
    int32_t lastRecordingState_ = CE_RECORDING_IDLE;
    std::string gpuName_;
    std::vector<RecentClip> recentClips_;
};

}
