#include "runtime/inject/game_detection.h"

#include "common/ipc/shared_defs.h"
#include "common/platform/module_enumeration.h"
#include "common/platform/process_identity.h"
#include "common/platform/raii_helpers.h"
#include "common/platform/utf8.h"

#include <psapi.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ce::runtime {
namespace {

std::string AsciiLower(std::string_view text) {
    std::string out(text);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

void CopyTruncatedUtf8(std::string_view src, char* dst, size_t capacity) {
    if (!dst || capacity == 0)
        return;
    size_t len = (std::min)(src.size(), capacity - 1);
    if (len < src.size()) {
        while (len > 0 && (static_cast<unsigned char>(src[len]) & 0xC0) == 0x80)
            --len;
    }
    if (len > 0)
        std::memcpy(dst, src.data(), len);
    dst[len] = '\0';
}

bool ContainsAsciiInsensitive(std::string_view haystack, std::string_view needle) {
    if (needle.empty() || haystack.size() < needle.size())
        return false;
    return AsciiLower(haystack).find(AsciiLower(needle)) != std::string::npos;
}

bool IsExcludedSystemPath(std::string_view imagePath) {
    if (imagePath.empty())
        return false;
    const std::string lower = AsciiLower(imagePath);
    if (lower.find("\\windows\\") != std::string::npos)
        return true;
    if (lower.find("\\windowsapps\\microsoft.") != std::string::npos)
        return true;
    return false;
}

bool IsKnownNonGameApplication(std::string_view exeName, std::string_view imagePath) {
    const std::string lowerExe = AsciiLower(exeName);
    return lowerExe == "freebuff.exe" || lowerExe == "freebuf.exe" ||
           ContainsAsciiInsensitive(imagePath, "codebufffreebuff-desktop");
}

bool IsExcludedNonGameProcess(std::string_view exeName) {
    static constexpr std::string_view kExcluded[] = {
        "ghostframe.exe",
        "ghostframe_elevation_service.exe",
        "ghostframe_setup_stub.exe",
        "ghostframe_uninstall.exe",
        "freebuff.exe",
        "freebuf.exe",
        "explorer.exe",
        "dwm.exe",
        "csrss.exe",
        "winlogon.exe",
        "taskmgr.exe",
        "applicationframehost.exe",
        "shellexperiencehost.exe",
        "startmenuexperiencehost.exe",
        "searchhost.exe",
        "textinputhost.exe",
        "systemsettings.exe",
        "lockapp.exe",
        "chrome.exe",
        "msedge.exe",
        "msedgewebview2.exe",
        "firefox.exe",
        "brave.exe",
        "opera.exe",
        "opera_gx.exe",
        "vivaldi.exe",
        "arc.exe",
        "waterfox.exe",
        "zen.exe",
        "discord.exe",
        "steam.exe",
        "steamwebhelper.exe",
        "epicgameslauncher.exe",
        "epicwebhelper.exe",
        "eadesktop.exe",
        "ubisoftconnect.exe",
        "upc.exe",
        "battlenet.exe",
        "battle.net.exe",
        "galaxyclient.exe",
        "riotclientservices.exe",
        "riotclientux.exe",
        "hd-multiinstancemanager.exe",
        "bluestacksservices.exe",
        "bsvcprocessor.exe",
        "overwolf.exe",
        "overwolfbrowser.exe",
        "curseforge.exe",
        "lghub.exe",
        "razerappengine.exe",
        "armourycrate.exe",
        "obs64.exe",
        "obs32.exe",
        "nvidia overlay.exe",
        "nvcontainer.exe",
        "geforceexperience.exe",
        "spotify.exe",
        "vlc.exe",
        "mpv.exe",
        "code.exe",
        "devenv.exe",
        "clion64.exe",
        "rider64.exe",
        "idea64.exe",
        "cursor.exe",
        "antigravity.exe",
        "windowsterminal.exe",
        "powershell.exe",
    };
    const std::string lower = AsciiLower(exeName);
    return std::find(std::begin(kExcluded), std::end(kExcluded), lower) != std::end(kExcluded);
}

struct LiveCaptureTelemetry {
    uint32_t hookedPid = 0;
    uint32_t screenGrabPid = 0;
    uint32_t desiredCaptureMode = 0;
    uint32_t targetGamePid = 0;
    std::string targetGameExe;
    bool injectActive = false;
    bool screenGrabActive = false;
};

LiveCaptureTelemetry ReadLiveCaptureTelemetry() {
    LiveCaptureTelemetry out;
    ce::HandleGuard hDisc(OpenFileMappingW(FILE_MAP_READ, FALSE, SHARED_MEM_DISCOVERY));
    if (!hDisc)
        return out;
    auto* disc = static_cast<const DiscoveryInfo*>(MapViewOfFile(hDisc.get(), FILE_MAP_READ, 0, 0, sizeof(DiscoveryInfo)));
    uint32_t injectPid = 0;
    if (disc && ValidateDiscoveryInfo(disc)) {
        injectPid = disc->GetInjectPid();
    }
    if (disc)
        UnmapViewOfFile(disc);
    if (!injectPid)
        return out;

    wchar_t memName[64]{};
    GenerateSharedMemName(memName, std::size(memName), injectPid);
    ce::HandleGuard hMap(OpenFileMappingW(FILE_MAP_READ, FALSE, memName));
    if (!hMap)
        return out;
    auto* shm = static_cast<const SharedMemoryLayout*>(
        MapViewOfFile(hMap.get(), FILE_MAP_READ, 0, 0, sizeof(SharedMemoryLayout)));
    if (shm && ValidateSharedMemory(shm) && shm->GetVersion() == SHARED_MEMORY_VERSION) {
        out.hookedPid = shm->GetSourcePid();
        out.injectActive = shm->runtimeState.HasRuntimeFlag(kCaptureRuntimeFlagInjectOverlayActive) ||
                           shm->runtimeState.HasRuntimeFlag(kCaptureRuntimeFlagInjectVideoCaptureRequested);
        out.screenGrabPid = shm->runtimeState.screenGrabTargetPid.load(std::memory_order_acquire);
        out.screenGrabActive = shm->runtimeState.screenGrabTargetActive.load(std::memory_order_acquire) != 0;
        out.desiredCaptureMode = shm->runtimeState.desiredCaptureMode.load(std::memory_order_acquire);
        out.targetGamePid = shm->runtimeState.targetGamePid.load(std::memory_order_acquire);
        const size_t len =
            strnlen(shm->runtimeState.targetGameExe, sizeof(shm->runtimeState.targetGameExe));
        out.targetGameExe.assign(shm->runtimeState.targetGameExe, len);
    }
    if (shm)
        UnmapViewOfFile(shm);
    return out;
}

struct ModuleProbeResult {
    bool enumerated = false;
    bool accessDenied = false;
    bool hasHookDll = false;
    bool hasCefOrXaml = false;
    bool hasStrongGameSignal = false;
    bool has3dApi = false;
    std::string graphicsApi;
};

ModuleProbeResult ProbeProcessModules(DWORD pid) {
    ModuleProbeResult res;
    ce::HandleGuard process(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid));
    if (!process) {
        res.accessDenied = (GetLastError() == ERROR_ACCESS_DENIED);
        return res;
    }
    std::vector<HMODULE> modules;
    if (!ce::EnumerateProcessModulesEx(process.get(), LIST_MODULES_ALL, modules)) {
        res.accessDenied = (GetLastError() == ERROR_ACCESS_DENIED);
        return res;
    }
    res.enumerated = true;

    bool hasD3D12 = false;
    bool hasD3D11 = false;
    bool hasVulkan = false;
    bool hasOpenGL = false;
    bool hasD3D9 = false;
    bool hasLegacy = false;

    for (HMODULE mod : modules) {
        char modPath[MAX_PATH]{};
        if (!GetModuleFileNameExA(process.get(), mod, modPath, MAX_PATH))
            continue;
        const char* slash = std::strrchr(modPath, '\\');
        const std::string name = AsciiLower(slash ? slash + 1 : modPath);

        if (name == "ghostframe_hook_x64.dll" || name == "ghostframe_hook_x86.dll" ||
            name == "vk_layer_ghostframe_overlay.dll" || name == "vk_layer_ghostframe_overlay_x86.dll") {
            res.hasHookDll = true;
        } else if (name == "libcef.dll" || name == "chrome_elf.dll" || name == "nw.dll" ||
                   name == "windows.ui.xaml.dll" || name == "microsoft.ui.xaml.dll" ||
                   name == "webview2loader.dll") {
            res.hasCefOrXaml = true;
        } else if (name == "d3d12.dll" || name == "d3d12core.dll") {
            hasD3D12 = true;
        } else if (name == "d3d11.dll" || name == "d3d10.dll" || name == "d3d10_1.dll") {
            hasD3D11 = true;
        } else if (name == "vulkan-1.dll") {
            hasVulkan = true;
        } else if (name == "opengl32.dll") {
            hasOpenGL = true;
        } else if (name == "d3d9.dll") {
            hasD3D9 = true;
        } else if (name == "d3d8.dll" || name == "ddraw.dll") {
            hasLegacy = true;
        } else if (name == "xinput1_3.dll" || name == "xinput1_4.dll" || name == "xinput9_1_0.dll" ||
                   name == "dinput8.dll" || name == "steam_api64.dll" || name == "steam_api.dll" ||
                   name == "eossdk-win64-shipping.dll" || name == "unityplayer.dll" ||
                   name == "gameassembly.dll" || name == "unrealengine.dll" || name == "ue4.dll" ||
                   name == "ue5.dll" ||
                   name == "nvngx_dlss.dll" || name == "sl.interposer.dll" ||
                   name == "bink2w64.dll" || name == "gameoverlayrenderer64.dll" ||
                   name == "gameoverlayrenderer.dll" ||
                   name.rfind("amd_fidelityfx", 0) == 0 || name.rfind("fmod", 0) == 0 ||
                   name.rfind("physx", 0) == 0) {
            res.hasStrongGameSignal = true;
        }
    }

    if (hasVulkan && !hasD3D12) {
        res.graphicsApi = "Vulkan";
        res.has3dApi = true;
    } else if (hasD3D12) {
        res.graphicsApi = "DX12";
        res.has3dApi = true;
    } else if (hasD3D11) {
        res.graphicsApi = "DX11";
        res.has3dApi = true;
    } else if (hasOpenGL) {
        res.graphicsApi = "OpenGL";
        res.has3dApi = true;
    } else if (hasD3D9) {
        res.graphicsApi = "DX9";
        res.has3dApi = true;
    } else if (hasLegacy) {
        res.graphicsApi = "DX8/DDraw";
        res.has3dApi = true;
    }
    return res;
}

struct WindowCandidate {
    DWORD pid = 0;
    HWND hwnd = nullptr;
    std::string title;
    bool fullscreen = false;
    LONG area = 0;
};

bool IsWindowFullscreenLike(HWND hwnd, const RECT& rect) {
    const HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!mon)
        return false;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi))
        return false;
    return rect.left <= mi.rcMonitor.left + 2 && rect.top <= mi.rcMonitor.top + 2 &&
           rect.right >= mi.rcMonitor.right - 2 && rect.bottom >= mi.rcMonitor.bottom - 2;
}

