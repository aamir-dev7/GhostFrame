#include "frontend/ui/ghostframe_ui.h"

#include <dwmapi.h>
#include <dxgi.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <vector>

#include "common/ipc/shared_defs.h"
#include "frontend/tray/tray_resources.h"
#include "frontend/ui/ui_assets.h"
#include "frontend/ui/webview_host.h"

namespace ce::ui {
namespace {

constexpr wchar_t kOverlayClass[] = L"GhostFrameSideOverlayClass";
constexpr wchar_t kSnipClass[] = L"GhostFrameRegionSnipClass";
constexpr UINT_PTR kHideAnimTimerId = 1;
constexpr UINT_PTR kStateRefreshTimerId = 2;
constexpr UINT_PTR kOutsideClickTimerId = 3;
constexpr UINT kHideAnimTimeoutMs = 240;
constexpr UINT kStateRefreshMs = 1000;
constexpr UINT kOutsideClickPollMs = 45;

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

void EnableBorderlessGlass(HWND hwnd) {
    const MARGINS margins{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
}

std::string EscapeJson(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", ch);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    return out;
}

std::string JsonField(const std::string& json, const char* key) {
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos)
        return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos)
        return {};
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t'))
        ++pos;
    if (pos >= json.size())
        return {};

    if (json[pos] == '"') {
        ++pos;
        std::string val;
        while (pos < json.size() && json[pos] != '"') {
            if (json[pos] == '\\' && pos + 1 < json.size()) {
                ++pos;
                switch (json[pos]) {
                    case '"': val.push_back('"'); break;
                    case '\\': val.push_back('\\'); break;
                    case 'n': val.push_back('\n'); break;
                    case 'r': val.push_back('\r'); break;
                    case 't': val.push_back('\t'); break;
                    default: val.push_back(json[pos]); break;
                }
            } else {
                val.push_back(json[pos]);
            }
            ++pos;
        }
        return val;
    }

    size_t end = pos;
    while (end < json.size() && json[end] != ',' && json[end] != '}' && json[end] != ' ')
        ++end;
    return json.substr(pos, end - pos);
}

std::string ReadSettingOr(const ghostframe::Runtime& rt, const char* sec, const char* key, const char* fallback) {
    std::string out;
    if (rt.setting(sec, key, out) && !out.empty())
        return out;
    return fallback;
}

bool ReadBoolOr(const ghostframe::Runtime& rt, const char* sec, const char* key, bool fallback) {
    std::string val = ReadSettingOr(rt, sec, key, fallback ? "true" : "false");
    for (char& c : val)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return val == "true" || val == "1" || val == "yes" || val == "on";
}

std::string NormalizeResolutionToken(std::string raw) {
    for (char& c : raw)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (raw == "4k" || raw == "2160p" || raw == "3840x2160")
        return "2160p";
    if (raw == "2k" || raw == "1440p" || raw == "2560x1440")
        return "1440p";
    if (raw == "1080p" || raw == "1920x1080")
        return "1080p";
    if (raw == "720p" || raw == "1280x720")
        return "720p";
    return "native";
}

bool IsAutoToken(std::string raw) {
    for (char& c : raw)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return raw.empty() || raw == "auto" || raw == "smart";
}

bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

std::string NormalizeFpsToken(std::string raw) {
    size_t start = 0;
    while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start])))
        ++start;
    size_t end = raw.size();
    while (end > start && std::isspace(static_cast<unsigned char>(raw[end - 1])))
        --end;
    raw = raw.substr(start, end - start);
    for (char& c : raw)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (raw.empty() || raw == "original" || raw == "native" || raw == "0")
        return "original";
    return raw;
}

std::string NormalizeQualityPresetToken(std::string raw) {
    for (char& c : raw)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (raw.empty() || raw == "max" || raw == "original")
        return "original";
    if (raw == "high" || raw == "balanced" || raw == "fast")
        return raw;
    return "original";
}

int ExtractMbps(std::string raw, int fallback) {
    if (IsAutoToken(raw))
        return fallback;
    for (char& c : raw)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    int n = 0;
    try {
        n = std::stoi(raw);
    } catch (...) {
        return fallback;
    }
    if (raw.find("kbps") != std::string::npos)
        n /= 1000;
    return std::clamp(n, 10, 250);
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0)
        return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string DetectPrimaryGpuName() {
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) {
        return "Hardware GPU";
    }
    std::string name = "Hardware GPU";
    IDXGIAdapter1* adapter = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        if (!adapter)
            continue;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
            std::string candidate = WideToUtf8(desc.Description);
            if (!candidate.empty()) {
                name = std::move(candidate);
                adapter->Release();
                break;
            }
        }
        adapter->Release();
        adapter = nullptr;
    }
    factory->Release();
    return name;
}

std::filesystem::path ResolveCapturesFolder(const ghostframe::Runtime& rt) {
    std::string dir = ReadSettingOr(rt, "Output", "output_dir", "");
    std::wstring wdir = Utf8ToWide(dir);
    if (wdir.empty())
        wdir = L"%VIDEOS%\\GhostFrame";

    wchar_t* videos = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &videos)) && videos) {
        size_t pos = 0;
        while ((pos = wdir.find(L"%VIDEOS%", pos)) != std::wstring::npos) {
            wdir.replace(pos, 8, videos);
        }
        CoTaskMemFree(videos);
    }
    wchar_t expanded[MAX_PATH]{};
    ExpandEnvironmentStringsW(wdir.c_str(), expanded, MAX_PATH);
    return std::filesystem::path(expanded);
}

bool IsVideoFileExtension(const std::filesystem::path& ext) {
    std::string e = WideToUtf8(ext.wstring());
    for (char& c : e)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e == ".mkv" || e == ".mp4" || e == ".mov" || e == ".avi" || e == ".webm";
}

