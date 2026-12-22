#pragma once

#include "frame_submission_result.h"
#include "submission_timing.h"
#include "mediaengine/audio/audio_sync/packet_boundary_fade.h"

class MediaEngine;

#include "mediaengine.h"

#include "common/capture/capture_pipeline_policy.h"

#include "common/capture/capture_policy/recording_health.h"

#include "common/capture/recording_memory.h"
#include "common/logging/logging.h"
#include "common/logging/log_meter.h"

#include "common/logging/log_privacy.h"

#include "common/platform/path_utils.h"

#include "common/capture/reserved_capture_output.h"

#include "common/ipc/media_finalization.h"
#include "common/ipc/shared_defs.h"

#include "mediaengine/audio/audio_capture.h"
#include "mediaengine/audio/app_audio_drain_diagnostics.h"

#include "mediaengine/audio/audio_encoder.h"

#include "mediaengine/audio/audio_latency_probe.h"

#include "mediaengine/mux/matroska_timing.h"

#include "mediaengine/mux/mux_invariants.h"

#include "mediaengine/audio/process_loopback_capture.h"

#include <dxgi1_5.h>

#include <algorithm>

#include <atomic>

#include <cctype>

#include <chrono>

#include <cmath>

#include <condition_variable>

#include <cstdio>

#include <deque>

#include <exception>

#include <filesystem>

#include <limits>

#include <map>

#include <memory>

#include <mutex>

#include <set>

#include <string>

#include <thread>

#include <tuple>

#include <utility>

#include "common/capture/frame_timing_utils.h"

#include "mediaengine/audio/audio_resampler.h"

#include "mediaengine/audio/audio_ring_buffer.h"

#include "mediaengine/audio/audio_sync_utils.h"

#include "mediaengine/audio/audio_time_utils.h"

#include "mediaengine/video/video_encoder.h"
#include "mediaengine/audio/mic_noise_suppressor.h"
#include "mediaengine/video/webcam_capture.h"

#include "mediaengine_instance.h"

struct AudioPullState;
struct AudioLoopState;

class MediaEngine {
public:
    explicit MediaEngine(MediaEngineInstance& owner)
        : instance(owner),
          sharedMemLayout(owner.recordingMemory),
          recording(false),
          audioRunning(false),
          recordingStartTime(),
          lastVideoFrameMs(0),
          videoElapsedMs(0) {}
    ~MediaEngine();

    struct AudioSource {
        std::unique_ptr<AudioCapture> capture;
        std::unique_ptr<ProcessLoopbackCapture> appCapture;
        std::unique_ptr<AudioEncoder> encoder;
        AudioEncoder* sharedEncoderPtr = nullptr;
        std::unique_ptr<AudioRingBuffer> ringBuffer;
        size_t fullRingBufferCapacityFloats = 0;
        std::unique_ptr<AudioResampler> resampler;
        int mixChannels = 2;
        uint32_t mixChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        // Linear gain from the source config (100 = unity). The mix multiplies
        // every sample by it before the track limiter.
        float gain = 1.0f;

