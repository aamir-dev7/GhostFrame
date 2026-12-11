#include "settings_store.h"
#include "common/config/configuration_state.h"
#include "common/config/config_ini_edit.h"
#include "common/config/config_text_encoding.h"
#include "common/logging/log_meter.h"
#include "common/logging/logging.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

namespace ce::runtime {
namespace {
using ce::config_reload::FileIdentity;
using ce::config_reload::LoadEvidence;
using ce::config_text::IniDocument;
using ce::config_text::IniEditStatus;
using ce::config_text::IniLine;
using ce::config_text::IniSection;

constexpr const char* kValidationProcessName = "<settings-validation>";
constexpr size_t kMaxConfigBytes = 16 * 1024 * 1024;
constexpr size_t kIoChunkBytes = 1024 * 1024;
constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;

uint64_t DefaultNowMs() noexcept {
    return GetTickCount64();
}

uint64_t ContentHash(std::string_view bytes) noexcept {
    uint64_t hash = kFnvOffsetBasis;
    for (const char raw : bytes) {
        hash ^= static_cast<unsigned char>(raw);
        hash *= kFnvPrime;
    }
    return hash;
}

FileIdentity StatIdentity(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    FileIdentity identity;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info))
        return identity;
    identity.exists = true;
    identity.lastWriteTime =
        (static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
    identity.size = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    return identity;
}

enum class ReadStatus { kOk, kMissing, kFailed };

ReadStatus ReadBytes(const std::wstring& path, std::string& bytes) {
    bytes.clear();
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        return (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) ? ReadStatus::kMissing
                                                                                 : ReadStatus::kFailed;
    }
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart >= 0 &&
              static_cast<uint64_t>(size.QuadPart) <= kMaxConfigBytes;
    if (ok) {
        bytes.resize(static_cast<size_t>(size.QuadPart));
        size_t done = 0;
        while (ok && done < bytes.size()) {
            const DWORD want = static_cast<DWORD>(std::min(bytes.size() - done, kIoChunkBytes));
            DWORD got = 0;
            ok = ReadFile(file, bytes.data() + done, want, &got, nullptr) != FALSE && got != 0;
            done += got;
        }
    }
    CloseHandle(file);
    if (!ok) {
        bytes.clear();
        return ReadStatus::kFailed;
    }
    return ReadStatus::kOk;
}

bool WriteBytes(const std::wstring& path, std::string_view text) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                    nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    bool ok = true;
    size_t done = 0;
    while (ok && done < text.size()) {
        const DWORD want = static_cast<DWORD>(std::min(text.size() - done, kIoChunkBytes));
        DWORD wrote = 0;
        ok = WriteFile(file, text.data() + done, want, &wrote, nullptr) != FALSE && wrote == want;
        done += wrote;
    }
    ok = (FlushFileBuffers(file) != FALSE) && ok;
    ok = (CloseHandle(file) != FALSE) && ok;
    return ok;
}

// Rewrites an existing file in place. Setup grants Users Modify on config.ini
// itself but not create rights in an install folder under Program Files, so
// the sibling temp file the atomic path needs cannot be created there; an
// in-place rewrite (which needs only the file rights setup granted) is the
// fallback. It is not crash-atomic, so it is used only when the temp path is
// unavailable; a torn write is read back by PublishCommit and the loader
// falls back to defaults rather than applying a half-written file.
bool WriteBytesInPlace(const std::wstring& path, std::string_view text, DWORD* error) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (error)
            *error = GetLastError();
        return false;
    }
    bool ok = true;
    size_t done = 0;
    while (ok && done < text.size()) {
        const DWORD want = static_cast<DWORD>(std::min(text.size() - done, kIoChunkBytes));
        DWORD wrote = 0;
        ok = WriteFile(file, text.data() + done, want, &wrote, nullptr) != FALSE && wrote == want;
        done += wrote;
    }
    ok = ok && SetEndOfFile(file) != FALSE;
    ok = (FlushFileBuffers(file) != FALSE) && ok;
    const bool closed = CloseHandle(file) != FALSE;
    if (error)
        *error = (ok && closed) ? ERROR_SUCCESS : GetLastError();
    return ok && closed;
}

