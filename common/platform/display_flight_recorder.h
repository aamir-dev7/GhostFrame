#pragma once

#include <windows.h>
#include <evntrace.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

#include "common/platform/display_timing_etw.h"

namespace display_flight_recorder {

inline constexpr GUID kCompositorProvider = {
    0x9e9bba3c, 0x2e38, 0x40cb, {0x99, 0xf4, 0x9e, 0x82, 0x81, 0x42, 0x51, 0x64}};
inline constexpr ULONGLONG kGraphicsKernelRecordKeywords = 0x8000000000000001ull;
inline constexpr ULONG kMaximumFileMegabytes = 256;
inline constexpr ULONG kBufferKilobytes = 256;

inline constexpr USHORT kDwmBatchCommitEvent = 151;
inline constexpr std::array<USHORT, 35> kWindowManagerEvents = {
    2,
    18,
    19,
    26,
    27,
    28,
    29,
    30,
    31,
    32,
    46,
    47,
    48,
    49,
    50,
    52,
    55,
    56,
    57,
    58,
    201,
    205,
    206,
    301,
    400,
    413,
    461,
    462,
    487,
    511,
    522,
    525,
    528,
    551,
    10002
};
static_assert(kWindowManagerEvents.size() <= display_timing_etw::kMaximumFilteredEventIds);
static_assert(
    [] {
        for (const USHORT id : kWindowManagerEvents) {
            if (id == kDwmBatchCommitEvent)
                return false;
        }
        return true;
    }(),
    "DCompCommitBatch floods the recording (see kWindowManagerEvents)");
inline constexpr ULONGLONG kWindowManagerKeywords =
    display_timing_etw::kWin32kTokenKeyword | 0x2000ull | 0x20000ull | 0x40000ull | 0x100000ull | 0x0001000000000000ull;

struct ProviderStatus {
    ULONG runtime = ERROR_SUCCESS;
    ULONG graphicsKernel = ERROR_SUCCESS;
    ULONG compositor = ERROR_SUCCESS;
    ULONG windowManager = ERROR_SUCCESS;
    ULONG nvidiaSchedule = ERROR_SUCCESS;
    ULONG frameType = ERROR_SUCCESS;
    ULONG process = ERROR_SUCCESS;
    bool usable() const noexcept { return runtime == ERROR_SUCCESS && graphicsKernel == ERROR_SUCCESS; }
};

inline ULONG EnableProvider(TRACEHANDLE session, const GUID& provider, UCHAR level, ULONGLONG keywords) {
    return EnableTraceEx2(session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, level, keywords, 0, 0, nullptr);
}

inline ProviderStatus EnableProviders(TRACEHANDLE session) {
    namespace dte = display_timing_etw;
    ProviderStatus status;
    status.runtime = EnableProvider(session, dte::kRuntimeProvider, TRACE_LEVEL_VERBOSE, dte::kRuntimeKeyword);
    status.graphicsKernel =
        EnableProvider(session, dte::kGraphicsKernelProvider, TRACE_LEVEL_VERBOSE, kGraphicsKernelRecordKeywords);
    status.compositor = EnableProvider(session, kCompositorProvider, TRACE_LEVEL_INFORMATION, ~0ull);
    status.windowManager = dte::EnableFilteredProvider(session, dte::kWin32kProvider, kWindowManagerKeywords,
                                                       kWindowManagerEvents.data(), kWindowManagerEvents.size());
    status.nvidiaSchedule =
        EnableProvider(session, dte::kNvidiaDisplayProvider, TRACE_LEVEL_VERBOSE, dte::kNvidiaDisplayKeyword);
    status.frameType = EnableProvider(session, dte::kFrameTypeProvider, TRACE_LEVEL_VERBOSE, dte::kFrameTypeKeyword);
    status.process =
        EnableProvider(session, dte::kKernelProcessProvider, TRACE_LEVEL_INFORMATION, dte::kKernelProcessKeyword);
    return status;
}

class FileProperties {
public:
    FileProperties(const wchar_t* sessionName, const wchar_t* logFile) {
        storage_.resize(sizeof(EVENT_TRACE_PROPERTIES) + 2 * kNameBytes);
        auto* properties = Get();
        properties->Wnode.BufferSize = static_cast<ULONG>(storage_.size());
        properties->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        properties->Wnode.ClientContext = 1;
        properties->BufferSize = kBufferKilobytes;
        properties->MinimumBuffers = 16;
        properties->MaximumBuffers = 64;
        properties->MaximumFileSize = kMaximumFileMegabytes;
        properties->FlushTimer = 1;
        properties->LogFileMode = EVENT_TRACE_FILE_MODE_CIRCULAR | EVENT_TRACE_INDEPENDENT_SESSION_MODE;
        properties->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        properties->LogFileNameOffset = static_cast<ULONG>(sizeof(EVENT_TRACE_PROPERTIES) + kNameBytes);
        Copy(properties->LoggerNameOffset, sessionName);
        Copy(properties->LogFileNameOffset, logFile);
    }
    EVENT_TRACE_PROPERTIES* Get() noexcept { return reinterpret_cast<EVENT_TRACE_PROPERTIES*>(storage_.data()); }

private:
    static constexpr std::size_t kNameBytes = (MAX_PATH + 1) * sizeof(wchar_t);
    void Copy(ULONG offset, const wchar_t* text) {
        if (!text)
            return;
        const std::size_t length = (std::min)(std::wcslen(text), static_cast<std::size_t>(MAX_PATH));
        std::memcpy(storage_.data() + offset, text, length * sizeof(wchar_t));
    }
    std::vector<unsigned char> storage_;
};

struct SealResult {
    ULONG status = ERROR_SUCCESS;
    ULONG restartStatus = ERROR_SUCCESS;
    ULONG eventsLost = 0;
    ULONG buffersLost = 0;
    ULONGLONG bytes = 0;
};

class Recorder {
public:
    Recorder() = default;
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    ~Recorder() noexcept {
        try {
            Stop();
        } catch (...) {
            std::atomic_signal_fence(std::memory_order_relaxed);
        }
    }