        std::unique_ptr<AudioResampler> syncResampler;
        // Microphone noise suppression (SpeexDSP), when enabled for this source.
        std::unique_ptr<MicNoiseSuppressor> noiseSuppressor;
        std::deque<float> postResampleBuffer;
        int64_t syncSamplesOutput = 0;
        int dropFadeSamplesRemaining = 0;
        float dropFadeStartL = 0.0f;
        float dropFadeStartR = 0.0f;
        std::vector<float> dropFadeStart;
        std::vector<float> lastEmittedFrame;
        int underrunFadeSamplesRemaining = 0;
        ce::audio::PacketBoundaryFade ingestBoundaryFade;
        ce::audio::PacketBoundaryFade outputBoundaryFade;
        uint64_t overflowDropSamples = 0;
        uint64_t retainedNewestTrimSamples = 0;
        uint64_t retainedTrimOwedSilenceSamples = 0;
        uint64_t retainedTrimSilenceSamples = 0;
        uint64_t latencyTrimSamples = 0;
        uint64_t tier2TrimSamples = 0;
        uint64_t bootstrapTrimSamples = 0;
        uint64_t postResampleTrimSamples = 0;
        uint64_t underrunPadSamples = 0;
        uint64_t coverageLossTrimSamples = 0;
        uint64_t startupSyntheticRingSamples = 0;
        uint64_t startupSyntheticResamplerSamples =
            0;
        uint64_t startupSyntheticPostSamples = 0;
        uint64_t startupGapProtectionSamples = 0;
        uint64_t qpcAlignedWrittenSamples = 0;
        uint64_t packetTimelineGapSamples = 0;
        uint64_t packetTimelineOverlapSamples = 0;
    uint64_t packetTimelinePreservedSamples = 0;
        ce::audio::SteadyPlacementCorrectionStats steadyPlacement;
        ce::audio::PlacementDriftLane placementDrift;
        uint64_t startupRebasedGapSamples = 0;
        uint64_t lateAppJoinSuppressedGapSamples = 0;
        uint64_t lateAppJoinPreservedGapSamples = 0;
        int64_t alignedStartMs = -1;
        int64_t observedLateStartMs = 0;
        bool hasAlignedStart = false;
        bool sawCaptureEpoch = false;
        bool timelineValid = false;
        bool isPrimed = false;
        bool bootstrapComplete = false;
        bool pendingUnderrunRecoveryFade = false;
        bool sawSyncPendingPackets = false;
        bool startupRealAudioSeen = false;
        bool pendingStartupJoinFade = false;
        bool fadeInAppliedThisPull = false;
        uint64_t pendingRetainedTrimSamples = 0;
        uint32_t pendingRetainedTrimEvents = 0;
        uint64_t pendingLatencyTrimSamples = 0;
        uint32_t pendingLatencyTrimEvents = 0;
        uint64_t pendingTier2TrimSamples = 0;
        uint32_t pendingTier2TrimEvents = 0;
        uint64_t pendingCoverageLossTrimSamples = 0;
        uint32_t pendingCoverageLossTrimEvents = 0;
        uint64_t lastRetainedTrimWarnTick = 0;
        uint64_t lastExtremeDriftWarnTick = 0;
        uint64_t lastPacketTimelineAdjustWarnTick = 0;
        uint64_t lastRealPacketIngestTick = 0;
        uint64_t timelineStarvationDropSamples = 0;
        uint64_t timelineDuplicateDropSamples = 0;
        uint32_t timelineDuplicateDropEvents = 0;
        uint64_t timelineStarvationBeganTick = 0;
        uint64_t lastTimelineStarvationWarnTick = 0;
        int64_t timelineResyncOffsetSamples = 0;
        uint64_t timelineResyncSuppressedSamples = 0;
        uint32_t timelineResyncEvents = 0;
        uint64_t lastAppPlaceDiagTick = 0;
        uint64_t lastAppConsumeDiagTick = 0;
        uint64_t lastCaptureGroupDivergenceWarnTick = 0;
        uint32_t appLatencyBuckets[5] = {0, 0, 0, 0, 0};
        uint64_t appLatencySampleCount = 0;
        uint64_t appLatencySumMs = 0;
        uint32_t appLatencyMaxMs = 0;
        uint64_t appLatencyTargetSumMs = 0;
        uint64_t appLatencyExcessSumMs = 0;
        uint32_t appLatencyExcessMaxMs = 0;
        uint32_t appLatencyDrainingSamples = 0;
        uint64_t appLatencyStopDrainSampleCount = 0;
        uint64_t appLatencyStopDrainSumMs = 0;
        uint32_t appLatencyStopDrainMaxMs = 0;
        uint64_t appLatencyDrainTransitions = 0;
        uint32_t appLatencyMaxAbsCompDelta = 0;
        std::unique_ptr<ce::log_meter::ChangeGate> appLatencyWarningLog =
            std::make_unique<ce::log_meter::ChangeGate>(5000);
        bool appLatencyWarnActive = false;
        std::unique_ptr<ce::audio::AppAudioDrainDiagnostics> appAudioDrainDiagnostics =
            std::make_unique<ce::audio::AppAudioDrainDiagnostics>();
        bool appAudioBacklogDrainInitialized = false;
        ce::audio::TrailingPeakHold appAudioDrainTargetHold;
        bool appAudioBacklogDrainActive = false;
        uint32_t appAudioBacklogDrainReason =
            static_cast<uint32_t>(ce::audio::CfrAppAudioBacklogDrainReason::SourceBootstrapPending);
        int64_t appAudioBacklogTargetSamples = 0;
        int64_t appAudioBacklogExcessSamples = 0;
        int32_t appAudioBacklogCompensationDelta = 0;
        uint64_t catastrophicResyncSamples = 0;
        uint32_t catastrophicResyncEvents = 0;
        double wgcCoverageLossTrimAccumulator = 0.0;
        uint64_t timelineResetGeneration = 0;
        std::shared_ptr<std::atomic<uint64_t>> epochResetRequested = std::make_shared<std::atomic<uint64_t>>(0);
        std::shared_ptr<std::atomic<uint64_t>> epochResetAcknowledged = std::make_shared<std::atomic<uint64_t>>(0);
        uint64_t epochSyncTailFlushedGeneration = 0;
        uint64_t lastEpochTransitionWaitLogTick = 0;

