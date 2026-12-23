#pragma once

#include <d3d11_4.h>
#include "av1_show_existing_session.h"
#include "frame_fence_policy.h"
#include "encoder_auto_probe.h"
#include "encoder_device_bridge.h"
#include "encoder_gpu_stage_probe.h"
#include "encoder_input_retention.h"
#include "encoder_packet_stats.h"
#include "encoder_texture_export.h"
#include "frame_scaler.h"
#include "gpu_memory_breakdown.h"
#include "video_encoder_diagnostics.h"
#include "common/capture/recording_memory.h"
#include "mediaengine/engine/retained_frame_desc.h"
#include "overlay_source_restore.h"
#include "retained_yuv_overlays.h"
#include "rgb_yuv_draw.h"
#include "sampleable_source_copy.h"
#include "source_read_markers.h"
#include <d3d12.h>
#include <windows.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "common/config/config.h"
#include "common/capture/capture_policy/cfr_overload_recovery.h"
#include "common/capture/cursor_capture_state.h"
#include "common/capture/reserved_capture_output.h"
#include "common/ipc/shared_defs.h"
#include "mediaengine/engine/mux_flow_snapshot.h"
#include "mediaengine/mux/mux_invariants.h"
#include "mediaengine/mux/mux_queue_pressure.h"
#include "mediaengine/mux/replay_buffer.h"
#include "mediaengine/mux/resilient_output_sink.h"
#include "video_format_policy.h"
#include "webcam_renderer.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libswscale/swscale.h>
}

class CursorRenderer;
class WebcamCapture;
class MediaEngineInstance;
struct FrameStats;
struct ResolvedVideoFormat;

constexpr int kCacheLogIntervalFrames = 500;

class VideoEncoder {
public:
    explicit VideoEncoder(MediaEngineInstance& instance);
    ~VideoEncoder();

    bool Init(const VideoConfig& config, int width, int height, int fps, std::function<void(AVPacket*)> packetCallback);

    bool Start();

    bool EncodeFrame(HANDLE sharedHandle, HANDLE fenceHandle, uint64_t fenceValue, int64_t timestamp,
                     uint32_t sourcePid, int width, int height, int format, bool isHDR, bool isShmem = false,
                     int shmemSlot = 0);

    bool RepeatLastFrame(int64_t timestamp, bool useExplicitCfrTimeline = false);

    bool PrepareFrameD3D11(ID3D11Texture2D* texture, uint32_t frameWidth, uint32_t frameHeight, bool isHDR);
    bool PrepareInjectVideo(int frameWidth, int frameHeight, int format, bool isHDR);
    bool EncodeFrameD3D11(ID3D11Texture2D* texture, int64_t pts, uint32_t frameWidth, uint32_t frameHeight, bool isHDR,
                          int32_t captureLeft, int32_t captureTop, bool useExplicitCfrTimeline = false);

    void WriteFrame(AVPacket* pkt);

    void Stop();
    void Cancel();
    void ConfigureReplayBuffer(bool enabled, int durationSeconds, int maxMemoryMb);
    bool SaveInstantReplay(const std::string& outputPath, std::string* errorOut = nullptr) const;
    bool WasLastOutputPublished() const;
    std::string PublishedOutputPath() const;
    bool WasLastOutputDegraded() const;

    void SetAdapterLUID(int32_t low, int32_t high);
    // Camera overlay source (owned by MediaEngine) and its placement.
    void SetWebcam(WebcamCapture* capture, int sizePercent, int corner, bool mirror);
    // Replay standby: packets go to the replay ring only (no file output).
    // Must be set while the encoder is not active; it resets the output context.
    void SetReplayOnly(bool enabled);

    bool PrewarmStartupAutoEncoder();
    void PublishEncoderSelectionState(bool clearedOnFailure = false);

    bool EnsureDevice();

