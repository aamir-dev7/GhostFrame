#include "mediaengine_internal.h"

void MediaEngine::SyncAudioToFirstVideoFrame(int64_t startQpcMs,  int64_t startQpc100ns,  bool preservePendingPackets) {

        audioSyncPending.store(true, std::memory_order_release);
        audioResetPreservePackets.store(preservePendingPackets, std::memory_order_release);
        recordingStartSystemQPCMs.store(startQpcMs, std::memory_order_release);
        recordingStartSystemQpc100ns.store(startQpc100ns, std::memory_order_release);
        const uint64_t generation = audioResetRequestedGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
        DLL_Log(
            "[A/V START] Shared startup reset issued: generation=%llu startMs=%lld startQpc100ns=%lld "
            "sources=%zu preservePending=%d worker=%d",
            static_cast<unsigned long long>(generation), startQpcMs, startQpc100ns, audioSources.size(),
            preservePendingPackets ? 1 : 0, audioRunning.load(std::memory_order_acquire) ? 1 : 0);
        audioDrainCv.notify_all();

        bool resetAppliedByWorker = false;
        if (audioRunning.load(std::memory_order_acquire)) {
            std::unique_lock<std::mutex> lock(audioDrainMutex);
            audioDrainCv.wait(lock, [this, generation]() {
                return audioResetAcknowledgedGeneration.load(std::memory_order_acquire) >= generation ||
                       !audioRunning.load(std::memory_order_acquire);
            });
            resetAppliedByWorker = audioResetAcknowledgedGeneration.load(std::memory_order_acquire) >= generation;
        }
        if (!resetAppliedByWorker) {
            ApplyAudioTimelineReset(generation, startQpcMs, preservePendingPackets);
            audioResetAcknowledgedGeneration.store(generation, std::memory_order_release);
        }

        ResetAudioPullStateForRecording();
        audioResetCommittedGeneration.store(generation, std::memory_order_release);
        audioSyncPending.store(false, std::memory_order_release);
        preservePendingStartupAudioPackets.store(false, std::memory_order_release);
        audioDrainCv.notify_all();
        DLL_Log("[A/V START] Shared startup reset committed: generation=%llu routeAcks=%zu encoderAndPullState=ready",
                static_cast<unsigned long long>(generation), audioSources.size());

}

void MediaEngine::StartWebcamFromConfig() {
    if (videoEnc)
        videoEnc->SetWebcam(nullptr, 0, 0, false);
    if (webcam) {
        webcam->Stop();
        webcam.reset();
    }
    if (!config.webcamEnabled)
        return;
    webcam = std::make_unique<WebcamCapture>();
    // The shared device has D3D11 multithread protection enabled, which the
    // Media Foundation callback thread needs while it copies on the same
    // immediate context the encoder uses.
    ID3D11Device* device = instance.GetSharedDevice();
    if (webcam->Start(device, config.webcamDevice)) {
        DLL_Log("[Webcam] Capture ready from '%s'", webcam->DeviceName().c_str());
        if (videoEnc)
            videoEnc->SetWebcam(webcam.get(), config.webcamSizePercent, config.webcamCorner, config.webcamMirror);
    } else {
        DLL_Log("[Webcam] Could not start camera capture: %s", webcam->LastError().c_str());
    }
}

