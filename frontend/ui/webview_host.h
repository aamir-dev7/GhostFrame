#pragma once

#include <windows.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <WebView2.h>

#include <functional>
#include <string>

namespace ce::ui {

class WebViewHost {
public:
    using MessageCallback = std::function<void(const std::string& jsonUtf8)>;
    using ReadyCallback = std::function<void()>;

    WebViewHost() = default;
    ~WebViewHost();

    WebViewHost(const WebViewHost&) = delete;
    WebViewHost& operator=(const WebViewHost&) = delete;

    void Initialize(HWND hwnd, std::wstring initialHtmlUtf16, bool transparentBackground,
                    MessageCallback onMessage, ReadyCallback onReady);
    void Resize(int width, int height);
    void SetVisible(bool visible);
    void PostJson(const std::string& jsonUtf8);
    void ExecuteScript(const std::wstring& script);
    bool IsReady() const noexcept {
        return ready_;
    }

private:
    HWND hwnd_ = nullptr;
    bool transparent_ = false;
    bool ready_ = false;
    bool initializing_ = false;
    std::wstring html_;
    std::string pendingJson_;
    MessageCallback onMessage_;
    ReadyCallback onReady_;

    Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
    Microsoft::WRL::ComPtr<ICoreWebView2> webview_;
};

}