        int64_t prevLeadSamples = 0;
        int64_t prevLeadSnapshotMs = 0;
        int64_t lastRateUpdateMs = 0;
        int32_t currentRateDelta = 0;
        int32_t targetRateDelta = 0;
        bool rateCompActive = false;
        bool targetRateSaturated = false;

        AudioConfig config;
        int track = 0;
        size_t configuredSourceIndex = std::numeric_limits<size_t>::max();
        size_t captureFanoutOwnerIndex = std::numeric_limits<size_t>::max();
        std::shared_ptr<std::atomic<bool>> appCaptureRouteEnded = std::make_shared<std::atomic<bool>>(false);

        size_t ringBufferPeakSamples = 0;
        uint32_t ringBufferUnderrunCount = 0;
        AudioConfig::SourceType sourceType = AudioConfig::SystemAudio;
    };

    struct TrackAudioFormat {
        int channels = 2;
        uint32_t channelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        int sampleRate = 48000;
        int priority = 10;
    };
    float ComputeRaisedCosineFade(size_t index, size_t totalSamples);
    void ApplyPacketBoundaryFadeIn(float* interleavedSamples, size_t sampleCount, size_t channels, size_t fadeSamples);
    uint32_t DefaultChannelMaskForChannels(int channels);
    int ParseAudioSampleRate(const AudioConfig& audioConfig);
    int AudioSourceLayoutPriority(AudioConfig::SourceType sourceType);
    TrackAudioFormat ProbeSourceTrackFormat(const AudioConfig& audioConfig);
    std::map<int, TrackAudioFormat> ResolveTrackAudioFormats(const AppConfig& appConfig);
    TrackAudioFormat GetTrackAudioFormat(int track) const;
    void CaptureDropFadeAnchor(AudioSource& src, int channels);
    float GetDropFadeAnchor(const AudioSource& src, int channel);
    void ApplyResampledChunkFades(AudioSource& src, float* outFloats, int outSamples, int channels);

    MediaEngineInstance& instance;
    std::unique_ptr<VideoEncoder> videoEnc;
    std::unique_ptr<WebcamCapture> webcam;
    std::vector<AudioSource> audioSources;
    ce::RecordingMemory& sharedMemLayout;

    bool audioOnly = false;
    AVFormatContext* audioOnlyFmtCtx = nullptr;
    std::string audioOnlyFilename;
    std::filesystem::path audioOnlyOutputDirectory;
    std::string audioOnlyPublishedPath;
    ce::capture_output::ReservedCaptureOutput audioOnlyOutputReservation;
    bool audioOnlyTrailerSucceeded = false;
    uint64_t audioOnlyWrittenPackets = 0;
    uint64_t audioOnlyWriteErrorCount = 0;
    uint32_t lastOutputDegradedFlags = 0;
    uint32_t GetLastOutputDegradedFlags() const {
        return lastOutputDegradedFlags;
    }
    std::string lastOutputPath;
    uint32_t CopyLastOutputPath(char* buffer, uint32_t capacity) const {
        return ce::media_result::CopyOutputPath(lastOutputPath, buffer, capacity);
    }
    std::vector<AudioEncoder*> trackEncoders;

    AppConfig config;
    std::unique_ptr<AppConfig> deferredConfig;
    std::recursive_mutex muxMutex;
    mutable std::mutex audioCursorSyncMutex;
    bool recording;
    bool processLoopbackIntegrityFailureSignaled = false;
    bool timingModeFrozenForSession = false;
    bool sessionUseVfr = false;
    bool activeScreenGrab = false;