BOOL CALLBACK EnumGameWindowsProc(HWND hwnd, LPARAM lParam) {
    auto* candidates = reinterpret_cast<std::unordered_map<DWORD, WindowCandidate>*>(lParam);
    if (!IsWindowVisible(hwnd))
        return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != nullptr)
        return TRUE;

    RECT rect{};
    if (!GetWindowRect(hwnd, &rect))
        return TRUE;
    if (IsIconic(hwnd)) {
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        if (GetWindowPlacement(hwnd, &placement) &&
            (placement.rcNormalPosition.right > placement.rcNormalPosition.left) &&
            (placement.rcNormalPosition.bottom > placement.rcNormalPosition.top)) {
            rect = placement.rcNormalPosition;
        }
    }
    const LONG width = rect.right - rect.left;
    const LONG height = rect.bottom - rect.top;
    if (width < 320 || height < 200)
        return TRUE;

    const bool fullscreen = IsWindowFullscreenLike(hwnd, rect);
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((exStyle & WS_EX_TOOLWINDOW) != 0 && !fullscreen)
        return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId())
        return TRUE;

    wchar_t titleBuf[256]{};
    const int titleLen = GetWindowTextW(hwnd, titleBuf, static_cast<int>(std::size(titleBuf)));
    std::string titleUtf8;
    if (titleLen > 0)
        titleUtf8 = ce::utf8::FromWide(std::wstring_view(titleBuf, static_cast<size_t>(titleLen)));
    if (titleUtf8.empty() && !fullscreen)
        return TRUE;

    const LONG area = width * height;
    auto it = candidates->find(pid);
    if (it == candidates->end() || (fullscreen && !it->second.fullscreen) ||
        (fullscreen == it->second.fullscreen && area > it->second.area)) {
        (*candidates)[pid] = WindowCandidate{pid, hwnd, std::move(titleUtf8), fullscreen, area};
    }
    return TRUE;
}

