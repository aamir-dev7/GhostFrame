#include "process_start_poll.h"
#include "common/platform/thread_label.h"

#include <winternl.h>

#include <unordered_set>
#include <vector>

#include "common/logging/logging.h"

namespace ce::process_start {

namespace {

constexpr ULONG kSystemProcessInformationClass = 5;

using PfnNtQuerySystemInformation = NTSTATUS(NTAPI*)(ULONG systemInformationClass, PVOID systemInformation,
                                                     ULONG systemInformationLength, PULONG returnLength);

PfnNtQuerySystemInformation ResolveNtQuerySystemInformation() {
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll ? reinterpret_cast<PfnNtQuerySystemInformation>(GetProcAddress(ntdll, "NtQuerySystemInformation"))
                 : nullptr;
}

std::string Utf8FromUnicodeString(const UNICODE_STRING& value) {
    if (!value.Buffer || value.Length == 0) {
        return {};
    }
    const int wideLength = static_cast<int>(value.Length / sizeof(wchar_t));
    const int byteLength = WideCharToMultiByte(CP_UTF8, 0, value.Buffer, wideLength, nullptr, 0, nullptr, nullptr);
    if (byteLength <= 0) {
        return {};
    }
    std::string result(static_cast<size_t>(byteLength), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, value.Buffer, wideLength, result.data(), byteLength, nullptr, nullptr) !=
        byteLength) {
        return {};
    }
    return result;
}

bool SnapshotProcesses(PfnNtQuerySystemInformation query, const std::unordered_set<DWORD>* knownPids,
                       std::vector<std::pair<DWORD, std::string>>& out) {
    if (!query) {
        return false;
    }
    out.clear();

    std::vector<unsigned char> buffer(256 * 1024);
    for (int attempt = 0; attempt < 8; ++attempt) {
        ULONG returned = 0;
        const NTSTATUS status =
            query(kSystemProcessInformationClass, buffer.data(), static_cast<ULONG>(buffer.size()), &returned);
        if (status == 0) {
            break;
        }
        if (status != static_cast<NTSTATUS>(0xC0000004L)) {
            return false;
        }
        const size_t suggested = returned != 0 ? static_cast<size_t>(returned) : buffer.size();
        buffer.resize(suggested + 64 * 1024);
        if (attempt == 7) {
            return false;
        }
    }

    size_t offset = 0;
    while (offset + sizeof(SYSTEM_PROCESS_INFORMATION) <= buffer.size()) {
        const auto* entry = reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(buffer.data() + offset);
        const auto pid = static_cast<DWORD>(reinterpret_cast<uintptr_t>(entry->UniqueProcessId));
        if (pid != 0) {
            const bool isCandidateStart = knownPids != nullptr && knownPids->find(pid) == knownPids->end();
            out.emplace_back(pid, isCandidateStart ? Utf8FromUnicodeString(entry->ImageName) : std::string());
        }
        if (entry->NextEntryOffset == 0) {
            break;
        }
        const size_t next = offset + entry->NextEntryOffset;
        if (next <= offset || next >= buffer.size()) {
            break;
        }
        offset = next;
    }
    return true;
}

}

Poller::~Poller() {
    Stop();
}

bool Poller::Start(StartCallback callback, unsigned intervalMs) {
    if (thread_ || !callback) {
        return false;
    }
    callback_ = std::move(callback);
    intervalMs_ = ClampPollIntervalMs(intervalMs);
    logSink_ = ce::log::CurrentSink();

    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stopEvent_) {
        LogError("[ProcessPoll] Cannot create the stop event (error=%lu)", GetLastError());
        callback_ = nullptr;
        return false;
    }

    thread_ = CreateThread(
        nullptr, 0,
        [](LPVOID parameter) -> DWORD {
            ce::platform::NameCurrentThread("CE inject process poll");
            static_cast<Poller*>(parameter)->Run();
            return 0;
        },
        this, 0, nullptr);
    if (!thread_) {
        LogError("[ProcessPoll] Cannot start the poll thread (error=%lu)", GetLastError());
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
        callback_ = nullptr;
        return false;
    }
    LogInfo("[ProcessPoll] Native process-start poll active at %u ms", intervalMs_);
    return true;
}

void Poller::Stop() {
    if (stopEvent_) {
        SetEvent(stopEvent_);
    }
    if (thread_) {
        WaitForSingleObject(thread_, INFINITE);
        CloseHandle(thread_);
        thread_ = nullptr;
    }
    if (stopEvent_) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    callback_ = nullptr;
}

bool Poller::IsRunning() const {
    return thread_ != nullptr;
}

void Poller::Run() {
    ce::log::SinkScope threadLog(logSink_);
    const PfnNtQuerySystemInformation query = ResolveNtQuerySystemInformation();
    if (!query) {
        LogError("[ProcessPoll] ntdll!NtQuerySystemInformation unavailable; no process-start notifications");
        return;
    }

    std::unordered_set<DWORD> known;
    std::vector<std::pair<DWORD, std::string>> snapshot;
    bool baselineEstablished = false;

    for (;;) {
        if (SnapshotProcesses(query, baselineEstablished ? &known : nullptr, snapshot)) {
            if (!baselineEstablished) {
                for (const auto& [pid, name] : snapshot) {
                    (void)name;
                    known.insert(pid);
                }
                baselineEstablished = true;
            } else {
                std::unordered_set<DWORD> current;
                current.reserve(snapshot.size());
                for (const auto& [pid, name] : snapshot) {
                    current.insert(pid);
                    if (known.find(pid) == known.end() && !name.empty()) {
                        callback_(pid, name);
                    }
                }
                known = std::move(current);
            }
        }

        if (WaitForSingleObject(stopEvent_, intervalMs_) == WAIT_OBJECT_0) {
            return;
        }
    }
}

}