bool ReplaceConfigContents(const std::wstring& tempPath, const std::wstring& path, std::string_view text,
                           DWORD* error) {
    DWORD firstError = ERROR_SUCCESS;
    if (WriteBytes(tempPath, text)) {
        if (MoveFileExW(tempPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        firstError = GetLastError();
    } else {
        firstError = GetLastError();
    }
    DeleteFileW(tempPath.c_str());
    DWORD fallbackError = ERROR_SUCCESS;
    if (WriteBytesInPlace(path, text, &fallbackError))
        return true;
    if (error)
        *error = fallbackError != ERROR_SUCCESS ? fallbackError : firstError;
    return false;
}

std::string ToAnsiPath(const std::wstring& path, bool& usable) {
    usable = false;
    if (path.empty())
        return {};
    const int length = WideCharToMultiByte(CP_ACP, 0, path.data(), static_cast<int>(path.size()), nullptr, 0, nullptr,
                                           nullptr);
    if (length <= 0)
        return {};
    std::string narrow(static_cast<size_t>(length), '\0');
    BOOL usedDefault = FALSE;
    WideCharToMultiByte(CP_ACP, 0, path.data(), static_cast<int>(path.size()), narrow.data(), length, nullptr,
                        &usedDefault);
    usable = usedDefault == FALSE;
    return narrow;
}

ConfigDiagnostics PromoteRejectedValues(ConfigDiagnostics diagnostics) {
    for (ConfigDiagnostic& entry : diagnostics.entries) {
        if (entry.kind == ConfigDiagnosticKind::kInvalidValue)
            entry.severity = ConfigDiagnosticSeverity::kError;
    }
    return diagnostics;
}

bool HasErrors(const ConfigDiagnostics& diagnostics) {
    return std::any_of(diagnostics.entries.begin(), diagnostics.entries.end(), [](const ConfigDiagnostic& entry) {
        return entry.severity == ConfigDiagnosticSeverity::kError;
    });
}

size_t CountErrors(const ConfigDiagnostics& diagnostics) {
    return static_cast<size_t>(std::count_if(diagnostics.entries.begin(), diagnostics.entries.end(),
                                             [](const ConfigDiagnostic& entry) {
                                                 return entry.severity == ConfigDiagnosticSeverity::kError;
                                             }));
}

void AddError(ConfigDiagnostics& diagnostics, ConfigDiagnosticKind kind, std::string section, std::string key,
              std::string message) {
    ConfigDiagnostic entry;
    entry.severity = ConfigDiagnosticSeverity::kError;
    entry.kind = kind;
    entry.section = std::move(section);
    entry.key = std::move(key);
    entry.message = std::move(message);
    diagnostics.Add(std::move(entry));
}

std::string NormalizedName(std::string_view text) {
    const size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return {};
    const size_t last = text.find_last_not_of(" \t");
    std::string name(text.substr(first, last - first + 1));
    for (char& ch : name)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return name;
}

bool IsMultiLineListKey(std::string_view key) {
    const std::string name = NormalizedName(key);
    return name == "whitelist" || name == "overlay_whitelist" || name == "overlay-whitelist" ||
           name == "wgc_window_detection" || name == "wgc-window-detection" || name == "process_list";
}

bool ListEndsOpen(const std::vector<IniLine>& lines) {
    bool listOpen = false;
    bool entriesFollow = false;
    for (const IniLine& line : lines) {
        if (line.hasEquals) {
            listOpen = IsMultiLineListKey(ce::config_text::WideToCodePage(line.key, CP_UTF8));
            entriesFollow = false;
        } else if (listOpen && !line.key.empty() && line.key.front() != L';') {
            entriesFollow = true;
        }
    }
    return listOpen && entriesFollow;
}

bool InsertionWouldSplitList(const IniDocument& document, std::string_view section) {
    const std::string wanted = NormalizedName(section);
    for (const IniSection& candidate : document.sections) {
        if (NormalizedName(ce::config_text::WideToCodePage(candidate.name, CP_UTF8)) != wanted)
            continue;
        return ListEndsOpen(candidate.lines);
    }
    return false;
}

const char* StatusName(CommitStatus status) {
    switch (status) {
        case CommitStatus::Committed:
            return "Committed";
        case CommitStatus::Invalid:
            return "Invalid";
        case CommitStatus::Conflict:
            return "Conflict";
        case CommitStatus::IoError:
            break;
    }
    return "IoError";
}

ConfigDiagnostics LoadValidated(const IniDocument& candidate, AppConfig& config) {
    ConfigDiagnostics diagnostics;
    ScopedQuietConfigLog quiet;
    LoadConfigFromDocument(candidate, config, kValidationProcessName, &diagnostics);
    return PromoteRejectedValues(std::move(diagnostics));
}

bool EqualsOrdinalIgnoreCase(std::string_view a, std::string_view b) {
    const std::wstring wa = ce::config_text::CodePageToWide(a, CP_UTF8);
    const std::wstring wb = ce::config_text::CodePageToWide(b, CP_UTF8);
    if (wa.size() != wb.size())
        return false;
    if (wa.empty())
        return true;
    return CompareStringOrdinal(wa.data(), static_cast<int>(wa.size()), wb.data(), static_cast<int>(wb.size()),
                                TRUE) == CSTR_EQUAL;
}

std::string_view TrimAsciiView(std::string_view text) {
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    const size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

bool NormalizeManualGameExe(std::string_view raw, std::string& outExe) {
    outExe.clear();
    std::string_view view = TrimAsciiView(raw);
    if (view.size() >= 2 &&
        ((view.front() == '"' && view.back() == '"') || (view.front() == '\'' && view.back() == '\''))) {
        view = TrimAsciiView(view.substr(1, view.size() - 2));
    }
    if (view.empty() || !ce::config_text::IsValidUtf8(view))
        return false;
    if (view.find_first_of(std::string_view("\r\n\0,;=[]*?<>|", 12)) != std::string_view::npos)
        return false;
    const size_t slash = view.find_last_of("\\/");
    if (slash != std::string_view::npos)
        view = view.substr(slash + 1);
    view = TrimAsciiView(view);
    if (view.empty() || view.find(':') != std::string_view::npos)
        return false;
    std::string exe(view);
    const size_t dot = exe.find_last_of('.');
    if (dot == std::string::npos) {
        exe += ".exe";
    } else {
        std::string ext = exe.substr(dot);
        for (char& ch : ext)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (ext != ".exe" || dot == 0)
            return false;
    }
    if (exe.size() >= 128)
        return false;
    outExe = std::move(exe);
    return true;
}

std::string ExtractExeTargetName(std::string_view rawToken) {
    std::string_view view = TrimAsciiView(rawToken);
    if (view.size() >= 2 &&
        ((view.front() == '"' && view.back() == '"') || (view.front() == '\'' && view.back() == '\''))) {
        view = TrimAsciiView(view.substr(1, view.size() - 2));
    }
    if (view.find(':') != std::string_view::npos) {
        // For path/window syntax like game.exe:Title:exact or "C:\path\game.exe":Title:exact, keep exact match on raw
        // unless it's a pure Windows path without extra colons.
        const size_t firstColon = view.find(':');
        if (firstColon > 1)
            view = TrimAsciiView(view.substr(0, firstColon));
    }
    const size_t slash = view.find_last_of("\\/");
    if (slash != std::string_view::npos)
        view = view.substr(slash + 1);
    return std::string(TrimAsciiView(view));
}

bool UpdateManualWhitelistInIni(IniDocument& document, std::string_view exeName, bool add, bool& changed) {
    changed = false;
    std::vector<ce::config_text::IniSourceLine>& lines = document.sourceLines;
    std::string dominantEol = "\r\n";
    for (const auto& line : lines) {
        if (!line.eol.empty()) {
            dominantEol = line.eol;
            break;
        }
    }

    size_t sectionHeader = static_cast<size_t>(-1);
    size_t sectionEnd = lines.size();
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view trimmed = TrimAsciiView(lines[i].text);
        if (trimmed.empty() || trimmed.front() == ';')
            continue;
        if (trimmed.front() == '[') {
            const size_t close = trimmed.find(']');
            const std::string_view secName =
                TrimAsciiView(close == std::string_view::npos ? trimmed.substr(1) : trimmed.substr(1, close - 1));
            if (sectionHeader == static_cast<size_t>(-1)) {
                if (EqualsOrdinalIgnoreCase(secName, "Injection")) {
                    sectionHeader = i;
                }
            } else {
                sectionEnd = i;
                break;
            }
        }
    }

    if (sectionHeader == static_cast<size_t>(-1)) {
        if (!add)
            return true;
        if (!lines.empty()) {
            if (lines.back().eol.empty())
                lines.back().eol = dominantEol;
            if (!TrimAsciiView(lines.back().text).empty())
                lines.push_back(ce::config_text::IniSourceLine{std::string(), dominantEol});
        }
        lines.push_back(ce::config_text::IniSourceLine{"[Injection]", dominantEol});
        lines.push_back(ce::config_text::IniSourceLine{"whitelist=" + std::string(exeName), dominantEol});
        ce::config_text::RebuildIniSections(&document);
        changed = true;
        return true;
    }

    size_t whitelistIdx = static_cast<size_t>(-1);
    size_t lastContentInSection = sectionHeader;
    for (size_t i = sectionHeader + 1; i < sectionEnd; ++i) {
        const std::string_view trimmed = TrimAsciiView(lines[i].text);
        if (trimmed.empty() || trimmed.front() == ';')
            continue;
        lastContentInSection = i;
        const size_t eq = trimmed.find('=');
        if (eq != std::string_view::npos && EqualsOrdinalIgnoreCase(TrimAsciiView(trimmed.substr(0, eq)), "whitelist")) {
            whitelistIdx = i;
            break;
        }
    }

    if (whitelistIdx == static_cast<size_t>(-1)) {
        if (!add)
            return true;
        // Find real last content in section before inserting
        lastContentInSection = sectionHeader;
        for (size_t i = sectionHeader + 1; i < sectionEnd; ++i) {
            const std::string_view trimmed = TrimAsciiView(lines[i].text);
            if (!trimmed.empty() && trimmed.front() != ';')
                lastContentInSection = i;
        }
        const size_t insertAt = lastContentInSection + 1;
        std::string newEol = dominantEol;
        if (insertAt > 0 && lines[insertAt - 1].eol.empty()) {
            lines[insertAt - 1].eol = dominantEol;
            newEol.clear();
        }
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insertAt),
                     ce::config_text::IniSourceLine{"whitelist=" + std::string(exeName), newEol});
        ce::config_text::RebuildIniSections(&document);
        changed = true;
        return true;
    }

    std::vector<std::string> entries;
    auto pushToken = [&](std::string_view token) {
        const std::string_view t = TrimAsciiView(token);
        if (!t.empty() && t != "(" && t != ")")
            entries.emplace_back(t);
    };

    const std::string_view firstLine = TrimAsciiView(lines[whitelistIdx].text);
    const size_t eq = firstLine.find('=');
    const std::string_view rest = TrimAsciiView(firstLine.substr(eq + 1));
    if (!rest.empty() && rest != "(" && rest != ")") {
        std::stringstream ss{std::string(rest)};
        std::string item;
        while (std::getline(ss, item, ','))
            pushToken(item);
    }

    size_t eraseEnd = whitelistIdx + 1;
    for (size_t i = whitelistIdx + 1; i < sectionEnd; ++i) {
        const std::string_view t = TrimAsciiView(lines[i].text);
        if (t.empty()) {
            eraseEnd = i;
            break;
        }
        if (t.front() == ';') {
            eraseEnd = i;
            break;
        }
        if (t.find('=') != std::string_view::npos) {
            eraseEnd = i;
            break;
        }
        if (t == ")") {
            eraseEnd = i + 1;
            break;
        }
        if (t != "(")
            pushToken(t);
        eraseEnd = i + 1;
    }

    if (add) {
        const bool exists = std::any_of(entries.begin(), entries.end(), [&](const std::string& existing) {
            return EqualsOrdinalIgnoreCase(existing, exeName) ||
                   EqualsOrdinalIgnoreCase(ExtractExeTargetName(existing), exeName);
        });
        if (exists)
            return true;
        entries.emplace_back(exeName);
        changed = true;
    } else {
        const size_t beforeCount = entries.size();
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                                     [&](const std::string& existing) {
                                         return EqualsOrdinalIgnoreCase(existing, exeName) ||
                                                EqualsOrdinalIgnoreCase(ExtractExeTargetName(existing), exeName);
                                     }),
                      entries.end());
        changed = entries.size() != beforeCount;
        if (!changed)
            return true;
    }

    std::string joined = "whitelist=";
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i > 0)
            joined.push_back(',');
        joined += entries[i];
    }
    if (eraseEnd > whitelistIdx + 1) {
        lines[whitelistIdx].eol = lines[eraseEnd - 1].eol;
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(whitelistIdx + 1),
                    lines.begin() + static_cast<std::ptrdiff_t>(eraseEnd));
    }
    lines[whitelistIdx].text = std::move(joined);
    ce::config_text::RebuildIniSections(&document);
    return true;
}

