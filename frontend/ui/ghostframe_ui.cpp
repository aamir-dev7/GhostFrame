#include "frontend/ui/ghostframe_ui.h"

#include <dwmapi.h>
#include <dxgi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "common/capture/encoder_capacity_cache.h"
#include "common/config/config_ini_reader.h"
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

// Defined further down; the process-icon path needs them before that point.
std::string WideToUtf8(const std::wstring& w);
std::wstring Utf8ToWide(const std::string& s);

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
        const auto appendCodePoint = [&val](uint32_t cp) {
            if (cp < 0x80) {
                val.push_back(static_cast<char>(cp));
            } else if (cp < 0x800) {
                val.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                val.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            } else if (cp < 0x10000) {
                val.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                val.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                val.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            } else {
                val.push_back(static_cast<char>(0xF0u | (cp >> 18)));
                val.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
                val.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                val.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            }
        };
        const auto readHex4 = [&](size_t at, uint32_t& out) {
            if (at + 4 > json.size())
                return false;
            out = 0;
            for (size_t i = 0; i < 4; ++i) {
                const char c = json[at + i];
                out <<= 4;
                if (c >= '0' && c <= '9')
                    out |= static_cast<uint32_t>(c - '0');
                else if (c >= 'a' && c <= 'f')
                    out |= static_cast<uint32_t>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F')
                    out |= static_cast<uint32_t>(c - 'A' + 10);
                else
                    return false;
            }
            return true;
        };
        while (pos < json.size() && json[pos] != '"') {
            if (json[pos] == '\\' && pos + 1 < json.size()) {
                ++pos;
                switch (json[pos]) {
                    case '"': val.push_back('"'); break;
                    case '\\': val.push_back('\\'); break;
                    case '/': val.push_back('/'); break;
                    case 'b': val.push_back('\b'); break;
                    case 'f': val.push_back('\f'); break;
                    case 'n': val.push_back('\n'); break;
                    case 'r': val.push_back('\r'); break;
                    case 't': val.push_back('\t'); break;
                    case 'u': {
                        // WebView2 may escape non-ASCII as \uXXXX (with surrogate
                        // pairs); decode to UTF-8 instead of dropping the escape.
                        uint32_t cp = 0;
                        if (readHex4(pos + 1, cp)) {
                            pos += 4;
                            if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 < json.size() && json[pos + 1] == '\\' &&
                                json[pos + 2] == 'u') {
                                uint32_t low = 0;
                                if (readHex4(pos + 3, low) && low >= 0xDC00 && low <= 0xDFFF) {
                                    cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                                    pos += 6;
                                }
                            }
                            appendCodePoint(cp);
                        }
                        break;
                    }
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

// ---- Target-window preview (lightweight: one frame on demand, 320px JPEG) ----
// The preview is a confirmation aid only: it never starts a capture session and
// adds no per-frame cost to recording. PrintWindow is tried first (works even
// when the game window is partially covered); a near-black result (typical for
// exclusive-fullscreen DirectX) falls back to a screen BitBlt of the client
// rect, and if that is also black no preview is shown.
struct PreviewWindowSearch {
    DWORD pid = 0;
    HWND best = nullptr;
    LONG bestArea = 0;
};

BOOL CALLBACK FindPreviewWindowProc(HWND hwnd, LPARAM lParam) {
    auto* search = reinterpret_cast<PreviewWindowSearch*>(lParam);
    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr)
        return TRUE;
    // A minimized window renders nothing (its rect sits at -32000,-32000),
    // so capturing it only yields black frames; skip it.
    if (IsIconic(hwnd))
        return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != search->pid)
        return TRUE;
    RECT rect{};
    if (!GetWindowRect(hwnd, &rect))
        return TRUE;
    const LONG area = (rect.right - rect.left) * (rect.bottom - rect.top);
    if (area > search->bestArea && rect.right > rect.left && rect.bottom > rect.top) {
        search->bestArea = area;
        search->best = hwnd;
    }
    return TRUE;
}

bool CaptureWindowBgra(HWND hwnd, bool viaPrintWindow, std::vector<uint8_t>& out, int& width, int& height) {
    RECT client{};
    if (!GetClientRect(hwnd, &client) || client.right <= client.left || client.bottom <= client.top)
        return false;
    width = static_cast<int>(client.right - client.left);
    height = static_cast<int>(client.bottom - client.top);
    if (width < 16 || height < 16 || width > 8192 || height > 8192)
        return false;

    HDC screenDc = GetDC(nullptr);
    if (!screenDc)
        return false;
    HDC memDc = CreateCompatibleDC(screenDc);
    if (!memDc) {
        ReleaseDC(nullptr, screenDc);
        return false;
    }
    HBITMAP bitmap = CreateCompatibleBitmap(screenDc, width, height);
    if (!bitmap) {
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
        return false;
    }
    HGDIOBJ previous = SelectObject(memDc, bitmap);
    bool painted = false;
    if (viaPrintWindow) {
        painted = PrintWindow(hwnd, memDc, PW_CLIENTONLY | PW_RENDERFULLCONTENT) != FALSE;
    } else {
        POINT origin{client.left, client.top};
        ClientToScreen(hwnd, &origin);
        painted = BitBlt(memDc, 0, 0, width, height, screenDc, origin.x, origin.y, SRCCOPY) != FALSE;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;  // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    out.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0);
    const int lines = GetDIBits(memDc, bitmap, 0, static_cast<UINT>(height), out.data(), &info, DIB_RGB_COLORS);
    SelectObject(memDc, previous);
    DeleteObject(bitmap);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return painted && lines == height;
}

double AverageSampledLuminance(const std::vector<uint8_t>& bgra) {
    if (bgra.empty())
        return 0.0;
    uint64_t sum = 0;
    uint64_t count = 0;
    for (size_t i = 0; i + 3 < bgra.size(); i += 64) {  // every 16th pixel
        sum += static_cast<uint64_t>(bgra[i]) + bgra[i + 1] + bgra[i + 2];
        ++count;
    }
    return count == 0 ? 0.0 : static_cast<double>(sum) / (static_cast<double>(count) * 3.0);
}

std::string Base64EncodeBytes(const uint8_t* data, size_t size) {
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((size + 2) / 3) * 4);
    for (size_t i = 0; i < size; i += 3) {
        const size_t remaining = size - i;
        uint32_t triple = static_cast<uint32_t>(data[i]) << 16;
        if (remaining > 1)
            triple |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (remaining > 2)
            triple |= data[i + 2];
        out += kAlphabet[(triple >> 18) & 0x3Fu];
        out += kAlphabet[(triple >> 12) & 0x3Fu];
        out += remaining > 1 ? kAlphabet[(triple >> 6) & 0x3Fu] : '=';
        out += remaining > 2 ? kAlphabet[triple & 0x3Fu] : '=';
    }
    return out;
}

