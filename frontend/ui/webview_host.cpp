#include "frontend/ui/webview_host.h"

#include <shlobj.h>
#include <shellapi.h>

#include <filesystem>
#include <utility>

namespace ce::ui {
namespace {

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

std::wstring UserDataDirectory() {
    wchar_t* localAppData = nullptr;
    std::filesystem::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData)) && localAppData) {
        dir = std::filesystem::path(localAppData) / L"GhostFrame" / L"WebView2";
        CoTaskMemFree(localAppData);
    } else {
        wchar_t temp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        dir = std::filesystem::path(temp) / L"GhostFrame_WebView2";
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir.wstring();
}

std::string WideToUtf8(const wchar_t* wide) {
    if (!wide || !*wide)
        return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1)
        return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty())
        return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0)
        return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

// The package ships Microsoft's WebView2 evergreen bootstrapper next to the
// binaries; using it is the difference between a dead overlay and a working
// one on a PC where the runtime was removed.
std::wstring WebView2BootstrapperPath() {
    wchar_t path[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(sizeof(path) / sizeof(path[0])));
    if (length == 0 || length >= sizeof(path) / sizeof(path[0]))
        return {};
    std::wstring full(path, length);
    const size_t slash = full.find_last_of(L"\\/");
    if (slash == std::wstring::npos)
        return {};
    return full.substr(0, slash + 1) + L"MicrosoftEdgeWebview2Setup.exe";
}

}

WebViewHost::~WebViewHost() {
 if (suspendState_)
 suspendState_->alive = false;
    if (controller_) {
        controller_->Close();
        controller_.Reset();
    }
    webview_.Reset();
}

void WebViewHost::Initialize(HWND hwnd, std::wstring initialHtmlUtf16, bool transparentBackground,
                             MessageCallback onMessage, ReadyCallback onReady) {
    if (initializing_ || ready_ || !hwnd)
        return;
    initializing_ = true;
    hwnd_ = hwnd;
    html_ = std::move(initialHtmlUtf16);
    transparent_ = transparentBackground;
    onMessage_ = std::move(onMessage);
    onReady_ = std::move(onReady);

    auto notifyWebViewMissing = []() {
        static bool shown = false;
        if (shown)
            return;
        shown = true;
        const std::wstring bootstrapper = WebView2BootstrapperPath();
        if (!bootstrapper.empty() && GetFileAttributesW(bootstrapper.c_str()) != INVALID_FILE_ATTRIBUTES) {
            const int answer = MessageBoxW(
                nullptr,
                L"GhostFrame requires the Microsoft Edge WebView2 Runtime to display the overlay UI.\n\n"
                L"Install it now with the bundled Microsoft bootstrapper? GhostFrame has to be restarted "
                L"after the installation.",
                L"GhostFrame - WebView2 Runtime Required", MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND);
            if (answer == IDYES) {
                const HINSTANCE launched = ShellExecuteW(nullptr, L"open", bootstrapper.c_str(), L"/silent /install",
                                                        nullptr, SW_HIDE);
                if (reinterpret_cast<INT_PTR>(launched) > 32) {
                    MessageBoxW(nullptr,
                                L"The WebView2 installer is running in the background. Restart GhostFrame after it "
                                L"finishes.",
                                L"GhostFrame", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
                    return;
                }
            }
        }
        MessageBoxW(nullptr,
                    L"GhostFrame requires the Microsoft Edge WebView2 Runtime to display the overlay UI.\n\n"
                    L"Please install WebView2 Runtime from Microsoft (or re-run GhostFrame Setup).",
                    L"GhostFrame - WebView2 Runtime Required", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    };

    const std::wstring userDataDir = UserDataDirectory();
    const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, userDataDir.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this, notifyWebViewMissing](HRESULT envResult, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(envResult) || !env || !IsWindow(hwnd_)) {
                    initializing_ = false;
                    if (FAILED(envResult)) {
                        notifyWebViewMissing();
                    }
                    return envResult;
                }
                return env->CreateCoreWebView2Controller(
                    hwnd_,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [this](HRESULT ctrlResult, ICoreWebView2Controller* controller) -> HRESULT {
                            initializing_ = false;
                            if (FAILED(ctrlResult) || !controller || !IsWindow(hwnd_))
                                return ctrlResult;
                            controller_ = controller;
                            controller_->get_CoreWebView2(&webview_);
                            if (!webview_)
                                return E_FAIL;

                            if (transparent_) {
                                ComPtr<ICoreWebView2Controller2> ctrl2;
                                if (SUCCEEDED(controller_.As(&ctrl2)) && ctrl2) {
                                    COREWEBVIEW2_COLOR clear{0, 0, 0, 0};
                                    ctrl2->put_DefaultBackgroundColor(clear);
                                }
                            } else {
                                ComPtr<ICoreWebView2Controller2> ctrl2;
                                if (SUCCEEDED(controller_.As(&ctrl2)) && ctrl2) {
                                    COREWEBVIEW2_COLOR dark{255, 11, 13, 18};
                                    ctrl2->put_DefaultBackgroundColor(dark);
                                }
                            }

                            ComPtr<ICoreWebView2Settings> settings;
                            if (SUCCEEDED(webview_->get_Settings(&settings)) && settings) {
                                settings->put_IsScriptEnabled(TRUE);
                                settings->put_IsWebMessageEnabled(TRUE);
                                settings->put_AreDefaultContextMenusEnabled(FALSE);
                                settings->put_AreDevToolsEnabled(FALSE);
                                settings->put_IsZoomControlEnabled(FALSE);
                                settings->put_IsStatusBarEnabled(FALSE);
                            }

                            RECT bounds{};
                            GetClientRect(hwnd_, &bounds);
                            controller_->put_Bounds(bounds);
                            controller_->put_IsVisible(IsWindowVisible(hwnd_) ? TRUE : FALSE);

                            EventRegistrationToken msgToken{};
                            webview_->add_WebMessageReceived(
                                Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                    [this](ICoreWebView2*,
                                           ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                        LPWSTR jsonWide = nullptr;
                                        if (SUCCEEDED(args->get_WebMessageAsJson(&jsonWide)) && jsonWide) {
                                            std::string utf8 = WideToUtf8(jsonWide);
                                            CoTaskMemFree(jsonWide);
                                            if (onMessage_ && !utf8.empty())
                                                onMessage_(utf8);
                                        }
                                        return S_OK;
                                    })
                                    .Get(),
                                &msgToken);

                            EventRegistrationToken navToken{};
                            webview_->add_NavigationCompleted(
                                Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                    [this](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) -> HRESULT {
                                        ready_ = true;
                                        if (!pendingJson_.empty()) {
                                            PostJson(pendingJson_);
                                            pendingJson_.clear();
                                        }
                                        if (onReady_)
                                            onReady_();
                                        if (!IsWindowVisible(hwnd_)) {
                                            SetVisible(false);
                                        }
                                        return S_OK;
                                    })
                                    .Get(),
                                &navToken);

                            webview_->NavigateToString(html_.c_str());
                            return S_OK;
                        })
                        .Get());
            })
            .Get());

    if (FAILED(hr)) {
        initializing_ = false;
        notifyWebViewMissing();
    }
}