struct Snapshot {
    FileIdentity identity;
    uint64_t hash = 0;
    std::shared_ptr<const IniDocument> document = std::make_shared<const IniDocument>();
    ConfigDiagnostics diagnostics;
};

class FileBackedSettings final : public detail::ConfigurationFiles {
public:
    FileBackedSettings(std::wstring path, uint64_t (*nowMs)() noexcept, std::function<unsigned long()> restore)
        : path_(std::move(path)),
          nowMs_(nowMs ? nowMs : DefaultNowMs),
          ansiPath_(ToAnsiPath(path_, ansiUsable_)),
          restore_(std::move(restore)) {}

    uint32_t NowMs() const noexcept override {
        return static_cast<uint32_t>(nowMs_());
    }
    FileIdentity Identity() const override {
        return StatIdentity(path_);
    }
    LoadEvidence Load(AppConfig& candidate, FileIdentity) override {
        return Read(candidate, loaded_);
    }
    bool Accept(const AppConfig&) override {
        if (!HasErrors(loaded_.diagnostics))
            return true;
        const ConfigDiagnostic* first = nullptr;
        for (const ConfigDiagnostic& entry : loaded_.diagnostics.entries) {
            if (entry.severity == ConfigDiagnosticSeverity::kError) {
                first = &entry;
                break;
            }
        }
        LogWarn("[Settings] external edit refused (errors=%zu, first=[%s] %s): keeping the published settings",
                CountErrors(loaded_.diagnostics), first ? first->section.c_str() : "",
                first ? first->message.substr(0, 120).c_str() : "");
        refusal_ = first ? "config.ini edit refused: [" + first->section + "] " + first->message.substr(0, 200)
                         : std::string("config.ini edit refused");
        return false;
    }
    std::optional<std::string> TakeRefusal() {
        std::optional<std::string> refusal = std::move(refusal_);
        refusal_.reset();
        return refusal;
    }
    void Pending(FileIdentity identity) override {
        const auto verdict =
            pending_.Observe(ce::log_meter::FieldKey(identity.exists, identity.lastWriteTime, identity.size));
        if (verdict)
            LogDebug("[Settings] file change pending (exists=%d size=%llu repeats=%llu)", identity.exists,
                     static_cast<unsigned long long>(identity.size),
                     static_cast<unsigned long long>(verdict.suppressed));
    }
    void Deferred(const LoadEvidence& evidence) override {
        const bool changed = evidence.identityBeforeLoad != evidence.identityAfterLoad;
        const auto verdict = deferred_.Observe(ce::log_meter::FieldKey(
            evidence.fileReadBeforeLoad, evidence.readFailuresDuringLoad, changed, evidence.identityBeforeLoad.size,
            evidence.identityAfterLoad.size));
        if (verdict)
            LogWarn("[Settings] keeping settings; reload deferred (readable=%d readFailures=%llu changedDuringLoad=%d "
                    "repeats=%llu)",
                    evidence.fileReadBeforeLoad, static_cast<unsigned long long>(evidence.readFailuresDuringLoad),
                    changed, static_cast<unsigned long long>(verdict.suppressed));
    }