bool MediaEngine::Init(const AppConfig* config) {
        std::lock_guard<std::recursive_mutex> lock(muxMutex);
        DLL_Log("MediaEngine::Init starting");

        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        qpcFreq = f.QuadPart;
        DLL_Log("MediaEngine: Trusted QPC Frequency: %lld", qpcFreq);

        this->config = *config;
        trackAudioFormats = ResolveTrackAudioFormats(*config);
        DLL_Log("[AVSyncAuto] engine_config: resolvedRenderLatencyMs=%.3f confidence=%s reason=%s usedAudioProbe=%d",
                static_cast<double>(this->config.avSyncResolvedRenderLatencyMs), this->config.avSyncConfidence.c_str(),
                this->config.avSyncReason.c_str(), this->config.avSyncUsedAudioProbe ? 1 : 0);

        if (audioOnly) {
            DLL_Log("MediaEngine::Init audio-only mode - skipping VideoEncoder");
            videoEnc = nullptr;
            InitAudioOnlyMuxer(config);
        } else {
            DLL_Log("MediaEngine::Init creating VideoEncoder");
            videoEnc = std::make_unique<VideoEncoder>(instance);
            DLL_Log("MediaEngine::Init calling VideoEncoder::Init");
            bool vRes = videoEnc->Init(config->video, 0, 0, config->video.fps,
                                       [this](AVPacket* pkt) { this->WritePacket(pkt); });
            if (!vRes) {
                DLL_Log("MediaEngine::Init VideoEncoder init failed");
                return false;
            }
            videoEnc->ConfigureReplayBuffer(config->replay.enabled, config->replay.durationSeconds,
                                            config->replay.maxMemoryMb);
            if (instance.sharedDevice) {
                videoEnc->PrewarmStartupAutoEncoder();
            } else {
                videoEnc->PublishEncoderSelectionState();
            }
            StartWebcamFromConfig();
            DLL_Log("MediaEngine::Init VideoEncoder initialized OK");
        }

        DLL_Log("MediaEngine::Init audio sources count=%d", (int)config->audioSources.size());

        std::map<int, AudioEncoder*> trackToEncoder;
        std::set<std::string> seenAppAudioTrackKeys;

        for (size_t i = 0; i < config->audioSources.size(); i++) {
            const AudioConfig& audioConfig = config->audioSources[i];
            if (!audioConfig.enabled) {
                DLL_Log("MediaEngine::Init audio source %zu disabled", i);
                continue;
            }

            DLL_Log(
                "MediaEngine::Init setting up audio source %zu (type=%d device=%s "
                "process=%s)",
                i, (int)audioConfig.sourceType, audioConfig.device.empty() ? "default" : audioConfig.device.c_str(),
                audioConfig.processName.empty() ? "N/A" : audioConfig.processName.c_str());

            std::vector<int> targetTracks = audioConfig.tracks;
            if (targetTracks.empty()) {
                targetTracks.push_back((int)(i + 1));
            }

            DLL_Log("MediaEngine::Init Audio source %zu targets %zu tracks", i, targetTracks.size());

            for (int track : targetTracks) {
                if (audioConfig.sourceType == AudioConfig::AppAudio) {
                    const std::string appKey = AppAudioTrackKey(audioConfig, track);
                    if (!seenAppAudioTrackKeys.insert(appKey).second) {
                        DLL_Log(
                            "MediaEngine::Init WARNING: duplicate app-audio source (process='%s' processId=%lu) "
                            "already targets track %d - skipping duplicate capture to avoid comb-filter artifacts",
                            audioConfig.processName.empty() ? "<pid>" : audioConfig.processName.c_str(),
                            (unsigned long)audioConfig.processId, track);
                        continue;
                    }
                }
                TrackAudioFormat trackFormat = GetTrackAudioFormat(track);
                AudioConfig resolvedAudioConfig = audioConfig;
                resolvedAudioConfig.outputChannels = audioConfig.downmix ? 2 : trackFormat.channels;
                resolvedAudioConfig.outputChannelMask =
                    audioConfig.downmix ? DefaultChannelMaskForChannels(2) : trackFormat.channelMask;
                AudioEncoder* encoderForTrack = nullptr;
                auto it = trackToEncoder.find(track);
                if (it != trackToEncoder.end()) {
                    encoderForTrack = it->second;
                    DLL_Log("MediaEngine::Init Audio source %zu reusing encoder for track %d", i, track);
                } else {
                    auto newEncoder = std::make_unique<AudioEncoder>();
                    bool aRes =
                        newEncoder->Init(resolvedAudioConfig, [this](AVPacket* pkt) { this->WritePacket(pkt); });

                    if (!aRes) {
                        DLL_Log("MediaEngine::Init Audio encoder for track %d failed", track);
                        continue;
                    }

                    if (!audioOnly) {
                        videoEnc->AddAudioContext(resolvedAudioConfig, newEncoder->GetCodecContext(), track);
                    }

                    encoderForTrack = newEncoder.get();
                    trackToEncoder[track] = encoderForTrack;

                    AudioSource source;
                    source.config = resolvedAudioConfig;
                    source.gain = resolvedAudioConfig.muted
                                      ? 0.0f
                                      : static_cast<float>(resolvedAudioConfig.volume) / 100.0f;
                    source.track = track;
                    source.configuredSourceIndex = i;
                    source.sourceType = audioConfig.sourceType;
                    source.mixChannels =
                        resolvedAudioConfig.outputChannels > 0 ? resolvedAudioConfig.outputChannels : 2;
                    source.mixChannelMask = resolvedAudioConfig.outputChannelMask != 0
                                                ? resolvedAudioConfig.outputChannelMask
                                                : DefaultChannelMaskForChannels(source.mixChannels);
                    source.encoder = std::move(newEncoder);
                    source.sharedEncoderPtr = source.encoder.get();

                    source.encoder->SetVideoTimeGetter([this]() { return GetVideoElapsedMs(); });

                    if (audioConfig.sourceType == AudioConfig::AppAudio) {
                        source.appCapture = std::make_unique<ProcessLoopbackCapture>(instance.roleHostPath);
                        source.appCapture->SetRequestedFormat(48000, source.mixChannels, source.mixChannelMask);
                    } else {
                        source.capture = std::make_unique<AudioCapture>();
                    }

                    InitAudioSourceBuffers(source, audioConfig, i);
                    if (resolvedAudioConfig.sourceType == AudioConfig::Microphone &&
                        resolvedAudioConfig.noiseSuppression) {
                        auto suppressor = std::make_unique<MicNoiseSuppressor>();
                        const int nsChannels =
                            resolvedAudioConfig.outputChannels > 0 ? resolvedAudioConfig.outputChannels : 2;
                        if (suppressor->Configure(nsChannels)) {
                            source.noiseSuppressor = std::move(suppressor);
                        } else {
                            DLL_Log("[MicNS] Noise suppression unavailable for track %d; using the raw microphone",
                                    track);
                        }
                    }

                    DLL_Log(
                        "MediaEngine::Init Created new encoder for track %d (source "
                        "%zu, type=%d)",
                        track, i, (int)audioConfig.sourceType);
                    audioSources.push_back(std::move(source));
                }

                if (it != trackToEncoder.end()) {
                    AudioSource source;
                    source.config = audioConfig;
                    source.config = resolvedAudioConfig;
                    source.gain = resolvedAudioConfig.muted
                                      ? 0.0f
                                      : static_cast<float>(resolvedAudioConfig.volume) / 100.0f;
                    source.track = track;
                    source.configuredSourceIndex = i;
                    source.sourceType = audioConfig.sourceType;
                    source.mixChannels =
                        resolvedAudioConfig.outputChannels > 0 ? resolvedAudioConfig.outputChannels : 2;
                    source.mixChannelMask = resolvedAudioConfig.outputChannelMask != 0
                                                ? resolvedAudioConfig.outputChannelMask
                                                : DefaultChannelMaskForChannels(source.mixChannels);
                    source.encoder = nullptr;
                    source.sharedEncoderPtr = encoderForTrack;

                    if (audioConfig.sourceType == AudioConfig::AppAudio) {
                        source.appCapture = std::make_unique<ProcessLoopbackCapture>(instance.roleHostPath);
                        source.appCapture->SetRequestedFormat(48000, source.mixChannels, source.mixChannelMask);
                    } else {
                        source.capture = std::make_unique<AudioCapture>();
                    }

                    InitAudioSourceBuffers(source, audioConfig, i);
                    if (resolvedAudioConfig.sourceType == AudioConfig::Microphone &&
                        resolvedAudioConfig.noiseSuppression) {
                        auto suppressor = std::make_unique<MicNoiseSuppressor>();
                        const int nsChannels =
                            resolvedAudioConfig.outputChannels > 0 ? resolvedAudioConfig.outputChannels : 2;
                        if (suppressor->Configure(nsChannels)) {
                            source.noiseSuppressor = std::move(suppressor);
                        } else {
                            DLL_Log("[MicNS] Noise suppression unavailable for track %d; using the raw microphone",
                                    track);
                        }
                    }

                    DLL_Log(
                        "MediaEngine::Init Audio source %zu shares encoder for track "
                        "%d (type=%d)",
                        i, track, (int)audioConfig.sourceType);
                    audioSources.push_back(std::move(source));
                }
            }
        }

        CoalesceCaptureRoutes();

        DLL_Log("MediaEngine::Init complete. Audio sources: %zu, unique tracks: %zu", audioSources.size(),
                trackToEncoder.size());

        if (audioOnly && audioOnlyFmtCtx) {
            for (auto& kv : trackToEncoder) {
                int track = kv.first;
                AudioEncoder* enc = kv.second;
                AVStream* stream = avformat_new_stream(audioOnlyFmtCtx, enc->GetCodecContext()->codec);

                if (stream) {
                    stream->id = track;
                    stream->time_base = enc->GetCodecContext()->time_base;
                    stream->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
                    avcodec_parameters_from_context(stream->codecpar, enc->GetCodecContext());
                    DLL_Log("MediaEngine: Created audio-only muxer stream for track %d (stream idx %d)", track,
                            stream->index);
                }
            }
        }

        return true;

}