bool MatchesEntryList(const std::vector<WhitelistEntry>& entries, const ProcessTargetIdentity& identity) {
    return std::any_of(entries.begin(), entries.end(),
                       [&](const WhitelistEntry& entry) { return MatchesProcessTarget(entry, identity); });
}

std::string ResolveCaptureModeLabel(const AppConfig& config, const ProcessTargetIdentity& identity,
                                    bool fullscreen) {
    if (const ApplicationProfile* profile =
            FindApplicationProfileForProcessIdentity(config.applicationProfiles, identity)) {
        switch (profile->resolvedVideoCapture) {
            case ApplicationVideoCapture::kInject:
                return "inject";
            case ApplicationVideoCapture::kWgc:
                return "wgc";
            case ApplicationVideoCapture::kDxgiDup:
                return "dxgi_dup";
            case ApplicationVideoCapture::kNone:
                return profile->injectionMode == ApplicationInjectionMode::kOverlay ? "overlay" : "none";
            case ApplicationVideoCapture::kInherit:
                break;
        }
    }
    if (IsInjectCaptureMethod(config.captureMethod))
        return "inject";
    if (IsWgcCaptureMethod(config.captureMethod))
        return "wgc";
    if (IsDxgiDupCaptureMethod(config.captureMethod))
        return "dxgi_dup";
    if (MatchesEntryList(config.gameWhitelist, identity))
        return "inject";
    if (MatchesEntryList(config.overlayWhitelist, identity))
        return "wgc";
    if (fullscreen && config.autoFullscreenPrefersDxgiDup)
        return "dxgi_dup";
    return "wgc";
}