    std::thread audioThread;
    std::atomic<bool> audioRunning;
    std::atomic<bool> audioSyncPending{false};
    std::atomic<uint64_t> audioResetRequestedGeneration{0};
    std::atomic<uint64_t> audioResetAcknowledgedGeneration{0};
    std::atomic<uint64_t> audioResetCommittedGeneration{0};
    std::atomic<bool> audioResetPreservePackets{false};
    std::mutex audioDrainMutex;
    std::mutex audioSourceStopMutex;
    std::condition_variable audioDrainCv;
    std::atomic<bool> audioStopDrainRequested{false};
    std::atomic<bool> audioStopDrainComplete{false};
    std::atomic<bool> audioFinalizingCfrStop{false};
    std::chrono::steady_clock::time_point recordingStartTime;
    ce::media::timing::SubmissionTiming submissionTiming;
    int64_t lastVideoFrameMs;
    std::atomic<int64_t> videoElapsedMs;
    std::atomic<int64_t> recordingStartSystemQPCMs{0};
    std::atomic<int64_t> recordingStartSystemQpc100ns{0};
    std::atomic<int64_t> screenGrabLatencyReductionQpc{0};
    std::atomic<int64_t> wgcStartupExtraDelayQpc{0};
    std::atomic<bool> preservePendingStartupAudioPackets{false};
    std::atomic<bool> audioPaused{false};

    int64_t GetVideoElapsedMs() const;
    bool SessionUsesVfr() const;
    bool SessionUsesScreenGrab() const;
    int64_t GetCommittedVideoElapsedUs(int64_t fallbackElapsedUs) const;
    void CommitVideoElapsedUs(ce::media::timing::SourceClock source, ce::time::Microseconds elapsed);
    size_t GetBufferedTimelineSamples(const AudioSource& src) const;
    bool AudioSourcesLostTheirDevice() const;
    bool AudioTracksHaveContentHoles() const;
    std::atomic<bool> audioWorkerFailedThisRecording{false};
    uint64_t audioOverrunLostSamplesThisRecording = 0;
    void LatchAudioOverrunLossForStop();
    bool AudioContentWasLost() const;

    static constexpr int64_t kNoAudioIngestHeadroom = std::numeric_limits<int64_t>::max();
    void PublishAudioIngestHeadroom(int64_t headroomSamples, int sampleRate);

    void ServiceSourceIngestStarvation(AudioSource& src, size_t srcIdx, int64_t packetStartSamples,
                                       int64_t exportedCursorSamples, int64_t overlapSamples,
                                       size_t retainedWriteSamples, int resampledSamples, int sampleRate,
                                       uint64_t nowTick);
    size_t DropOldestBufferedSamples(AudioSource& src, size_t samplesToDrop);
    void DiscardPendingAudioPackets();
    size_t StopAudioCaptureSources(bool discardPendingPackets);

    struct FinalSourceCatchupStatus {
        bool ready = true;
        size_t sourceIndex = 0;
        int track = 0;
        int64_t requestedSamples = 0;
        size_t bufferedSamples = 0;
        int64_t missingSamples = 0;
    };
    FinalSourceCatchupStatus GetFinalCfrSourceCatchupStatus(int64_t targetUs) const;
    bool WaitForFinalCfrAudioSourceCatchup(int64_t targetUs);
    size_t StopCaptureSourcesAndDrainAudioLoop();
    void AudioThreadEntry() noexcept;
    bool StartAudioThread();
    void DrainStoppedCaptureQueuesBeforeFinalPull(int64_t targetUs);
    void ApplyAudioTimelineReset(uint64_t generation, int64_t startQpcMs, bool preservePendingPackets);
    void SyncAudioToFirstVideoFrame(int64_t startQpcMs, int64_t startQpc100ns, bool preservePendingPackets = false);

    std::vector<int64_t> encodedSamplesPerSource;
    std::map<int, int64_t> trackTimelineSamples;
    std::map<int, uint64_t> trackRealMixedSamples;
    std::map<int, uint64_t> trackFullSilenceSamples;
    std::map<int, uint64_t> trackPartialSilenceSamples;

    std::map<int, bool> trackWasSilent;
    std::map<int, int64_t> trackFadeInSamplesRemaining;
    std::map<int, int64_t> trackFadeInLengthSamples;
    std::map<int, uint64_t> trackSilentSamples;
    std::map<int, uint64_t> trackSilentChunks;
    std::map<int, uint64_t> trackSilenceTransitions;
    std::map<int, uint64_t> trackLastSilenceLogTick;
    std::map<int, bool> trackBootstrapComplete;
    std::map<int, bool> trackFirstPullAfterBootstrap;
    std::map<int, int> trackBootstrapWaitLogCounters;
    std::map<int, uint64_t> trackBootstrapPendingSinceMs;

    std::map<int, std::vector<size_t>> cachedTrackToSources;

    std::atomic<int64_t> audioIngestWorstHeadroomSamples{std::numeric_limits<int64_t>::max()};
    ce::audio::AudioIngestReservoirState audioIngestReservoir;
    int64_t audioIngestReservoirExtraMs = 0;
    uint64_t audioIngestReservoirEvalTick = 0;
    uint64_t audioIngestReservoirLogTick = 0;
    int64_t audioIngestReservoirLoggedMs = 0;
    int64_t audioIngestReservoirPeakMs = 0;