void WebViewHost::Resize(int width, int height) {
    if (!controller_)
        return;
    RECT bounds{0, 0, width > 0 ? width : 0, height > 0 ? height : 0};
    controller_->put_Bounds(bounds);
}

void WebViewHost::SetVisible(bool visible) {
    if (!suspendState_)
        suspendState_ = std::make_shared<SuspendState>();
    suspendState_->visible = visible;
    if (!controller_)
        return;

    ComPtr<ICoreWebView2_3> web3;
    if (webview_)
        (void)webview_.As(&web3);

    if (visible) {
        if (web3) {
            suspendState_->suspended = false;
            web3->Resume();
        }
        controller_->put_IsVisible(TRUE);
        return;
    }

    controller_->put_IsVisible(FALSE);
    if (!web3 || !ready_ || suspendState_->suspended || suspendState_->inFlight)
        return;

    suspendState_->inFlight = true;
    const std::shared_ptr<SuspendState> state = suspendState_;
    const HRESULT started = web3->TrySuspend(
        Callback<ICoreWebView2TrySuspendCompletedHandler>(
            [state, web3](HRESULT result, BOOL succeeded) -> HRESULT {
                state->inFlight = false;
                state->suspended = SUCCEEDED(result) && succeeded != FALSE;
                // A show that raced this asynchronous suspension has to win:
                // otherwise the next Alt+Z paints an overlay whose document is
                // still parked and the drawer stays blank.
                if (state->alive && state->visible && state->suspended) {
                    state->suspended = false;
                    web3->Resume();
                }
                return S_OK;
            })
            .Get());
    if (FAILED(started))
        suspendState_->inFlight = false;
}

void WebViewHost::PostJson(const std::string& jsonUtf8) {
    if (!ready_ || !webview_) {
        pendingJson_ = jsonUtf8;
        return;
    }
    const std::wstring wide = Utf8ToWide(jsonUtf8);
    if (!wide.empty()) {
        webview_->PostWebMessageAsJson(wide.c_str());
    }
}

void WebViewHost::ExecuteScript(const std::wstring& script) {
    if (!ready_ || !webview_ || script.empty())
        return;
    webview_->ExecuteScript(script.c_str(), nullptr);
}

}