bool IsLikelyShippedGameExecutable(std::string_view imageName) {
    const std::string lower = AsciiLower(imageName);
    static constexpr std::string_view kShippingSuffixes[] = {
        "-win64-shipping.exe", "-windows-shipping.exe", "-win64-test.exe", "-shipping.exe"};
    return std::any_of(std::begin(kShippingSuffixes), std::end(kShippingSuffixes),
                       [&](std::string_view suffix) { return lower.size() > suffix.size() &&
                                                               lower.compare(lower.size() - suffix.size(), suffix.size(),
                                                                             suffix) == 0; });
}

std::string ExeLeafName(std::string_view pattern) {
    const size_t slash = pattern.find_last_of("\\/");
    return std::string(slash == std::string_view::npos ? pattern : pattern.substr(slash + 1));
}

}  // namespace

std::vector<ce_game_info_t> QueryDetectedAndConfiguredGames(const AppConfig& config) {
    std::unordered_map<DWORD, WindowCandidate> windowsByPid;
    EnumWindows(EnumGameWindowsProc, reinterpret_cast<LPARAM>(&windowsByPid));

    const LiveCaptureTelemetry telemetry = ReadLiveCaptureTelemetry();
    if (telemetry.targetGamePid != 0 && windowsByPid.find(telemetry.targetGamePid) == windowsByPid.end()) {
        windowsByPid.emplace(telemetry.targetGamePid,
                             WindowCandidate{telemetry.targetGamePid, nullptr, {}, false, 0});
    }
    std::vector<ce_game_info_t> results;
    std::unordered_map<std::string, size_t> indexByExeLower;

    for (const auto& [pid, win] : windowsByPid) {
        const ce::process::ProcessIdentityResult identityResult = ce::process::QueryProcessIdentity(pid);
        if (identityResult.imageName.empty())
            continue;

        const ProcessTargetIdentity identity{identityResult.imageName, identityResult.imagePath};
        const bool selectedTargetPid = pid == telemetry.targetGamePid &&
                                       (telemetry.targetGameExe.empty() ||
                                        AsciiLower(identityResult.imageName) == AsciiLower(telemetry.targetGameExe));
        const bool isManual = MatchesEntryList(config.manualWhitelist, identity);
        const ApplicationProfile* profile =
            FindApplicationProfileForProcessIdentity(config.applicationProfiles, identity);
        const bool isProfile = profile != nullptr;
        const bool isWhitelisted =
            isManual || isProfile || MatchesEntryList(config.gameWhitelist, identity) ||
            MatchesEntryList(config.overlayWhitelist, identity);
        const bool shippedGameName = IsLikelyShippedGameExecutable(identityResult.imageName);
        const bool knownNonGameApplication =
            IsKnownNonGameApplication(identityResult.imageName, identityResult.imagePath);
        const bool excluded = IsExcludedNonGameProcess(identityResult.imageName) ||
                              IsExcludedSystemPath(identityResult.imagePath);
        // An explicit user choice (manual list, profile, whitelist, or the
        // selected target) always wins over the heuristic exclusions; the
        // known-non-game list only suppresses auto-detection.
        if (!isWhitelisted && !selectedTargetPid && (knownNonGameApplication || excluded))
            continue;

        const ModuleProbeResult probe = ProbeProcessModules(pid);
        if (!isWhitelisted) {
            // A graphics API and a large window are common in desktop apps; require
            // game/runtime evidence unless the process presents a true fullscreen 3D window.
            if (probe.hasCefOrXaml && !probe.hasHookDll)
                continue;
            const bool recognizedGame = probe.hasHookDll || probe.hasStrongGameSignal || shippedGameName;
            const bool fullscreen3d = probe.has3dApi && win.fullscreen;
            const bool inaccessibleFullscreen = probe.accessDenied && win.fullscreen;
            if (!recognizedGame && !fullscreen3d && !inaccessibleFullscreen)
                continue;
        }

        ce_game_info_t info{};
        info.struct_size = sizeof(info);
        info.pid = pid;
        info.flags = CE_GAME_FLAG_DETECTED;
        if (isManual)
            info.flags |= CE_GAME_FLAG_MANUAL;
        if (isProfile)
            info.flags |= CE_GAME_FLAG_PROFILE;
        if (win.fullscreen)
            info.flags |= CE_GAME_FLAG_FULLSCREEN;
        if (probe.hasHookDll || pid == telemetry.hookedPid)
            info.flags |= CE_GAME_FLAG_HOOKED;
        if ((pid == telemetry.hookedPid && telemetry.injectActive) ||
            (pid == telemetry.screenGrabPid && telemetry.screenGrabActive)) {
            info.flags |= CE_GAME_FLAG_ACTIVE_CAPTURE;
        }
        const bool gameModeActive = (config.captureMode == "game") || (telemetry.desiredCaptureMode == 1);
        if (gameModeActive) {
            const std::string selectedExe =
                !telemetry.targetGameExe.empty() ? telemetry.targetGameExe : config.captureTargetProcess;
            const bool pidMatches = selectedTargetPid;
            const bool exeMatches =
                (!selectedExe.empty() && AsciiLower(identityResult.imageName) == AsciiLower(selectedExe));
            if (pidMatches || (telemetry.targetGamePid == 0 && exeMatches)) {
                info.flags |= CE_GAME_FLAG_SELECTED;
            }
        }

        CopyTruncatedUtf8(identityResult.imageName, info.exe_name, sizeof(info.exe_name));
        CopyTruncatedUtf8(!win.title.empty() ? win.title : identityResult.imageName, info.display_name,
                          sizeof(info.display_name));
        CopyTruncatedUtf8(probe.graphicsApi, info.graphics_api, sizeof(info.graphics_api));
        CopyTruncatedUtf8(ResolveCaptureModeLabel(config, identity, win.fullscreen), info.capture_mode,
                          sizeof(info.capture_mode));

        const std::string key = AsciiLower(identityResult.imageName);
        if (auto existingIt = indexByExeLower.find(key); existingIt != indexByExeLower.end()) {
            ce_game_info_t& existing = results[existingIt->second];
            existing.flags |= info.flags;
            if ((info.flags & CE_GAME_FLAG_ACTIVE_CAPTURE) != 0 ||
                ((info.flags & CE_GAME_FLAG_HOOKED) != 0 && (existing.flags & CE_GAME_FLAG_HOOKED) == 0) ||
                ((info.flags & CE_GAME_FLAG_SELECTED) != 0 && (existing.flags & CE_GAME_FLAG_ACTIVE_CAPTURE) == 0 &&
                 (existing.flags & CE_GAME_FLAG_HOOKED) == 0)) {
                existing.pid = info.pid;
                CopyTruncatedUtf8(info.display_name, existing.display_name, sizeof(existing.display_name));
                CopyTruncatedUtf8(info.graphics_api, existing.graphics_api, sizeof(existing.graphics_api));
                CopyTruncatedUtf8(info.capture_mode, existing.capture_mode, sizeof(existing.capture_mode));
            }
        } else {
            indexByExeLower.emplace(key, results.size());
            results.push_back(info);
        }
    }

    auto mergeConfigured = [&](const WhitelistEntry& entry, uint32_t flag, const std::string& captureMode) {
        if (!entry.HasProcess())
            return;
        const std::string leaf = ExeLeafName(entry.pattern);
        const std::string key = AsciiLower(leaf);
        if (auto it = indexByExeLower.find(key); it != indexByExeLower.end()) {
            results[it->second].flags |= flag;
            return;
        }
        ce_game_info_t info{};
        info.struct_size = sizeof(info);
        info.pid = 0;
        info.flags = flag;
        CopyTruncatedUtf8(leaf, info.exe_name, sizeof(info.exe_name));
        CopyTruncatedUtf8(!entry.windowName.empty() ? entry.windowName : leaf, info.display_name,
                          sizeof(info.display_name));
        CopyTruncatedUtf8(captureMode, info.capture_mode, sizeof(info.capture_mode));
        indexByExeLower.emplace(key, results.size());
        results.push_back(info);
    };

    const std::string manualMode =
        IsWgcCaptureMethod(config.captureMethod) ? "wgc"
        : IsDxgiDupCaptureMethod(config.captureMethod) ? "dxgi_dup"
                                                       : "inject";
    for (const WhitelistEntry& entry : config.manualWhitelist)
        mergeConfigured(entry, CE_GAME_FLAG_MANUAL, manualMode);

    for (const ApplicationProfile& profile : config.applicationProfiles) {
        std::string mode = "auto";
        switch (profile.resolvedVideoCapture) {
            case ApplicationVideoCapture::kInject: mode = "inject"; break;
            case ApplicationVideoCapture::kWgc: mode = "wgc"; break;
            case ApplicationVideoCapture::kDxgiDup: mode = "dxgi_dup"; break;
            case ApplicationVideoCapture::kNone:
                mode = profile.injectionMode == ApplicationInjectionMode::kOverlay ? "overlay" : "none";
                break;
            case ApplicationVideoCapture::kInherit: mode = "auto"; break;
        }
        mergeConfigured(profile.target, CE_GAME_FLAG_PROFILE, mode);
    }

    std::sort(results.begin(), results.end(), [](const ce_game_info_t& a, const ce_game_info_t& b) {
        const auto rank = [](const ce_game_info_t& g) {
            if (g.flags & CE_GAME_FLAG_ACTIVE_CAPTURE) return 0;
            if (g.flags & CE_GAME_FLAG_HOOKED) return 1;
            if (g.flags & CE_GAME_FLAG_DETECTED) return 2;
            return 3;
        };
        const int ra = rank(a);
        const int rb = rank(b);
        if (ra != rb)
            return ra < rb;
        return AsciiLower(a.exe_name) < AsciiLower(b.exe_name);
    });

    return results;
}

