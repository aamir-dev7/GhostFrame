#include "audio_encoder_internal.h"

#include "audio_fault_accounting.h"

AudioEncoder::EncodeResult AudioEncoder::EncodeSamples(const uint8_t* data, int sizeBytes, int channels, int sampleRate,
                                                       int bitsPerSample, int validBitsPerSample, int blockAlign,
                                                       bool isFloat, int64_t timestamp) {
    return EncodeSamples(data, sizeBytes, channels, sampleRate, bitsPerSample, validBitsPerSample, blockAlign, isFloat,
                         0, timestamp);
}

AudioEncoder::EncodeResult AudioEncoder::EncodeSamples(const uint8_t* data, int sizeBytes, int channels, int sampleRate,
                                                       int bitsPerSample, int validBitsPerSample, int blockAlign,
                                                       bool isFloat, uint32_t channelMask, int64_t timestamp) {
    EncodeResult result;
    int64_t submittedBefore = samplesCount;
    if (!initDone && !savedConfig.codec.empty()) {
        DLL_Log("[AudioEnc] Attempting reinit after previous failure");
        if (!Init(savedConfig, onPacket)) {
            DLL_Log("[AudioEnc] Reinit failed, cannot encode");
            result.failed = true;
            return result;
        }
    }

    if (!initDone || !codecCtx || !data || sizeBytes <= 0) {
        result.failed = true;
        return result;
    }

    submittedBefore = samplesCount;

    if (recordingStartUs < 0) {
        return result;
    }

    int64_t timestampUs = timestamp * 1000;
    if (recordingEndUs > 0 && timestampUs > recordingEndUs) {
        result.trimmedSamples = ce::audio::ComputeOutputRateChunkSamples(blockAlign > 0 ? sizeBytes / blockAlign : 0,
                                                                         sampleRate, codecCtx->sample_rate);
        return result;
    }

    AudioResampler::InputFormat inputFmt;
    inputFmt.channels = channels;
    inputFmt.sampleRate = sampleRate;
    inputFmt.bitsPerSample = bitsPerSample;
    inputFmt.validBitsPerSample = validBitsPerSample;
    inputFmt.isFloat = isFloat;
    inputFmt.blockAlign = blockAlign;
    inputFmt.channelMask = channelMask;

    bool needsInit = !resampler || !resampler->IsReady();
    if (!needsInit) {
        needsInit =
            (currentInputFormat.channels != inputFmt.channels || currentInputFormat.sampleRate != inputFmt.sampleRate ||
             currentInputFormat.bitsPerSample != inputFmt.bitsPerSample ||
             currentInputFormat.validBitsPerSample != inputFmt.validBitsPerSample ||
             currentInputFormat.isFloat != inputFmt.isFloat || currentInputFormat.channelMask != inputFmt.channelMask);
    }

    if (needsInit) {
        if (!resampler) {
            resampler = std::make_unique<AudioResampler>();
        }

        AudioResampler::OutputFormat outputFmt;
        outputFmt.channels = codecCtx->ch_layout.nb_channels;
        outputFmt.sampleRate = codecCtx->sample_rate;
        outputFmt.sampleFmt = codecCtx->sample_fmt;
        outputFmt.channelMask = outputChannelMask;

        if (!resampler->Init(inputFmt, outputFmt)) {
            DLL_Log("[AudioEnc] Failed to init resampler");
            result.failed = true;
            const int64_t inputSamples = blockAlign > 0 ? sizeBytes / blockAlign : 0;
            PlaceRefusedChunkHole(
                ce::audio::ComputeOutputRateChunkSamples(inputSamples, sampleRate, codecCtx->sample_rate), result);
            return result;
        }

        currentInputFormat = inputFmt;
        DLL_Log("[AudioEnc] Resampler initialized: %dHz %dch mask=0x%x %s%d -> %dHz %dch mask=0x%x fmt=%d", sampleRate,
                channels, channelMask, isFloat ? "float" : "int", bitsPerSample, codecCtx->sample_rate,
                outputFmt.channels, outputFmt.channelMask, (int)outputFmt.sampleFmt);
    }

    uint8_t** resampledData = nullptr;
    int convertedSamples = 0;

    if (!resampler->Process(data, sizeBytes, &resampledData, &convertedSamples)) {
        DLL_Log("[AudioEnc] Resample failed");
        result.failed = true;
        const int64_t inputSamples = blockAlign > 0 ? sizeBytes / blockAlign : 0;
        PlaceRefusedChunkHole(
            ce::audio::ComputeOutputRateChunkSamples(inputSamples, sampleRate, codecCtx->sample_rate), result);
        return result;
    }

    if (convertedSamples <= 0) {
        AudioResampler::FreeOutputBuffer(resampledData);
        return result;
    }

    if (codecCtx->sample_rate <= 0) {
        DLL_Log("[AudioEnc] ERROR: sample_rate=%d, codec context invalid, skipping encode", codecCtx->sample_rate);
        AudioResampler::FreeOutputBuffer(resampledData);
        result.failed = true;
        return result;
    }
    int currentFifoSize = av_audio_fifo_size(audioFifo);
    int samplesToWrite = convertedSamples;

    const int64_t allowedSamples = SamplesAllowedBeforeRecordingEnd();
    if (allowedSamples >= 0) {
        const int64_t maxSamples =
            ce::audio::ComputeDurationUsToSamples(recordingEndUs - recordingStartUs, codecCtx->sample_rate);
        if (allowedSamples <= 0) {
            if (endDropLogCount++ < 5) {
                DLL_Log(
                    "[AudioEnc] End boundary reached: dropping %d samples before FIFO write "
                    "(encoded=%lld fifo=%d max=%lld)",
                    convertedSamples, (long long)samplesCount, currentFifoSize, (long long)maxSamples);
            }
            AudioResampler::FreeOutputBuffer(resampledData);
            result.trimmedSamples = convertedSamples;
            return result;
        }
        if (samplesToWrite > allowedSamples) {
            DLL_Log(
                "[AudioEnc] Clamping audio write at recording end: write=%d -> %lld "
                "(encoded=%lld fifo=%d max=%lld)",
                samplesToWrite, (long long)allowedSamples, (long long)samplesCount, currentFifoSize,
                (long long)maxSamples);
            samplesToWrite = static_cast<int>(std::min<int64_t>(allowedSamples, INT_MAX));
            result.trimmedSamples = convertedSamples - samplesToWrite;
        }
    }

    if (av_audio_fifo_space(audioFifo) < samplesToWrite) {
        const int reallocRet = av_audio_fifo_realloc(audioFifo, currentFifoSize + samplesToWrite);
        if (reallocRet < 0) {
            char errbuf[256];
            av_strerror(reallocRet, errbuf, sizeof(errbuf));
            DLL_Log("[AudioEnc] FIFO realloc to %d samples failed: %s; refusing batch", currentFifoSize + samplesToWrite,
                    errbuf);
            AudioResampler::FreeOutputBuffer(resampledData);
            result.failed = true;
            AppendSilenceHole(ce::audio::ComputeConsumedChunkHoleSamples(samplesToWrite, 0, true));
            return result;
        }
    }
    int ret = av_audio_fifo_write(audioFifo, (void**)resampledData, samplesToWrite);
    if (ret < samplesToWrite) {
        DLL_Log("[AudioEnc] Failed to write to audio FIFO: wrote %d of %d", ret, samplesToWrite);
        result.failed = true;
        AppendSilenceHole(ce::audio::ComputeConsumedChunkHoleSamples(samplesToWrite, std::max(ret, 0), true));
    }
    result.acceptedSamples = std::max(ret, 0);
    resampledSamplesTotal += result.acceptedSamples;
    totalAcceptedSamples += result.acceptedSamples;

    AudioResampler::FreeOutputBuffer(resampledData);

    if (firstTimestamp < 0 && recordingStartUs >= 0) {
        firstTimestamp = timestamp;
        DLL_Log("[AudioEnc] First audio packet accepted: samples=%lld FIFO=%d PTS=0",
                static_cast<long long>(result.acceptedSamples), av_audio_fifo_size(audioFifo));
    }

    lastPacketTimestampMs = timestamp;

    const int fixedFrameSize = codecCtx->frame_size;
    constexpr int kMaxVariableFrameSamples = 4096;
    const int logFrameSize = fixedFrameSize > 0 ? fixedFrameSize : kMaxVariableFrameSamples;

    if (fifoLogCounter++ % 5000 == 0) {
        int currentSize = av_audio_fifo_size(audioFifo);
        const int currentCapacity = currentSize + av_audio_fifo_space(audioFifo);

        if (currentSize > currentCapacity / 2) {
            DLL_Log("[AudioEnc] WARN: Audio FIFO high: %d/%d samples", currentSize, currentCapacity);
        } else {
            DLL_Log("[AudioEnc] FIFO size=%d, frame_size=%d%s", currentSize, logFrameSize,
                    fixedFrameSize > 0 ? "" : " (variable)");
        }
    }

    while (true) {
        int fifoSamples = av_audio_fifo_size(audioFifo);
        if (fifoSamples <= 0 || (fixedFrameSize > 0 && fifoSamples < fixedFrameSize)) {
            break;
        }

        int frame_size = fixedFrameSize > 0 ? fixedFrameSize : std::min(fifoSamples, kMaxVariableFrameSamples);
        if (frame_size <= 0) {
            break;
        }

        ret = av_frame_make_writable(frame);
        if (ret < 0) {
            DLL_Log("[AudioEnc] Failed to make frame writable: %d", ret);
            result.failed = true;
            result.submittedSamples = samplesCount - submittedBefore;
            return result;
        }

        frame->nb_samples = frame_size;

        ret = av_audio_fifo_read(audioFifo, (void**)frame->data, frame_size);
        if (ret < frame_size) {
            DLL_Log("[AudioEnc] Failed to read from FIFO: got %d, expected %d", ret, frame_size);
            result.failed = true;
            samplesCount += std::max(ret, 0);
            AccountContentHole(std::max(ret, 0));
            result.submittedSamples = samplesCount - submittedBefore;
            return result;
        }

        frame->pts = samplesCount;

        if (frameLogCounter++ < 10) {
            DLL_Log(
                "[AudioEnc] FRAME PTS DEBUG: pts=%lld (%.3f sec) "
                "samplesCount=%lld streamIdx=%d ptsOffset=0",
                (long long)frame->pts, (double)frame->pts / codecCtx->sample_rate, (long long)samplesCount,
                streamIndex);
        }

        bool sent = false;
        constexpr int kMaxSendAttempts = 8;
        for (int attempt = 0; attempt < kMaxSendAttempts; ++attempt) {
            ret = avcodec_send_frame(codecCtx, frame);
            if (ret >= 0) {
                sent = true;
                break;
            }
            if (ret != AVERROR(EAGAIN)) {
                break;
            }
            ReceivePackets();
        }
        if (!sent) {
            char errbuf[256];
            av_strerror(ret, errbuf, sizeof(errbuf));
            DLL_Log("[AudioEnc] avcodec_send_frame failed: %s (code=%d); accounting %d samples as a recorded hole",
                    errbuf, ret, frame_size);
            result.failed = true;
            AccountContentHole(frame_size);
        }
        samplesCount += frame_size;

        const int pktCount = ReceivePackets();

        if (sent && pktCount == 0) {
            noPacketCount++;
            if (noPacketCount == 1 || noPacketCount % 100 == 1) {
                DLL_Log("[AudioEnc] No packets received after send_frame (count=%d, streamIdx=%d, samplesCount=%lld)",
                        noPacketCount, streamIndex, (long long)samplesCount);
            }
        }
    }
    result.submittedSamples = samplesCount - submittedBefore;
    return result;
}