    int64_t GetExpectedFinalDurationUs() const;
    int64_t GetAssignedCfrFrameCount() const;
    int GetConfiguredFps() const;
    int64_t GetEncodedDurationUs() const;
    uint64_t GetEncoderInFlightFrames() const;
    int64_t GetLastFrameEncodeTimeUs() const;
    int64_t GetLastFrameFenceWaitUs() const;
    ce::media::MuxFlowSnapshotV1 GetMuxFlowSnapshot() const;
    bool CanRepeatLastFrame() const;
    void ResetRepeatFrameCache();
    void RequestResumeKeyframe() { forceKeyframeOnResume = true; }
    bool WasLastFrameDeferred() const;
    int32_t QueryInjectFrameCopyCompletion(HANDLE fenceHandle, uint64_t fenceValue, uint32_t sourcePid,
                                           uint32_t transportGeneration) const;
    void SetInjectTransportGeneration(uint32_t transportGeneration);
    bool TakeSourceReadToken(uint64_t* sequence);
    bool FinishSourceReads(DWORD timeoutMs);

    void SetCursorCaptureState(const ce::cursor::CaptureState& state);

    int AddAudioStream(const AudioConfig& config, AVCodecContext* audioCtx = nullptr, int track = -1);

    void SetAudioContext(const AudioConfig& config, AVCodecContext* audioCtx);

    int AddAudioContext(const AudioConfig& config, AVCodecContext* audioCtx, int track);

    int GetAudioStreamIndex(int track = -1) const;

    int GetAudioTrackCount() const;

    void ClearAudioContexts();

    void SetSourcePrefers10Bit(bool prefer);

    void ResolveRetainedFrameRoute(const MediaEngineRetainedFrameQuery& query, MediaEngineRetainedFrameRoute* route);

    void SetCursorCompositionSuppressed(bool suppressed);

private:
    int AllocateOutputContext();
    friend struct VideoEncoderTestAccess;
    friend struct VideoEncoderScreenGrabTestAccess;
    MediaEngineInstance& instance;
    VideoEncoderDiagnostics diagnostics;
    bool CursorCompositionActive() const;

    bool DynamicOverlayRecompositionActive() const;
    ce::media::Av1RepeatOverlayState CurrentRepeatOverlayState() const;
    void ObserveFreshFrameDynamicOverlayPressure(ID3D11Texture2D* acceptedConvertedFrame);