    void Initialize(AppConfig& config, FileIdentity& applied) {
        if (!StatIdentity(path_).exists && ansiUsable_) {
            const DWORD created = CreateDefaultConfig(ansiPath_);
            if (created == ERROR_ACCESS_DENIED && restore_) {
                const uint64_t start = GetTickCount64();
                restoreResult_ = restore_();
                restoreMs_ = GetTickCount64() - start;
            }
            const bool restored = restoreResult_ &&
                                  (*restoreResult_ == ERROR_SUCCESS || *restoreResult_ == ERROR_FILE_EXISTS) &&
                                  StatIdentity(path_).exists;
            if (created != ERROR_SUCCESS && created != ERROR_FILE_EXISTS && !restored)
                creationError_ = created;
        }
        const LoadEvidence evidence = Read(config, applied_);
        if (!ce::config_reload::IsCoherentLoad(evidence)) {
            config = AppConfig{};
            templateApplied_ = LoadDefaultConfigTemplate(config);
            applied_ = Snapshot{};
        }
        applied = applied_.identity;
    }

    ReadStatus ReadText(std::string& bytes, FileIdentity& before, FileIdentity& after) const {
        before = StatIdentity(path_);
        const ReadStatus status = ReadBytes(path_, bytes);
        after = StatIdentity(path_);
        return status;
    }
    std::wstring TempPath() const {
        return path_ + L".tmp-" + std::to_wstring(GetCurrentProcessId());
    }
    const std::wstring& Path() const {
        return path_;
    }