    int warpCount = 0;
    int dropLogCounter = 0;
    int driftLogCounter = 0;
    std::map<int, int> trackSyncCheckCounters;
    std::map<int, TrackAudioFormat> trackAudioFormats;

    int injectFrameLogCount = 0;
    int screengrabFrameLogCount = 0;
    int silenceLogCounter = 0;
    int32_t QueryInjectFrameCopyCompletion(HANDLE fenceHandle, uint64_t fenceValue, uint32_t sourcePid,
                                           uint32_t transportGeneration) const;
    void SetInjectTransportGeneration(uint32_t transportGeneration);
    bool TakeInjectSourceReadToken(uint64_t* sequence);
    bool FinishInjectSourceReads(uint32_t timeoutMs);
    int mixLogCounter = 0;
    ce::media::MuxFlowSnapshotV1 GetMuxFlowSnapshot() const;
    bool CanRepeatLastFrame();
    void ResetRepeatFrameCache();
    void SetSourcePrefers10BitHint(bool prefer10Bit);
    bool QueryRetainedFrameRoute(const MediaEngineRetainedFrameQuery& query, MediaEngineRetainedFrameRoute* route);
    void SetCursorCompositionSuppressedHint(bool suppressed);
    void SetActiveScreenGrab(bool enabled);
    void SetAudioOnly(bool enabled);
    void SetPaused(bool paused, int64_t pausedUs);
    void StartWebcamFromConfig();
    void InitAudioOnlyMuxer(const AppConfig* config);
    bool CleanupAudioOnlyMuxer();

    int64_t qpcFreq = 0;
    bool Init(const AppConfig* config);
    int64_t GetLastVideoFenceWaitUs() const;
    void ResetAudioPullStateForRecording();
    bool StartRecording();
    void CancelUncommittedVideoRecording();
    bool StopRecording(bool cancelUncommittedVideo = false);
    ce::media::FrameSubmissionResultV1 SubmitInjectFrame(const VideoFrameSubmissionDesc& desc);
    bool RepeatLastFrame(int64_t timestampQPC, int64_t timelineElapsedUs,
                         const ce::cursor::CaptureState* cursorState = nullptr);
    ce::media::FrameSubmissionResultV1 SubmitRepeat(int64_t timestampQPC, int64_t timelineElapsedUs,
                                                   const ce::cursor::CaptureState* cursorState);
    void ExtendCfrToCommonAudioLattice();
    bool IsWgcCfrRecording() const;
    bool IsCfrRecording() const;
    double GetMaxAudioCaptureLatencyMs() const;
    int64_t GetMaxAudioCaptureLatencyQpc() const;
    void SetWgcStartupExtraDelayQpc(int64_t delayQpc);
    void SetScreenGrabLatencyReductionQpc(int64_t reductionQpc);
    bool PrepareFrameD3D11(void* texture, uint32_t width, uint32_t height, bool isHDR);
    bool PrepareInjectVideo(int32_t luidLow, int32_t luidHigh, uint32_t width, uint32_t height, uint32_t format,
                            bool isHDR);

    ce::media::FrameSubmissionResultV1 SubmitD3D11Frame(const D3D11FrameSubmissionDesc& desc);
    void AppendSyncResamplerOutput(AudioSource& src, size_t srcIdx, int channels, uint8_t** resampledData,
                                   int outSamples);
    bool PumpSourceRingThroughSyncResampler(AudioSource& src, size_t srcIdx, int channels, size_t maxFloats);
    bool FlushCaptureResamplerForEpoch(AudioSource& src, size_t srcIdx, uint64_t oldEpoch, uint64_t newEpoch);
    bool ServiceAudioEpochResetOnPull(AudioSource& src, size_t srcIdx);
    void FlushAudioOnlyResamplerTails();

void PullAndEncodeAudio(int64_t videoTimelineUs, bool forceDrain = false);

void WritePacket(AVPacket* pkt);
void ReloadConfig(const AppConfig* newConfig);
bool PrewarmStartupEncoder();
void ApplyConfigDeferredDuringRecording();

private:
    static std::string AppAudioTrackKey(const AudioConfig& cfg, int track) {
        std::string key = ce::audio::AppAudioTrackIdentity(cfg.processName, static_cast<unsigned long>(cfg.processId), track);
        for (const WhitelistEntry& exclusion : cfg.processExclusions) {
            key += ":" + std::to_string(static_cast<unsigned>(exclusion.mode)) + ":" +
                   std::to_string(exclusion.pattern.size()) + ":" + exclusion.pattern;
        }
        return key;
    }