    void BeginDeferredRecording();
    bool AdoptTextureDevice(ID3D11Texture2D* texture);
    void ReleaseInjectDeviceStateForScreenGrab();
    void ApplyGpuThreadPriority(int priority, const char* reason);
    void UpdateAdaptiveGpuThreadPriority(uint64_t nowMs, double encodeMs, bool encoderPressureActive);
    void ResetPacketTimelineDiagnostics();
    void RecordWrittenPacketTimeline(int streamIndex, int64_t pts, int64_t dts, int64_t duration, AVRational timeBase,
                                     uint32_t terminalDiscardSamples, int sampleRate);
    void NormalizeMonotonicStreamPacketPts(AVPacket* pkt);
    void ObserveVideoPacketEndUs(const AVPacket* pkt, const AVRational& streamTb);
    bool HoldOrAdvanceVfrPacket(AVPacket* pkt, AVRational nominalFrameRate, const AVRational& streamTb,
                                AVPacket** outReadyPacket);
    AVPacket* TakeFinalPendingVfrPacket(AVRational nominalFrameRate, const AVRational& streamTb);
    void DiscardPendingVfrPacket();
    void ReleaseHdrP010OutputViews();
    void LogPacketTimelineSummary(int64_t finalDurationUs);
    uint64_t GetWrittenVideoPacketCount() const;
    bool FinalizeOutputPublication(int trailerResult, int closeResult, int64_t finalDurationUs);
    bool NormalizeHdrPacketIfNeeded(AVPacket* packet);
    bool IsLiveOutput() const;
    std::string OutputTargetForLog() const;
    void ArmOutputIoDeadline();
    void ClearOutputIoDeadline();
    void SetWriterFinalizePhase(uint32_t phase);
    void RegisterOutputIoThread();
    void UnregisterOutputIoThread();
    bool CancelExpiredOutputIo(const char* context);
    void ConfigureLiveMuxTimestampOffset();
    int WriteInterleavedPacket(AVPacket* packet);
    int OpenOutputIo(AVDictionary** ioOptions);
    int CloseOutputIo();
    void CheckLocalOutputSpoolHealth();
    void RequestOutputFailure(const char* operation, int errorCode);
    void RequestLiveOutputFailure(const char* operation, int errorCode);
    void RequestLocalOutputFailure(const char* operation, int errorCode);
    size_t ActiveQueueLimitBytes() const;
    static int InterruptOutputIo(void* opaque);
    bool ReinitForFormatModeChange(bool isHDR, bool wants10BitInput, int width, int height);
    bool HandleResolutionChange(int width, int height);
    bool OpenOutputAndWriteHeader();
    void LogFrameRateStats(int64_t timestamp, int fpsLogIntervalFrames);
    bool ResolveFrameInput(HANDLE sharedHandle, HANDLE fenceHandle, uint64_t fenceValue, uint32_t sourcePid,
                           int format, bool isShmem, int shmemSlot, ID3D11Texture2D** outBgraTex,
                           ID3D11Fence** outD3d11Fence);
    bool WaitForFrameFence(ID3D11Fence*& d3d11Fence, uint64_t fenceValue, ID3D11Texture2D* bgraTex,
                           FrameStats& stats, std::chrono::high_resolution_clock::time_point& afterFence, HANDLE inputFenceHandle, uint32_t sourcePid);
    bool ConvertFrameToYuv(ID3D11Texture2D* bgraTex, bool useDirectRgbPath, AVFrame** outFrame, FrameStats& stats,
                           std::chrono::high_resolution_clock::time_point& afterConvert);
    bool SubmitFrameForEncode(AVFrame* d3d11Frame, int64_t timestamp, int64_t effectiveStartPts,
                              std::chrono::high_resolution_clock::time_point frameStart,
                              std::chrono::high_resolution_clock::time_point afterOpen,
                              std::chrono::high_resolution_clock::time_point afterConvert,
                              std::chrono::high_resolution_clock::time_point afterFence, FrameStats& stats);
    bool SendFrameToEncoder(AVFrame* frame, ce::media::gpu_stage::Path path, const char* label, AVPacket* pkt,
                            int* packetCount, bool logPacketDebug = false);
    int DrainEncoderPackets(AVPacket* pkt, const char* label, bool logPacketDebug);
    bool SendFrameNow(AVFrame* frame, ce::media::gpu_stage::Path path, const char* label, AVPacket* pkt,
                      int* packetCount, bool logPacketDebug, bool probeSend);
    bool HandOffFrameToEncoder(AVFrame* frame, ce::media::gpu_stage::Path path, const char* label, AVPacket* pkt,
                               int* packetCount, bool logPacketDebug);
    bool ServicePendingEncoderSubmits(bool drainAll, AVPacket* pkt, int* packetCount);
    void FlushPendingEncoderSubmits(const char* reason);
    void DropPendingEncoderSubmits(const char* reason);
    void RetainEncoderInputFrame(const AVFrame* frame);
    bool CreateEncoderFramesContext(const ResolvedVideoFormat& format, int framesWidth, int framesHeight);
    void ReleaseEncoderFramesContexts();
    ID3D11Texture2D* EncoderFrameTexture(const AVFrame* frame);
    void ResetEncoderSubmitAccounting();
    void LogEncoderPipelineDepth(int requestedSurfaces);
    void LogEncoderTimingWindow();
    void LogGpuStageTiming(ce::media::gpu_stage::Path path, bool flush = false);
    void FlushGpuStageTiming();
    void LogFramePerformance(const FrameStats& stats, double expectedFrameMs, int fpsLogIntervalFrames);

