#include "injection_internal.h"
#include "common/crypto/sha256.h"
#include "common/platform/utf8.h"

#include "injection_path_policy.h"
#include "installer/install_policy.h"

#include <filesystem>
#include <fstream>
#include <iterator>

bool InjectionManager::ValidateDllSecurity(const std::wstring& dllPath) {
    const std::string dllPathForLog = ce::injection::WidePathToUtf8(dllPath);

    if (packageDir_.empty()) {
        LogError("[Security] No package directory to trust DLLs from; refusing: %s", dllPathForLog.c_str());
        return false;
    }
    if (!ce::injection::IsPathInsidePackageDirectory(dllPath, packageDir_)) {
        LogError("[Security] DLL path is outside application directory: %s", dllPathForLog.c_str());
        return false;
    }

    PACL pDacl = NULL;
    PSECURITY_DESCRIPTOR pSD = NULL;
    if (GetNamedSecurityInfoW(dllPath.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &pDacl, NULL,
                              &pSD) == ERROR_SUCCESS) {
        struct SidDefinition {
            SID_IDENTIFIER_AUTHORITY authority;
            BYTE subAuthorityCount;
            DWORD subAuthorities[2];
            const char* displayName;
        };
        static const SidDefinition kWriteProtectionSids[] = {
            {SECURITY_WORLD_SID_AUTHORITY, 1, {SECURITY_WORLD_RID, 0}, "Everyone"},
            {SECURITY_NT_AUTHORITY, 1, {SECURITY_AUTHENTICATED_USER_RID, 0}, "Authenticated Users"},
            {SECURITY_NT_AUTHORITY, 2, {SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_USERS}, "BUILTIN\\Users"},
        };
        bool writableByBroadIdentity = false;
        for (const SidDefinition& sidDefinition : kWriteProtectionSids) {
            TRUSTEE_W trustee = {};
            trustee.TrusteeForm = TRUSTEE_IS_SID;
            trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;

            SID_IDENTIFIER_AUTHORITY authority = sidDefinition.authority;
            PSID pSid = NULL;
            if (!AllocateAndInitializeSid(&authority, sidDefinition.subAuthorityCount,
                                          sidDefinition.subAuthorities[0], sidDefinition.subAuthorities[1], 0, 0, 0,
                                          0, 0, 0, &pSid)) {
                continue;
            }
            trustee.ptstrName = (LPWSTR)pSid;

            ACCESS_MASK access = 0;
            GetEffectiveRightsFromAclW(pDacl, &trustee, &access);
            FreeSid(pSid);

            if (access & (FILE_WRITE_DATA | FILE_APPEND_DATA | WRITE_DAC | WRITE_OWNER)) {
                LogError("[Security] DLL is writable by %s! Access Mask: 0x%lX", sidDefinition.displayName, access);
                writableByBroadIdentity = true;
            }
        }
        LocalFree(pSD);

        if (writableByBroadIdentity) {
#ifdef CE_PRODUCTION_BUILD
            return false;
#else
            LogError("[Security] WARNING: Proceeding despite broadly writable DLL (dev build)");
#endif
        }
    }

    LogInfo("[Security] DLL security validation passed for %s", dllPathForLog.c_str());
    return true;
}

bool InjectionManager::VerifyDLLSignature(const std::wstring& widePath, bool logFailures) {
    const std::string dllPath = ce::injection::WidePathToUtf8(widePath);
    if (widePath.empty()) {
        if (logFailures) {
            LogError("[Security] No DLL path to verify");
        }
        return false;
    }

    WINTRUST_FILE_INFO fileInfo = {};
    fileInfo.cbStruct = sizeof(WINTRUST_FILE_INFO);
    fileInfo.pcwszFilePath = widePath.c_str();
    fileInfo.hFile = NULL;
    fileInfo.pgKnownSubject = NULL;

    GUID policyGUID = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    WINTRUST_DATA trustData = {};
    trustData.cbStruct = sizeof(WINTRUST_DATA);
    trustData.pPolicyCallbackData = NULL;
    trustData.pSIPClientData = NULL;
    trustData.dwUIChoice = WTD_UI_NONE;
    trustData.fdwRevocationChecks = WTD_REVOKE_NONE;
    trustData.dwUnionChoice = WTD_CHOICE_FILE;
    trustData.dwStateAction = WTD_STATEACTION_VERIFY;
    trustData.hWVTStateData = NULL;
    trustData.pwszURLReference = NULL;
    trustData.dwProvFlags = WTD_SAFER_FLAG;
    trustData.dwUIContext = 0;
    trustData.pFile = &fileInfo;

    LONG status = WinVerifyTrust(NULL, &policyGUID, &trustData);

    trustData.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(NULL, &policyGUID, &trustData);

    if (status == ERROR_SUCCESS) {
#ifdef CE_PRODUCTION_BUILD
        WINTRUST_DATA revocationTrustData = trustData;
        revocationTrustData.dwStateAction = WTD_STATEACTION_VERIFY;
        revocationTrustData.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
        revocationTrustData.hWVTStateData = NULL;
        const LONG revocationStatus = WinVerifyTrust(NULL, &policyGUID, &revocationTrustData);
        revocationTrustData.dwStateAction = WTD_STATEACTION_CLOSE;
        WinVerifyTrust(NULL, &policyGUID, &revocationTrustData);
        if (revocationStatus == TRUST_E_EXPLICIT_DISTRUST || revocationStatus == CRYPT_E_REVOKED ||
            revocationStatus == CERT_E_REVOKED) {
            LogError("[Security] DLL signature is revoked: %s (error 0x%lX)", dllPath.c_str(),
                     (unsigned long)revocationStatus);
            return false;
        }
        if (revocationStatus != ERROR_SUCCESS) {
            LogWarn(
                "[Security] Revocation check unavailable for %s (error 0x%lX); accepting the "
                "offline-tolerant signature result",
                dllPath.c_str(), (unsigned long)revocationStatus);
        }
#endif
        LogInfo("[Security] DLL signature valid: %s", dllPath.c_str());
        return true;
    } else {
        if (logFailures) {
            LogError("[Security] DLL signature verification failed: %s (error 0x%lu)", dllPath.c_str(),
                     (unsigned long)status);
            if (status == TRUST_E_NOSIGNATURE) {
                LogError("[Security] DLL is not signed");
            } else if (status == TRUST_E_EXPLICIT_DISTRUST) {
                LogError("[Security] DLL signature is explicitly distrusted");
            } else if (status == TRUST_E_SUBJECT_NOT_TRUSTED) {
                LogError("[Security] DLL signer is not trusted");
            } else if (status == CRYPT_E_SECURITY_SETTINGS) {
                LogError("[Security] Security settings prevent verification");
            }
        }
        return false;
    }
}

