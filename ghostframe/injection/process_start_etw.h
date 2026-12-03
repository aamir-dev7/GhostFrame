#pragma once

#include <windows.h>
#include <evntrace.h>

#include <atomic>
#include <functional>
#include <string>
#include <thread>

#include "ghostframe/elevation/elevation_client.h"
#include "process_start_trace_consumer.h"

namespace ce::process_start {

inline std::string ExtractFileName(const wchar_t* fullPath) {
    if (!fullPath || !*fullPath)
        return {};
    const wchar_t* slash = wcsrchr(fullPath, L'\\');
    if (!slash)
        slash = wcsrchr(fullPath, L'/');
    const wchar_t* name = slash ? (slash + 1) : fullPath;
    if (!*name)
        return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1)
        return {};
    std::string result(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name, -1, result.data(), len, nullptr, nullptr);
    return result;
}

using StartCallback = std::function<void(DWORD pid, const std::string& imageName)>;

template <typename Stop, typename Fallback, typename Rescan>
bool RecoverStoppedTrace(bool& selected, bool running, Stop stop, Fallback fallback, Rescan rescan) {
    if (!selected || running)
        return false;
    stop();
    if (!fallback())
        return false;
    selected = false;
    rescan();
    return true;
}

class EtwMonitor {
public:
    EtwMonitor();
    ~EtwMonitor() noexcept;

    EtwMonitor(const EtwMonitor&) = delete;
    EtwMonitor& operator=(const EtwMonitor&) = delete;

    bool Start(StartCallback callback);

    void Stop() noexcept;

    bool IsRunning() const;

    void OnEvent(const EVENT_RECORD* event);

private:
    static void WINAPI EventRecordCallback(EVENT_RECORD* event);
    static ULONG WINAPI BufferCallback(EVENT_TRACE_LOGFILEW* logfile);

    ce::elevation::Client broker_;
    TraceConsumer consumer_;
    StartCallback callback_;
};

}