std::string EncodeBgraAsJpegDataUri(const std::vector<uint8_t>& bgra, int width, int height) {
    // Downscale to at most 320px wide (nearest neighbour is plenty for a
    // confirmation thumbnail and keeps this path's cost negligible).
    constexpr int kMaxPreviewWidth = 320;
    int outWidth = width;
    int outHeight = height;
    std::vector<uint8_t> pixels = bgra;
    if (width > kMaxPreviewWidth) {
        outWidth = kMaxPreviewWidth;
        outHeight = std::max(1, height * kMaxPreviewWidth / width);
        pixels.assign(static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 4u, 0);
        for (int y = 0; y < outHeight; ++y) {
            const int srcY = y * height / outHeight;
            for (int x = 0; x < outWidth; ++x) {
                const int srcX = x * width / outWidth;
                const size_t src = (static_cast<size_t>(srcY) * static_cast<size_t>(width) + srcX) * 4u;
                const size_t dst = (static_cast<size_t>(y) * static_cast<size_t>(outWidth) + x) * 4u;
                pixels[dst] = bgra[src];
                pixels[dst + 1] = bgra[src + 1];
                pixels[dst + 2] = bgra[src + 2];
                pixels[dst + 3] = 255;
            }
        }
    }

    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE)
        return {};

    IWICImagingFactory* factory = nullptr;
    IStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* options = nullptr;
    HGLOBAL global = nullptr;
    std::string dataUri;
    do {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
            break;
        global = GlobalAlloc(GMEM_MOVEABLE, 0);
        if (!global || FAILED(CreateStreamOnHGlobal(global, FALSE, &stream)))
            break;
        if (FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder)))
            break;
        if (FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache)))
            break;
        // The options bag is an OUT parameter of CreateNewFrame and must be
        // handed to Initialize (passing nullptr here made every encode fail,
        // which is why previews came up empty). Mirrors screenshot_encoding.
        if (FAILED(encoder->CreateNewFrame(&frame, &options)))
            break;
        if (FAILED(frame->Initialize(options)))
            break;
        if (FAILED(frame->SetSize(static_cast<UINT>(outWidth), static_cast<UINT>(outHeight))))
            break;
        WICPixelFormatGUID pixelFormat = GUID_WICPixelFormat32bppBGRA;
        if (FAILED(frame->SetPixelFormat(&pixelFormat)))
            break;
        // The JPEG encoder does not support 32bpp BGRA: SetPixelFormat returns
        // the closest format it accepts (24bpp BGR). Rejecting that made every
        // preview encode fail (PNG screenshots keep BGRA, so the same check is
        // fine there). Accept what WIC picked and convert when needed.
        const UINT pitch = static_cast<UINT>(outWidth) * 4u;
        if (pixelFormat == GUID_WICPixelFormat32bppBGRA) {
            if (FAILED(frame->WritePixels(static_cast<UINT>(outHeight), pitch,
                                          static_cast<UINT>(pixels.size()), pixels.data())))
                break;
        } else if (pixelFormat == GUID_WICPixelFormat24bppBGR) {
            std::vector<uint8_t> bgr(static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 3u, 0);
            for (int y = 0; y < outHeight; ++y) {
                for (int x = 0; x < outWidth; ++x) {
                    const size_t src = (static_cast<size_t>(y) * outWidth + x) * 4u;
                    const size_t dst = (static_cast<size_t>(y) * outWidth + x) * 3u;
                    bgr[dst] = pixels[src];
                    bgr[dst + 1] = pixels[src + 1];
                    bgr[dst + 2] = pixels[src + 2];
                }
            }
            if (FAILED(frame->WritePixels(static_cast<UINT>(outHeight), static_cast<UINT>(outWidth) * 3u,
                                          static_cast<UINT>(bgr.size()), bgr.data())))
                break;
        } else {
            break;  // encoder picked an unexpected format: no preview this tick
        }
        if (FAILED(frame->Commit()) || FAILED(encoder->Commit()))
            break;
        HGLOBAL written = nullptr;
        if (FAILED(GetHGlobalFromStream(stream, &written)) || !written)
            break;
        const SIZE_T size = GlobalSize(written);
        const void* locked = GlobalLock(written);
        if (locked && size > 0) {
            dataUri = "data:image/jpeg;base64," +
                      Base64EncodeBytes(static_cast<const uint8_t*>(locked), size);
        }
        if (locked)
            GlobalUnlock(written);
    } while (false);

    if (options)
        options->Release();
    if (frame)
        frame->Release();
    if (encoder)
        encoder->Release();
    if (stream)
        stream->Release();
    if (factory)
        factory->Release();
    if (global)
        GlobalFree(global);
    return dataUri;
}