    void Adopt() {
        applied_ = std::move(loaded_);
        loaded_ = Snapshot{};
    }
    const Snapshot& Applied() const {
        return applied_;
    }
    void SetApplied(Snapshot snapshot) {
        applied_ = std::move(snapshot);
    }

    void ReportCreationFailure() {
        if (restoreResult_ && !creationError_)
            LogInfo("[Settings] config.ini was missing; the elevation service restored it (result=%lu, %llu ms)",
                    *restoreResult_, static_cast<unsigned long long>(restoreMs_));
        if (creationError_)
            LogWarn("[Settings] config.ini is missing and could not be created (error=%lu, path=%s, service=%s): %s "
                    "until it exists; running setup again restores it",
                    static_cast<unsigned long>(*creationError_), ansiPath_.c_str(),
                    restoreResult_ ? std::to_string(*restoreResult_).c_str() : "not asked",
                    templateApplied_ ? "the built-in first-run template applies"
                                     : "no embedded template, the bare defaults (no hotkeys) apply");
        creationError_.reset();
        restoreResult_.reset();
    }

private:
    LoadEvidence Read(AppConfig& candidate, Snapshot& snapshot) {
        LoadEvidence evidence;
        evidence.identityBeforeLoad = StatIdentity(path_);
        std::string bytes;
        evidence.fileReadBeforeLoad = ReadBytes(path_, bytes) == ReadStatus::kOk;
        snapshot.identity = evidence.identityBeforeLoad;
        snapshot.hash = ContentHash(bytes);
        snapshot.document = std::make_shared<const IniDocument>(ce::config_text::ParseUtf8Ini(bytes));
        snapshot.diagnostics = {};
        const uint64_t failures = ce::config_text::ConfigReadFailureCount();
        if (evidence.fileReadBeforeLoad) {
            ConfigDiagnostics diagnostics;
            if (ansiUsable_)
                LoadConfig(ansiPath_, candidate, "", &diagnostics);
            else
                LoadConfigFromDocument(*snapshot.document, candidate, "", &diagnostics);
            snapshot.diagnostics = PromoteRejectedValues(std::move(diagnostics));
        }
        evidence.readFailuresDuringLoad = ce::config_text::ConfigReadFailureCount() - failures;
        evidence.identityAfterLoad = StatIdentity(path_);
        return evidence;
    }