    void CoalesceCaptureRoutes();
    ProcessLoopbackCapture* GetAppCaptureForRoute(size_t srcIdx);
    std::pair<int64_t, int64_t> GetCaptureGroupBufferedSampleRange(size_t srcIdx) const;

    void InitAudioSourceBuffers(AudioSource& source, const AudioConfig& audioConfig, size_t sourceIdx);
    void AudioLoop();
    bool ComputeAudioPullTargets(AudioPullState& s, int64_t videoTimelineUs, bool forceDrain);
    bool PullTrackBootstrap(AudioPullState& s, int track, const std::vector<size_t>& srcIndices);
    bool PullTrackGapAndBuffer(AudioPullState& s, int track, const std::vector<size_t>& srcIndices);
    bool PullTrackEncodeSources(AudioPullState& s, int track, const std::vector<size_t>& srcIndices);
    bool CopySourcePostResampleSamples(AudioPullState& s, int track, size_t srcIdx);
    bool ReportAppAudioConsume(AudioPullState& s, int track, size_t srcIdx);
    bool MixSourceIntoTrack(AudioPullState& s, int track, size_t srcIdx);
    bool PullTrackSyncMonitoring(AudioPullState& s, int track, const std::vector<size_t>& srcIndices);
    bool AudioLoopInit(AudioLoopState& s);
    bool AudioLoopIteration(AudioLoopState& s);
    bool AudioLoopPollSource(AudioLoopState& s, size_t srcIdx);
    bool AudioLoopCommitSource(AudioLoopState& s, size_t srcIdx);
    bool AudioLoopTail(AudioLoopState& s);
    bool SourceParticipatesInSharedStartupRebase(size_t srcIdx) const;
    bool TrySelectSharedStartupRebase(AudioLoopState& s, bool finalStopDrain);
};

struct AudioPullState {
    static constexpr int SAMPLE_RATE = 48000;
    static constexpr int64_t kSteadyAudioPullLatencyMs = ce::audio::kDefaultSteadyAudioPullLatencyMs;
    static constexpr int64_t kPrimedSourceCushionSamples = SAMPLE_RATE / 40;
    static constexpr int64_t kBaseTargetLatencySamples = (kSteadyAudioPullLatencyMs * SAMPLE_RATE) / 1000;
    static constexpr int64_t kMaxPipelineLagContributionMs = 10000;
    static constexpr int64_t kWgcCoverageLossMaxBufferedLagMs = 300;
    static constexpr int64_t kRuntimeMaxLeadSamples = SAMPLE_RATE / 10;
    static constexpr int64_t kRuntimeMaxDropPerCall = SAMPLE_RATE / 200;
    static constexpr int64_t kRuntimeDropFadeSamples = SAMPLE_RATE / 100;
    static constexpr int64_t kOverloadAudioPullQuantumSamples = SAMPLE_RATE / 50;
    static constexpr int64_t kLatencyTrimHysteresisSamples = ce::audio::kDefaultAudioPullQuantumSamples;
    static constexpr int64_t kMinCompensationBufferSamples = kBaseTargetLatencySamples / 4;
    static constexpr int64_t kWgcCfrLeadWarningSamples = SAMPLE_RATE / 10;
    static constexpr bool kWgcPreferVideoRepeatsOverAudioCuts = true;
    static constexpr double kDefaultMaxCompensationPercent = 1.0;
    static constexpr double kTier1MaxPitchPercent = 0.05;
    static constexpr double kAppAudioDrainMaxPitchPercent = 0.5;
    static constexpr int64_t kAppAudioDrainSlackSamples = SAMPLE_RATE / 50;
    static constexpr int64_t kAppAudioDrainDeadbandSamples = SAMPLE_RATE / 100;
    static constexpr int64_t kAppAudioLatencyWarnExcessSamples = SAMPLE_RATE / 20;
    static constexpr int64_t kTier2DriftThresholdMs = 20;
    static constexpr int64_t kWgcEncoderShortfallBufferedLagMaxMs = 4000;
    static constexpr uint32_t kWgcEncoderHealthyDeliveryMarginFps = 4;
    static constexpr int64_t kWgcCoverageLossLeadSlackSamples = SAMPLE_RATE / 25;
    static constexpr int64_t kWgcCoverageLossMaxDropPerCall = ce::audio::kDefaultAudioPullQuantumSamples;
    static constexpr int64_t kWgcVisualSyncMaxBufferedLagMs = 4000;
    static constexpr size_t kMinBootstrapRealSamples = static_cast<size_t>(SAMPLE_RATE / 40);
    static constexpr int64_t kSparseStartedPartialSilenceThresholdSamples = ce::audio::kDefaultAudioPullQuantumSamples * 4;

