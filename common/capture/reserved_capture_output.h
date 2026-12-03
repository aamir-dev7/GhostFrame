#pragma once

#include "inflight_journal.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

namespace ce::capture_output {

struct OutputNameSeed {
    uint64_t utcMilliseconds = 0;
    uint32_t processId = 0;
    uint64_t sequence = 0;
};

OutputNameSeed MakeOutputNameSeed();

std::wstring RecordingOutputPrefix(const std::string& profileName, const std::wstring& defaultPrefix);

std::wstring ExpandConfiguredPathReferences(const std::wstring& value);

std::filesystem::path GetPackageDirectory();
std::filesystem::path ResolveCaptureDirectory(const std::string& configuredDirectory,
                                              const std::filesystem::path& executableDirectory);

class ReservedCaptureOutput {
public:
    ReservedCaptureOutput() = default;
    ~ReservedCaptureOutput();

    ReservedCaptureOutput(const ReservedCaptureOutput&) = delete;
    ReservedCaptureOutput& operator=(const ReservedCaptureOutput&) = delete;
    ReservedCaptureOutput(ReservedCaptureOutput&& other) noexcept;
    ReservedCaptureOutput& operator=(ReservedCaptureOutput&& other) noexcept;

    static ReservedCaptureOutput Reserve(const std::filesystem::path& directory, const std::wstring& prefix,
                                         const std::wstring& extension);
    static ReservedCaptureOutput ReserveForTesting(const std::filesystem::path& directory, const std::wstring& prefix,
                                                   const std::wstring& extension, const OutputNameSeed& seed);

    explicit operator bool() const {
        return reservationHandle_ != INVALID_HANDLE_VALUE && !path_.empty();
    }

    const std::filesystem::path& Path() const {
        return path_;
    }
    std::string Utf8Path() const;

    bool ReleaseToWriter();

    void Publish();

    void KeepStagingForRecovery();

    bool CommitStagingFile(ReservedCaptureOutput& staging);

    bool PublishToNewPath(const std::filesystem::path& directory, const std::wstring& prefix,
                          const std::wstring& extension);

    bool PublishToNewPathWithSeed(const std::filesystem::path& directory, const std::wstring& prefix,
                                  const std::wstring& extension, const OutputNameSeed& seed);
    bool PublishToNewPathForTesting(const std::filesystem::path& directory, const std::wstring& prefix,
                                    const std::wstring& extension, const OutputNameSeed& seed);

    bool CleanupOwnedFile();

    bool TrackInFlight(const InFlightJournal& journal);

private:
    struct FileIdentity {
        DWORD volumeSerial = 0;
        uint64_t fileIndex = 0;
        bool valid = false;
    };

    static ReservedCaptureOutput ReserveWithSeed(const std::filesystem::path& directory, const std::wstring& prefix,
                                                 const std::wstring& extension, const OutputNameSeed& seed);
    static bool QueryIdentity(HANDLE handle, FileIdentity& identity);
    bool CurrentPathMatchesReservation() const;
    void ForgetInFlight();
    void Reset() noexcept;

    std::filesystem::path path_;
    HANDLE reservationHandle_ = INVALID_HANDLE_VALUE;
    FileIdentity identity_;
    bool published_ = false;
    std::filesystem::path inFlightJournal_;
};

}
