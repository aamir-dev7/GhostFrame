#pragma once

#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ce::logging {

class DirectLogFileSink {
public:
    using DirectoryResolver = bool (*)(char* directory, size_t directorySize);
    using FileOpened = void (*)(HANDLE file, bool emptyFile);

    enum class Append : uint8_t {
        kWritten,
        kBusy,
        kFailed,
    };

    DirectLogFileSink(DirectoryResolver resolveDirectory, FileOpened onOpened) noexcept;
    ~DirectLogFileSink();
    DirectLogFileSink(const DirectLogFileSink&) = delete;
    DirectLogFileSink& operator=(const DirectLogFileSink&) = delete;

    Append TryAppend(std::string_view fileName, std::string_view record);
    Append Write(std::string_view fileName, std::string_view record);
    void NoteLost() noexcept;
    std::string Rebind();

private:
    Append AppendLocked(std::string_view fileName, std::string_view record);
    void CloseHandlesLocked();

    DirectoryResolver resolveDirectory_;
    FileOpened onOpened_;
    std::mutex mutex_;
    std::string directory_;
    std::unordered_map<std::string, HANDLE> handles_;
    std::atomic<uint32_t> lostRecords_{0};
};

}
