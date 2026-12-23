#include "frontend/app/updater.h"

#include "common/build_version.h"
#include "include/ghostframe/ghostframe.h"

#include <winhttp.h>
#include <bcrypt.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <utility>
#include <vector>

namespace ce::frontend {
namespace {

constexpr wchar_t kRegistryKey[] = L"Software\\GhostFrame\\Updater";
constexpr wchar_t kEnvManifestUrl[] = L"GF_UPDATE_URL";

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty())
        return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                                          nullptr, nullptr);
    if (needed <= 0)
        return {};
    std::string result(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), needed, nullptr,
                        nullptr);
    return result;
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty())
        return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0)
        return {};
    std::wstring result(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), needed);
    return result;
}

int64_t UnixSecondsNow() {
    FILETIME fileTime{};
    GetSystemTimeAsFileTime(&fileTime);
    ULARGE_INTEGER value{};
    value.LowPart = fileTime.dwLowDateTime;
    value.HighPart = fileTime.dwHighDateTime;
    constexpr ULONGLONG kEpochDiff100ns = 116444736000000000ull;
    if (value.QuadPart <= kEpochDiff100ns)
        return 0;
    return static_cast<int64_t>((value.QuadPart - kEpochDiff100ns) / 10000000ull);
}

struct HttpHandle {
    HINTERNET value = nullptr;
    ~HttpHandle() {
        if (value)
            WinHttpCloseHandle(value);
    }
    HttpHandle() = default;
    HttpHandle(const HttpHandle&) = delete;
    HttpHandle& operator=(const HttpHandle&) = delete;
    void Reset(HINTERNET handle = nullptr) {
        if (value)
            WinHttpCloseHandle(value);
        value = handle;
    }
};

