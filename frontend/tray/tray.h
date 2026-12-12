#pragma once

#include <windows.h>
#include <cstdint>
#include <functional>
#include <string>
#include "frontend/tray/tray_resources.h"
#include "frontend/app/setup_model.h"

#define WM_TRAYICON (WM_USER + 1)
#define WM_SHUTDOWN_TIMER (WM_USER + 2)

class TrayIcon {
public:
    struct Callbacks {
        std::function<void()> onShowMain;
        std::function<void()> onToggleSideOverlay;
        std::function<void()> onQuit;
        std::function<void()> onOpenConfig;
        std::function<ce::frontend::TraySetupState()> setupState;
        std::function<void(ce::frontend::TrayCommand)> onSetupCommand;
        std::function<void(ce::frontend::UpdateCommand)> onUpdateCommand;
        std::function<void(int32_t level, const char* message)> log;
    };

    TrayIcon(HINSTANCE hInstance, Callbacks callbacks);
    TrayIcon(HINSTANCE hInstance, std::function<void()> onQuit, std::function<void()> onOpenConfig);
    ~TrayIcon();

    void Update();
    void Run();

    void SetRecordingState(bool recording);

    void ShowNotification(const char* titleUtf8, const char* textUtf8);

    void StartShutdownAnimation();

    void Remove();

    bool IsShuttingDown() const {
        return shuttingDown;
    }

private:
    HINSTANCE hInstance;
    HWND hWnd = nullptr;
    NOTIFYICONDATAA nid{};
    UINT taskbarCreatedMessage = 0;
    Callbacks callbacks;

    HICON hIconIdle = nullptr;
    HICON hIconRecording = nullptr;
    HICON hIconShutdown = nullptr;

    bool shuttingDown = false;
    bool blinkState = false;
    bool iconInitialized = false;
    bool iconRemovalRequested = false;
    UINT_PTR blinkTimerId = 0;

    static LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam);
    void InitWindow();
    void InitIcon();
    void RestoreAfterTaskbarCreated();
    void Log(int32_t level, const char* format, ...) const __attribute__((format(printf, 3, 4)));
    void UpdateBlinkState();
    void ShowContextMenu();
};