    std::function<void(AVPacket*)> onPacket;
    AVFormatContext* fmtCtx;
    AVCodecContext* codecCtx;
    AVStream* stream;
    AVBufferRef* hwDeviceCtx;
    AVBufferRef* hwFramesCtx;
    AVBufferRef* d3d11DeviceCtx;
    AVBufferRef* d3d11FramesCtx;
    AVBufferRef* encoderDeviceCtx = nullptr;
    ce::media::EncoderDeviceBridge encoderBridge;
    bool encoderBridgeInUse = false;
    ce::gpu_memory::EncoderGpuMemoryState gpuMemory;
    void LogGpuMemory(const char* stage, bool force);
    std::deque<ce::media::PendingEncoderSubmit> pendingEncoderSubmits;
    size_t deferredSubmitDepth = 1;
    ce::media::SubmitGateStats submitGateStats;
    std::atomic<uint64_t> pendingEncoderSubmitCount{0};
    ce::media::EncoderInputRetention encoderInputRetention;
    ce::media::Av1ShowExistingSession av1Repeats;
    ce::media::AutoEncoderBinding autoEncoder;
    bool ResolveAutoEncoder(const char* site, bool retireCurrent = false);
    bool ReinitWithSavedConfig(int frameWidth, int frameHeight);
    bool EnsureDeviceOnce();

    ID3D11Device5* d3d11Device;
    ID3D11DeviceContext4* d3d11Context;

    int32_t luidLow = 0;
    int32_t luidHigh = 0;

    std::atomic<bool> initDone{false};
    bool currentIsHDR = false;
    bool currentUse10BitInput = false;
    std::atomic<bool> sourcePrefers10Bit_{false};
    std::atomic<bool> fileOpened{false};
    std::atomic<bool> recordingRequested{false};
    std::atomic<bool> isStopping = false;
    std::atomic<bool> flushRequested = false;
    std::atomic<bool> codecOpenFailed{false};
    bool codecOpenPermanentlyFailed = false;
    bool startupEncoderUnavailable = false;
    bool qsvSurfaceMappingLogged = false;
    uint32_t qsvSurfaceMappingFailures = 0;
    bool hdrPacketMetadataLogged = false;
    std::atomic<bool> discardOutputRequested{false};
    std::atomic<bool> outputPublished{false};
    std::atomic<uint32_t> muxOutputErrorCount{0};
    std::atomic<uint32_t> hdrMetadataDropCount{0};
    std::atomic<bool> cfrCoverageIncomplete{false};
    std::atomic<bool> lastStopFinalizeTimedOut{false};
    std::atomic<bool> sourceContractChanged{false};
    std::atomic<bool> outputSpoolDegraded{false};
    bool liveOutput = false;
    // Replay standby: encode into the replay ring only. No output file is
    // reserved, opened or published; the null muxer keeps the stream layout.
    bool replayOnly = false;
    bool replayBufferEnabled = false;
    ce::mux::ReplayRingBuffer replayBuffer;
    std::atomic<bool> liveOutputFailed{false};
    std::atomic<bool> outputIoAbort{false};
    std::atomic<uint64_t> outputIoDeadlineMs{0};
    std::atomic<uint64_t> lastDiskSpaceCheckMs{0};
    std::mutex outputIoCancelMutex;
    HANDLE outputIoThread = nullptr;
    size_t liveQueueLimitBytes = 1024 * 1024;

    std::string colorConversion = "d3d11";
    std::atomic<int64_t> startPts{-1};
    VideoConfig savedConfig;
    int width, height;
    int inputWidth = 0;
    int inputHeight = 0;
    int outputWidth = 0;
    int outputHeight = 0;
    bool scalingEnabled = false;
    bool captureCursor = true;
    std::atomic<bool> cursorCompositionSuppressed{false};
    int gpuPriority = 0;
    int currentGpuThreadPriority = 0;
    uint64_t gpuPriorityPressureSinceMs = 0;
    uint64_t gpuPriorityHealthySinceMs = 0;
    std::unique_ptr<CursorRenderer> cursorRenderer;
    WebcamCapture* webcam = nullptr;
    int webcamSizePercent = 25;
    int webcamCorner = 0;
    bool webcamMirror = true;
    WebcamRenderer webcamRenderer;
    std::string outputFilename;
    ce::capture_output::ReservedCaptureOutput outputReservation;
    ce::mux::ResilientOutputSink outputSink;

    AudioConfig savedAudioConfig;
    AVCodecContext* savedAudioCodecCtx = nullptr;
    int audioStreamIndex = -1;

    struct AudioStreamContext {
        AudioConfig config;
        AVCodecContext* codecCtx = nullptr;
        int streamIndex = -1;
        int track = 0;
    };
    std::vector<AudioStreamContext> audioContexts;