std::string CaptureProcessPreviewDataUri(uint32_t pid) {
    if (pid == 0)
        return {};
    PreviewWindowSearch search;
    search.pid = pid;
    EnumWindows(FindPreviewWindowProc, reinterpret_cast<LPARAM>(&search));
    if (!search.best)
        return {};
    std::vector<uint8_t> bgra;
    int width = 0;
    int height = 0;
    if (!CaptureWindowBgra(search.best, true, bgra, width, height))
        return {};
    const double printLuminance = AverageSampledLuminance(bgra);
    if (printLuminance < 6.0) {
        // PrintWindow came back black (common for hardware-accelerated games):
        // try copying what is actually on screen inside the client rect.
        std::vector<uint8_t> screenBgra;
        int screenW = 0;
        int screenH = 0;
        const bool screenOk = CaptureWindowBgra(search.best, false, screenBgra, screenW, screenH);
        const double screenLuminance = screenOk ? AverageSampledLuminance(screenBgra) : 0.0;
        if (screenOk && screenLuminance >= 1.5) {
            bgra = std::move(screenBgra);
            width = screenW;
            height = screenH;
        } else if (printLuminance < 1.5) {
            return {};  // genuinely black from both routes: no preview frame
        }
        // else: very dark scene (night/dark game) — keep the PrintWindow frame
    }
    return EncodeBgraAsJpegDataUri(bgra, width, height);
}

// Small RGBA images (process icons) encode far better as PNG: crisp at 16 px
// and lossless, which is what makes them look like Task Manager's icons.
std::string EncodeRgbaAsPngDataUri(const std::vector<uint8_t>& rgba, int width, int height) {
    if (rgba.empty() || width <= 0 || height <= 0)
        return {};
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE)
        return {};

    IWICImagingFactory* factory = nullptr;
    IStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* options = nullptr;
    HGLOBAL global = nullptr;
    std::string dataUri;
    do {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
            break;
        global = GlobalAlloc(GMEM_MOVEABLE, 0);
        if (!global || FAILED(CreateStreamOnHGlobal(global, FALSE, &stream)))
            break;
        if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)))
            break;
        if (FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache)))
            break;
        if (FAILED(encoder->CreateNewFrame(&frame, &options)))
            break;
        if (FAILED(frame->Initialize(options)))
            break;
        if (FAILED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height))))
            break;
        WICPixelFormatGUID pixelFormat = GUID_WICPixelFormat32bppRGBA;
        if (FAILED(frame->SetPixelFormat(&pixelFormat)) || pixelFormat != GUID_WICPixelFormat32bppRGBA)
            break;
        const UINT pitch = static_cast<UINT>(width) * 4u;
        if (FAILED(frame->WritePixels(static_cast<UINT>(height), pitch, static_cast<UINT>(rgba.size()),
                                      const_cast<BYTE*>(rgba.data()))))
            break;
        if (FAILED(frame->Commit()) || FAILED(encoder->Commit()))
            break;
        HGLOBAL written = nullptr;
        if (FAILED(GetHGlobalFromStream(stream, &written)) || !written)
            break;
        const SIZE_T size = GlobalSize(written);
        const void* locked = GlobalLock(written);
        if (locked && size > 0)
            dataUri = "data:image/png;base64," + Base64EncodeBytes(static_cast<const uint8_t*>(locked), size);
        if (locked)
            GlobalUnlock(written);
    } while (false);

    if (options)
        options->Release();
    if (frame)
        frame->Release();
    if (encoder)
        encoder->Release();
    if (stream)
        stream->Release();
    if (factory)
        factory->Release();
    if (global)
        GlobalFree(global);
    return dataUri;
}

// Resolves the executable behind a pid through the documented image-name query
// so the shell can hand back the very icon Explorer and Task Manager display.
std::string QueryProcessImagePath(uint32_t pid) {
    if (pid == 0)
        return {};
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return {};
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    std::string narrow;
    if (QueryFullProcessImageNameW(process, 0, path.data(), &size) && size > 0) {
        path.resize(size);
        narrow = WideToUtf8(path);
    }
    CloseHandle(process);
    return narrow;
}

std::string EncodeShellIconDataUri(HICON icon) {
    if (!icon)
        return {};
    const int extent = 32;  // large icon size: crisp when scaled to 16 px
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = extent;
    bmi.bmiHeader.biHeight = -extent;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits)
        return {};
    HDC dc = CreateCompatibleDC(nullptr);
    std::string dataUri;
    if (dc) {
        HGDIOBJ previous = SelectObject(dc, dib);
        DrawIconEx(dc, 0, 0, icon, extent, extent, 0, nullptr, DI_NORMAL);
        SelectObject(dc, previous);
        const auto* pixels = static_cast<const uint8_t*>(bits);
        std::vector<uint8_t> rgba(static_cast<size_t>(extent) * static_cast<size_t>(extent) * 4u, 0);
        for (size_t i = 0; i < rgba.size(); i += 4) {
            rgba[i] = pixels[i + 2];
            rgba[i + 1] = pixels[i + 1];
            rgba[i + 2] = pixels[i];
            rgba[i + 3] = pixels[i + 3];
        }
        dataUri = EncodeRgbaAsPngDataUri(rgba, extent, extent);
        DeleteDC(dc);
    }
    DeleteObject(dib);
    return dataUri;
}