    std::wstring path_;
    uint64_t (*nowMs_)() noexcept;
    bool ansiUsable_ = false;
    std::string ansiPath_;
    Snapshot applied_;
    Snapshot loaded_;
    std::optional<std::string> refusal_;
    std::function<unsigned long()> restore_;
    std::optional<DWORD> creationError_;
    std::optional<unsigned long> restoreResult_;
    uint64_t restoreMs_ = 0;
    bool templateApplied_ = false;
    ce::log_meter::ChangeGate pending_;
    ce::log_meter::ChangeGate deferred_;
};

detail::ConfigurationState InitialState(FileBackedSettings& files) {
    AppConfig config;
    FileIdentity applied;
    files.Initialize(config, applied);
    return detail::ConfigurationState(std::move(config), applied, files.NowMs());
}

const char* EditRejection(IniEditStatus status) {
    switch (status) {
        case IniEditStatus::kInvalidSection:
            return "the section name cannot be written to config.ini";
        case IniEditStatus::kInvalidKey:
            return "the key name cannot be written to config.ini";
        case IniEditStatus::kInvalidValue:
            return "the value cannot be written to config.ini (one line of UTF-8 text)";
        case IniEditStatus::kChanged:
        case IniEditStatus::kUnchanged:
        case IniEditStatus::kNotFound:
            break;
    }
    return nullptr;
}

}

class SettingsStore::Impl {
public:
    Impl(std::wstring path, uint64_t (*nowMs)() noexcept, std::function<unsigned long()> restore)
        : files_(std::move(path), nowMs, std::move(restore)), state_(InitialState(files_)) {
        config_ = std::make_shared<const AppConfig>(state_.Current());
        document_ = files_.Applied().document;
    }

    std::shared_ptr<const AppConfig> Current() const {
        std::lock_guard<std::mutex> lock(publishMutex_);
        return config_;
    }
    uint64_t Revision() const {
        std::lock_guard<std::mutex> lock(publishMutex_);
        return revision_;
    }
    std::optional<std::string> Value(std::string_view section, std::string_view key) const {
        std::shared_ptr<const IniDocument> document;
        {
            std::lock_guard<std::mutex> lock(publishMutex_);
            document = document_;
        }
        std::string value;
        if (!ce::config_text::LookupIniValue(*document, section, key, CP_UTF8, &value))
            return std::nullopt;
        return value;
    }

    bool Poll() {
        std::lock_guard<std::mutex> lock(writeMutex_);
        files_.ReportCreationFailure();
        if (!state_.Poll(files_).has_value())
            return false;
        files_.Adopt();
        Publish(std::make_shared<const AppConfig>(state_.Current()), files_.Applied().document);
        LogInfo("[Settings] external edit published revision=%llu", static_cast<unsigned long long>(Revision()));
        return true;
    }

    uint32_t NextPollDelayMs() const {
        std::lock_guard<std::mutex> lock(writeMutex_);
        return state_.WaitMs(files_.NowMs());
    }

    std::optional<std::string> TakeRejection() {
        std::lock_guard<std::mutex> lock(writeMutex_);
        return files_.TakeRefusal();
    }

    CommitResult Commit(const std::vector<SettingsEdit>& edits, uint64_t baseRevision) {
        std::lock_guard<std::mutex> lock(writeMutex_);
        CommitResult result;
        result.revision = Revision();
        result.status = Transact(edits, baseRevision, result);
        if (result.status == CommitStatus::Committed)
            LogInfo("[Settings] commit revision=%llu edits=%zu result=%s",
                    static_cast<unsigned long long>(result.revision), edits.size(), StatusName(result.status));
        else
            LogWarn("[Settings] commit revision=%llu edits=%zu result=%s",
                    static_cast<unsigned long long>(result.revision), edits.size(), StatusName(result.status));
        return result;
    }

    CommitResult CommitLatest(const std::vector<SettingsEdit>& edits) {
        std::lock_guard<std::mutex> lock(writeMutex_);
        if (state_.Poll(files_).has_value()) {
            files_.Adopt();
            Publish(std::make_shared<const AppConfig>(state_.Current()), files_.Applied().document);
        }
        CommitResult result;
        result.revision = Revision();
        result.status = Transact(edits, result.revision, result);
        if (result.status == CommitStatus::Committed)
            LogInfo("[Settings] latest commit revision=%llu edits=%zu result=%s",
                    static_cast<unsigned long long>(result.revision), edits.size(), StatusName(result.status));
        else
            LogWarn("[Settings] latest commit revision=%llu edits=%zu result=%s",
                    static_cast<unsigned long long>(result.revision), edits.size(), StatusName(result.status));
        return result;
    }

    CommitResult Check(const std::vector<SettingsEdit>& edits, uint64_t baseRevision) const {
        std::lock_guard<std::mutex> lock(writeMutex_);
        CommitResult result;
        result.revision = Revision();
        Candidate candidate;
        result.status = Prepare(edits, baseRevision, result, candidate);
        return result;
    }