    bool isCfrRecording{};
    bool isWgcCfrRecording{};
    uint64_t pullTick{};
    int64_t effectiveAudioPullLatencyMs{};
    int64_t baseTargetLatencySamples{};
    int64_t reservoirPassBaseMs{};
    int64_t wallVideoMs{};
    int64_t encodedVideoMs{};
    int64_t audioTargetUs{};
    int64_t audioTargetMs{};
    std::chrono::steady_clock::time_point now{};
    int64_t steadyElapsedUs{};
    int64_t timelineShortfallMs{};
    int64_t videoPipelineLagMs{};
    uint32_t configuredWgcOutputFps{};
    uint32_t wgcTargetFps{};
    uint32_t wgcDeliveredFps{};
    uint32_t wgcDeliveredMin250Fps{};
    uint32_t wgcDeliveredMin500Fps{};
    int64_t wgcBufferedVideoContentLagMs{};
    bool wgcCoverageLossActive{};
    uint32_t wgcOverloadFlags{};
    bool wgcEncoderBottlenecked{};
    uint32_t wgcQueueEmptyTickPermille{};
    uint32_t wgcBufferedAtTickMin{};
    uint32_t wgcSingleFrameTickCount{};
    int64_t wgcSelectionBiasUs{};
    uint32_t wgcRecordingCadenceFps{};
    ce::audio::WgcAudioLagTargets wgcAudioLagTargets{};
    int64_t wgcSteadyStateBufferedAudioLagMs{};
    uint32_t effectiveDeliveredFpsForAudioContinuity{};
    bool wgcEncoderOnlyOverload{};
    int64_t wgcEncoderShortfallBufferedLagMs{};
    int64_t screenGrabDriftLagMs{};
    int64_t effectiveSourceClockDriftLagMs{};
    int64_t wgcSelectedContentLeadMs{};
    int64_t wgcSelectedContentLagMs{};
    int64_t wgcVisualContentLagMs{};
    int64_t screenGrabTargetBufferLagMs{};
    int64_t effectiveAudioTargetBufferLagMs{};
    int64_t targetBufferedLagCapMs{};
    uint32_t maxWgcAudioLeadExcessSamples{};
    int64_t wallVideoLagMs{};
    bool cfrTimelineRecoveryActive{};
    uint64_t reservoirTick{};
    bool reservoirActive{};
    int64_t elapsedSinceEvalMs{};
    int64_t observedHeadroomSamples{};
    bool headroomObserved{};
    int64_t observedHeadroomMs{};
    ce::audio::AudioIngestReservoirDecision reservoirDecision{};
    bool reservoirChanged{};
    int64_t encodedVideoUs{};
    uint32_t telemetryTargetFps{};
    int64_t steadyElapsedMs{};
    MediaEngine::TrackAudioFormat trackFormat{};
    int CHANNELS{};
    uint32_t CHANNEL_MASK{};
    bool trackAllPrimed{};
    int64_t trackMaxObservedLateStartMs{};
    bool trackStartupSettled{};
    int64_t trackAudioPullLatencyMs{};
    int64_t trackAudioTargetUs{};
    int64_t trackAudioTargetMs{};
    int64_t targetSamples{};
    int64_t targetBufferedSamples{};
    bool trackReadyForBootstrap{};
    size_t requiredBootstrapSamples{};
    size_t firstSrcIdx{};
    int64_t pendingSamples{};
    bool initialTrackCatchup{};
    bool overloadPullQuantum{};
    int64_t samplesToEncode{};
    int64_t MAX_GAP_SAMPLES{};
    int64_t MAX_SILENCE_CHUNK{};
    bool trackLargeBacklogDrain{};
    bool deferForSourceBuffer{};
    bool finalStopDrain{};
    size_t totalFloats{};
    std::vector<float> mixBuffer{};
    int activeSources{};
    int eligibleSources{};
    bool applyTransitionFade{};
    bool isAppAudioSource{};
    size_t primedSampleCount{};
    size_t bufferedRealSamples{};
    bool srcReady{};
    bool optionalUnstarted{};
    bool packetlessSilenceReady{};
    size_t bufferedTimelineSamples{};
    bool srcTimelineReady{};
    bool forcedBootstrap{};
    uint64_t bootstrapTrimmed{};
    uint64_t bootstrapProtected{};
    bool appCaptureRouteEnded{};
    bool inactiveStartedAppSourceMaySilence{};
    bool sparseStartedSourceCanSilence{};
    bool sparseStartedSourceMaySilence{};
    int64_t sourceIngestIdleMs{};
    bool sourceRecentlyDeliveredRealPackets{};
    bool expectedTimelineSilence{};
    size_t droppedFloats{};
    size_t retainedFloats{};
    int64_t remainingStartupProtectionSamples{};
    bool startupTimelineProtected{};
    int64_t targetLatencySamples{};
    size_t MIN_POST_RESAMPLE_FLOATS{};
    size_t startupProtectedFloats{};
    size_t MAX_POST_RESAMPLE_FLOATS{};
    std::vector<float> srcData{};
    size_t available{};
    size_t toCopy{};
    size_t syntheticCopiedSamples{};
    size_t realCopiedSamples{};
    bool wasSilent{};
    uint64_t nowTick{};
    uint64_t lastLogTick{};
    std::map<int, bool>::iterator it{};
    int64_t trackPos{};
    bool applyStartupTrackFade{};
    int64_t fadeSamples{};
    int64_t fadeStart{};
    std::vector<uint8_t> encodeData{};
    int64_t audioChunkTimestampMs{};
    int64_t videoMs{};
    int64_t encodedVideoUsForSummary{};
    int64_t scheduledVideoUsForSummary{};
    int64_t audioSamples{};
    int64_t audioUs{};
    int64_t audioMs{};
    int64_t avDrift{};
    int64_t latencyAdjustedAvDrift{};
    int64_t pipelineLagMs{};
    int64_t residualSamples{};
    int64_t residualUs{};
    int64_t audioVsEncodedUs{};
    int64_t audioVsTargetUs{};
    int64_t audioVsScheduledUs{};
    uint64_t overflowDropped{};
    uint64_t retainedTrimmed{};
    uint64_t latencyTrimmed{};
    uint64_t tier2Trimmed{};
    uint64_t postTrimmed{};
    uint64_t underrunPadded{};
    uint64_t coverageLossTrimmed{};
    uint64_t packetGapAdjusted{};
    uint64_t packetOverlapTrimmed{};
    uint64_t categorizedLatencyTrim{};
    uint64_t uncategorizedLatencyTrim{};
    int64_t reservoirLeadAllowanceSamples{};
    AudioEncoder::EncodeResult encodeResult{};
    int64_t videoTimelineUs{};
    bool forceDrain{};
};