// Japanese apps ship 256 px icons: the 32 px variant keeps the list identical
// to Task Manager. Falls back to the path-based shell icon when a process image
// cannot be opened (protected/elevated targets).
std::string ShellIconDataUriForProcess(uint32_t pid, const std::string& exeName) {
    SHFILEINFOW info{};
    int largeIconSize = 32;
    int smallIconSize = 16;
    using GetIconSizesForDpiFn = HRESULT(WINAPI*)(UINT, int*, int*);
    static GetIconSizesForDpiFn getIconSizesForDpi = []() -> GetIconSizesForDpiFn {
        HMODULE shell32 = LoadLibraryExW(L"shell32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!shell32)
            return nullptr;
        return reinterpret_cast<GetIconSizesForDpiFn>(
            reinterpret_cast<void*>(GetProcAddress(shell32, "GetIconSizesForDpi")));
    }();
    if (getIconSizesForDpi)
        (void)getIconSizesForDpi(96, &smallIconSize, &largeIconSize);
    largeIconSize = std::clamp(largeIconSize, 16, 64);
    (void)smallIconSize;

    std::string imagePath = QueryProcessImagePath(pid);
    if (!imagePath.empty()) {
        const std::wstring widePath = Utf8ToWide(imagePath);
        if (!widePath.empty() &&
            SHGetFileInfoW(widePath.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON)) {
            if (info.hIcon) {
                std::string uri = EncodeShellIconDataUri(info.hIcon);
                DestroyIcon(info.hIcon);
                if (!uri.empty())
                    return uri;
            }
        }
    }
    if (!exeName.empty()) {
        // A bare exe name would be resolved against the current directory, so it
        // could pick up an unrelated file. Only use it when it names a real path
        // we failed to open above.
        const std::wstring wideExe = Utf8ToWide(exeName);
        if (wideExe.find_first_of(L"\\/") != std::wstring::npos &&
            SHGetFileInfoW(wideExe.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON)) {
            if (info.hIcon) {
                std::string uri = EncodeShellIconDataUri(info.hIcon);
                DestroyIcon(info.hIcon);
                if (!uri.empty())
                    return uri;
            }
        }
    }
    // Last resort: the generic application icon, never an empty gap.
    if (SHGetFileInfoW(L"x.exe", FILE_ATTRIBUTE_NORMAL, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON)) {
        if (info.hIcon) {
            std::string uri = EncodeShellIconDataUri(info.hIcon);
            DestroyIcon(info.hIcon);
            return uri;
        }
    }
    return {};
}

// Cached per-pid icon lookup. The candidate list is rebuilt on every state
// publish, so the cache is keyed by pid + exe and pruned to the live list; only
// genuinely new processes pay for icon extraction and PNG encoding.
std::vector<ProcessIconEntry> ResolveProcessIconDataUris(std::vector<ProcessIconEntry>& cache,
                                                         const std::vector<ce_game_info_t>& processes) {
    std::vector<ProcessIconEntry> resolved;
    resolved.reserve(processes.size());
    std::vector<ProcessIconEntry> nextCache;
    nextCache.reserve(cache.size());
    for (const auto& p : processes) {
        const std::string exe(p.exe_name);
        const auto hit = std::find_if(cache.begin(), cache.end(), [&](const ProcessIconEntry& entry) {
            return entry.pid == p.pid && EqualsIgnoreCase(entry.exe, exe);
        });
        if (hit != cache.end()) {
            nextCache.push_back(*hit);
            resolved.push_back(*hit);
            continue;
        }
        ProcessIconEntry entry{p.pid, exe, ShellIconDataUriForProcess(p.pid, exe)};
        nextCache.push_back(entry);
        resolved.push_back(std::move(entry));
    }
    cache = std::move(nextCache);
    return resolved;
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
        filenameUtf8.find('\\') != std::string::npos) {
        return false;
    }
    const std::wstring wname = Utf8ToWide(filenameUtf8);
    if (wname.empty() || wname == L"." || wname == L"..")
        return false;
    // The name must be a single leaf segment ("a..b.mkv" is fine, ".." traversal is not).
    const std::filesystem::path leaf(wname);
    if (leaf.filename().wstring() != wname)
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
    int32_t avDriftMs = 0;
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
        const uint32_t leadSamples = shm->runtimeState.wgcAudioLeadExcessSamples.load(std::memory_order_acquire);
        out.avDriftMs = static_cast<int32_t>(static_cast<uint64_t>(leadSamples) * 1000ull / 48000ull);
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

std::string WideToUtf8Text(const std::wstring& text) {
    return ce::config_text::WideToCodePage(text, CP_UTF8);
}

std::wstring IniValue(const ce::config_text::IniSection& section, const wchar_t* key) {
    const size_t keyLength = wcslen(key);
    for (const ce::config_text::IniLine& line : section.lines) {
        if (!line.hasEquals || line.key.size() != keyLength)
            continue;
        if (CompareStringOrdinal(line.key.c_str(), static_cast<int>(line.key.size()), key,
                                 static_cast<int>(keyLength), TRUE) == CSTR_EQUAL)
            return line.value;
    }
    return {};
}

bool IniBool(const ce::config_text::IniSection& section, const wchar_t* key, bool fallback) {
    const std::wstring value = IniValue(section, key);
    if (value.empty())
        return fallback;
    return CompareStringOrdinal(value.c_str(), static_cast<int>(value.size()), L"true", 4, TRUE) == CSTR_EQUAL ||
           value == L"1";
}

int IniInt(const ce::config_text::IniSection& section, const wchar_t* key, int fallback) {
    const std::wstring value = IniValue(section, key);
    if (value.empty())
        return fallback;
    try {
        return std::stoi(value);
    } catch (...) {
        return fallback;
    }
}

}