    int64_t nextOutputTime_ms = -1;
    int64_t outputFrameCount = 0;
    int64_t inputFrameCount = 0;
    int64_t skippedFrameCount = 0;
    int64_t duplicatedFrameCount = 0;
    int64_t overlayAwareRepeatRenderCount = 0;
    ce::capture_policy::CfrDynamicOverlayRepeatState dynamicOverlayRepeatState{};
    ce::media::Av1RepeatOverlayState lastSubmittedRepeatOverlayState{};

    ID3D11Texture2D* cachedSharedTextures[SHARED_TEXTURE_SLOT_COUNT] = {};
    HANDLE cachedTextureHandles[SHARED_TEXTURE_SLOT_COUNT] = {};
    uint32_t cachedTransportGeneration = 0;
    HANDLE cachedFenceHandle = nullptr;
    ID3D11Fence* cachedD3D11Fence = nullptr;
    static constexpr DWORD kSourceReadTeardownTimeoutMs = 2000;
    ID3D11Query* sourceReadQuery = nullptr;
    ID3D11Device* sourceReadQueryDevice = nullptr;
    std::deque<ce::media::SourceReadMarker> outstandingSourceReads;
    uint64_t pendingSourceReadSequence = 0;
    bool sourceReadMarkerLogged = false;
    bool PrepareSourceReadCompletion();
    void SignalSourceReadCompletion();
    void PollSourceReadCompletion();
    void ReleaseSourceReadQueries();
    ce::frame_fence::RemovedTransport removedFrameTransport;
    uint32_t cachedSourcePid = 0;

    ce::media::ExportedTextureViews exportedTextureViews;

    ce::RecordingMemory& pSharedMem;

    std::atomic<uint64_t> lastEncoderOverloadTickMs{0};
    std::atomic<uint64_t> lastMuxOverloadTickMs{0};
    std::atomic<int64_t> encodedDurationUs{0};
    std::atomic<uint32_t> currentQueuePackets{0};
    std::atomic<uint32_t> peakQueueBytes{0};
    std::atomic<uint32_t> peakQueuePackets{0};
    std::atomic<uint32_t> muxBackpressureCount{0};
    std::atomic<uint32_t> muxBackpressureWaitUs{0};
    std::atomic<uint32_t> muxBackpressureMaxWaitUs{0};
    struct MuxPressureWindow {
        ce::mux::MuxWriterWindowRates rates;
        uint64_t windowMs = 0;
        uint32_t maxWriteUs = 0;
    };
    ce::mux::MuxQueuePressureTracker muxQueuePressure;
    uint64_t muxEnqueuedBytesTotal = 0;
    uint64_t muxPressureWindowStartMs = 0;
    uint64_t muxPressureWindowEnqueuedBytes = 0;
    uint64_t muxPressureWindowWrittenBytes = 0;
    uint64_t muxPressureWindowBusyUs = 0;
    std::atomic<uint64_t> muxEnqueuedPayloadBytes{0};
    ce::mux::MuxWriterActivityTracker muxWriterActivity;
    uint64_t lastSlowMuxWriteLogMs = 0;
    uint32_t suppressedSlowMuxWrites = 0;
    std::atomic<uint32_t> packetDurationClampCount{0};
    std::atomic<uint32_t> negativePtsCount{0};
    std::atomic<uint32_t> nonMonotonicPtsCount{0};
    std::vector<ce::mux::PacketTimelineStats> writtenPacketTimelines;
    int64_t lastQueuedVideoPts = AV_NOPTS_VALUE;
    AVPacket* pendingVfrPacket = nullptr;
    int audioWriteLogCount = 0;
    std::atomic<int64_t> lastMuxerVideoPtsUs{0};