std::string FormatFileSize(uint64_t bytes) {
    char buf[32]{};
    if (bytes >= 1024ull * 1024ull * 1024ull) {
        snprintf(buf, sizeof(buf), "%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024ull * 1024ull) {
        snprintf(buf, sizeof(buf), "%.0f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else {
        snprintf(buf, sizeof(buf), "%llu KB", static_cast<unsigned long long>((bytes + 1023ull) / 1024ull));
    }
    return buf;
}

bool ResolveSafeClipPath(const ghostframe::Runtime& rt, const std::string& filenameUtf8, std::filesystem::path& outPath) {
    if (filenameUtf8.empty() || filenameUtf8.find('/') != std::string::npos ||
        filenameUtf8.find('\\') != std::string::npos || filenameUtf8.find("..") != std::string::npos) {
        return false;
    }
    const std::wstring wname = Utf8ToWide(filenameUtf8);
    if (wname.empty())
        return false;
    std::filesystem::path candidate = ResolveCapturesFolder(rt) / wname;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(candidate, ec) || !IsVideoFileExtension(candidate.extension()))
        return false;
    outPath = std::move(candidate);
    return true;
}

std::string BrowseForExecutable(HWND owner) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg)
        return {};
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        dlg->SetOptions(opts | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    }
    const COMDLG_FILTERSPEC filter[] = {{L"Executable Files (*.exe)", L"*.exe"}};
    dlg->SetFileTypes(1, filter);
    dlg->SetDefaultExtension(L"exe");
    std::string picked;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                picked = WideToUtf8(path);
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
    return picked;
}

struct LiveSharedTelemetry {
    bool paused = false;
    uint32_t smartBitrateMbps = 0;
};

LiveSharedTelemetry ReadLiveSharedTelemetry() {
    LiveSharedTelemetry out;
    HANDLE hDisc = OpenFileMappingW(FILE_MAP_READ, FALSE, SHARED_MEM_DISCOVERY);
    if (!hDisc)
        return out;
    auto* disc = static_cast<DiscoveryInfo*>(MapViewOfFile(hDisc, FILE_MAP_READ, 0, 0, sizeof(DiscoveryInfo)));
    uint32_t pid = 0;
    if (disc && ValidateDiscoveryInfo(disc)) {
        pid = disc->GetInjectPid();
    }
    if (disc)
        UnmapViewOfFile(disc);
    CloseHandle(hDisc);
    if (pid == 0)
        return out;

    wchar_t name[64]{};
    GenerateSharedMemName(name, std::size(name), pid);
    HANDLE hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
    if (!hMap)
        return out;
    auto* shm = static_cast<SharedMemoryLayout*>(MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, sizeof(SharedMemoryLayout)));
    if (shm && ValidateSharedMemory(shm) && shm->GetVersion() == SHARED_MEMORY_VERSION) {
        out.paused = shm->runtimeState.recordingPaused.load(std::memory_order_acquire) != 0;
        out.smartBitrateMbps = shm->runtimeState.activeSmartBitrateMbps.load(std::memory_order_acquire);
    }
    if (shm)
        UnmapViewOfFile(shm);
    CloseHandle(hMap);
    return out;
}

struct SnipSessionState {
    int vx = 0;
    int vy = 0;
    int vw = 0;
    int vh = 0;
    HDC memBgDc = nullptr;
    HBITMAP memBgBm = nullptr;
    HDC memDimDc = nullptr;
    HBITMAP memDimBm = nullptr;
    bool dragging = false;
    POINT startPt{};
    POINT curPt{};
    RECT result{};
    bool accepted = false;
    bool closed = false;
};

RECT NormalizedRect(POINT a, POINT b, int maxW, int maxH) {
    RECT r{};
    r.left = std::clamp(static_cast<int>((std::min)(a.x, b.x)), 0, maxW);
    r.right = std::clamp(static_cast<int>((std::max)(a.x, b.x)), 0, maxW);
    r.top = std::clamp(static_cast<int>((std::min)(a.y, b.y)), 0, maxH);
    r.bottom = std::clamp(static_cast<int>((std::max)(a.y, b.y)), 0, maxH);
    return r;
}

}

GhostFrameUi::GhostFrameUi(HINSTANCE hInstance, ghostframe::Runtime& runtime, Callbacks callbacks)
    : hInstance_(hInstance), runtime_(runtime), callbacks_(std::move(callbacks)), gpuName_(DetectPrimaryGpuName()) {}

GhostFrameUi::~GhostFrameUi() {
    Shutdown();
}

bool GhostFrameUi::RegisterWindowClasses() {
    HICON appIcon =
        static_cast<HICON>(LoadImageW(hInstance_, MAKEINTRESOURCEW(IDI_ICON_IDLE), IMAGE_ICON, 0, 0,
                                      LR_DEFAULTSIZE | LR_SHARED));

    WNDCLASSEXW ovWc{};
    ovWc.cbSize = sizeof(ovWc);
    ovWc.style = CS_HREDRAW | CS_VREDRAW;
    ovWc.lpfnWndProc = OverlayWndProc;
    ovWc.hInstance = hInstance_;
    ovWc.hIcon = appIcon;
    ovWc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    ovWc.hbrBackground = nullptr;
    ovWc.lpszClassName = kOverlayClass;
    RegisterClassExW(&ovWc);

    WNDCLASSEXW snipWc{};
    snipWc.cbSize = sizeof(snipWc);
    snipWc.style = CS_HREDRAW | CS_VREDRAW;
    snipWc.lpfnWndProc = SnipWndProc;
    snipWc.hInstance = hInstance_;
    snipWc.hCursor = LoadCursor(nullptr, IDC_CROSS);
    snipWc.hbrBackground = nullptr;
    snipWc.lpszClassName = kSnipClass;
    RegisterClassExW(&snipWc);
    return true;
}

bool GhostFrameUi::CreateSideOverlayWindow() {
    overlayHwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kOverlayClass, L"GhostFrame",
        WS_POPUP | WS_CLIPCHILDREN,
        0, 0, 404, 760,
        nullptr, nullptr, hInstance_, this);
    if (!overlayHwnd_)
        return false;
    EnableBorderlessGlass(overlayHwnd_);
    SetWindowDisplayAffinity(overlayHwnd_, WDA_EXCLUDEFROMCAPTURE);
    RefreshRecentRecordings();
    overlayWebView_ = std::make_unique<WebViewHost>();
    overlayWebView_->Initialize(
        overlayHwnd_, GetSideOverlayHtml(), false,
        [this](const std::string& msg) { HandleWebCommand(msg); },
        [this]() {
 if (overlayWebView_ && IsOverlayVisible())
 overlayWebView_->ExecuteScript(L"window.__gfSetOpen && window.__gfSetOpen(true);");
 SyncFromRuntime();
 });
    return true;
}

bool GhostFrameUi::Initialize(bool showOverlayInitially) {
    RegisterWindowClasses();
    // The drawer is built once, even when it starts hidden: WebView2 creation and
    // the first paint cost hundreds of milliseconds, and paying that inside the
    // first Alt+Z is exactly the "not instant" regression the overlay cannot
    // afford. The hidden window is immediately suspended instead.
    if (!CreateSideOverlayWindow())
        return false;
    if (showOverlayInitially)
        ShowSideOverlay();
    else
        FinishHideSideOverlay();
    return true;
}