    CommitResult UpdateManualGame(std::string_view exeNameOrPath, bool add, bool* outChanged) {
        if (outChanged)
            *outChanged = false;
        std::lock_guard<std::mutex> lock(writeMutex_);
        CommitResult result;
        result.revision = Revision();

        std::string exeName;
        if (!NormalizeManualGameExe(exeNameOrPath, exeName)) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kInvalidValue, "Injection", "whitelist",
                     "must be a valid executable name (e.g. game.exe)");
            result.status = CommitStatus::Invalid;
            return result;
        }

        // Sync any external disk changes before updating whitelist so user edits don't cause false conflicts.
        if (state_.Poll(files_).has_value()) {
            files_.Adopt();
            Publish(std::make_shared<const AppConfig>(state_.Current()), files_.Applied().document);
            result.revision = Revision();
        }

        std::string bytes;
        FileIdentity before;
        FileIdentity after;
        if (files_.ReadText(bytes, before, after) == ReadStatus::kFailed) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kNotice, "", "", "config.ini could not be read");
            result.status = CommitStatus::IoError;
            return result;
        }
        if (before != after) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kNotice, "", "",
                     "config.ini changed during read; please retry");
            result.status = CommitStatus::Conflict;
            return result;
        }
        if (!ce::config_text::IsValidUtf8(bytes)) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kInvalidValue, "", "",
                     "config.ini is not UTF-8 text");
            result.status = CommitStatus::Invalid;
            return result;
        }

        IniDocument doc = ce::config_text::ParseUtf8Ini(bytes);
        bool changed = false;
        if (!UpdateManualWhitelistInIni(doc, exeName, add, changed)) {
            result.status = CommitStatus::Invalid;
            return result;
        }
        if (outChanged)
            *outChanged = changed;
        if (!changed) {
            result.status = CommitStatus::Committed;
            return result;
        }

        const std::string text = ce::config_text::SerializeIni(doc);
        AppConfig next;
        result.diagnostics = LoadValidated(doc, next);
        if (HasErrors(result.diagnostics)) {
            result.status = CommitStatus::Invalid;
            return result;
        }

        const std::wstring temp = files_.TempPath();
        DWORD error = ERROR_SUCCESS;
        if (!ReplaceConfigContents(temp, files_.Path(), text, &error)) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kNotice, "", "",
                     "config.ini could not be replaced (Windows error " + std::to_string(error) + ")");
            result.status = CommitStatus::IoError;
            return result;
        }

        PublishCommit(next, doc, text, result);
        LogInfo("[Settings] manual game %s '%s' revision=%llu", add ? "added" : "removed", exeName.c_str(),
                static_cast<unsigned long long>(result.revision));
        return result;
    }