    int encodeFrameCounter = 0;
    int64_t lastAssignedVideoPts = -1;
    std::atomic<int64_t>& lastEncodeTimeUs;
    std::atomic<int64_t>& lastFenceWaitUs;
    // Capacity guard accounting: mean encode time and the preset this output
    // opened with feed the cache that informs the next recording's preset.
    uint64_t capacityEncodeUsTotal = 0;
    uint32_t capacityEncodeSamples = 0;
    std::string lastOpenedPreset;
    std::unordered_map<int64_t, int64_t> encoderSubmitQpcByPts;
    uint64_t encoderSendAccumUs = 0;
    uint64_t encoderSendCalls = 0;
    uint64_t encoderReceiveAccumUs = 0;
    uint64_t encoderReceiveCalls = 0;
    uint64_t encoderPacketLatencyAccumUs = 0;
    uint64_t encoderPacketLatencySamples = 0;
    uint32_t encoderPacketLatencyMaxUs = 0;
    uint32_t encoderEagainDrainCount = 0;
    uint64_t encoderTimingLastLogTick = 0;
    uint64_t encoderInFlightPeak = 0;
    int64_t encoderPipelineInFlight = 0;
    std::atomic<uint64_t> encoderFramesSubmitted{0};
    std::atomic<uint64_t> encoderPacketsReceived{0};
    ce::media::gpu_stage::Monitor gpuStageMonitor;
    std::atomic<bool> lastFrameDeferred{false};
    HANDLE fenceEvent = nullptr;

    ID3D11Texture2D* repeatFrameTexture = nullptr;
    ID3D11Texture2D* stagedRepeatFrameTexture = nullptr;
    ID3D11Texture2D* stagedRepeatFrameSource = nullptr;
    ID3D11Texture2D* repeatFrameCachedFromStage = nullptr;
    ID3D11Texture2D* repeatSourceFrameTexture = nullptr;
    ID3D11Texture2D* pendingRepeatSourceFrameTexture = nullptr;
    bool pendingRepeatSourceFrameValid = false;
    bool repeatSourceNeedsOverlayRecompose = false;
    uint32_t repeatSourceFrameWidth = 0;
    uint32_t repeatSourceFrameHeight = 0;
    bool repeatSourceFrameIsHDR = false;
    int repeatSourceCaptureOriginX = 0;
    int repeatSourceCaptureOriginY = 0;
    bool repeatSourceCacheFailureLogged = false;
    bool repeatSourceRenderTargetFallbackLogged = false;
    bool repeatOverlayRecomposeFallbackLogged = false;
    bool repeatSourceCacheKeyedMutexLogged = false;
    uint64_t repeatSourceCacheKeyedAcquireFailCount = 0;

    bool CacheRepeatSourceFrameTexture(ID3D11Texture2D* sourceTexture, uint32_t frameWidth, uint32_t frameHeight,
                                       bool isHDR, int captureOriginX, int captureOriginY,
                                       bool acquireKeyedMutex = true);
    bool StageRepeatSourceFrameTexture(ID3D11Texture2D* sourceTexture);
    void CommitStagedRepeatSourceFrameTexture(uint32_t frameWidth, uint32_t frameHeight, bool isHDR,
                                              int captureOriginX, int captureOriginY);
    void DiscardStagedRepeatSourceFrameTexture();
    void InvalidateRepeatSourceFrameTexture();
    bool PopulateD3D11FrameFromRepeatSource(AVFrame* d3d11Frame);

    int64_t lastLogFrameCount = 0;
    bool needsCounterReset = true;
    bool forceKeyframeOnResume = false;
    std::string autoEncoderFallbackNote;
    int64_t qpcFrequency = 0;

    int audioPacketCount = 0;
    int videoPacketCount = 0;
    int vidDebugCount = 0;
    int asyncWriteErrorCount = 0;

    EncoderPacketStats packetStats;

    struct CachedHdrP010OutputViews {
        ID3D11Texture2D* texture = nullptr;
        UINT arraySlice = 0;
        ID3D11RenderTargetView1* lumaView = nullptr;
        ID3D11RenderTargetView1* chromaView = nullptr;
    };
    std::vector<CachedHdrP010OutputViews> hdrP010OutputViewCache;

    ID3D11Texture2D* bgraStagingTexture = nullptr;
    ID3D11Texture2D* shmemUploadTexture = nullptr;

    bool videoProcessorInit = false;