GhostFrameUi::GhostFrameUi(HINSTANCE hInstance, ghostframe::Runtime& runtime, Callbacks callbacks,
                           std::wstring settingsPath)
    : hInstance_(hInstance), runtime_(runtime), callbacks_(std::move(callbacks)), gpuName_(DetectPrimaryGpuName()),
      settingsPath_(std::move(settingsPath)) {}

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

void GhostFrameUi::HandleFinalized(const char* outputPath, bool ok, const char* message) {
    const std::string detail = message ? message : "";
    std::string msg;
    if (outputPath && *outputPath) {
        std::filesystem::path p(Utf8ToWide(outputPath));
        const std::string name = WideToUtf8(p.filename().wstring());
        if (!ok)
            msg = detail.empty() ? ("Recording failed: " + name) : (detail + ": " + name);
        else if (!detail.empty())
            msg = "Saved with issues: " + name + " (" + detail + ")";
        else
            msg = "Saved: " + name;
    } else if (!ok) {
        msg = detail.empty() ? "Recording failed" : detail;
    } else {
        msg = detail.empty() ? "Recording saved cleanly" : detail;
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
        if (EqualsIgnoreCase(sec, "Video") && EqualsIgnoreCase(key, "fps")) {
            edit.set(sec, key, NormalizeFpsToken(val));
        } else {
            // Encoder/codec values pass through as sent; settings validation
            // rejects unknown names with a diagnostic instead of this layer
            // silently rewriting the user's choice to auto/flac.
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

void GhostFrameUi::ApplySettingsChanges(
    const std::string& section,
    const std::vector<std::pair<std::string, std::optional<std::string>>>& edits, const char* successToast) {
    ghostframe::SettingsEdit edit;
    if (!runtime_.editSettings(edit)) {
        SyncFromRuntime("Settings unavailable right now");
        return;
    }
    for (const auto& [key, value] : edits) {
        const ghostframe::Status setStatus = value ? edit.set(section, key, *value) : edit.set(section, key, std::nullopt);
        if (!setStatus) {
            SyncFromRuntime("Failed to prepare setting");
            return;
        }
    }
    const ghostframe::Status status = edit.commit();
    if (!status) {
        std::string err = "Failed to save setting";
        std::vector<ghostframe::Diagnostic> diags;
        if (edit.diagnostics(diags) && !diags.empty() && !diags[0].message.empty())
            err = diags[0].message;
        SyncFromRuntime(err.c_str());
        return;
    }
    profilesCacheMs_ = 0;  // force a re-read on the next state push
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
    if (cmd == "install_update") {
        if (callbacks_.onInstallUpdate)
            callbacks_.onInstallUpdate();
        return;
    }
    if (cmd == "check_update") {
        if (callbacks_.onCheckUpdate)
            callbacks_.onCheckUpdate();
        return;
    }
    if (cmd == "save_profile" || cmd == "delete_profile") {
        const std::string section = JsonField(jsonUtf8, "section");
        if (section.empty()) {
            SyncFromRuntime("Profile section missing");
            return;
        }
        if (cmd == "delete_profile") {
            ApplySettingsChanges(section,
                                 {{"process", std::nullopt}, {"window_title", std::nullopt},
                                  {"window_match", std::nullopt}, {"video_capture", std::nullopt},
                                  {"dll_injection", std::nullopt}, {"monitor", std::nullopt},
                                  {"audio_enabled", std::nullopt}, {"audio_volume", std::nullopt},
                                  {"audio_muted", std::nullopt}},
                                 "Profile removed");
            return;
        }
        const auto optionalOrRemove = [](const std::string& value, const char* inheritToken) -> std::optional<std::string> {
            if (value.empty() || value == inheritToken)
                return std::nullopt;
            return value;
        };
        const std::string capture = JsonField(jsonUtf8, "capture");
        const std::string injection = JsonField(jsonUtf8, "injection");
        const std::string monitor = JsonField(jsonUtf8, "monitor");
        const std::string audio = JsonField(jsonUtf8, "audio");
        const std::string volume = JsonField(jsonUtf8, "volume");
        std::vector<std::pair<std::string, std::optional<std::string>>> edits;
        edits.emplace_back("video_capture", optionalOrRemove(capture, "inherit"));
        edits.emplace_back("dll_injection", optionalOrRemove(injection, "auto"));
        edits.emplace_back("monitor", optionalOrRemove(monitor, "inherit"));
        if (audio == "true" || audio == "false")
            edits.emplace_back("audio_enabled", audio);
        if (!volume.empty())
            edits.emplace_back("audio_volume", volume);
        ApplySettingsChanges(section, edits, "Profile saved");
        return;
    }
    if (cmd == "low_end_mode") {
        // Potato-PC bundle from the 2026 low-end guidance: 720p30, the
        // cheapest encoder preset and auto bitrate, all in one atomic commit.
        ApplySettingsEdits({{"VideoScaling", "enabled", "true"},
                            {"VideoScaling", "output_resolution", "720p"},
                            {"Video", "fps", "30"},
                            {"Video", "quality_preset", "fast"},
                            {"Video", "bitrate", "auto"},
                            {"Video", "max_bitrate", "auto"}},
                           "Low-end mode applied: 720p, 30 FPS, fast preset, auto bitrate");
        return;
    }
    if (cmd == "test_pc") {
        ce_readiness_info_t info{};
        info.struct_size = sizeof(info);
        const bool ready = runtime_.readiness(info).ok();
        const std::string encoder = ready && info.encoder_name[0] ? std::string(info.encoder_name) : std::string();
        if (encoder.empty()) {
            SyncFromRuntime("Test my PC: no encoder selected yet - start a recording once, then retry");
            return;
        }
        std::vector<ce::capture::EncoderCapacityEntry> entries;
        (void)ce::capture::LoadCapacityCache(entries);
        const ce::capture::CapacityEstimate estimate = ce::capture::EstimateCapacity(entries, encoder);
        if (!estimate.hasData) {
            SyncFromRuntime("Test my PC: encoder selected, no measurement yet - record a clip, then retry");
            return;
        }
        char text[256];
        snprintf(text, sizeof(text), "Test my PC: %s %ux%u@%ufps measured %.2f ms/frame -> ~%.0f fps capacity",
                 encoder.c_str(), estimate.entry->width, estimate.entry->height, estimate.entry->fps,
                 estimate.meanEncodeMs, estimate.sustainableFps);
        SyncFromRuntime(text);
        return;
    }
    if (cmd == "toggle_record") {
        // Fire the start/toggle immediately and reflect the engine's answer in
        // the same sync. A refusal must never leave the drawer stuck on
        // "Starting" with nothing happening.
        const ghostframe::Status st = runtime_.toggleRecording(ghostframe::Mode::Video, "GhostFrame UI");
        std::string toast;
        if (!st) {
            const int code = static_cast<int>(st.code());
            if (code == CE_E_NOT_FOUND)
                toast = "No running capture target - pick a process first";
            else if (code == CE_E_INVALID_STATE)
                toast = "Recorder is still starting up - try again in a moment";
            else if (code == CE_E_BUSY)
                toast = "Another recording request is already in flight";
            else if (const char* msg = st.message(); msg && *msg)
                toast = msg;
            else
                toast = "Recording could not be started";
        }
        SyncFromRuntime(toast.empty() ? nullptr : toast.c_str());
        // The engine confirms live on its own thread; poll fast for a short
        // window so the drawer flips to "Recording" the instant it happens
        // instead of waiting for the 1 s refresh tick.
        if (st)
            fastPollUntilMs_ = GetTickCount64() + 4000;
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
        // Standby publishes no LIVE state; the config flag is the UI-side signal.
        const bool standbyOn = ReadBoolOr(runtime_, "Replay", "standby", false);
        if (replayOn && (isLive || standbyOn)) {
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
        // No LIVE gate: a standby session is internally recording but publishes
        // no LIVE state. The media loop ignores the event when nothing records.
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
    if (cmd == "select_process") {
        // Unified picker selection with automatic routing: the process kind
        // decides the recorder. A game goes to Game mode (hook/WGC window,
        // never the desktop); an app goes to Desktop window-only capture
        // (only that window, never the full monitor). The user can therefore
        // never record the "wrong scope" by picking in the wrong tab.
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
        std::vector<ce_game_info_t> procs;
        (void)runtime_.queryProcesses(procs);
        const ce_game_info_t* found = nullptr;
        for (const auto& p : procs) {
            if ((pid != 0 && p.pid == pid) || (!exe.empty() && EqualsIgnoreCase(p.exe_name, exe))) {
                found = &p;
                break;
            }
        }
        if (!found) {
            SyncFromRuntime("That process is no longer running — press Scan and pick again.");
            return;
        }
        // Route broadly: detected games, anything whose profile resolves to
        // inject capture, and fullscreen 3D windows are treated as games so
        // exclusive-fullscreen titles go through the game path (WGC window
        // capture of an exclusive-fullscreen window would come up black).
        const bool isGame = (found->flags & CE_GAME_FLAG_DETECTED) != 0 ||
                            std::string(found->capture_mode) == "inject" ||
                            ((found->flags & CE_GAME_FLAG_FULLSCREEN) != 0 && found->graphics_api[0] != '\0');
        const std::string foundExe(found->exe_name);
        const std::string foundTitle(found->display_name[0] ? std::string(found->display_name) : foundExe);
        const ghostframe::Status modeSt = runtime_.setCaptureMode(isGame ? "game" : "desktop");
        if (!modeSt) {
            SyncFromRuntime(modeSt.message());
            return;
        }
        const ghostframe::Status selSt = runtime_.selectGameTarget(foundExe, found->pid);
        if (!selSt) {
            SyncFromRuntime(selSt.message());
            return;
        }
        const std::string routeToast =
            isGame ? ("Game capture: " + foundTitle + " — only this game will be recorded")
                   : ("Window capture: " + foundTitle +
                      " — only this window will be recorded, not your desktop");
        SyncFromRuntime(routeToast.c_str());
        return;
    }
    if (cmd == "clear_target") {
        const ghostframe::Status st = runtime_.selectGameTarget("", 0);
        SyncFromRuntime(st ? "Target cleared - back to mode default" : st.message());
        return;
    }
    if (cmd == "set_codec") {
        const std::string encoder = JsonField(jsonUtf8, "encoder");
        ApplySettingsEdits({{"Video", "encoder", encoder.empty() ? "auto" : encoder}}, nullptr);
        return;
    }
    if (cmd == "set_audio_codec") {
        const std::string codec = JsonField(jsonUtf8, "codec");
        ApplySettingsEdits({{"Audio", "codec", codec.empty() ? "flac" : codec}}, nullptr);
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

void GhostFrameUi::RefreshScanCaches() {
    const ULONGLONG nowMs = GetTickCount64();
    if (lastProcessScanMs_ != 0 && nowMs - lastProcessScanMs_ < 2500)
        return;
    lastProcessScanMs_ = nowMs;
    (void)runtime_.queryGames(gamesCache_);
    (void)runtime_.queryProcesses(processesCache_);
}

void GhostFrameUi::RefreshProfileCache() {
    const ULONGLONG nowMs = GetTickCount64();
    if (profilesCacheMs_ != 0 && nowMs - profilesCacheMs_ < 2000)
        return;
    profilesCacheMs_ = nowMs;
    profilesCache_.clear();
    if (settingsPath_.empty())
        return;
    std::ifstream file(std::filesystem::path(settingsPath_), std::ios::binary);
    if (!file)
        return;
    const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.empty() || bytes.size() > 16 * 1024 * 1024)
        return;
    const ce::config_text::IniDocument document = ce::config_text::ParseUtf8Ini(bytes);
    constexpr wchar_t kPrefix[] = L"Profile.";
    const size_t prefixLength = wcslen(kPrefix);
    for (const ce::config_text::IniSection& section : document.sections) {
        if (section.name.size() <= prefixLength ||
            CompareStringOrdinal(section.name.c_str(), static_cast<int>(prefixLength), kPrefix,
                                 static_cast<int>(prefixLength), TRUE) != CSTR_EQUAL)
            continue;
        ProfileView view;
        view.section = WideToUtf8Text(section.name);
        view.name = WideToUtf8Text(section.name.substr(prefixLength));
        view.process = WideToUtf8Text(IniValue(section, L"process"));
        view.windowTitle = WideToUtf8Text(IniValue(section, L"window_title"));
        const std::wstring capture = IniValue(section, L"video_capture");
        view.videoCapture = capture.empty() ? "inherit" : WideToUtf8Text(capture);
        const std::wstring monitor = IniValue(section, L"monitor");
        view.monitor = monitor.empty() ? "inherit" : WideToUtf8Text(monitor);
        const std::wstring injection = IniValue(section, L"dll_injection");
        view.dllInjection = injection.empty() ? "auto" : WideToUtf8Text(injection);
        view.audioEnabled = IniBool(section, L"audio_enabled", false);
        view.audioVolume = std::clamp(IniInt(section, L"audio_volume", 100), 0, 200);
        view.audioMuted = IniBool(section, L"audio_muted", false);
        profilesCache_.push_back(std::move(view));
    }
}

std::string GhostFrameUi::BuildStateJson(const char* optionalToast) {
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
    const bool readinessLive = readinessOk &&
                               (readiness.state == CE_READINESS_RECORDING || readiness.state == CE_READINESS_PAUSED);
    // A stale pause flag must never outlive the recording: the drawer keys the
    // Pause/Resume tile off this and would otherwise show "Resume" with
    // nothing recording.
    const bool isPaused = readinessLive && (live.paused || (readinessOk && readiness.state == CE_READINESS_PAUSED));

    RefreshScanCaches();
    const std::vector<ce_game_info_t>& games = gamesCache_;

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

    // Target preview: refresh at most every 1s and only while the drawer is
    // open, so an idle/closed drawer costs nothing. A failed (black) capture
    // keeps the last good frame for the same pid.
    if (targetPid != 0 && IsOverlayVisible()) {
        const ULONGLONG nowMs = GetTickCount64();
        if (previewPid_ != targetPid || nowMs - lastPreviewMs_ >= 1000) {
            std::string uri = CaptureProcessPreviewDataUri(targetPid);
            if (!uri.empty()) {
                previewDataUri_ = std::move(uri);
                previewPid_ = targetPid;
            } else if (previewPid_ != targetPid) {
                previewDataUri_.clear();
            }
            lastPreviewMs_ = nowMs;
        }
    } else if (targetPid == 0) {
        previewDataUri_.clear();
        previewPid_ = 0;
    }

    const std::vector<ce_game_info_t>& processes = processesCache_;
    const std::string windowTargetExe = ReadSettingOr(runtime_, "Capture", "window_target_process", "");

    // Real shell icons for the picker, exactly what Task Manager shows. Each
    // distinct executable path is resolved once and the encoded image is cached
    // until the process list itself changes.
    std::vector<ProcessIconEntry> icons = ResolveProcessIconDataUris(processIconCache_, processes);

    std::string elapsed = "00:00";
    if (recState == CE_RECORDING_LIVE && liveSinceMs_ != 0) {
        const uint64_t secs = (GetTickCount64() - liveSinceMs_) / 1000;
        char buf[16];
        if (secs >= 3600) {
            snprintf(buf, sizeof(buf), "%llu:%02llu:%02llu",
                     static_cast<unsigned long long>(secs / 3600),
                     static_cast<unsigned long long>((secs / 60) % 60),
                     static_cast<unsigned long long>(secs % 60));
        } else {
            snprintf(buf, sizeof(buf), "%02llu:%02llu",
                     static_cast<unsigned long long>(secs / 60),
                     static_cast<unsigned long long>(secs % 60));
        }
        elapsed = buf;
    }

    const std::string fps = NormalizeFpsToken(ReadSettingOr(runtime_, "Video", "fps", "original"));
    const std::string brSetting = ReadSettingOr(runtime_, "Video", "bitrate", "auto");
    const bool bitrateAuto = IsAutoToken(brSetting);
    const int brMbps = ExtractMbps(brSetting, 75);
    const std::string qPreset =
        NormalizeQualityPresetToken(ReadSettingOr(runtime_, "Video", "quality_preset", "original"));
    const std::string encoder = ReadSettingOr(runtime_, "Video", "encoder", "auto");
    const std::string audioCodec = ReadSettingOr(runtime_, "Audio", "codec", "flac");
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
    j += ",\"avDriftMs\":" + std::to_string(live.avDriftMs);
    const auto readVolumePercent = [&](const char* section) {
        int value = 100;
        try {
            value = std::stoi(ReadSettingOr(runtime_, section, "volume", "100"));
        } catch (...) {
        }
        return std::clamp(value, 0, 200);
    };
    j += ",\"sysVol\":" + std::to_string(readVolumePercent("SystemAudio"));
    j += ",\"micVol\":" + std::to_string(readVolumePercent("Microphone"));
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

    j += ",\"windowTargetExe\":\"" + EscapeJson(windowTargetExe) + "\"";
    j += ",\"targetPreview\":\"" + EscapeJson(previewDataUri_) + "\"";
    j += ",\"previewPid\":" + std::to_string(previewPid_);

    RefreshProfileCache();
    j += ",\"profiles\":[";
    for (size_t idx = 0; idx < profilesCache_.size(); ++idx) {
        if (idx)
            j += ",";
        const ProfileView& p = profilesCache_[idx];
        j += "{\"section\":\"" + EscapeJson(p.section) + "\",\"name\":\"" + EscapeJson(p.name) +
             "\",\"process\":\"" + EscapeJson(p.process) + "\",\"windowTitle\":\"" + EscapeJson(p.windowTitle) +
             "\",\"capture\":\"" + EscapeJson(p.videoCapture) + "\",\"monitor\":\"" + EscapeJson(p.monitor) +
             "\",\"injection\":\"" + EscapeJson(p.dllInjection) +
             "\",\"audioOn\":" + (p.audioEnabled ? "true" : "false") +
             ",\"audioVolume\":" + std::to_string(p.audioVolume) +
             ",\"audioMuted\":" + (p.audioMuted ? "true" : "false") + "}";
    }
    j += "]";

    j += ",\"processes\":[";
    bool firstProc = true;
    for (size_t idx = 0; idx < processes.size(); ++idx) {
        const auto& p = processes[idx];
        if (!firstProc)
            j += ",";
        firstProc = false;
        const bool isGame = (p.flags & CE_GAME_FLAG_DETECTED) != 0;
        const bool procSelected = (p.flags & CE_GAME_FLAG_SELECTED) != 0 ||
                                  (targetPid != 0 && p.pid == targetPid) ||
                                  (!targetExe.empty() && EqualsIgnoreCase(p.exe_name, targetExe));
        j += "{\"pid\":" + std::to_string(p.pid);
        j += ",\"exe\":\"" + EscapeJson(p.exe_name) + "\"";
        j += ",\"icon\":\"" + EscapeJson(icons[idx].dataUri) + "\"";
        j += ",\"kind\":\"" + std::string(isGame ? "game" : "window") + "\"";
        j += ",\"selected\":" + std::string(procSelected ? "true" : "false");
        j += "}";
    }
    j += "]";
    const bool updateReadyNow = callbacks_.updateReady && callbacks_.updateReady();
    const std::string updateVersionNow =
        updateReadyNow && callbacks_.updateVersion ? callbacks_.updateVersion() : std::string();
    j += ",\"updateReady\":" + std::string(updateReadyNow ? "true" : "false");
    j += ",\"updateVersion\":\"" + EscapeJson(updateVersionNow) + "\"";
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
                    const bool pollFast = self->fastPollUntilMs_ != 0 &&
                                          GetTickCount64() < self->fastPollUntilMs_ &&
                                          self->lastRecordingState_ != CE_RECORDING_LIVE;
                    self->fastPollUntilMs_ = pollFast ? self->fastPollUntilMs_ : 0;
                    if (self->IsOverlayVisible() && (pollFast || self->lastRecordingState_ != CE_RECORDING_LIVE)) {
                        self->SyncFromRuntime();
                        // Force re-arm at the fast cadence while a start is in
                        // flight, then fall back to the 1 s drawer refresh.
                        SetTimer(self->overlayHwnd_, kStateRefreshTimerId,
                                 pollFast && self->lastRecordingState_ != CE_RECORDING_LIVE ? 60 : kStateRefreshMs,
                                 nullptr);
                    }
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
