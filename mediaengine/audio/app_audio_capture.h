#pragma once

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <windows.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio_capture.h"
#include "audio_recovery_policy.h"
#include "common/logging/log_meter.h"
#include "process_audio_session_monitor.h"
#include "process_tree_selection.h"

class AppAudioCapture {
public:
    AppAudioCapture();
    ~AppAudioCapture();

    AppAudioCapture(const AppAudioCapture&) = delete;
    AppAudioCapture& operator=(const AppAudioCapture&) = delete;

    bool StartByPID(DWORD processId);

    bool StartByName(const std::string& processName, const std::vector<WhitelistEntry>& exclusions = {});

    void Stop(bool discardPendingPackets = true);

    bool GetNextPacket(AudioPacket& packet);

    void DiscardPendingPackets();

    size_t PendingPacketCount();
    HANDLE GetPacketReadyEvent() const {
        return packetReadyEvent_;
    }

    uint64_t GetQueueOverrunPacketCount() const {
        return queueOverrunPackets.load(std::memory_order_relaxed);
    }

    uint64_t GetQueueOverrunFrameCount() const {
        return queueOverrunFrames.load(std::memory_order_relaxed);
    }

    void SetRequestedFormat(int sampleRate, int channels, uint32_t channelMask);

    bool IsCapturing() const {
        return isCapturing.load();
    }

    bool IsMonitoring() const {
        return isMonitoring.load();
    }

    DWORD GetTargetPID() const {
        return targetPID.load();
    }

    bool IsWorkerRecycleRequested() const {
        return workerRecycleRequested.load(std::memory_order_acquire);
    }

    const std::string& GetTargetProcessName() const {
        return targetProcessName;
    }

    static bool IsSupported();

private:
    static constexpr size_t kMaxQueuedPackets = 256;

    class ActivationHandler;
    class CaptureApartment;
    bool RetainCaptureApartment();

    bool InitializeCaptureForPID(DWORD pid);
    bool ActivateClientForPID(DWORD pid, bool allowEventDriven);
    bool ReactivateClientForPID(DWORD pid, bool allowEventDriven);
    bool ActivateAudioInterfaceForPID(DWORD pid, IAudioClient** audioClient);
    bool StartCaptureThreadForCurrentClient();
    bool QueueCaptureEpochMarker(AudioPacketRecordType recordType, uint64_t epoch, const char* reason);
    bool BeginAsyncStartForPID(DWORD pid);
    void FinalizePendingAsyncStart();

    void ReleaseClientInterfaces();

    void CleanupCapture();

    void CaptureLoop();
    bool HandleSessionActivity(bool activationQualified);

    void ProcessMonitorLoop();

    static ce::process_loopback::ProcessNameSelection FindProcessByName(
        const std::string& name, const std::vector<WhitelistEntry>& exclusions, bool logSelection = true);

    static bool IsProcessRunning(DWORD pid);

    std::shared_ptr<CaptureApartment> captureApartment_;
    IAudioClient* pAudioClient = nullptr;
    IAudioCaptureClient* pCaptureClient = nullptr;
    WAVEFORMATEX* pwfx = nullptr;
    DWORD activeStreamFlags = 0;
    uint64_t releasedClients_ = 0;
    uint64_t streamLatency100ns = 0;
    uint64_t defaultDevicePeriod100ns = 0;
    uint64_t minDevicePeriod100ns = 0;
    uint32_t bufferFrameCount = 0;
    int requestedSampleRate = 48000;
    int requestedChannels = 2;
    uint32_t requestedChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;

    ce::audio::StreamRecoveryConfig recoveryConfig_;
    ce::process_loopback::ProcessAudioSessionMonitor audioSessionMonitor_;
    std::atomic<uint64_t> activationAudioSessionGeneration_{0};
    std::atomic<bool> activationHadObservedTargetSession_{false};

    std::atomic<DWORD> targetPID{0};
    std::string targetProcessName;
    std::vector<WhitelistEntry> processExclusions_;
    ce::log_meter::ChangeGate selectionDeferredLog_{30000};

    std::atomic<bool> isCapturing{false};
    std::atomic<bool> isMonitoring{false};
    std::atomic<bool> shouldStop{false};
    std::atomic<bool> workerRecycleRequested{false};

    std::thread captureThread;
    std::thread monitorThread;

    std::mutex queueMutex;
    std::deque<AudioPacket> packetQueue;
    std::atomic<uint64_t> queueOverrunPackets{0};
    std::atomic<uint64_t> queueOverrunFrames{0};
    std::atomic<uint64_t> captureEpoch{0};

    std::mutex startMutex;
    std::future<bool> pendingStartFuture;
    std::atomic<bool> asyncStartInProgress{false};
    std::atomic<bool> startPendingResult{false};
    std::atomic<bool> startPendingValid{false};

    HANDLE captureEvent_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    HANDLE packetReadyEvent_ = nullptr;
};