    ID3D11VertexShader* swapRBShaderVS = nullptr;
    ID3D11PixelShader* swapRBShaderPS = nullptr;
    ID3D11PixelShader* hdrP010LumaPS = nullptr;
    ID3D11PixelShader* hdrP010ChromaPS = nullptr;
    ID3D11PixelShader* sdrYuvLumaPS = nullptr;
    ID3D11PixelShader* sdrYuvChromaPS = nullptr;
    bool sdrYuvShaderLogged = false;
    ce::video_scale::FrameScaler frameScaler;
    SampleableSourceCopy sampleableSourceCopy;
    ce::log_meter::ChangeGate shaderRouteRefusalLog{30000};
    ID3D11SamplerState* swapRBSampler = nullptr;
    ID3D11SamplerState* hdrP010Sampler = nullptr;
    ID3D11Buffer* swapRBShaderCB = nullptr;
    ID3D11Texture2D* swapRBTexture = nullptr;
    ID3D11RenderTargetView* swapRBTextureRTV = nullptr;
    uint32_t swapRBTexWidth = 0;
    uint32_t swapRBTexHeight = 0;
    uint32_t lockedGeometryWidth = 0;
    uint32_t lockedGeometryHeight = 0;
    ID3D11Texture2D* geometryFitTexture = nullptr;
    ID3D11RenderTargetView* geometryFitRTV = nullptr;
    DXGI_FORMAT geometryFitFormat = DXGI_FORMAT_UNKNOWN;
    uint32_t lastFittedSourceWidth = 0;
    uint32_t lastFittedSourceHeight = 0;
    ID3D11Texture2D* rgb10IntermediateTexture = nullptr;
    ID3D11RenderTargetView* rgb10IntermediateRTV = nullptr;
    uint32_t rgb10IntermediateWidth = 0;
    uint32_t rgb10IntermediateHeight = 0;
    bool swapRBShaderCreated = false;

    bool vpFirstCallLogged = false;
    bool hdrP010DirectLogged = false;
    bool hdrToSdrLogged = false;
    HMONITOR sdrWhiteMonitor = nullptr;
    float sdrWhiteNits = 203.0f;

    bool use10BitPipeline = false;

    using CursorSourceRestore = OverlaySourceRestore;
    using FaceCameraSourceRestore = OverlaySourceRestore;
    ID3D11Texture2D* cursorRestoreTexture = nullptr;
    ID3D11Texture2D* cursorCompositeTexture = nullptr;
    bool cursorPrecompositionLogged = false;
    bool cursorFullCopyFallbackLogged = false;
    uint32_t cursorPrecompositionFailureLogs = 0;
    ce::cursor::CaptureState cursorCaptureState;
    ce::cursor::CaptureState rawCursorCaptureState;
    bool geometryFitActive = false;
    int32_t geometryFitX = 0;
    int32_t geometryFitY = 0;
    int32_t geometryFitW = 0;
    int32_t geometryFitH = 0;
    uint32_t geometryFitSourceWidth = 0;
    uint32_t geometryFitSourceHeight = 0;
    void ApplyGeometryFitToCursorState();
    RetainedYuvOverlays retainedYuv;
    bool UnpackRetainedP010(ID3D11Texture2D* input, ID3D11Texture2D* output, UINT outputSlice, UINT slotWidth,
                            UINT slotHeight);
    bool ConvertRetainedYuvFrame(ID3D11Texture2D* input, AVFrame* outputFrame, bool overlayCursor, int captureOriginX,
                                 int captureOriginY, uint64_t keyedMutexAcquireKey);
    void LogRetainedYuvLayerFailure(const char* overlay, const RECT& rect);
    void CleanupRetainedYuvResources();

    bool PrepareVideoProcessorCursorInput(ID3D11Texture2D* source, bool overlayCursor, CursorSourceRestore* restore,
                                          ID3D11Texture2D** preparedSource);
    void CleanupCursorCompositionResources();
    bool ConfigureAndOpenCodec();
    AVFrame* PrepareEncoderInputFrame(AVFrame* d3d11Frame);
    bool ShouldEncodeHdrOutput() const;
    void UpdateSdrWhiteLevelForCaptureArea(int captureOriginX, int captureOriginY, UINT captureWidth,
                                           UINT captureHeight);
    bool ShouldUse10BitOutput(bool input10Bit) const;
    bool ShouldUse10BitOutput() const;