struct AudioLoopState {
    static constexpr int64_t kStartupFirstPacketGapCapSamples = 480;
    static constexpr int64_t kStartupFirstPacketRebaseThresholdSamples = 2400;
    static constexpr int64_t kAudioWorkerSchedulingGapThresholdUs = 25000;

    int packetCount{};
    int mixCount{};
    std::vector<int64_t> sourceTimestamps{};
    std::vector<bool> sourceLoggedPreStartDrop{};
    std::vector<AudioPacket> sourceLastPackets{};
    std::vector<std::chrono::steady_clock::time_point> lastPacketTime{};
    std::vector<AudioPacket> deferredFirstTimelinePackets{};
    std::vector<bool> deferredFirstTimelinePacketValid{};
    std::vector<int64_t> deferredFirstTimelinePacketStartSamples{};
    std::vector<uint64_t> sourceCaptureEpochs{};
    std::vector<uint64_t> captureFanoutPacketCounts{};
    std::vector<uint64_t> batchedPreStartDiscardCounts{};
    std::chrono::steady_clock::time_point lastAudioWorkerIteration{};
    std::chrono::steady_clock::time_point audioWorkerSchedulingDiagnosticsArmTime{};
    uint64_t audioWorkerSchedulingGapEvents{};
    int64_t audioWorkerSchedulingGapMaxUs{};
    int64_t lastAudioWorkerSchedulingGapLogMs{};
    int64_t sharedStartupRebaseOffsetSamples{};
    uint64_t appliedAudioResetGeneration{};
    bool audioOnlyStopTailFinalized{};
    std::vector<int64_t> audioEqualizationDelaySamples{};
    bool gotAnyPacket{};
    std::chrono::steady_clock::time_point now{};
    std::vector<std::deque<AudioPacket>> pendingEpochPackets{};
    std::vector<std::deque<AudioPacket>> captureFanoutQueues{};
    std::map<int, int64_t> trackNextTimestamp{};
    AudioPacket packet{};
};