void GhostFrameUi::Shutdown() {
    (void)gpuName_;
    shuttingDown_ = true;
    (void)runtime_.setHotkeyCaptureActive(false);
    if (overlayHwnd_) {
        KillTimer(overlayHwnd_, kHideAnimTimerId);
        KillTimer(overlayHwnd_, kStateRefreshTimerId);
        KillTimer(overlayHwnd_, kOutsideClickTimerId);
    }
    overlayWebView_.reset();
    if (overlayHwnd_) {
        DestroyWindow(overlayHwnd_);
        overlayHwnd_ = nullptr;
    }
}

void GhostFrameUi::ShowSideOverlay() {
    if (!overlayHwnd_ && !CreateSideOverlayWindow())
        return;
    KillTimer(overlayHwnd_, kHideAnimTimerId);
    
    animClosing_ = false;
    overlayShownAtMs_ = GetTickCount64();
    outsideMouseWasDown_ =
        ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
    HWND fg = GetForegroundWindow();
    if (fg && fg != overlayHwnd_)
        previousForeground_ = fg;

    if (overlayWebView_)
        overlayWebView_->SetVisible(true);

    HMONITOR mon = MonitorFromWindow(previousForeground_ ? previousForeground_ : overlayHwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (GetMonitorInfoW(mon, &mi)) {
        const RECT r = mi.rcMonitor;
        const int w = 404;
        const int h = static_cast<int>(r.bottom - r.top);
        const int x = static_cast<int>(r.left);
        const int y = static_cast<int>(r.top);
        SetWindowPos(overlayHwnd_, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    } else {
        ShowWindow(overlayHwnd_, SW_SHOWNOACTIVATE);
    }
    SetTimer(overlayHwnd_, kStateRefreshTimerId, kStateRefreshMs, nullptr);
    SetTimer(overlayHwnd_, kOutsideClickTimerId, kOutsideClickPollMs, nullptr);
    // Reassert the open state on every show. A completed hide leaves the DOM in
 // its anim-closed state; only driving it back here makes the second Alt+Z
 // slide the drawer in instead of revealing an already transformed-out view.
 if (overlayWebView_)
        overlayWebView_->ExecuteScript(L"window.__gfSetOpen && window.__gfSetOpen(true);");
    RefreshRecentRecordings();
    SyncFromRuntime();
}

void GhostFrameUi::FinishHideSideOverlay() {
    if (!overlayHwnd_)
        return;
    KillTimer(overlayHwnd_, kHideAnimTimerId);
    KillTimer(overlayHwnd_, kStateRefreshTimerId);
    KillTimer(overlayHwnd_, kOutsideClickTimerId);
    (void)runtime_.setHotkeyCaptureActive(false);
    animClosing_ = false;
    if (overlayWebView_)
        overlayWebView_->SetVisible(false);
    ShowWindow(overlayHwnd_, SW_HIDE);
    if (GetForegroundWindow() == overlayHwnd_ && previousForeground_ && IsWindow(previousForeground_) &&
        previousForeground_ != overlayHwnd_) {
        SetForegroundWindow(previousForeground_);
    }
    previousForeground_ = nullptr;
    // Deliberately no SetProcessWorkingSetSize here. Trimming the working set
    // evicts the suspended WebView2 document, so the next Alt+Z pages it back
    // in and the drawer stops being instant. Suspension is the idle-memory
    // control that does not fight the first paint.
}

void GhostFrameUi::HideSideOverlay() {
    (void)runtime_.setHotkeyCaptureActive(false);
    if (!overlayHwnd_ || !IsWindowVisible(overlayHwnd_)) {
        FinishHideSideOverlay();
        return;
    }
    if (shuttingDown_) {
        FinishHideSideOverlay();
        return;
    }
    if (animClosing_)
        return;

    if (overlayWebView_ && overlayWebView_->IsReady()) {
        animClosing_ = true;
        overlayWebView_->ExecuteScript(L"window.__gfSetOpen && window.__gfSetOpen(false);");
        SetTimer(overlayHwnd_, kHideAnimTimerId, kHideAnimTimeoutMs, nullptr);
    } else {
        FinishHideSideOverlay();
    }
}

void GhostFrameUi::ToggleSideOverlay() {
    if (IsOverlayVisible())
        HideSideOverlay();
    else
        ShowSideOverlay();
}

bool GhostFrameUi::IsOverlayVisible() const noexcept {
    return overlayHwnd_ && IsWindowVisible(overlayHwnd_) && !animClosing_;
}

LRESULT CALLBACK GhostFrameUi::SnipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SnipSessionState* st = nullptr;
    if (msg == WM_NCCREATE) {
        st = static_cast<SnipSessionState*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
    } else {
        st = reinterpret_cast<SnipSessionState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN:
            st->dragging = true;
            st->startPt = {static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            st->curPt = st->startPt;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if (st->dragging) {
                st->curPt = {static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (st->dragging) {
                ReleaseCapture();
                st->dragging = false;
                st->curPt = {static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
                st->result = NormalizedRect(st->startPt, st->curPt, st->vw, st->vh);
                st->accepted = (st->result.right - st->result.left >= 8) && (st->result.bottom - st->result.top >= 8);
                st->closed = true;
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_RBUTTONUP:
            st->accepted = false;
            st->closed = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                st->accepted = false;
                st->closed = true;
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            HDC backDc = CreateCompatibleDC(hdc);
            HBITMAP backBm = CreateCompatibleBitmap(hdc, st->vw, st->vh);
            HBITMAP oldBackBm = static_cast<HBITMAP>(SelectObject(backDc, backBm));

            BitBlt(backDc, 0, 0, st->vw, st->vh, st->memDimDc, 0, 0, SRCCOPY);
            if (st->dragging) {
                const RECT sel = NormalizedRect(st->startPt, st->curPt, st->vw, st->vh);
                const int rw = sel.right - sel.left;
                const int rh = sel.bottom - sel.top;
                if (rw > 0 && rh > 0) {
                    BitBlt(backDc, sel.left, sel.top, rw, rh, st->memBgDc, sel.left, sel.top, SRCCOPY);
                    HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 38, 56));
                    HPEN oldPen = static_cast<HPEN>(SelectObject(backDc, pen));
                    HBRUSH oldBrush = static_cast<HBRUSH>(SelectObject(backDc, GetStockObject(NULL_BRUSH)));
                    Rectangle(backDc, sel.left, sel.top, sel.right, sel.bottom);
                    SelectObject(backDc, oldBrush);
                    SelectObject(backDc, oldPen);
                    DeleteObject(pen);

                    char badge[48]{};
                    snprintf(badge, sizeof(badge), " %d x %d px ", rw, rh);
                    SetBkMode(backDc, OPAQUE);
                    SetBkColor(backDc, RGB(14, 15, 22));
                    SetTextColor(backDc, RGB(244, 245, 250));
                    const int labelY = (sel.top >= 24) ? (sel.top - 22) : (sel.bottom + 4);
                    TextOutA(backDc, sel.left, labelY, badge, static_cast<int>(strlen(badge)));
                }
            }
            BitBlt(hdc, 0, 0, st->vw, st->vh, backDc, 0, 0, SRCCOPY);
            SelectObject(backDc, oldBackBm);
            DeleteObject(backBm);
            DeleteDC(backDc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DESTROY:
            st->closed = true;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void GhostFrameUi::StartRegionSnip() {
    const bool wasVisible = IsOverlayVisible();
    if (wasVisible) {
        FinishHideSideOverlay();
        Sleep(80);
    }

    SnipSessionState st{};
    st.vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    st.vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    st.vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    st.vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (st.vw <= 0 || st.vh <= 0)
        return;

    HDC screenDc = GetDC(nullptr);
    st.memBgDc = CreateCompatibleDC(screenDc);
    st.memBgBm = CreateCompatibleBitmap(screenDc, st.vw, st.vh);
    HBITMAP oldBg = static_cast<HBITMAP>(SelectObject(st.memBgDc, st.memBgBm));
    BitBlt(st.memBgDc, 0, 0, st.vw, st.vh, screenDc, st.vx, st.vy, SRCCOPY | CAPTUREBLT);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = st.vw;
    bi.bmiHeader.biHeight = -st.vh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* dimBits = nullptr;
    st.memDimDc = CreateCompatibleDC(screenDc);
    st.memDimBm = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &dimBits, nullptr, 0);
    HBITMAP oldDim = static_cast<HBITMAP>(SelectObject(st.memDimDc, st.memDimBm));
    if (st.memDimBm && dimBits) {
        GetDIBits(st.memBgDc, st.memBgBm, 0, st.vh, dimBits, &bi, DIB_RGB_COLORS);
        auto* px = static_cast<uint8_t*>(dimBits);
        const size_t totalBytes = static_cast<size_t>(st.vw) * static_cast<size_t>(st.vh) * 4;
        for (size_t i = 0; i < totalBytes; ++i) {
            px[i] = static_cast<uint8_t>(px[i] >> 1);
        }
    }
    ReleaseDC(nullptr, screenDc);

    HWND snipHwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kSnipClass, L"",
        WS_POPUP | WS_VISIBLE,
        st.vx, st.vy, st.vw, st.vh,
        nullptr, nullptr, hInstance_, &st);

    if (snipHwnd) {
        SetForegroundWindow(snipHwnd);
        MSG msg{};
        while (!st.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    SelectObject(st.memBgDc, oldBg);
    SelectObject(st.memDimDc, oldDim);
    DeleteObject(st.memBgBm);
    DeleteObject(st.memDimBm);
    DeleteDC(st.memBgDc);
    DeleteDC(st.memDimDc);

    if (st.accepted) {
        const int32_t absX = st.vx + st.result.left;
        const int32_t absY = st.vy + st.result.top;
        const int32_t w = st.result.right - st.result.left;
        const int32_t h = st.result.bottom - st.result.top;
        runtime_.takeRegionScreenshot(absX, absY, w, h);
    } else if (wasVisible) {
        ShowSideOverlay();
        SyncFromRuntime("Region screenshot canceled");
    }
}

void GhostFrameUi::HandleHotkey(int32_t hotkeyAction) {
    if (hotkeyAction == CE_HOTKEY_SIDE_OVERLAY) {
        ToggleSideOverlay();
    } else if (hotkeyAction == CE_HOTKEY_SAVE_REPLAY) {
        HandleWebCommand("{\"cmd\":\"save_replay\"}");
    } else if (hotkeyAction == CE_HOTKEY_PAUSE_RESUME) {
        HandleWebCommand("{\"cmd\":\"toggle_pause\"}");
    } else if (hotkeyAction == CE_HOTKEY_REGION_SHOT) {
        StartRegionSnip();
    }
}

void GhostFrameUi::HandleFinalized(const char* outputPath, bool ok) {
    std::string msg = ok ? "Recording saved cleanly" : "Recording ended";
    if (outputPath && *outputPath) {
        std::filesystem::path p(Utf8ToWide(outputPath));
        msg = "Saved: " + WideToUtf8(p.filename().wstring());
    }
    RefreshRecentRecordings();
    SyncFromRuntime(msg.c_str());
}

void GhostFrameUi::RefreshRecentRecordings() {
    recentClips_.clear();
    const std::filesystem::path folder = ResolveCapturesFolder(runtime_);
    std::error_code ec;
    if (!std::filesystem::exists(folder, ec) || !std::filesystem::is_directory(folder, ec))
        return;

    struct Entry {
        std::string name;
        uint64_t size = 0;
        std::filesystem::file_time_type mtime{};
    };
    std::vector<Entry> found;
    for (const auto& de : std::filesystem::directory_iterator(
             folder, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (!de.is_regular_file(ec))
            continue;
        if (!IsVideoFileExtension(de.path().extension()))
            continue;
        const uint64_t sz = de.file_size(ec);
        if (ec || sz == 0)
            continue;
        const auto mt = de.last_write_time(ec);
        if (ec)
            continue;
        found.push_back({WideToUtf8(de.path().filename().wstring()), sz, mt});
    }

    std::sort(found.begin(), found.end(),
              [](const Entry& a, const Entry& b) { return a.mtime > b.mtime; });
    const size_t limit = (std::min<size_t>)(found.size(), 6);
    recentClips_.reserve(limit);
    for (size_t i = 0; i < limit; ++i) {
        recentClips_.push_back({std::move(found[i].name), FormatFileSize(found[i].size)});
    }
}

void GhostFrameUi::HandleScreenshot(bool ok, const char* pathUtf8) {
    if (!ok) {
        SyncFromRuntime("Screenshot capture failed");
        return;
    }
    std::string msg = "Screenshot saved";
    if (pathUtf8 && *pathUtf8) {
        std::filesystem::path p(Utf8ToWide(pathUtf8));
        msg = "Shot: " + WideToUtf8(p.filename().wstring());
    }
    SyncFromRuntime(msg.c_str());
}

void GhostFrameUi::ApplySettingsEdits(const std::vector<std::tuple<std::string, std::string, std::string>>& edits,
                                      const char* successToast) {
    ghostframe::SettingsEdit edit;
    if (!runtime_.editSettings(edit)) {
        SyncFromRuntime("Settings unavailable right now");
        return;
    }
    for (const auto& [sec, key, val] : edits) {
        if (EqualsIgnoreCase(sec, "Video") && EqualsIgnoreCase(key, "encoder")) {
            edit.set(sec, key, "auto");
        } else if (EqualsIgnoreCase(sec, "Video") && EqualsIgnoreCase(key, "fps")) {
            edit.set(sec, key, NormalizeFpsToken(val));
        } else if ((EqualsIgnoreCase(sec, "Audio") || EqualsIgnoreCase(sec, "SystemAudio") ||
                    EqualsIgnoreCase(sec, "Microphone")) &&
                   EqualsIgnoreCase(key, "codec")) {
            edit.set(sec, key, "flac");
        } else {
            edit.set(sec, key, val);
        }
    }
    const ghostframe::Status status = edit.commit();
    if (!status) {
        std::string err = "Failed to save setting";
        std::vector<ghostframe::Diagnostic> diags;
        if (edit.diagnostics(diags) && !diags.empty() && !diags[0].message.empty()) {
            err = diags[0].message;
        }
        SyncFromRuntime(err.c_str());
        return;
    }
    SyncFromRuntime(successToast);
}

void GhostFrameUi::HandleWebCommand(const std::string& jsonUtf8) {
    const std::string cmd = JsonField(jsonUtf8, "cmd");
    if (cmd.empty())
        return;

    if (cmd == "ready") {
        SyncFromRuntime();
        return;
    }
    if (cmd == "toggle_record") {
        const ghostframe::Status st = runtime_.toggleRecording(ghostframe::Mode::Video, "GhostFrame UI");
        SyncFromRuntime(!st ? (st.code() == CE_E_NOT_FOUND ? "No running target game to record" : st.message())
                            : nullptr);
        return;
    }
    if (cmd == "toggle_pause") {
        const auto st = runtime_.status();
        const bool isLive = st.result && st.value.recording_state == CE_RECORDING_LIVE;
        if (!isLive) {
            SyncFromRuntime("Start Recording before pausing");
            return;
        }
        HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\GhostFrame_TogglePause");
        if (ev) {
            SetEvent(ev);
            CloseHandle(ev);
            SyncFromRuntime("Toggled recording pause");
        } else {
            SyncFromRuntime("Media session not ready");
        }
        return;
    }
    if (cmd == "screenshot") {
        runtime_.takeScreenshot();
        return;
    }
    if (cmd == "screenshot_region") {
        StartRegionSnip();
        return;
    }
    if (cmd == "instant_replay_action") {
        const auto st = runtime_.status();
        const bool isLive = st.result && st.value.recording_state == CE_RECORDING_LIVE;
        const bool replayOn = ReadBoolOr(runtime_, "Replay", "enabled", true);
        if (isLive && replayOn) {
            HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\GhostFrame_SaveReplay");
            if (ev) {
                SetEvent(ev);
                CloseHandle(ev);
                SyncFromRuntime("Saving Instant Replay clip...");
            } else {
                SyncFromRuntime("Replay buffer initializing...");
            }
        } else {
            ApplySettingsEdits({{"Replay", "enabled", replayOn ? "false" : "true"}},
                               replayOn ? "Instant Replay disabled" : "Instant Replay armed");
        }
        return;
    }
    if (cmd == "save_replay") {
        const auto st = runtime_.status();
        const bool isLive = st.result && st.value.recording_state == CE_RECORDING_LIVE;
        if (!isLive) {
            SyncFromRuntime("Start Recording with Replay ON to capture highlights");
            return;
        }
        if (!ReadBoolOr(runtime_, "Replay", "enabled", true)) {
            SyncFromRuntime("Enable Instant Replay first");
            return;
        }
        HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\GhostFrame_SaveReplay");
        if (ev) {
            SetEvent(ev);
            CloseHandle(ev);
            SyncFromRuntime("Saving Instant Replay clip...");
        } else {
            SyncFromRuntime("Replay buffer initializing...");
        }
        return;
    }
    if (cmd == "toggle_side_overlay") {
        ToggleSideOverlay();
        return;
    }
    if (cmd == "hide_overlay") {
        HideSideOverlay();
        return;
    }
    if (cmd == "overlay_close_done") {
        if (animClosing_)
            FinishHideSideOverlay();
        return;
    }
    if (cmd == "open_captures_folder") {
        const auto folder = ResolveCapturesFolder(runtime_);
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (cmd == "refresh_recordings") {
        RefreshRecentRecordings();
        SyncFromRuntime();
        return;
    }
    if (cmd == "play_recording") {
        std::filesystem::path clip;
        if (ResolveSafeClipPath(runtime_, JsonField(jsonUtf8, "name"), clip)) {
            ShellExecuteW(nullptr, L"open", clip.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else {
            RefreshRecentRecordings();
            SyncFromRuntime("Recording file not found");
        }
        return;
    }
    if (cmd == "reveal_recording") {
        std::filesystem::path clip;
        if (ResolveSafeClipPath(runtime_, JsonField(jsonUtf8, "name"), clip)) {
            const std::wstring args = L"/select,\"" + clip.wstring() + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        } else {
            RefreshRecentRecordings();
            SyncFromRuntime("Recording file not found");
        }
        return;
    }
    if (cmd == "delete_recording") {
        const std::string name = JsonField(jsonUtf8, "name");
        std::filesystem::path clip;
        if (!ResolveSafeClipPath(runtime_, name, clip)) {
            RefreshRecentRecordings();
            SyncFromRuntime("Recording file not found");
            return;
        }
        std::wstring from = clip.wstring();
        from.push_back(L'\0');
        from.push_back(L'\0');
        SHFILEOPSTRUCTW op{};
        op.hwnd = overlayHwnd_;
        op.wFunc = FO_DELETE;
        op.pFrom = from.data();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
        const int shRes = SHFileOperationW(&op);
        std::error_code ec;
        if (shRes != 0 && std::filesystem::exists(clip, ec)) {
            std::filesystem::remove(clip, ec);
        }
        RefreshRecentRecordings();
        SyncFromRuntime(("Deleted: " + name).c_str());
        return;
    }
    if (cmd == "set_setting") {
        const std::string sec = JsonField(jsonUtf8, "section");
        const std::string key = JsonField(jsonUtf8, "key");
        const std::string val = JsonField(jsonUtf8, "value");
        if (!sec.empty() && !key.empty()) {
            ApplySettingsEdits({{sec, key, val}}, nullptr);
        }
        return;
    }
    if (cmd == "set_hotkey_capture") {
        const bool active = JsonField(jsonUtf8, "active") == "true";
        (void)runtime_.setHotkeyCaptureActive(active);
        return;
    }
    if (cmd == "set_hotkey") {
        (void)runtime_.setHotkeyCaptureActive(false);
        const std::string key = JsonField(jsonUtf8, "key");
        const std::string val = JsonField(jsonUtf8, "value");
        if (!key.empty()) {
            ApplySettingsEdits({{"Hotkeys", key, val}}, "Shortcut updated");
        }
        return;
    }
    if (cmd == "refresh_games") {
        SyncFromRuntime();
        return;
    }
    if (cmd == "add_manual_game") {
        const std::string exe = JsonField(jsonUtf8, "exe");
        if (!exe.empty()) {
            const ghostframe::Status st = runtime_.addManualGame(exe);
            if (!st) {
                SyncFromRuntime(st.message());
            } else {
                const std::filesystem::path p(Utf8ToWide(exe));
                const std::string label = p.has_filename() ? WideToUtf8(p.filename().wstring()) : exe;
                SyncFromRuntime(("Added game: " + label).c_str());
            }
        }
        return;
    }
    if (cmd == "remove_manual_game") {
        const std::string exe = JsonField(jsonUtf8, "exe");
        if (!exe.empty()) {
            const ghostframe::Status st = runtime_.removeManualGame(exe);
            SyncFromRuntime(st ? ("Removed: " + exe).c_str() : st.message());
        }
        return;
    }
    if (cmd == "browse_game_exe") {
        const std::string picked = BrowseForExecutable(overlayHwnd_);
        if (!picked.empty()) {
            const ghostframe::Status st = runtime_.addManualGame(picked);
            if (!st) {
                SyncFromRuntime(st.message());
            } else {
                const std::filesystem::path p(Utf8ToWide(picked));
                const std::string label = p.has_filename() ? WideToUtf8(p.filename().wstring()) : picked;
                SyncFromRuntime(("Added game: " + label).c_str());
            }
        }
        return;
    }
    if (cmd == "set_capture_mode") {
        std::string mode = JsonField(jsonUtf8, "mode");
        for (char& c : mode)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (mode != "game")
            mode = "desktop";
        const ghostframe::Status st = runtime_.setCaptureMode(mode);
        SyncFromRuntime(st ? (mode == "game" ? "Game Mode (strict game-only)" : "Desktop Mode") : st.message());
        return;
    }
    if (cmd == "select_target_game") {
        const std::string exe = JsonField(jsonUtf8, "exe");
        uint32_t pid = 0;
        const std::string pidStr = JsonField(jsonUtf8, "pid");
        if (!pidStr.empty()) {
            try {
                pid = static_cast<uint32_t>(std::stoul(pidStr));
            } catch (...) {
                pid = 0;
            }
        }
        if (!exe.empty() || pid != 0) {
            const ghostframe::Status st = runtime_.selectGameTarget(exe, pid);
            SyncFromRuntime(st ? ("Target: " + exe).c_str() : st.message());
        }
        return;
    }
    if (cmd == "set_codec") {
        ApplySettingsEdits({{"Video", "encoder", "auto"}}, nullptr);
        return;
    }
    if (cmd == "set_audio_codec") {
        ApplySettingsEdits({{"Audio", "codec", "flac"}}, nullptr);
        return;
    }
    if (cmd == "set_resolution") {
        const std::string res = NormalizeResolutionToken(JsonField(jsonUtf8, "resolution"));
        ApplySettingsEdits({{"VideoScaling", "enabled", res == "native" ? "false" : "true"},
                            {"VideoScaling", "output_resolution", res}},
                           res == "native" ? "Resolution: Original" : nullptr);
        return;
    }
    if (cmd == "set_video") {
        std::vector<std::tuple<std::string, std::string, std::string>> edits;
        const std::string fps = JsonField(jsonUtf8, "fps");
        const std::string br = JsonField(jsonUtf8, "bitrate");
        const std::string maxBr = JsonField(jsonUtf8, "max_bitrate");
        if (!fps.empty())
            edits.emplace_back("Video", "fps", NormalizeFpsToken(fps));
        if (!br.empty())
            edits.emplace_back("Video", "bitrate", br);
        if (!maxBr.empty())
            edits.emplace_back("Video", "max_bitrate", maxBr);
        if (!edits.empty())
            ApplySettingsEdits(edits, nullptr);
        return;
    }
    if (cmd == "set_quality_preset") {
        struct QualityProfile {
            const char* name;
            const char* nvencPreset;
            const char* nvencTuning;
            const char* multipass;
            const char* spatialAq;
            const char* temporalAq;
            const char* amfPreset;
            const char* qsvPreset;
            const char* mfQualityVsSpeed;
        };
        static constexpr QualityProfile kProfiles[] = {
            {"original", "p6", "hq", "qres", "true", "true", "high_quality", "slow", "100"},
            {"high", "p4", "hq", "disabled", "false", "false", "quality", "medium", "75"},
            {"balanced", "p2", "hq", "disabled", "false", "false", "balanced", "fast", "50"},
            {"fast", "p1", "ll", "disabled", "false", "false", "speed", "veryfast", "0"},
        };
        const std::string preset = NormalizeQualityPresetToken(JsonField(jsonUtf8, "preset"));
        for (const auto& prof : kProfiles) {
            if (preset == prof.name) {
                ApplySettingsEdits({{"Video", "quality_preset", prof.name},
                                    {"NVENC", "preset", prof.nvencPreset},
                                    {"NVENC", "tuning", prof.nvencTuning},
                                    {"NVENC", "multipass", prof.multipass},
                                    {"NVENC", "spatial_aq", prof.spatialAq},
                                    {"NVENC", "temporal_aq", prof.temporalAq},
                                    {"NVENC", "aq_strength", "8"},
                                    {"NVENC", "lookahead", "off"},
                                    {"AMF", "preset", prof.amfPreset},
                                    {"AMF", "spatial_aq", prof.spatialAq},
                                    {"QuickSync", "preset", prof.qsvPreset},
                                    {"MediaFoundation", "quality_vs_speed", prof.mfQualityVsSpeed}},
                                   nullptr);
                break;
            }
        }
        return;
    }
}

std::string GhostFrameUi::BuildStateJson(const char* optionalToast) const {
    const auto st = runtime_.status();
    const int32_t recState = st.result ? st.value.recording_state : CE_RECORDING_IDLE;
    const LiveSharedTelemetry live = ReadLiveSharedTelemetry();

    ce_readiness_info_t readiness{};
    readiness.struct_size = sizeof(readiness);
    const bool readinessOk = runtime_.readiness(readiness).ok();
    const char* recorderStatus = "initializing";
    std::string recorderDetail = readinessOk ? readiness.detail : "Initializing recorder...";
    if (readinessOk) {
        switch (readiness.state) {
            case CE_READINESS_READY:
                recorderStatus = "ready";
                if (recorderDetail.empty()) {
                    recorderDetail = readiness.encoder_name[0]
                                         ? (std::string("Ready (") + readiness.encoder_name + ")")
                                         : "Recorder ready";
                }
                break;
            case CE_READINESS_ERROR:
                recorderStatus = "error";
                if (recorderDetail.empty())
                    recorderDetail = "Recorder initialization error";
                break;
            case CE_READINESS_RECORDING:
                recorderStatus = "recording";
                break;
            case CE_READINESS_PAUSED:
                recorderStatus = "paused";
                break;
            case CE_READINESS_INITIALIZING:
            default:
                recorderStatus = "initializing";
                if (recorderDetail.empty())
                    recorderDetail = "Setting up encoder & capture...";
                break;
        }
    }
    const bool isPaused = live.paused || (readinessOk && readiness.state == CE_READINESS_PAUSED);

    std::vector<ce_game_info_t> games;
    (void)runtime_.queryGames(games);

    std::string captureMode = (readinessOk && readiness.capture_mode[0])
                                  ? std::string(readiness.capture_mode)
                                  : ReadSettingOr(runtime_, "Capture", "mode", "desktop");
    for (char& c : captureMode)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (captureMode != "game")
        captureMode = "desktop";

    const std::string targetExe = (readinessOk && readiness.target_exe[0])
                                      ? std::string(readiness.target_exe)
                                      : ReadSettingOr(runtime_, "Capture", "target_process", "");
    const uint32_t targetPid = readinessOk ? readiness.target_pid : 0;

    std::string elapsed = "00:00";
    if (recState == CE_RECORDING_LIVE && liveSinceMs_ != 0) {
        const uint64_t secs = (GetTickCount64() - liveSinceMs_) / 1000;
        char buf[16];
        snprintf(buf, sizeof(buf), "%02llu:%02llu",
                 static_cast<unsigned long long>(secs / 60),
                 static_cast<unsigned long long>(secs % 60));
        elapsed = buf;
    }

    const std::string fps = NormalizeFpsToken(ReadSettingOr(runtime_, "Video", "fps", "original"));
    const std::string brSetting = ReadSettingOr(runtime_, "Video", "bitrate", "auto");
    const bool bitrateAuto = IsAutoToken(brSetting);
    const int brMbps = ExtractMbps(brSetting, 75);
    const std::string qPreset =
        NormalizeQualityPresetToken(ReadSettingOr(runtime_, "Video", "quality_preset", "original"));
    const std::string encoder = "auto";
    const std::string audioCodec = "flac";
    const bool scalingOn = ReadBoolOr(runtime_, "VideoScaling", "enabled", false);
    const std::string resolution =
        scalingOn ? NormalizeResolutionToken(ReadSettingOr(runtime_, "VideoScaling", "output_resolution", "native"))
                  : std::string("native");
    const bool sysAudio = ReadBoolOr(runtime_, "SystemAudio", "enabled", true);
    const bool micAudio = ReadBoolOr(runtime_, "Microphone", "enabled", false);
    const bool replayOn = ReadBoolOr(runtime_, "Replay", "enabled", true);
    int replaySec = 30;
    try {
        replaySec = std::clamp(std::stoi(ReadSettingOr(runtime_, "Replay", "duration_seconds", "30")), 10, 300);
    } catch (...) {}

    const std::string hkRec = ReadSettingOr(runtime_, "Hotkeys", "start_stop", "F9");
    const std::string hkPause = ReadSettingOr(runtime_, "Hotkeys", "pause_resume", "CTRL+P");
    const std::string hkOv = ReadSettingOr(runtime_, "Hotkeys", "side_overlay", "ALT+Z");
    const std::string hkRep = ReadSettingOr(runtime_, "Hotkeys", "save_replay", "ALT+F10");
    const std::string hkShot = ReadSettingOr(runtime_, "Hotkeys", "screenshot", "CTRL+0");
    const std::string hkReg = ReadSettingOr(runtime_, "Hotkeys", "region_screenshot", "CTRL+SHIFT+S");

    std::string j = "{";
    j += "\"overlayOpen\":" + std::string(IsOverlayVisible() ? "true" : "false");
    j += ",\"recordingState\":" + std::to_string(recState);
    j += ",\"paused\":" + std::string(isPaused ? "true" : "false");
    j += ",\"recorderStatus\":\"" + EscapeJson(recorderStatus) + "\"";
    j += ",\"recorderStatusDetail\":\"" + EscapeJson(recorderDetail) + "\"";
    j += ",\"captureMode\":\"" + EscapeJson(captureMode) + "\"";
    j += ",\"targetExe\":\"" + EscapeJson(targetExe) + "\"";
    j += ",\"targetPid\":" + std::to_string(targetPid);
    j += ",\"elapsedText\":\"" + EscapeJson(elapsed) + "\"";
    j += ",\"fps\":\"" + EscapeJson(fps) + "\"";
    j += ",\"bitrateAuto\":" + std::string(bitrateAuto ? "true" : "false");
    j += ",\"bitrateMbps\":" + std::to_string(brMbps);
    j += ",\"smartBitrateMbps\":" + std::to_string(live.smartBitrateMbps);
    j += ",\"qualityPreset\":\"" + EscapeJson(qPreset) + "\"";
    j += ",\"encoder\":\"" + EscapeJson(encoder) + "\"";
    j += ",\"audioCodec\":\"" + EscapeJson(audioCodec) + "\"";
    j += ",\"resolution\":\"" + EscapeJson(resolution) + "\"";
    j += ",\"systemAudio\":" + std::string(sysAudio ? "true" : "false");
    j += ",\"micAudio\":" + std::string(micAudio ? "true" : "false");
    j += ",\"replayEnabled\":" + std::string(replayOn ? "true" : "false");
    j += ",\"replaySeconds\":" + std::to_string(replaySec);
    j += ",\"hkRecord\":\"" + EscapeJson(hkRec) + "\"";
    j += ",\"hkPauseResume\":\"" + EscapeJson(hkPause) + "\"";
    j += ",\"hkSideOverlay\":\"" + EscapeJson(hkOv) + "\"";
    j += ",\"hkSaveReplay\":\"" + EscapeJson(hkRep) + "\"";
    j += ",\"hkScreenshot\":\"" + EscapeJson(hkShot) + "\"";
    j += ",\"hkRegionShot\":\"" + EscapeJson(hkReg) + "\"";
    j += ",\"recentClips\":[";
    for (size_t i = 0; i < recentClips_.size(); ++i) {
        if (i != 0)
            j += ",";
        j += "{\"name\":\"" + EscapeJson(recentClips_[i].name) + "\",\"size\":\"" +
             EscapeJson(recentClips_[i].sizeText) + "\"}";
    }
    j += "]";

    j += ",\"detectedGames\":[";
    bool firstDet = true;
    for (const auto& g : games) {
        if ((g.flags & CE_GAME_FLAG_DETECTED) == 0)
            continue;
        if (!firstDet)
            j += ",";
        firstDet = false;
        const bool hooked = (g.flags & CE_GAME_FLAG_HOOKED) != 0;
        const bool activeCap = (g.flags & CE_GAME_FLAG_ACTIVE_CAPTURE) != 0;
        const bool manual = (g.flags & CE_GAME_FLAG_MANUAL) != 0;
        const bool selected = (g.flags & CE_GAME_FLAG_SELECTED) != 0;
        const bool eligible =
            (g.flags & (CE_GAME_FLAG_MANUAL | CE_GAME_FLAG_PROFILE | CE_GAME_FLAG_HOOKED |
                        CE_GAME_FLAG_ACTIVE_CAPTURE | CE_GAME_FLAG_SELECTED)) != 0;
        j += "{\"pid\":" + std::to_string(g.pid);
        j += ",\"exe\":\"" + EscapeJson(g.exe_name) + "\"";
        j += ",\"title\":\"" + EscapeJson(g.display_name) + "\"";
        j += ",\"api\":\"" + EscapeJson(g.graphics_api) + "\"";
        j += ",\"captureMode\":\"" + EscapeJson(g.capture_mode) + "\"";
        j += ",\"hooked\":" + std::string(hooked ? "true" : "false");
        j += ",\"activeCapture\":" + std::string(activeCap ? "true" : "false");
        j += ",\"manual\":" + std::string(manual ? "true" : "false");
        j += ",\"selected\":" + std::string(selected ? "true" : "false");
        j += ",\"captureEligible\":" + std::string(eligible ? "true" : "false");
        j += "}";
    }
    j += "]";

    j += ",\"manualGames\":[";
    std::vector<std::string> seenManual;
    bool firstMan = true;
    for (const auto& g : games) {
        if ((g.flags & CE_GAME_FLAG_MANUAL) == 0 || g.exe_name[0] == '\0')
            continue;
        const std::string exe(g.exe_name);
        const bool dup = std::any_of(seenManual.begin(), seenManual.end(),
                                     [&](const std::string& prev) { return EqualsIgnoreCase(prev, exe); });
        if (dup)
            continue;
        seenManual.push_back(exe);
        if (!firstMan)
            j += ",";
        firstMan = false;
        j += "\"" + EscapeJson(exe) + "\"";
    }
    j += "]";
    if (optionalToast && *optionalToast) {
        j += ",\"toast\":\"" + EscapeJson(optionalToast) + "\"";
    }
    j += "}";
    return j;
}

void GhostFrameUi::SyncFromRuntime(const char* optionalToast) {
    const auto st = runtime_.status();
    const int32_t recState = st.result ? st.value.recording_state : CE_RECORDING_IDLE;
    if (recState == CE_RECORDING_LIVE && lastRecordingState_ != CE_RECORDING_LIVE) {
        liveSinceMs_ = GetTickCount64();
    } else if (recState == CE_RECORDING_IDLE) {
        if (lastRecordingState_ != CE_RECORDING_IDLE)
            RefreshRecentRecordings();
        liveSinceMs_ = 0;
    }
    lastRecordingState_ = recState;

    const std::string json = BuildStateJson(optionalToast);
    if (overlayWebView_)
        overlayWebView_->PostJson(json);
}

LRESULT CALLBACK GhostFrameUi::OverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    GhostFrameUi* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<GhostFrameUi*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<GhostFrameUi*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        switch (msg) {
            case WM_SIZE:
                if (self->overlayWebView_) {
                    self->overlayWebView_->Resize(LOWORD(lParam), HIWORD(lParam));
                }
                return 0;
            case WM_TIMER:
                if (wParam == kHideAnimTimerId) {
                    self->FinishHideSideOverlay();
                    return 0;
                }
                if (wParam == kStateRefreshTimerId) {
                    if (self->IsOverlayVisible() && self->lastRecordingState_ != CE_RECORDING_LIVE)
                        self->SyncFromRuntime();
                    return 0;
                }
                if (wParam == kOutsideClickTimerId) {
                    if (self->IsOverlayVisible() && !self->animClosing_) {
                        const SHORT btns =
                            GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON);
                        const bool down = (btns & 0x8000) != 0;
                        if (down && !self->outsideMouseWasDown_ &&
                            (GetTickCount64() - self->overlayShownAtMs_) >= 160) {
                            POINT pt{};
                            RECT rc{};
                            if (GetCursorPos(&pt) && GetWindowRect(hwnd, &rc) && !PtInRect(&rc, pt)) {
                                self->HideSideOverlay();
                            }
                        }
                        self->outsideMouseWasDown_ = down;
                    }
                    return 0;
                }
                break;
            case WM_ACTIVATE:
                if (LOWORD(wParam) == WA_INACTIVE) {
                    (void)self->runtime_.setHotkeyCaptureActive(false);
                    if (self->IsOverlayVisible() && !self->animClosing_ && !self->shuttingDown_ &&
                        (GetTickCount64() - self->overlayShownAtMs_) >= 120) {
                        POINT pt{};
                        RECT rc{};
                        if (!GetCursorPos(&pt) || !GetWindowRect(hwnd, &rc) || !PtInRect(&rc, pt)) {
                            self->HideSideOverlay();
                        }
                    }
                }
                break;
            case WM_KEYDOWN:
                if (wParam == VK_ESCAPE) {
                    self->HideSideOverlay();
                    return 0;
                }
                break;
            case WM_CLOSE:
                if (!self->shuttingDown_) {
                    self->HideSideOverlay();
                    return 0;
                }
                break;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}