bool InjectionManager::VerifyInstalledDllDigest(const std::wstring& widePath) {
    // Fallback for unsigned payload DLLs: the installer records every file's
    // SHA-256 in GhostFrame_install.manifest inside the protected package
    // directory (ValidateDllSecurity already proved the DLL lives there and is
    // not broadly writable). A byte-for-byte match with that digest proves the
    // DLL is exactly the file the setup wrote, so a missing Authenticode
    // signature no longer has to disable game injection.
    const std::string dllPath = ce::injection::WidePathToUtf8(widePath);
    if (widePath.empty() || packageDir_.empty())
        return false;

    std::error_code ec;
    const std::filesystem::path canonicalDll = std::filesystem::weakly_canonical(widePath, ec);
    if (ec)
        return false;
    const std::filesystem::path canonicalPackage = std::filesystem::weakly_canonical(packageDir_, ec);
    if (ec)
        return false;
    const std::filesystem::path relative = std::filesystem::relative(canonicalDll, canonicalPackage, ec);
    if (ec || relative.empty() || relative.is_absolute())
        return false;

    const std::filesystem::path manifestPath = canonicalPackage / ce::setup::kManifestFile;
    std::ifstream manifestFile(manifestPath, std::ios::binary);
    if (!manifestFile)
        return false;
    std::string manifestText((std::istreambuf_iterator<char>(manifestFile)), std::istreambuf_iterator<char>());
    const ce::setup::Manifest manifest = ce::setup::ParseManifest(manifestText);
    if (!manifest.valid)
        return false;
    const std::string expected = ce::setup::FindManifestDigest(manifest, relative.generic_string());
    if (!ce::setup::IsSha256HexDigest(expected))
        return false;

    const std::string actual = ce::crypto::FileSha256Hex(canonicalDll);
    if (actual.empty())
        return false;
    return actual == expected;
}

void InjectionManager::ScanExistingProcesses() {
    const int64_t scanStartUs = Log_GetQpcUs();
    const int64_t snapshotStartUs = scanStartUs;
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    const int64_t snapshotUs = Log_GetQpcUs() - snapshotStartUs;
    if (hSnapshot == INVALID_HANDLE_VALUE) {
        LogInfo("[StartupPerf] ScanExistingProcesses: CreateToolhelp32Snapshot failed after %.3f ms (error=%lu)",
                QpcDeltaToMs(snapshotUs), GetLastError());
        return;
    }

    PROCESSENTRY32W pe32;
    pe32.dwSize = sizeof(PROCESSENTRY32W);
    int scannedProcesses = 0;
    int whitelistedProcesses = 0;
    int injectAttempts = 0;
    int injectSuccesses = 0;

    if (Process32FirstW(hSnapshot, &pe32)) {
        do {
            ++scannedProcesses;
            std::string name = ce::utf8::FromWide(pe32.szExeFile);
            if (name.empty())
                continue;
            if (TerminateNgxUpdaterIfDisabled(pe32.th32ProcessID, name, "StartupScan")) {
                continue;
            }
            std::lock_guard<std::mutex> injectLock(injectMutex);
            if (IsWhitelisted(pe32.th32ProcessID, name)) {
                ++whitelistedProcesses;
                if (!IsAlreadyInjectedLocked(pe32.th32ProcessID) && !IsRecentlyFailedLocked(pe32.th32ProcessID) &&
                    !IsAlreadyPendingLocked(pe32.th32ProcessID)) {
                    ++injectAttempts;
                    LogInfo("[Scan] Found existing whitelisted process: %s (PID: %lu)", name.c_str(),
                            (unsigned long)pe32.th32ProcessID);
                    pendingInjections.push_back(
                        {pe32.th32ProcessID, name, "StartupScan", GetTickCount64() + injection_kPendingInjectionDelayMs});
                    ++injectSuccesses;
                }
            }
        } while (Process32NextW(hSnapshot, &pe32));
    }
    CloseHandle(hSnapshot);
    LogInfo(
        "[StartupPerf] ScanExistingProcesses: snapshot=%.3f ms, total=%.3f ms, scanned=%d, whitelisted=%d, "
        "injectAttempts=%d, queuedForDelayedInjection=%d",
        QpcDeltaToMs(snapshotUs), QpcDeltaToMs(Log_GetQpcUs() - scanStartUs), scannedProcesses, whitelistedProcesses,
        injectAttempts, injectSuccesses);
}