    ULONG Start(const wchar_t* sessionName, const std::wstring& workFile) {
        Stop();
        sessionName_ = sessionName ? sessionName : L"";
        workFile_ = workFile;
        DeleteFileW(workFile_.c_str());
        FileProperties properties(sessionName_.c_str(), workFile_.c_str());
        TRACEHANDLE session = 0;
        ULONG status = StartTraceW(&session, sessionName_.c_str(), properties.Get());
        if (status == ERROR_ALREADY_EXISTS) {
            FileProperties stale(sessionName_.c_str(), nullptr);
            ControlTraceW(0, sessionName_.c_str(), stale.Get(), EVENT_TRACE_CONTROL_STOP);
            FileProperties retry(sessionName_.c_str(), workFile_.c_str());
            status = StartTraceW(&session, sessionName_.c_str(), retry.Get());
        }
        if (status != ERROR_SUCCESS)
            return status;
        session_ = session;
        providers_ = EnableProviders(session_);
        if (!providers_.usable()) {
            const ULONG failure = providers_.runtime != ERROR_SUCCESS ? providers_.runtime : providers_.graphicsKernel;
            Stop();
            return failure;
        }
        return ERROR_SUCCESS;
    }

    SealResult Seal(const std::wstring& sealedFile) {
        SealResult result;
        if (!session_) {
            result.status = ERROR_INVALID_STATE;
            return result;
        }
        FileProperties properties(sessionName_.c_str(), nullptr);
        result.status = ControlTraceW(session_, sessionName_.c_str(), properties.Get(), EVENT_TRACE_CONTROL_STOP);
        session_ = 0;
        result.eventsLost = properties.Get()->EventsLost;
        result.buffersLost = properties.Get()->LogBuffersLost + properties.Get()->RealTimeBuffersLost;
        if (result.status == ERROR_SUCCESS) {
            WIN32_FILE_ATTRIBUTE_DATA attributes{};
            if (GetFileAttributesExW(workFile_.c_str(), GetFileExInfoStandard, &attributes))
                result.bytes = (static_cast<ULONGLONG>(attributes.nFileSizeHigh) << 32) | attributes.nFileSizeLow;
            if (!MoveFileExW(workFile_.c_str(), sealedFile.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                result.status = GetLastError();
        }
        const std::wstring name = sessionName_;
        const std::wstring work = workFile_;
        result.restartStatus = Start(name.c_str(), work);
        return result;
    }

    void Stop() {
        if (session_) {
            FileProperties properties(sessionName_.c_str(), nullptr);
            ControlTraceW(session_, sessionName_.c_str(), properties.Get(), EVENT_TRACE_CONTROL_STOP);
            session_ = 0;
        }
        if (!workFile_.empty())
            DeleteFileW(workFile_.c_str());
    }

    bool Running() const noexcept { return session_ != 0; }
    const ProviderStatus& Providers() const noexcept { return providers_; }

private:
    TRACEHANDLE session_ = 0;
    std::wstring sessionName_;
    std::wstring workFile_;
    ProviderStatus providers_;
};

}