    void CleanupResources();

    bool InitVideoProcessor();
    void CleanupVideoProcessor();
    AVPixelFormat GetActiveD3D11SwFormat() const;
    bool PrepareD3D11TextureForEncode(ID3D11Texture2D* srcTexture, ID3D11Texture2D* dstTexture, bool overlayCursor,
                                      int captureOriginX = 0, int captureOriginY = 0,
                                      bool allowCursorHandleVisibilityFallback = false,
                                      uint64_t keyedMutexAcquireKey = 0);
    bool ConvertBGRAtoNV12(ID3D11Texture2D* bgraTexture, AVFrame* outputFrame, bool overlayCursor = false,
                           bool allowDirectInputView = true, int captureOriginX = 0, int captureOriginY = 0,
                           uint64_t keyedMutexAcquireKey = 0);
    bool CacheRepeatFrameTexture(ID3D11Texture2D* sourceTexture);
    bool EnsureRepeatCacheTexture(ID3D11Texture2D*& texture, ID3D11Texture2D* sourceTexture);
    bool StageRepeatFrameTexture(ID3D11Texture2D* convertedFrame);
    void EndRepeatFrameStage();
    void ReleaseStagedRepeatFrameTexture();
    struct RepeatFrameStageScope {
        VideoEncoder* encoder;
        ~RepeatFrameStageScope() { encoder->EndRepeatFrameStage(); }
    };
    bool EnsureSwapRBShader();
    ce::video_color::RgbYuvDrawKernels ConversionDrawKernels() const;
    bool FitSourceToLockedGeometry(ID3D11Texture2D* source, ID3D11Texture2D** fitted);
    void ReleaseGeometryFitResources();
    void RequestStopForSourceContractChange(const char* reason, bool sourceIsHdr, bool sourceIs10Bit);
    CachedHdrP010OutputViews* GetYuvPlaneOutputViews(ID3D11Texture2D* output, UINT outputArraySlice,
                                                     const char* logPrefix);
    bool ConvertRgbWithShaders(ID3D11Texture2D* source, ID3D11Texture2D* output, UINT outputArraySlice,
                               bool outputIsHDR);
    ID3D11Texture2D* RenderFullscreenCopy(ID3D11Texture2D* input, uint32_t w, uint32_t h, DXGI_FORMAT inputSrvFormat,
                                          DXGI_FORMAT outputFormat, ID3D11Texture2D*& cachedTexture,
                                          ID3D11RenderTargetView*& cachedRTV, uint32_t& cachedWidth,
                                          uint32_t& cachedHeight, const char* logPrefix,
                                          ce::video_format::RgbColorTransform colorTransform =
                                              ce::video_format::RgbColorTransform::kNone,
                                          float toneMapSdrWhiteNits = 203.0f);
    ID3D11Texture2D* SwapRBChannels(ID3D11Texture2D* input, uint32_t w, uint32_t h);

    std::thread writerThread;
    std::future<void> writerFinished;
    std::queue<AVPacket*> packetQueue;
    std::mutex queueMutex;
    std::condition_variable queueCV;
    std::atomic<bool> writerRunning = false;
    std::atomic<bool> writerFinalizeTimedOut = false;
    std::atomic<uint32_t> writerFinalizePhase = 0;
    std::atomic<uint64_t> writerProgressCount = 0;
    std::atomic<bool> writerFinalizeSlowWarningLogged = false;
    std::atomic<size_t> currentQueueBytes = 0;

    const size_t MAX_QUEUE_BYTES = 512 * 1024 * 1024;

    void AsyncWriteLoop();
    void PublishRuntimeState();
    void ResetMuxQueuePressure();
    MuxPressureWindow TakeMuxPressureWindowLocked(uint64_t nowMs);
    void LogMuxQueuePressure(const ce::mux::MuxQueuePressureUpdate& update, const MuxPressureWindow& window,
                             size_t queuedBytes, uint32_t queuedPackets, size_t limitBytes);
    void ObserveMuxWrite(size_t packetBytes, uint64_t writeUs);
};