private:
    void Publish(std::shared_ptr<const AppConfig> config, std::shared_ptr<const IniDocument> document) {
        std::lock_guard<std::mutex> lock(publishMutex_);
        config_ = std::move(config);
        document_ = std::move(document);
        ++revision_;
    }

    struct Candidate {
        std::string bytes;
        std::string text;
        IniDocument document;
        AppConfig config;
    };

    CommitStatus Prepare(const std::vector<SettingsEdit>& edits, uint64_t baseRevision, CommitResult& result,
                         Candidate& out) const {
        for (const SettingsEdit& edit : edits) {
            if (IsMultiLineListKey(edit.key)) {
                AddError(result.diagnostics, ConfigDiagnosticKind::kInvalidValue, edit.section, edit.key,
                         "is a multi-line list (its continuation lines are not one value); edit config.ini directly");
                return CommitStatus::Invalid;
            }
        }
        if (baseRevision != result.revision) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kNotice, "", "",
                     "the settings changed after revision " + std::to_string(baseRevision) +
                         "; reload and retry the edit");
            return CommitStatus::Conflict;
        }

        std::string bytes;
        FileIdentity before;
        FileIdentity after;
        if (files_.ReadText(bytes, before, after) == ReadStatus::kFailed) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kNotice, "", "", "config.ini could not be read");
            return CommitStatus::IoError;
        }
        const Snapshot& applied = files_.Applied();
        if (before != after || before != applied.identity || ContentHash(bytes) != applied.hash) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kNotice, "", "",
                     "config.ini changed outside the settings API; the published settings are stale");
            return CommitStatus::Conflict;
        }
        if (!ce::config_text::IsValidUtf8(bytes)) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kInvalidValue, "", "",
                     "config.ini is not UTF-8 text; saving through the settings API would mix encodings "
                     "(save the file as UTF-8 first)");
            return CommitStatus::Invalid;
        }

        IniDocument candidate = ce::config_text::ParseUtf8Ini(bytes);
        for (const SettingsEdit& edit : edits) {
            if (!ApplyEdit(candidate, edit, result.diagnostics))
                return CommitStatus::Invalid;
        }
        const std::string text = ce::config_text::SerializeIni(candidate);
        AppConfig next;
        result.diagnostics = LoadValidated(candidate, next);
        if (HasErrors(result.diagnostics))
            return CommitStatus::Invalid;
        out = Candidate{std::move(bytes), text, std::move(candidate), std::move(next)};
        return CommitStatus::Committed;
    }

    CommitStatus Transact(const std::vector<SettingsEdit>& edits, uint64_t baseRevision, CommitResult& result) {
        Candidate candidate;
        const CommitStatus status = Prepare(edits, baseRevision, result, candidate);
        if (status != CommitStatus::Committed || candidate.text == candidate.bytes)
            return status;

        const std::string& text = candidate.text;
        const std::wstring temp = files_.TempPath();
        DWORD error = ERROR_SUCCESS;
        if (!ReplaceConfigContents(temp, files_.Path(), text, &error)) {
            AddError(result.diagnostics, ConfigDiagnosticKind::kNotice, "", "",
                     "config.ini could not be replaced (Windows error " + std::to_string(error) + ")");
            return CommitStatus::IoError;
        }
        PublishCommit(candidate.config, candidate.document, text, result);
        return CommitStatus::Committed;
    }

    static bool ApplyEdit(IniDocument& candidate, const SettingsEdit& edit, ConfigDiagnostics& diagnostics) {
        if (edit.value && !ce::config_text::LookupIniValue(candidate, edit.section, edit.key, CP_UTF8, nullptr) &&
            InsertionWouldSplitList(candidate, edit.section)) {
            AddError(diagnostics, ConfigDiagnosticKind::kInvalidValue, edit.section, edit.key,
                     "the section ends with a multi-line list; a new key there would split it (add the key in the "
                     "file)");
            return false;
        }
        const IniEditStatus status =
            edit.value ? ce::config_text::SetIniValue(&candidate, edit.section, edit.key, *edit.value)
                       : ce::config_text::RemoveIniValue(&candidate, edit.section, edit.key);
        if (const char* reason = EditRejection(status)) {
            AddError(diagnostics, ConfigDiagnosticKind::kInvalidValue, edit.section, edit.key, reason);
            return false;
        }
        return true;
    }

    void PublishCommit(const AppConfig& next, IniDocument& candidate, const std::string& text, CommitResult& result) {
        FileIdentity written;
        std::string readBack;
        const bool intact = ReadBytes(files_.Path(), readBack) == ReadStatus::kOk && readBack == text;
        if (intact)
            written = files_.Identity();
        else
            LogWarn("[Settings] config.ini changed again right after the commit; the next poll reloads it");

        Snapshot snapshot;
        snapshot.identity = written;
        snapshot.hash = intact ? ContentHash(text) : 0;
        snapshot.document = std::make_shared<const IniDocument>(std::move(candidate));
        snapshot.diagnostics = result.diagnostics;
        files_.SetApplied(snapshot);

        state_.Replace(next, written);
        Publish(std::make_shared<const AppConfig>(state_.Current()), snapshot.document);
        result.revision = Revision();
    }

    mutable std::mutex writeMutex_;
    FileBackedSettings files_;
    detail::ConfigurationState state_;
    mutable std::mutex publishMutex_;
    std::shared_ptr<const AppConfig> config_;
    std::shared_ptr<const IniDocument> document_;
    uint64_t revision_ = 1;
};

SettingsStore::SettingsStore(std::wstring path, uint64_t (*nowMs)() noexcept,
                             std::function<unsigned long()> restoreMissingFile)
    : impl_(std::make_unique<Impl>(std::move(path), nowMs, std::move(restoreMissingFile))) {}

SettingsStore::~SettingsStore() = default;

std::shared_ptr<const AppConfig> SettingsStore::Current() const {
    return impl_->Current();
}

uint64_t SettingsStore::Revision() const {
    return impl_->Revision();
}

std::optional<std::string> SettingsStore::Value(std::string_view section, std::string_view key) const {
    return impl_->Value(section, key);
}

bool SettingsStore::Poll() {
    return impl_->Poll();
}

uint32_t SettingsStore::NextPollDelayMs() const {
    return impl_->NextPollDelayMs();
}

std::optional<std::string> SettingsStore::TakeRejection() {
    return impl_->TakeRejection();
}

ConfigDiagnostics SettingsStore::Validate(const IniDocument& candidate) {
    AppConfig scratch;
    return LoadValidated(candidate, scratch);
}

CommitResult SettingsStore::Commit(const std::vector<SettingsEdit>& edits, uint64_t baseRevision) {
    return impl_->Commit(edits, baseRevision);
}

CommitResult SettingsStore::CommitLatest(const std::vector<SettingsEdit>& edits) {
    return impl_->CommitLatest(edits);
}

CommitResult SettingsStore::Check(const std::vector<SettingsEdit>& edits, uint64_t baseRevision) const {
    return impl_->Check(edits, baseRevision);
}

CommitResult SettingsStore::UpdateManualGame(std::string_view exeNameOrPath, bool add, bool* outChanged) {
    return impl_->UpdateManualGame(exeNameOrPath, add, outChanged);
}

}