// One WinHTTP request connection for `urlText`. Returns false (with the last
// Win32/WinHTTP error preserved in *error) when the session cannot be opened.
bool OpenRequest(const std::wstring& urlText, HttpHandle* session, HttpHandle* connection, HttpHandle* request) {
    // Explicit buffers for every component: leaving the pointers null and the
    // lengths zero makes WinHttpCrackUrl fail with ERROR_WINHTTP_INVALID_URL
    // (12005) on some Windows builds, even for well-formed URLs.
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t schemeBuffer[64]{};
    wchar_t hostBuffer[512]{};
    wchar_t userBuffer[128]{};
    wchar_t passwordBuffer[128]{};
    wchar_t pathBuffer[4096]{};
    wchar_t extraBuffer[4096]{};
    parts.lpszScheme = schemeBuffer;
    parts.dwSchemeLength = static_cast<DWORD>(std::size(schemeBuffer));
    parts.lpszHostName = hostBuffer;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(hostBuffer));
    parts.lpszUserName = userBuffer;
    parts.dwUserNameLength = static_cast<DWORD>(std::size(userBuffer));
    parts.lpszPassword = passwordBuffer;
    parts.dwPasswordLength = static_cast<DWORD>(std::size(passwordBuffer));
    parts.lpszUrlPath = pathBuffer;
    parts.dwUrlPathLength = static_cast<DWORD>(std::size(pathBuffer));
    parts.lpszExtraInfo = extraBuffer;
    parts.dwExtraInfoLength = static_cast<DWORD>(std::size(extraBuffer));
    if (!WinHttpCrackUrl(urlText.c_str(), 0, 0, &parts))
        return false;
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    const std::wstring extra(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;

    session->Reset(WinHttpOpen(L"GhostFrame-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session->value)
        return false;
    WinHttpSetTimeouts(session->value, 10000, 10000, 15000, 30000);
    connection->Reset(WinHttpConnect(session->value, host.c_str(), parts.nPort, 0));
    if (!connection->value)
        return false;
    request->Reset(WinHttpOpenRequest(connection->value, L"GET", (path + extra).c_str(), nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      secure ? WINHTTP_FLAG_SECURE : 0));
    if (!request->value)
        return false;
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(request->value, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    if (!WinHttpSendRequest(request->value, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
        return false;
    if (!WinHttpReceiveResponse(request->value, nullptr))
        return false;
    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request->value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) ||
        status != 200) {
        SetLastError(ERROR_INVALID_DATA);
        return false;
    }
    return true;
}

// Errors are captured into *error before the RAII handles close, because a
// successful WinHttpCloseHandle would otherwise reset the last error to 0
// and the caller's log line would lose the real failure (network, 404, ...).
bool HttpGetText(const std::wstring& urlText, std::string* out, DWORD* error, size_t maxBytes = 1u << 20) {
    HttpHandle session;
    HttpHandle connection;
    HttpHandle request;
    if (!OpenRequest(urlText, &session, &connection, &request)) {
        if (error)
            *error = GetLastError();
        return false;
    }
    std::string body;
    std::array<char, 8192> buffer{};
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.value, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
            if (error)
                *error = GetLastError();
            return false;
        }
        if (read == 0)
            break;
        if (body.size() + read > maxBytes) {
            if (error)
                *error = ERROR_INVALID_DATA;
            return false;
        }
        body.append(buffer.data(), read);
    }
    *out = std::move(body);
    return true;
}

bool HttpDownloadToFile(const std::wstring& urlText, const std::wstring& destination, DWORD* error) {
    HttpHandle session;
    HttpHandle connection;
    HttpHandle request;
    if (!OpenRequest(urlText, &session, &connection, &request)) {
        if (error)
            *error = GetLastError();
        return false;
    }
    const HANDLE file = CreateFileW(destination.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (error)
            *error = GetLastError();
        return false;
    }
    bool ok = true;
    std::array<char, 128 * 1024> buffer{};
    for (;;) {
        DWORD read = 0;
        if (!WinHttpReadData(request.value, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
            ok = false;
            break;
        }
        if (read == 0)
            break;
        DWORD written = 0;
        if (!WriteFile(file, buffer.data(), read, &written, nullptr) || written != read) {
            ok = false;
            break;
        }
    }
    if (ok && !FlushFileBuffers(file))
        ok = false;
    if (!ok && error)
        *error = GetLastError();
    CloseHandle(file);
    return ok;
}

std::string Sha256HexOfFile(const std::wstring& path) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        return {};
    struct AlgorithmGuard {
        BCRYPT_ALG_HANDLE value;
        ~AlgorithmGuard() {
            if (value)
                BCryptCloseAlgorithmProvider(value, 0);
        }
    } guard{algorithm};
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) != 0)
        return {};
    struct HashGuard {
        BCRYPT_HASH_HANDLE value;
        ~HashGuard() {
            if (value)
                BCryptDestroyHash(value);
        }
    } hashGuard{hash};

    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    std::array<unsigned char, 128 * 1024> buffer{};
    bool ok = true;
    DWORD read = 0;
    while (ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr) && read > 0) {
        if (BCryptHashData(hash, buffer.data(), read, 0) != 0) {
            ok = false;
            break;
        }
    }
    CloseHandle(file);
    if (!ok)
        return {};
    std::array<unsigned char, 32> digest{};
    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) != 0)
        return {};
    constexpr char kHex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (const unsigned char byte : digest) {
        result.push_back(kHex[byte >> 4]);
        result.push_back(kHex[byte & 0x0f]);
    }
    return result;
}

uint64_t FileSizeOrZero(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        return 0;
    return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

DWORD RunAndWaitZero(const std::wstring& exePath, const wchar_t* arguments) {
    std::wstring commandLine = L"\"" + exePath + L"\" " + (arguments ? arguments : L"");
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exePath.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &startup, &process))
        return GetLastError();
    const DWORD waited = WaitForSingleObject(process.hProcess, 120000);
    DWORD exitCode = ERROR_TIMEOUT;
    if (waited == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &exitCode);
    else
        TerminateProcess(process.hProcess, ERROR_TIMEOUT);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return exitCode;
}

} // namespace

Updater::Updater(std::wstring installDirectory, Callbacks callbacks)
    : installDirectory_(std::move(installDirectory)), callbacks_(std::move(callbacks)) {}

Updater::~Updater() {
    Stop();
}

void Updater::Log(int32_t level, const std::string& message) const {
    if (callbacks_.log)
        callbacks_.log(level, message.c_str());
}

