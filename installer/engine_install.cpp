// Installing or updating GhostFrame.
//
// The file set changes as one unit: every payload file is first extracted
// beside its destination (".cenew"), then the existing file is renamed aside
// (".cebak") and the new one renamed into place. A failure at any point puts
// the previous files back, so an update never leaves a half-replaced program.
// Registration (shortcuts, startup, service, driver) happens only after the
// files are committed and reports problems as warnings: the program is already
// usable by then.
//
// config.ini is never part of that unit. It is created when missing; when it
// exists it is left byte-for-byte alone and the shipped defaults are written to
// config.ini.new beside it.

#include "setup.h"
#include "filesystem_guard.h"

#include "common/crypto/sha256.h"

#include <algorithm>
#include <map>
#include <string>

namespace ce::setup {
namespace {

constexpr uint64_t kDiskSlackBytes = 64ull << 20;

struct StagedFile {
    const FileEntry* entry = nullptr;
    std::wstring destination;
    std::wstring staging;
    std::wstring backup;
    bool hadOriginal = false;
    bool swapped = false;
};

// Undoes a failed file commit. Registration is not part of it.
class Rollback {
public:
    Rollback(std::vector<StagedFile>& files, const std::wstring& directory) : files_(files), directory_(directory) {}
    void NoteCreatedDirectory(const std::wstring& path) { directories_.push_back(path); }
    void Run() {
        for (auto it = files_.rbegin(); it != files_.rend(); ++it) {
            const InstallationPathGuard guard(directory_, it->entry->path);
            if (!guard.Valid()) {
                if (guard.Error() != ERROR_FILE_NOT_FOUND && guard.Error() != ERROR_PATH_NOT_FOUND)
                    Log("rollback: skipping %s (unsafe or unavailable folder, error %lu)",
                        it->entry->path.c_str(), guard.Error());
                continue;
            }
            const std::wstring destination = JoinPath(guard.Directory(), Widen(it->entry->path));
            if (it->swapped) {
                DeleteFileInDirectory(guard.ParentHandle(), destination);
                const std::wstring backup = destination + kBackupSuffixWide;
                if (it->hadOriginal && !RenameFileInDirectory(guard.ParentHandle(), backup, destination))
                    Log("rollback: could not restore %s (error %lu)", Narrow(destination).c_str(), GetLastError());
            }
            DeleteFileInDirectory(guard.ParentHandle(), destination + kStagingSuffixWide);
        }
        // Only the folders this run created, and only while empty.
        for (auto it = directories_.rbegin(); it != directories_.rend(); ++it)
            RemoveDirectoryW(it->c_str());
    }

private:
    std::vector<StagedFile>& files_;
    const std::wstring& directory_;
    std::vector<std::wstring> directories_;
};

std::wstring FormatMegabytes(uint64_t bytes) {
    return std::to_wstring((bytes + (1u << 20) - 1) >> 20) + L" MB";
}

bool CreateDirectoryTracked(const std::wstring& path, Rollback& rollback, DWORD* error) {
    if (DirectoryExists(path))
        return true;
    const std::wstring parent = DirectoryOf(path);
    if (!parent.empty() && parent != path && !CreateDirectoryTracked(parent, rollback, error))
        return false;
    if (CreateDirectoryW(path.c_str(), nullptr)) {
        rollback.NoteCreatedDirectory(path);
        return true;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS)
        return true;
    if (error)
        *error = GetLastError();
    return false;
}

void Fail(InstallResult& result, const std::wstring& message) {
    result.success = false;
    result.error = message;
    Log("install failed: %s", Narrow(message).c_str());
}

// Best effort: the setup ships Microsoft's WebView2 evergreen bootstrapper.
// Setup is elevated at this point, so a successful run installs it per machine
// and the Alt+Z drawer works on a clean or debloated PC instead of only
// producing a warning.
bool TryInstallWebView2(const std::wstring& directory) {
    const std::wstring bootstrapper = JoinPath(directory, L"MicrosoftEdgeWebview2Setup.exe");
    if (!PathExists(bootstrapper))
        return false;
    std::wstring commandText = L"\"" + bootstrapper + L"\" /silent /install";
    std::vector<wchar_t> command(commandText.begin(), commandText.end());
    command.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(bootstrapper.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        directory.c_str(), &startup, &process)) {
        Log("webview2: bootstrapper could not start (error %lu)", GetLastError());
        return false;
    }
    const DWORD waited = WaitForSingleObject(process.hProcess, 5 * 60 * 1000);
    DWORD exitCode = ERROR_TIMEOUT;
    if (waited == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &exitCode);
    else
        TerminateProcess(process.hProcess, ERROR_TIMEOUT);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    Log("webview2: bootstrapper finished (wait=%lu exit=%lu)", waited, exitCode);
    return waited == WAIT_OBJECT_0 && (exitCode == 0 || exitCode == 1638 || exitCode == 3010);
}

// Everything past the point of no return: registration reports warnings only.
void RegisterInstallation(const InstallRequest& request, const std::wstring& directory,
                          const std::wstring& previousDirectory, uint64_t totalBytes,
                          InstallResult& result, const ProgressFn& progress) {
    const auto warn = [&](const std::wstring& message) {
        result.warnings.push_back(message);
        Log("warning: %s", Narrow(message).c_str());
    };
    if (progress)
        progress(86, L"Registering GhostFrame...");
    DWORD error = 0;
    if (!WriteUninstallRecord(directory, totalBytes, &error))
        warn(L"GhostFrame could not be added to Installed Apps: " + ErrorText(error));

    const auto shortcut = [&](uint32_t option, const std::wstring& link, const wchar_t* label) {
        if (request.options & option) {
            if (!CreateAppShortcut(link, directory, &error))
                warn(std::wstring(L"The ") + label + L" shortcut could not be created: " + ErrorText(error));
        } else if (!RemoveOwnedShortcut(link, directory, previousDirectory)) {
            warn(std::wstring(L"The old ") + label + L" shortcut could not be removed.");
        }
    };
    shortcut(kOptStartMenuShortcut, StartMenuShortcutPath(), L"Start menu");
    shortcut(kOptDesktopShortcut, DesktopShortcutPath(), L"desktop");

    if (progress)
        progress(90, L"Configuring startup and the elevation service...");
    std::wstring sid;
    bool administrator = false;
    IntegrationRequest role;
    role.directory = directory;
    role.options = request.options;
    role.applyAutostart = true;
    const ServicePlan service = PlanService(request.options, ElevationServiceExists());
    role.applyService = service == ServicePlan::Install;
    role.removeService = service == ServicePlan::Remove;
    if (!ResolveOwner(&sid, &administrator) || sid == L"S-1-5-18") {
        // LocalSystem is what a deployment tool runs as; startup entries and the
        // service's allowed user belong to a person, not to that account.
        warn(L"No signed-in user could be determined, so startup and the elevation service were not configured. "
             L"Toggle them from the GhostFrame tray menu.");
    } else {
        role.ownerSid = sid;
        role.ownerAdministrator = administrator;
        const DWORD roleResult = RunIntegrationRole(role);
        if (roleResult != ERROR_SUCCESS) {
            warn(L"Startup or the elevation service could not be configured: " + ErrorText(roleResult) +
                 L" You can toggle both from the GhostFrame tray menu.");
        } else {
            result.serviceEnabled = role.applyService;
            result.startupConfigured = true;
        }
    }

    // Preflight runtime dependencies for clean cross-PC plug-and-play feedback.
    if (HMODULE vc = LoadLibraryExW(L"vcruntime140_1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        FreeLibrary(vc);
    } else if (!PathExists(JoinPath(directory, L"vcruntime140_1.dll"))) {
        warn(L"Visual C++ 2015-2022 Redistributable (x64) was not found in System32. Install it from Microsoft "
             L"(aka.ms/vs/17/release/vc_redist.x64.exe) if GhostFrame.exe reports a missing DLL.");
    }

    auto hasWebView2Key = [](HKEY root, const wchar_t* subkey) {
        wchar_t ver[64] = {};
        DWORD bytes = sizeof(ver);
        return RegGetValueW(root, subkey, L"pv", RRF_RT_REG_SZ, nullptr, ver, &bytes) == ERROR_SUCCESS && ver[0] != L'\0';
    };
    const auto detectWebView2 = [&]() {
        return hasWebView2Key(HKEY_LOCAL_MACHINE,
                              L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}") ||
               hasWebView2Key(HKEY_LOCAL_MACHINE,
                              L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}") ||
               hasWebView2Key(HKEY_CURRENT_USER,
                              L"Software\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}");
    };
    bool hasWebView2 = detectWebView2();
    if (!hasWebView2) {
        Log("webview2: runtime not detected; running the bundled bootstrapper");
        TryInstallWebView2(directory);
        hasWebView2 = detectWebView2();
    }
    if (!hasWebView2) {
        warn(L"Microsoft Edge WebView2 Runtime was not detected. The Alt+Z overlay requires the WebView2 Evergreen "
             L"Runtime (developer.microsoft.com/microsoft-edge/webview2).");
    }
}

}  // namespace

InstallResult RunInstall(PayloadReader& payload, const InstallRequest& request, const ProgressFn& progress) {
    InstallResult result;
    InstallRequest effectiveRequest = request;
    // Setup.exe installs register GhostFrame for the signed-in user's next
    // logon by default, including updates and silent deployments. An explicit
    // opt-out (--no-autostart, wizard overrideOff) is honored: unattended
    // deployments on shared machines must be able to decline autostart.
    if (!(request.optionsOff & kOptAutostart))
        effectiveRequest.options |= kOptAutostart;
    else
        effectiveRequest.options &= ~static_cast<uint32_t>(kOptAutostart);
    const auto report = [&](int percent, const std::wstring& status) {
        Log("[%d%%] %s", percent, Narrow(status).c_str());
        if (progress)
            progress(percent, status);
    };
    const std::wstring directory = NormalizeDirectory(request.directory);
    Log("install: %s version %s, options 0x%x", Narrow(directory).c_str(), kVersionUtf8, effectiveRequest.options);

    // 1. Preflight ----------------------------------------------------------
    report(1, L"Checking the installation folder...");
    const DirectoryIssue issue = ValidateInstallDirectory(directory, WindowsDirectory());
    if (issue != DirectoryIssue::Ok) {
        Fail(result, Widen(DirectoryIssueText(issue)));
        return result;
    }
    if (PathExists(directory) && !DirectoryExists(directory)) {
        Fail(result, L"A file with that name already exists. Choose a different folder.");
        return result;
    }
    if (DirectoryExists(directory) && IsReparsePoint(directory))
        Log("install: the target folder is itself a link; continuing");
    ULARGE_INTEGER freeBytes{};
    const std::wstring anchor = NearestExistingDirectory(directory);
    if (!anchor.empty() && GetDiskFreeSpaceExW(anchor.c_str(), &freeBytes, nullptr, nullptr)) {
        const uint64_t needed = payload.TotalSize() + kDiskSlackBytes;
        if (freeBytes.QuadPart < needed) {
            Fail(result, L"There is not enough free disk space. " + FormatMegabytes(needed) + L" are needed, " +
                             FormatMegabytes(freeBytes.QuadPart) + L" are available.");
            return result;
        }
    }

    // The old install, wherever it is: a move leaves nothing running or behind.
    const ExistingInstall existing = request.filesOnly ? ExistingInstall() : ReadExistingInstall(directory);
    const std::wstring previousDirectory =
        existing.registered && !EqualsNoCase(NormalizeDirectory(existing.directory), directory)
            ? NormalizeDirectory(existing.directory)
            : std::wstring();

    // 2. Close what runs from the folder -------------------------------------
    report(3, L"Closing GhostFrame...");
    std::wstring closeError;
    if (!CloseRunningInstances(directory, &closeError, progress, !request.filesOnly, request.closeTimeoutSeconds)) {
        Fail(result, closeError);
        return result;
    }
    if (!previousDirectory.empty() &&
        !CloseRunningInstances(previousDirectory, &closeError, progress, true, request.closeTimeoutSeconds)) {
        Fail(result, closeError);
        return result;
    }

    // 3. Stage -------------------------------------------------------------
    std::vector<StagedFile> files;
    Rollback rollback(files, directory);
    DWORD error = 0;
    if (!CreateDirectoryTracked(directory, rollback, &error)) {
        Fail(result, L"The installation folder could not be created: " + ErrorText(error));
        return result;
    }
    Manifest previous;
    LoadManifest(directory, &previous);

    std::vector<std::string> shipped;
    uint64_t totalBytes = 0;
    for (const FileEntry& entry : payload.Files()) {
        // The user's configuration is handled separately and never staged.
        if (EqualsNoCase(Widen(entry.path), L"config.ini"))
            continue;
        shipped.push_back(entry.path);
        totalBytes += entry.size;
        StagedFile staged;
        staged.entry = &entry;
        staged.destination = JoinPath(directory, Widen(entry.path));
        staged.staging = staged.destination + kStagingSuffixWide;
        staged.backup = staged.destination + kBackupSuffixWide;
        files.push_back(std::move(staged));
    }
    CleanTemporaryFiles(directory, shipped);

    uint64_t extracted = 0;
    for (StagedFile& staged : files) {
        if (HasReparseAncestor(directory, staged.entry->path)) {
            rollback.Run();
            Fail(result, L"A folder inside the installation is a link and cannot be installed into: " +
                             Widen(staged.entry->path));
            return result;
        }
        const std::wstring parent = DirectoryOf(staged.destination);
        if (!CreateDirectoryTracked(parent, rollback, &error)) {
            rollback.Run();
            Fail(result, L"A folder could not be created: " + ErrorText(error));
            return result;
        }
        if (DirectoryExists(staged.destination)) {
            rollback.Run();
            Fail(result, L"A folder is in the way of " + Widen(staged.entry->path) + L".");
            return result;
        }
        DeleteFileW(staged.staging.c_str());
        const uint64_t before = extracted;
        const PayloadStatus status = payload.ExtractFile(*staged.entry, staged.staging, &error, [&](uint64_t done) {
            const uint64_t absolute = before + done;
            const int percent = 5 + static_cast<int>(65 * absolute / std::max<uint64_t>(totalBytes, 1));
            if (progress)
                progress(percent, L"Copying " + Widen(staged.entry->path));
        });
        if (status != PayloadStatus::Ok) {
            rollback.Run();
            std::wstring message = L"Could not write " + Widen(staged.entry->path) + L": " +
                                   Widen(PayloadStatusText(status));
            if (status == PayloadStatus::IoError)
                message += L" " + ErrorText(error);
            Fail(result, message);
            return result;
        }
        extracted += staged.entry->size;
    }

    // 4. Commit --------------------------------------------------------------
    report(72, L"Replacing program files...");
    for (StagedFile& staged : files) {
        staged.hadOriginal = PathExists(staged.destination);
        if (staged.hadOriginal) {
            DeleteFileW(staged.backup.c_str());
            if (!MoveFileExW(staged.destination.c_str(), staged.backup.c_str(), MOVEFILE_WRITE_THROUGH)) {
                const DWORD moveError = GetLastError();
                rollback.Run();
                Fail(result, Widen(staged.entry->path) + L" is in use and cannot be replaced: " + ErrorText(moveError));
                return result;
            }
        }
        // Counted as swapped from here on: even a failed rename must restore the backup.
        staged.swapped = true;
        if (!MoveFileExW(staged.staging.c_str(), staged.destination.c_str(), MOVEFILE_WRITE_THROUGH)) {
            const DWORD moveError = GetLastError();
            rollback.Run();
            Fail(result, L"Could not install " + Widen(staged.entry->path) + L": " + ErrorText(moveError));
            return result;
        }
    }

    // 5. Configuration -----------------------------------------------------
    report(80, L"Preparing your configuration...");
    if (const FileEntry* config = payload.Find("config.ini")) {
        std::string contents;
        if (payload.ReadContents(*config, &contents, &error) == PayloadStatus::Ok) {
            const std::wstring configPath = JoinPath(directory, L"config.ini");
            const ConfigPlan plan = PlanConfig(PathExists(configPath));
            if (plan.writeConfig) {
                result.configWritten = WriteFileAtomically(configPath, contents.data(), contents.size(), false, &error);
                if (!result.configWritten)
                    result.warnings.push_back(L"The default config.ini could not be written: " + ErrorText(error));
            }
            if (plan.writeTemplate) {
                const std::wstring templatePath = JoinPath(directory, L"config.ini.new");
                result.templateWritten =
                    WriteFileAtomically(templatePath, contents.data(), contents.size(), true, &error);
                if (!result.templateWritten)
                    result.warnings.push_back(L"config.ini.new could not be written: " + ErrorText(error));
            }
            // On every run, not only the one that created the file: a config.ini from an older setup or an
            // unmanaged copy, or one an elevated editor replaced through a rename, has only the folder's read-only
            // inheritance, and every edit would ask for administrator rights.
            int opened = 0;
            for (const wchar_t* name : {L"config.ini", L"config.ini.new"}) {
                const std::wstring path = JoinPath(directory, name);
                if (!PathExists(path))
                    continue;
                if (GrantUsersModify(path, false, &error))
                    ++opened;
                else
                    result.warnings.push_back(std::wstring(name) + L" may need administrator rights to edit: " +
                                              ErrorText(error));
            }
            Log("config: created=%d template=%d opened_to_users=%d", result.configWritten ? 1 : 0,
                result.templateWritten ? 1 : 0, opened);
        } else {
            result.warnings.push_back(L"The default configuration could not be read from the setup file.");
        }
    }

    // 6. Folders the program writes at run time ------------------------------
    report(83, L"Setting folder permissions...");
    for (const char* name : kDataDirectories) {
        const std::wstring folder = JoinPath(directory, Widen(name));
        if (!CreateDirectoryTree(folder, &error) || !GrantUsersModify(folder, true, &error))
            result.warnings.push_back(L"The " + Widen(name) + L" folder could not be prepared: " + ErrorText(error));
    }

    // 7. Manifest, uninstaller bookkeeping, leftovers ------------------------
    report(85, L"Finishing up...");
    for (const StagedFile& staged : files) {
        if (!staged.hadOriginal)
            continue;
        bool deferred = false;
        if (!RemoveOrRenameAway(staged.backup, &deferred))
            Log("cleanup: previous %s kept as %s", Narrow(staged.destination).c_str(), Narrow(staged.backup).c_str());
    }
    for (const std::string& stale : StaleFiles(previous, shipped)) {
        if (HasReparseAncestor(directory, stale))
            continue;
        bool deferred = false;
        if (!RemoveOrRenameAway(JoinPath(directory, Widen(stale)), &deferred))
            result.warnings.push_back(L"The previous version's file " + Widen(stale) + L" could not be removed.");
    }
    std::vector<std::string> manifestFiles = shipped;
    std::sort(manifestFiles.begin(), manifestFiles.end());
    // Record each installed file's SHA-256 so the injection path can verify a
    // payload DLL is the genuine installer output when it has no signature.
    ce::setup::ManifestDigests manifestDigests;
    for (const std::string& file : manifestFiles) {
        const std::string digest = ce::crypto::FileSha256Hex(JoinPath(directory, Widen(file)));
        if (!digest.empty())
            manifestDigests.emplace(AsciiLowerCopy(file), digest);
    }
    const std::string manifest = SerializeManifest(kVersionUtf8, manifestFiles, manifestDigests);
    if (!WriteFileAtomically(JoinPath(directory, kManifestFile), manifest.data(), manifest.size(), true, &error))
        result.warnings.push_back(L"The file list could not be written, so Uninstall cannot remove every file: " +
                                  ErrorText(error));

    // 8. Registration (warnings only) ----------------------------------------
    if (!request.filesOnly)
        RegisterInstallation(effectiveRequest, directory, previousDirectory, totalBytes, result, progress);

    // A moved installation: the old folder's files go, its data stays.
    if (!previousDirectory.empty()) {
        report(98, L"Checking the previous installation folder...");
        RemovePreviousInstallation(previousDirectory, directory, &result.warnings, &result.rebootRecommended);
    }

    report(100, L"Done.");
    result.success = true;
    return result;
}

}  // namespace ce::setup