int AudioEncoder::ReceivePackets() {
    int pktCount = 0;
    while (true) {
        AVPacket* pkt = av_packet_alloc();
        const int ret = avcodec_receive_packet(codecCtx, pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            av_packet_free(&pkt);
            break;
        }
        if (ret < 0) {
            char errbuf[256];
            av_strerror(ret, errbuf, sizeof(errbuf));
            DLL_Log("[AudioEnc] avcodec_receive_packet failed: %s", errbuf);
            av_packet_free(&pkt);
            break;
        }

        ApplyPacketDuration(pkt);
        pktCount++;
        if (streamIndex < 0) {
            if (!warnedOnce) {
                DLL_Log("[AudioEnc] Buffering audio packets - stream not yet assigned");
                warnedOnce = true;
            }
            static const size_t MAX_PENDING_PACKETS = 1000;
            if (pendingPackets.size() >= MAX_PENDING_PACKETS) {
                if (!warnedMax) {
                    DLL_Log(
                        "[AudioEnc] WARNING: Pending packet buffer full (%zu), "
                        "dropping oldest packet",
                        MAX_PENDING_PACKETS);
                    warnedMax = true;
                }
                AVPacket* oldest = pendingPackets.front();
                av_packet_free(&oldest);
                pendingPackets.pop_front();
            }
            AVPacket* cloned = av_packet_clone(pkt);
            if (cloned) {
                pendingPackets.push_back(cloned);
            } else {
                DLL_Log("[AudioEnc] ERROR: av_packet_clone failed, dropping packet (size=%d)", pkt->size);
            }
            av_packet_free(&pkt);
            continue;
        }

        pkt->stream_index = streamIndex;
        if (onPacket) {
            onPacket(pkt);
        } else {
            DLL_Log("[AudioEnc] WARNING: onPacket callback is NULL!");
        }
        av_packet_free(&pkt);
    }
    return pktCount;
}

