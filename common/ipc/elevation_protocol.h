#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace ce::elevation {

inline constexpr wchar_t kServiceName[] = L"GhostFrameElevation";
inline constexpr wchar_t kPipeName[] = L"\\\\.\\pipe\\GhostFrameElevation.v1";
inline constexpr unsigned long kConsumerTraceRights = 0x0001  | 0x0004  |
                                                      0x0400 ;
inline constexpr wchar_t kTraceName[] = L"CE_DisplayTiming_Elevation";
inline constexpr uint32_t kProtocolMagic = 0x31454543;
inline constexpr uint32_t kProtocolVersion = 1;
inline constexpr size_t kMaximumPayload = 4096;
inline constexpr size_t kMetricCount = 9;

enum class Operation : uint32_t {
    Hello = 1,
    SubscribeSensors,
    SampleSensors,
    AcquireTrace,
    ReleaseTrace,
    Status,
    AcquireProcessTrace,
    ReleaseProcessTrace,
    RestoreConfig,
    StartDisplayFlightTrace,
    SealDisplayFlightTrace
};

struct Header {
    uint32_t magic = kProtocolMagic;
    uint32_t version = kProtocolVersion;
    Operation operation = Operation::Hello;
    uint32_t size = 0;
    uint32_t error = 0;
    uint32_t sequence = 0;
};

inline constexpr uint32_t kSensorCapability = 1;
inline constexpr uint32_t kDisplayTraceCapability = 2;
inline constexpr uint32_t kProcessStartTraceCapability = 4;
inline constexpr uint32_t kProcessOnlyTraceCapability = 8;
inline constexpr uint32_t kConfigRestoreCapability = 16;
inline constexpr uint32_t kDisplayFlightTraceCapability = 32;
struct Capabilities {
    uint32_t protocolVersion = kProtocolVersion;
    uint32_t features = kSensorCapability | kDisplayTraceCapability | kProcessOnlyTraceCapability |
                        kConfigRestoreCapability | kDisplayFlightTraceCapability;
    uint32_t serverPid = 0;
    uint32_t controllerPid = 0;
};

struct Hello {
    uint32_t controllerPid = 0;
    uint32_t sessionId = 0;
};

struct SensorRequest {
    uint32_t pollIntervalMs = 1000;
    std::array<std::array<char, 256>, kMetricCount> selectors{};
};

struct SensorSample {
    uint64_t sampledTickMs = 0;
    std::array<char, 2048> line{};
};

struct FlightTraceStatus {
    uint32_t status = 0;
};

inline constexpr wchar_t kSealedDisplayTraceFolder[] = L"DisplayTraces";
inline constexpr wchar_t kSealedDisplayTracePrefix[] = L"display_trace_";
struct SealedDisplayTrace {
    std::array<wchar_t, 260> path{};
    uint32_t status = 0;
    uint32_t restartStatus = 0;
    uint32_t eventsLost = 0;
    uint32_t buffersLost = 0;
    uint64_t bytes = 0;
};

inline bool IsSealedDisplayTracePath(const std::array<wchar_t, 260>& path) {
    const auto* end = std::char_traits<wchar_t>::find(path.data(), path.size(), L'\0');
    if (!end)
        return false;
    const std::wstring_view value(path.data(), static_cast<size_t>(end - path.data()));
    if (value.size() < 3 || value[1] != L':' || value[2] != L'\\' || value.find(L"\\..") != std::wstring_view::npos ||
        value.find(L'/') != std::wstring_view::npos)
        return false;
    const size_t fileStart = value.rfind(L'\\') + 1;
    const std::wstring_view file = value.substr(fileStart);
    const size_t folderStart = value.rfind(L'\\', fileStart - 2);
    if (folderStart == std::wstring_view::npos ||
        value.substr(folderStart + 1, fileStart - folderStart - 2) != kSealedDisplayTraceFolder)
        return false;
    const std::wstring_view prefix(kSealedDisplayTracePrefix);
    const std::wstring_view suffix(L".etl");
    if (file.size() <= prefix.size() + suffix.size() || file.substr(0, prefix.size()) != prefix ||
        file.substr(file.size() - suffix.size()) != suffix)
        return false;
    for (wchar_t character : file.substr(prefix.size(), file.size() - prefix.size() - suffix.size())) {
        if (character < L'0' || character > L'9')
            return false;
    }
    return true;
}

inline bool IsOperation(Operation operation) {
    return operation >= Operation::Hello && operation <= Operation::SealDisplayFlightTrace;
}

inline size_t RequestSize(Operation operation) {
    switch (operation) {
        case Operation::Hello:
            return sizeof(Hello);
        case Operation::SubscribeSensors:
            return sizeof(SensorRequest);
        default:
            return 0;
    }
}

inline bool ValidateHeader(const Header& header, bool response) {
    return header.magic == kProtocolMagic && header.version == kProtocolVersion && IsOperation(header.operation) &&
           header.sequence != 0 && header.size <= kMaximumPayload &&
           (response || (header.error == 0 && header.size == RequestSize(header.operation)));
}

inline bool ValidateSelector(const std::array<char, 256>& selector) {
    const auto* end = static_cast<const char*>(std::memchr(selector.data(), 0, selector.size()));
    if (!end)
        return false;
    const std::string_view value(selector.data(), static_cast<size_t>(end - selector.data()));
    if (value == "auto" || value == "off")
        return true;
    if (value.size() < 2 || value.front() != '/')
        return false;
    for (unsigned char character : value) {
        if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
              (character >= '0' && character <= '9') || character == '/' || character == '_' || character == '-' ||
              character == '.'))
            return false;
    }
    return true;
}

inline bool ValidateRequest(const Header& header, const void* payload, size_t size) {
    if (!ValidateHeader(header, false) || size != header.size || (size != 0 && !payload))
        return false;
    if (header.operation == Operation::Hello) {
        Hello hello;
        std::memcpy(&hello, payload, sizeof(hello));
        return hello.controllerPid != 0;
    }
    if (header.operation == Operation::SubscribeSensors) {
        SensorRequest request;
        std::memcpy(&request, payload, sizeof(request));
        if (request.pollIntervalMs < 250 || request.pollIntervalMs > 10000)
            return false;
        for (const auto& selector : request.selectors) {
            if (!ValidateSelector(selector))
                return false;
        }
    }
    return true;
}

static_assert(sizeof(Header) == 24);
static_assert(sizeof(SensorRequest) <= kMaximumPayload);
static_assert(sizeof(SealedDisplayTrace) <= kMaximumPayload);

}