void Updater::Start() {
    if (thread_.joinable())
        return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopRequested_ = false;
    }
    thread_ = std::thread([this]() { ThreadMain(); });
}

void Updater::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopRequested_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void Updater::WaitSeconds(int seconds) {
    std::unique_lock<std::mutex> lock(mutex_);
    wake_.wait_for(lock, std::chrono::seconds(seconds),
                   [this]() { return stopRequested_ || manualCheckRequested_; });
}

void Updater::ThreadMain() {
    WaitSeconds(static_cast<int>(ce::update::kInitialDelaySeconds));
    for (;;) {
        bool manual = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopRequested_)
                return;
            manual = manualCheckRequested_;
            manualCheckRequested_ = false;
        }
        // A verified update is installed as soon as no recording is running.
        // This is retried every loop iteration, so a recording that started in
        // between only delays the restart instead of cancelling it.
        if (AutoInstallEnabled() && UpdateReady() && !(callbacks_.isRecording && callbacks_.isRecording())) {
            Log(CE_LOG_INFO, "[Update] Installing the downloaded update automatically and restarting");
            InstallReady();
            return;
        }
        if (IsInstalled() && (manual || ReadAutoEnabled()) &&
            ce::update::CheckDue(ReadLastCheck(), UnixSecondsNow(), manual))
            (void)DoCheck(manual);
        WaitSeconds(30);
    }
}

void Updater::CheckNow() {
    if (UpdateReady()) {
        NotifyReady(true);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        manualCheckRequested_ = true;
    }
    wake_.notify_all();
}

bool Updater::AutoEnabled() const {
    return ReadAutoEnabled();
}

bool Updater::AutoInstallEnabled() const {
    return ReadAutoInstall();
}

void Updater::ToggleAutoInstall() {
    const bool enabled = !ReadAutoInstall();
    WriteAutoInstall(enabled);
    Log(CE_LOG_INFO, enabled ? "[Update] Automatic install and restart enabled"
                             : "[Update] Automatic install and restart disabled");
}

void Updater::ToggleAuto() {
    const bool enabled = !ReadAutoEnabled();
    WriteAutoEnabled(enabled);
    Log(CE_LOG_INFO, enabled ? "[Update] Automatic update checks enabled" : "[Update] Automatic update checks disabled");
    if (enabled)
        CheckNow();
}

bool Updater::BetaChannel() const {
    return ReadBetaChannel();
}

void Updater::ToggleChannel() {
    const bool enabled = !ReadBetaChannel();
    WriteBetaChannel(enabled);
    {
        std::lock_guard<std::mutex> lock(readyMutex_);
        // A downloaded update from the old channel must not be installed after
        // the user switches channels.
        ready_ = false;
        readyRelease_ = {};
        notifiedVersion_.clear();
    }
    Log(CE_LOG_INFO, enabled ? "[Update] Beta updates enabled" : "[Update] Beta updates disabled (stable channel)");
    CheckNow();
}

bool Updater::Busy() const {
    return busy_.load(std::memory_order_acquire);
}

bool Updater::UpdateReady() const {
    std::lock_guard<std::mutex> lock(readyMutex_);
    return ready_;
}

std::string Updater::ReadyVersion() const {
    std::lock_guard<std::mutex> lock(readyMutex_);
    return ready_ ? readyRelease_.version : std::string();
}

void Updater::NotifyReady(bool force) {
    std::string version;
    int build = 0;
    {
        std::lock_guard<std::mutex> lock(readyMutex_);
        if (!ready_)
            return;
        version = readyRelease_.version;
        build = readyRelease_.build;
    }
    const std::string key = version + "+" + std::to_string(build);
    if (!force && notifiedVersion_ == key)
        return;
    notifiedVersion_ = key;
    const std::string text = "GhostFrame " + version + " is downloaded. Open the tray menu and choose \"" +
                             "Restart to update\" to finish installing it.";
    if (callbacks_.notify)
        callbacks_.notify("GhostFrame update ready", text);
    Log(CE_LOG_INFO, "[Update] Update ready: " + version + " downloaded and verified");
}