uint32_t QueryForegroundProcessPid() {
    HWND fg = GetForegroundWindow();
    if (!fg)
        return 0;
    if (HWND root = GetAncestor(fg, GA_ROOTOWNER))
        fg = root;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return static_cast<uint32_t>(pid);
}

std::vector<ce_game_info_t> QueryWindowProcesses(const AppConfig& config) {
    std::unordered_map<DWORD, WindowCandidate> windowsByPid;
    EnumWindows(EnumGameWindowsProc, reinterpret_cast<LPARAM>(&windowsByPid));

    const LiveCaptureTelemetry telemetry = ReadLiveCaptureTelemetry();
    const uint32_t foregroundPid = QueryForegroundProcessPid();
    const bool gameModeActive = (config.captureMode == "game") || (telemetry.desiredCaptureMode == 1);
    const std::string selectedExe = gameModeActive
        ? (!telemetry.targetGameExe.empty() ? telemetry.targetGameExe : config.captureTargetProcess)
        : config.captureWindowTargetProcess;

    std::vector<ce_game_info_t> results;
    std::unordered_map<std::string, size_t> indexByExeLower;
    std::unordered_map<std::string, LONG> areaByExeLower;
    for (const auto& [pid, win] : windowsByPid) {
        const ce::process::ProcessIdentityResult identityResult = ce::process::QueryProcessIdentity(pid);
        if (identityResult.imageName.empty())
            continue;
        if (IsExcludedSystemPath(identityResult.imagePath))
            continue;

        const ProcessTargetIdentity identity{identityResult.imageName, identityResult.imagePath};
        const bool isManual = MatchesEntryList(config.manualWhitelist, identity);
        const bool isProfile =
            FindApplicationProfileForProcessIdentity(config.applicationProfiles, identity) != nullptr;
        const bool isWhitelisted =
            isManual || isProfile || MatchesEntryList(config.gameWhitelist, identity) ||
            MatchesEntryList(config.overlayWhitelist, identity);
        const bool knownNonGame =
            IsKnownNonGameApplication(identityResult.imageName, identityResult.imagePath) ||
            IsExcludedNonGameProcess(identityResult.imageName);

        const ModuleProbeResult probe = ProbeProcessModules(pid);
        const bool shippedGameName = IsLikelyShippedGameExecutable(identityResult.imageName);
        const bool recognizedGame = probe.hasHookDll || probe.hasStrongGameSignal || shippedGameName;
        const bool fullscreen3d = probe.has3dApi && win.fullscreen;
        // CE_GAME_FLAG_DETECTED means "treat as a game target" for the picker;
        // plain desktop apps stay window-only rows (no DETECTED bit).
        const bool gameLike = isWhitelisted ||
                              (!knownNonGame &&
                               (recognizedGame || fullscreen3d || (probe.accessDenied && win.fullscreen) ||
                                pid == telemetry.hookedPid || pid == telemetry.screenGrabPid));

        ce_game_info_t info{};
        info.struct_size = sizeof(info);
        info.pid = pid;
        info.flags = CE_GAME_FLAG_WINDOW;
        if (gameLike)
            info.flags |= CE_GAME_FLAG_DETECTED;
        if (isManual)
            info.flags |= CE_GAME_FLAG_MANUAL;
        if (isProfile)
            info.flags |= CE_GAME_FLAG_PROFILE;
        if (win.fullscreen)
            info.flags |= CE_GAME_FLAG_FULLSCREEN;
        if (pid == foregroundPid)
            info.flags |= CE_GAME_FLAG_FOREGROUND;
        if (probe.hasHookDll || pid == telemetry.hookedPid)
            info.flags |= CE_GAME_FLAG_HOOKED;
        if ((pid == telemetry.hookedPid && telemetry.injectActive) ||
            (pid == telemetry.screenGrabPid && telemetry.screenGrabActive)) {
            info.flags |= CE_GAME_FLAG_ACTIVE_CAPTURE;
        }
        const bool pidSelected = gameModeActive ? (pid == telemetry.targetGamePid)
                                                : (pid == telemetry.targetGamePid && telemetry.targetGamePid != 0);
        const bool exeSelected =
            !selectedExe.empty() && AsciiLower(identityResult.imageName) == AsciiLower(selectedExe);
        if ((gameModeActive && (pidSelected || (telemetry.targetGamePid == 0 && exeSelected))) ||
            (!gameModeActive && exeSelected)) {
            info.flags |= CE_GAME_FLAG_SELECTED;
        }

        CopyTruncatedUtf8(identityResult.imageName, info.exe_name, sizeof(info.exe_name));
        CopyTruncatedUtf8(!win.title.empty() ? win.title : identityResult.imageName, info.display_name,
                          sizeof(info.display_name));
        CopyTruncatedUtf8(probe.graphicsApi, info.graphics_api, sizeof(info.graphics_api));
        CopyTruncatedUtf8(ResolveCaptureModeLabel(config, identity, win.fullscreen), info.capture_mode,
                          sizeof(info.capture_mode));

        const std::string key = AsciiLower(identityResult.imageName);
        if (auto existingIt = indexByExeLower.find(key); existingIt != indexByExeLower.end()) {
            ce_game_info_t& existing = results[existingIt->second];
            const LONG prevArea = areaByExeLower[key];
            existing.flags |= info.flags & CE_GAME_FLAG_DETECTED;
            const bool preferNew = (info.flags & CE_GAME_FLAG_FOREGROUND) != 0 ||
                                   ((info.flags & CE_GAME_FLAG_ACTIVE_CAPTURE) != 0 &&
                                    (existing.flags & CE_GAME_FLAG_ACTIVE_CAPTURE) == 0) ||
                                   ((info.flags & CE_GAME_FLAG_FULLSCREEN) != 0 &&
                                    (existing.flags & CE_GAME_FLAG_FULLSCREEN) == 0) ||
                                   (win.area > prevArea &&
                                    (existing.flags & (CE_GAME_FLAG_FOREGROUND | CE_GAME_FLAG_ACTIVE_CAPTURE)) == 0);
            if (preferNew) {
                const uint32_t merged = existing.flags | info.flags;
                existing = info;
                existing.flags = merged;
                areaByExeLower[key] = win.area;
            }
        } else {
            indexByExeLower.emplace(key, results.size());
            areaByExeLower.emplace(key, win.area);
            results.push_back(info);
        }
    }

    std::sort(results.begin(), results.end(), [](const ce_game_info_t& a, const ce_game_info_t& b) {
        const auto rank = [](const ce_game_info_t& p) {
            if ((p.flags & CE_GAME_FLAG_ACTIVE_CAPTURE) != 0) return 0;
            if ((p.flags & CE_GAME_FLAG_SELECTED) != 0) return 1;
            if ((p.flags & CE_GAME_FLAG_FOREGROUND) != 0) return 2;
            if ((p.flags & CE_GAME_FLAG_DETECTED) != 0) return 3;
            return 4;
        };
        const int ra = rank(a);
        const int rb = rank(b);
        if (ra != rb)
            return ra < rb;
        return AsciiLower(a.exe_name) < AsciiLower(b.exe_name);
    });
    return results;
}

}
