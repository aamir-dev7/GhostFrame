#pragma once

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio_recovery_policy.h"

enum class AudioPacketRecordType : uint8_t {
    Data,
    EpochStart,
    EndOfStream,
};

struct AudioPacket {
    std::vector<uint8_t> data;
    int64_t timestamp = 0;
    int channels = 0;
    int sampleRate = 0;
    int bitsPerSample = 0;
    int blockAlign = 0;
    int validBitsPerSample = 0;
    uint32_t channelMask = 0;
    bool isFloat = false;
    uint64_t devicePosition = 0;
    uint64_t qpcPosition = 0;
    uint64_t rawQpcPosition = 0;
    uint64_t streamLatency = 0;
    uint64_t captureEpoch = 0;
    AudioPacketRecordType recordType = AudioPacketRecordType::Data;
    bool endOfStream = false;
};

class AudioCapture {
public:
    AudioCapture();
    ~AudioCapture();

    bool Start(const std::string& deviceId, bool isLoopback);
    static bool ProbeMixFormat(const std::string& deviceId, bool isLoopback, AudioPacket* format);

    void Stop(bool discardPendingPackets = true);

    bool GetNextPacket(AudioPacket& packet);

    void DiscardPendingPackets();

    size_t PendingPacketCount();

    uint32_t GetDeviceUnavailableEpisodes() const {
        return deviceUnavailableEpisodes_.load(std::memory_order_acquire);
    }

private:
    class EndpointListener final : public IMMNotificationClient {
    public:
        explicit EndpointListener(AudioCapture& owner) : owner_(owner) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
        ULONG STDMETHODCALLTYPE AddRef() override;
        ULONG STDMETHODCALLTYPE Release() override;
        HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR deviceId, DWORD newState) override;
        HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR deviceId) override;
        HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR deviceId) override;
        HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR deviceId) override;
        HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR deviceId, const PROPERTYKEY key) override;

    private:
        AudioCapture& owner_;
        std::atomic<ULONG> refs_{1};
    };

    static constexpr size_t kMaxQueuedPackets = 256;

    IMMDeviceEnumerator* pEnumerator;
    IMMDevice* pDevice;
    IAudioClient* pAudioClient;
    IAudioCaptureClient* pCaptureClient;
    WAVEFORMATEX* pwfx;
    HANDLE captureEvent_ = nullptr;
    DWORD activeStreamFlags = 0;
    bool isLoopback_ = false;
    std::string deviceId_;
    std::string deviceName_;
    uint64_t streamLatency100ns_ = 0;
    uint64_t defaultDevicePeriod100ns_ = 0;
    uint64_t minDevicePeriod100ns_ = 0;
    uint32_t bufferFrameCount_ = 0;
    std::atomic<uint64_t> captureEpoch_{0};

    std::atomic<bool> isCapturing;
    std::thread captureThread;
    DWORD workerThreadId_ = 0;

    std::mutex startupMutex_;
    std::condition_variable startupCv_;
    bool startupComplete_ = false;
    bool startupSucceeded_ = false;

    std::mutex reactivationMutex_;

    std::mutex queueMutex;
    std::deque<AudioPacket> packetQueue;

    ce::audio::StreamRecoveryConfig recoveryConfig_;

    EndpointListener endpointListener_{*this};
    bool endpointListenerRegistered_ = false;
    std::atomic<bool> defaultDeviceChanged_{false};
    std::atomic<bool> endpointArrived_{false};
    std::atomic<uint32_t> deviceUnavailableEpisodes_{0};
    void RegisterEndpointListenerOnWorker();
    void UnregisterEndpointListenerOnWorker();
    bool DefaultEndpointDiffersFromActiveOnWorker();

    void CaptureLoop();
    void CompleteStartup(bool succeeded);

    void ReleaseActiveClientOnWorkerThread(bool releaseDevice);
    void ReleaseAllInterfacesOnWorkerThread();

    bool ResolveCaptureDevice();
    bool ActivateAndStartClientOnDevice();
    bool ReactivateClient();
};