void Updater::InstallReady() {
    std::wstring downloaded;
    {
        std::lock_guard<std::mutex> lock(readyMutex_);
        if (!ready_)
            return;
        downloaded = DownloadPath();
    }
    if (callbacks_.isRecording && callbacks_.isRecording()) {
        Log(CE_LOG_WARN, "[Update] Install postponed: a recording is in progress");
        if (callbacks_.notify)
            callbacks_.notify("GhostFrame update ready",
                              "Stop the current recording first, then open the tray menu and choose "
                              "\"Restart to update\".");
        return;
    }
    if (busy_.exchange(true, std::memory_order_acq_rel))
        return;
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = downloaded.c_str();
    info.lpParameters = L"/S --launch";
    info.lpDirectory = installDirectory_.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) {
        const DWORD error = GetLastError();
        busy_.store(false, std::memory_order_release);
        if (error == ERROR_CANCELLED)
            Log(CE_LOG_INFO, "[Update] Install canceled at the administrator prompt; the update stays downloaded");
        else
            Log(CE_LOG_WARN, "[Update] Could not launch the downloaded setup (Windows error " +
                                    std::to_string(error) + ")");
        return;
    }
    if (info.hProcess)
        CloseHandle(info.hProcess);
    Log(CE_LOG_INFO, "[Update] Silent installer launched; GhostFrame will close and relaunch updated");
    if (callbacks_.onInstallLaunched)
        callbacks_.onInstallLaunched();
}

bool Updater::IsInstalled() const {
    const std::wstring manifest = installDirectory_ + L"\\GhostFrame_install.manifest";
    return GetFileAttributesW(manifest.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool Updater::AllowLoopback() const {
    wchar_t value[1024]{};
    return GetEnvironmentVariableW(kEnvManifestUrl, value, static_cast<DWORD>(std::size(value))) > 0;
}

std::string Updater::ManifestUrl() const {
    wchar_t value[1024]{};
    if (GetEnvironmentVariableW(kEnvManifestUrl, value, static_cast<DWORD>(std::size(value))) > 0)
        return WideToUtf8(value);
    return ce::update::kLatestJsonUrl;
}

std::wstring Updater::DownloadPath() const {
    wchar_t temp[MAX_PATH + 2]{};
    const DWORD length = GetTempPathW(static_cast<DWORD>(std::size(temp)), temp);
    std::wstring directory = length > 0 ? std::wstring(temp, length) : L".\\";
    directory += L"GhostFrameUpdate";
    CreateDirectoryW(directory.c_str(), nullptr);
    return directory + L"\\GhostFrameSetup.exe";
}

bool Updater::DoCheck(bool manual) {
    if (busy_.exchange(true, std::memory_order_acq_rel))
        return false;
    struct BusyGuard {
        std::atomic<bool>& flag;
        ~BusyGuard() { flag.store(false, std::memory_order_release); }
    } guard{busy_};

    const std::string url = ManifestUrl();
    Log(CE_LOG_INFO, "[Update] Checking for updates" + std::string(manual ? " (manual)" : "") + ": " + url);
    std::string json;
    DWORD httpError = 0;
    if (!HttpGetText(Utf8ToWide(url), &json, &httpError)) {
        Log(CE_LOG_WARN,
            "[Update] Could not fetch the release manifest (Windows error " + std::to_string(httpError) + ")");
        return false;
    }
    // Remember the check only after the network answered: a boot-time failure
    // must not suppress the next attempt for 12 hours.
    WriteLastCheck(UnixSecondsNow());
    ce::update::ReleaseInfo release;
    if (!ce::update::ParseLatestJson(json, AllowLoopback(), &release)) {
        Log(CE_LOG_WARN, "[Update] Release manifest is invalid or untrusted; ignoring it");
        return false;
    }
    if (!ReadBetaChannel() && !ce::update::EqualsNoCaseAscii(release.channel, "stable")) {
        Log(CE_LOG_INFO, "[Update] Ignoring " + release.channel + " release " + release.version +
                              " (beta channel is off)");
        return false;
    }
    if (!ce::update::IsNewerRelease(release, CAPTURE_VERSION, BUILD_NUMBER)) {
        Log(CE_LOG_INFO, "[Update] GhostFrame is up to date (" + std::string(CAPTURE_VERSION) + ")");
        return false;
    }
    Log(CE_LOG_INFO, "[Update] Newer release available: " + release.version + " (build " +
                         std::to_string(release.build) + "), downloading installer");
    const std::wstring destination = DownloadPath();
    const bool haveVerifiedFile = FileSizeOrZero(destination) == release.size &&
                                  ce::update::LowerAsciiCopy(Sha256HexOfFile(destination)) == release.sha256;
    if (!haveVerifiedFile) {
        DWORD downloadError = 0;
        if (!HttpDownloadToFile(Utf8ToWide(release.setupUrl), destination, &downloadError)) {
            Log(CE_LOG_WARN, "[Update] Installer download failed (Windows error " +
                                    std::to_string(downloadError) + ")");
            DeleteFileW(destination.c_str());
            return false;
        }
    }
    if (!VerifyDownload(release, destination)) {
        DeleteFileW(destination.c_str());
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(readyMutex_);
        ready_ = true;
        readyRelease_ = release;
    }
    // When the update will install itself, the "restart to update" balloon is
    // misleading: the app restarts on its own as soon as it is idle.
    const bool autoInstallNow =
        AutoInstallEnabled() && !(callbacks_.isRecording && callbacks_.isRecording());
    if (!autoInstallNow)
        NotifyReady(manual);
    return true;
}

bool Updater::VerifyDownload(const ce::update::ReleaseInfo& release, const std::wstring& path) {
    if (FileSizeOrZero(path) != release.size) {
        Log(CE_LOG_WARN, "[Update] Downloaded installer size mismatch; discarding it");
        return false;
    }
    const std::string hash = ce::update::LowerAsciiCopy(Sha256HexOfFile(path));
    if (hash != release.sha256) {
        Log(CE_LOG_WARN, "[Update] Downloaded installer hash mismatch; discarding it");
        return false;
    }
    const DWORD verified = RunAndWaitZero(path, L"--verify-payload");
    if (verified != 0) {
        Log(CE_LOG_WARN,
            "[Update] Downloaded installer payload verification failed (exit " + std::to_string(verified) + ")");
        return false;
    }
    return true;
}

bool Updater::ReadAutoEnabled() const {
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kRegistryKey, L"Enabled", RRF_RT_REG_DWORD, nullptr, &value, &size) !=
        ERROR_SUCCESS)
        return true;
    return value != 0;
}