int64_t AudioEncoder::SamplesAllowedBeforeRecordingEnd() const {
    if (!codecCtx || codecCtx->sample_rate <= 0 || recordingEndUs <= 0 || recordingStartUs < 0 ||
        recordingEndUs < recordingStartUs) {
        return -1;
    }
    const int64_t maxSamples =
        ce::audio::ComputeDurationUsToSamples(recordingEndUs - recordingStartUs, codecCtx->sample_rate);
    return ce::audio::ComputeAudioSamplesAllowedBeforeEnd(maxSamples, samplesCount,
                                                          audioFifo ? av_audio_fifo_size(audioFifo) : 0);
}

void AudioEncoder::PlaceRefusedChunkHole(int64_t chunkSamplesAtCodecRate, EncodeResult& result) {
    const int64_t chunkSamples = std::max<int64_t>(0, chunkSamplesAtCodecRate);
    const int64_t allowed = SamplesAllowedBeforeRecordingEnd();
    const int64_t placed = allowed >= 0 ? std::min(chunkSamples, allowed) : chunkSamples;
    result.trimmedSamples = chunkSamples - placed;
    if (result.trimmedSamples > 0) {
        DLL_Log("[AudioEnc] Refused chunk crosses the recording end: placing %lld hole samples, trimming %lld",
                (long long)placed, (long long)result.trimmedSamples);
    }
    AppendSilenceHole(ce::audio::ComputeConsumedChunkHoleSamples(placed, 0, true));
}