void Updater::WriteAutoEnabled(bool enabled) const {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return;
    const DWORD value = enabled ? 1 : 0;
    RegSetValueExW(key, L"Enabled", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}

bool Updater::ReadBetaChannel() const {
    DWORD value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kRegistryKey, L"BetaChannel", RRF_RT_REG_DWORD, nullptr, &value, &size) !=
        ERROR_SUCCESS)
        return false;
    return value != 0;
}

void Updater::WriteBetaChannel(bool enabled) const {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return;
    const DWORD value = enabled ? 1 : 0;
    RegSetValueExW(key, L"BetaChannel", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}

bool Updater::ReadAutoInstall() const {
    DWORD value = 1;  // install + restart automatically by default
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kRegistryKey, L"AutoInstall", RRF_RT_REG_DWORD, nullptr, &value, &size) !=
        ERROR_SUCCESS)
        return true;
    return value != 0;
}

void Updater::WriteAutoInstall(bool enabled) const {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return;
    const DWORD value = enabled ? 1 : 0;
    RegSetValueExW(key, L"AutoInstall", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}

int64_t Updater::ReadLastCheck() const {
    uint64_t value = 0;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kRegistryKey, L"LastCheck", RRF_RT_REG_QWORD, nullptr, &value, &size) !=
        ERROR_SUCCESS)
        return 0;
    return static_cast<int64_t>(value);
}

void Updater::WriteLastCheck(int64_t unixSeconds) const {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return;
    const uint64_t value = static_cast<uint64_t>(unixSeconds);
    RegSetValueExW(key, L"LastCheck", 0, REG_QWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}

} // namespace ce::frontend