void AudioEncoder::AppendSilenceHole(int64_t holeSamples) {
    if (holeSamples <= 0 || holeSamples > INT_MAX || !audioFifo || !codecCtx || codecCtx->sample_rate <= 0) {
        return;
    }
    const bool planar = av_sample_fmt_is_planar(codecCtx->sample_fmt) != 0;
    const int channels = codecCtx->ch_layout.nb_channels;
    const int bytesPerSample = av_get_bytes_per_sample(codecCtx->sample_fmt);
    const size_t zeroBytes = ce::audio::ComputeAudioSampleBufferBytes(holeSamples, bytesPerSample, channels);
    int written = 0;
    if (zeroBytes > 0) {
        std::vector<uint8_t> zeroBuf(zeroBytes, 0);
        std::vector<uint8_t*> planePtrs(planar ? channels : 1);
        for (int plane = 0; plane < static_cast<int>(planePtrs.size()); ++plane) {
            planePtrs[plane] =
                zeroBuf.data() + ce::audio::ComputeAudioPlaneOffsetBytes(plane, holeSamples, bytesPerSample, planar);
        }
        written = av_audio_fifo_write(audioFifo, (void**)planePtrs.data(), static_cast<int>(holeSamples));
    }
    if (written >= holeSamples) {
        return;
    }
    const int64_t residual = holeSamples - std::max(written, 0);
    if (av_audio_fifo_size(audioFifo) <= 0) {
        samplesCount += residual;
    } else {
        if (residualHoleLogCount++ < 10) {
            DLL_Log(
                "[AudioEnc] ERROR: intake hole of %lld samples only silence-filled %d with %d samples still pending; "
                "the %lld-sample residual cannot be placed exactly and later samples shift early",
                (long long)holeSamples, written, av_audio_fifo_size(audioFifo), (long long)residual);
        }
    }
}
