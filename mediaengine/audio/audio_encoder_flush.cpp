#include "audio_encoder_internal.h"

void AudioEncoder::DrainIntakeResamplerTail() {
    if (!resampler || !resampler->IsReady() || !audioFifo) {
        return;
    }
    int64_t drained = 0;
    int64_t trimmed = 0;
    constexpr int kMaxTailPasses = 8;
    for (int pass = 0; pass < kMaxTailPasses; ++pass) {
        uint8_t** tailData = nullptr;
        int tailSamples = 0;
        const AudioResampler::FlushResult flushResult = resampler->Flush(&tailData, &tailSamples);
        if (flushResult != AudioResampler::FlushResult::Output || tailSamples <= 0) {
            AudioResampler::FreeOutputBuffer(tailData);
            if (flushResult == AudioResampler::FlushResult::Error) {
                DLL_Log("[AudioEncoder] WARNING: intake resampler tail flush failed; end is silence-padded");
            }
            break;
        }
        const int64_t allowed = SamplesAllowedBeforeRecordingEnd();
        const int toWrite =
            allowed >= 0 ? static_cast<int>(std::min<int64_t>(tailSamples, std::max<int64_t>(allowed, 0))) : tailSamples;
        const int written = toWrite > 0 ? av_audio_fifo_write(audioFifo, reinterpret_cast<void**>(tailData), toWrite) : 0;
        AudioResampler::FreeOutputBuffer(tailData);
        drained += std::max(written, 0);
        trimmed += tailSamples - std::max(toWrite, 0);
        if (written < toWrite) {
            DLL_Log("[AudioEncoder] WARNING: intake resampler tail FIFO write failed (%d of %d); end is silence-padded",
                    written, toWrite);
            break;
        }
        if (toWrite < tailSamples) {
            break;
        }
    }
    if (drained > 0 || trimmed > 0) {
        resampledSamplesTotal += drained;
        totalAcceptedSamples += drained;
        DLL_Log("[AudioEncoder] Drained intake resampler tail: stream=%d samples=%lld beyondEnd=%lld", streamIndex,
                static_cast<long long>(drained), static_cast<long long>(trimmed));
    }
}

void AudioEncoder::Flush() {
    if (!initDone || !codecCtx)
        return;

    DLL_Log("[AudioEncoder] Flushing encoder...");

    int64_t targetSamples = INT64_MAX;
    int64_t maxSamples = INT64_MAX;
    if (recordingEndUs > 0 && recordingStartUs >= 0 && recordingEndUs >= recordingStartUs) {
        int64_t durationUs = recordingEndUs - recordingStartUs;

        targetSamples = ce::audio::ComputeDurationUsToSamples(durationUs, codecCtx->sample_rate);
        maxSamples = targetSamples;

        DLL_Log(
            "[AudioEncoder] Video duration: %lld us, target audio samples: %lld, "
            "current: %lld",
            durationUs, targetSamples, samplesCount);
    }

    const int fixedFrameSize = codecCtx->frame_size;
    const bool supportsVariableFrame =
        codecCtx->codec && (codecCtx->codec->capabilities & AV_CODEC_CAP_VARIABLE_FRAME_SIZE);
    const bool supportsSmallLastFrame =
        codecCtx->codec && (codecCtx->codec->capabilities & AV_CODEC_CAP_SMALL_LAST_FRAME);
    const bool canSendShortFrame = allowShortFinalFrame && (supportsVariableFrame || supportsSmallLastFrame);

    if (!canSendShortFrame && fixedFrameSize > 0 && maxSamples != INT64_MAX) {
        int64_t rem = maxSamples % fixedFrameSize;
        if (rem != 0) {
            maxSamples += (fixedFrameSize - rem);
        }
    }

    bool finalDiscardSideDataAttached = false;
    int64_t finalDiscardSideDataSamples = 0;
    auto attachEndSkipSideData = [&](AVPacket* pkt, int64_t endSkipSamples) {
        if (!pkt || endSkipSamples <= 0 || endSkipSamples > UINT32_MAX) {
            return false;
        }
        size_t existingSize = 0;
        uint8_t* skipData = av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, &existingSize);
        uint32_t startSkipSamples = 0;
        uint32_t existingEndSkipSamples = 0;
        uint8_t startSkipReason = 0;
        if (skipData && existingSize >= 10) {
            startSkipSamples = AV_RL32(skipData);
            existingEndSkipSamples = AV_RL32(skipData + 4);
            startSkipReason = skipData[8];
        } else {
            skipData = av_packet_new_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, 10);
        }
        if (!skipData) {
            DLL_Log("[AudioEncoder] WARNING: failed to add packet end-skip side data: stream=%d endSkip=%lld samples",
                    streamIndex, endSkipSamples);

            return false;
        }

        const uint64_t mergedEndSkip =
            std::min<uint64_t>(UINT32_MAX, static_cast<uint64_t>(existingEndSkipSamples) + endSkipSamples);
        AV_WL32(skipData, startSkipSamples);
        AV_WL32(skipData + 4, static_cast<uint32_t>(mergedEndSkip));
        skipData[8] = startSkipReason;
        skipData[9] = 0;
        finalDiscardSideDataAttached = true;
        finalDiscardSideDataSamples = static_cast<int64_t>(mergedEndSkip);
        DLL_Log(
            "[AudioEncoder] Merged packet skip side data: stream=%d startSkip=%u existingEnd=%u addedEnd=%lld "
            "mergedEnd=%llu samples",
            streamIndex, startSkipSamples, existingEndSkipSamples, endSkipSamples,
            static_cast<unsigned long long>(mergedEndSkip));
        return true;
    };

    std::vector<AVPacket*> flushedPackets;
    auto drainPackets = [&]() {
        while (true) {
            AVPacket* pkt = av_packet_alloc();
            int dret = avcodec_receive_packet(codecCtx, pkt);
            if (dret == AVERROR(EAGAIN) || dret == AVERROR_EOF) {
                av_packet_free(&pkt);
                break;
            }
            if (dret < 0) {
                av_packet_free(&pkt);
                break;
            }
            ApplyPacketDuration(pkt);
            pkt->stream_index = streamIndex;
            flushedPackets.push_back(pkt);
        }
    };

    int64_t queuedSilenceSamplesTotal = 0;
    int silenceQueueLogCount = 0;
    auto queueSilenceToFifo = [&](int64_t silenceSamples) -> int {
        if (!audioFifo || silenceSamples <= 0) {
            return 0;
        }
        bool planarPre = av_sample_fmt_is_planar(codecCtx->sample_fmt) != 0;
        int nchPre = codecCtx->ch_layout.nb_channels;
        int bpsPre = av_get_bytes_per_sample(codecCtx->sample_fmt);
        int numPlanesPre = planarPre ? nchPre : 1;
        const size_t zeroBytes = ce::audio::ComputeAudioSampleBufferBytes(silenceSamples, bpsPre, nchPre);
        if (zeroBytes == 0) {
            DLL_Log("[AudioEncoder] Silence queue skipped invalid format: silenceSamples=%lld nch=%d bps=%d planar=%d",
                    silenceSamples, nchPre, bpsPre, (int)planarPre);
            return 0;
        }

        std::vector<uint8_t> zeroBuf(zeroBytes, 0);
        std::vector<uint8_t*> planePtrs(numPlanesPre);
        for (int plane = 0; plane < numPlanesPre; plane++) {
            planePtrs[plane] =
                zeroBuf.data() + ce::audio::ComputeAudioPlaneOffsetBytes(plane, silenceSamples, bpsPre, planarPre);
        }
        int written = av_audio_fifo_write(audioFifo, (void**)planePtrs.data(), (int)silenceSamples);
        const int64_t beforeQueued = queuedSilenceSamplesTotal;
        if (written > 0) {
            queuedSilenceSamplesTotal += written;
        }
        const bool crossedSecond =
            codecCtx->sample_rate > 0 && written > 0 &&
            (queuedSilenceSamplesTotal / codecCtx->sample_rate) != (beforeQueued / codecCtx->sample_rate);
        if (written <= 0 || silenceQueueLogCount < 3 || crossedSecond) {
            DLL_Log(
                "[AudioEncoder] Silence queue: requested=%lld wrote=%d totalQueued=%lld nch=%d bps=%d planar=%d "
                "bytes=%zu planes=%d (samplesCount=%lld targetSamples=%lld codecLimitSamples=%lld)",
                silenceSamples, written, queuedSilenceSamplesTotal, nchPre, bpsPre, (int)planarPre, zeroBytes,
                numPlanesPre, samplesCount, targetSamples, maxSamples);
        }
        ++silenceQueueLogCount;
        return written;
    };

    DLL_Log(
        "[AudioEncoder] Post-duration: fixedFrameSize=%d canSendShortFrame=%d "
        "audioFifo=%p codecCtx=%p",
        fixedFrameSize, (int)canSendShortFrame, (void*)audioFifo, (void*)codecCtx);

    DrainIntakeResamplerTail();

    if (audioFifo && frame) {
        int frame_size = codecCtx->frame_size ? codecCtx->frame_size : 4096;
        int sampleSize = av_get_bytes_per_sample(codecCtx->sample_fmt);
        int channels = codecCtx->ch_layout.nb_channels;
        bool planar = av_sample_fmt_is_planar(codecCtx->sample_fmt) != 0;
        int numPlanes = planar ? channels : 1;

        while (true) {
            int fifoSize = av_audio_fifo_size(audioFifo);
            const int64_t remainingAllowed =
                maxSamples == INT64_MAX ? INT64_MAX : (maxSamples - samplesCount);
            if (remainingAllowed <= 0) {
                if (fifoSize > 0) {
                    DLL_Log(
                        "[AudioEncoder] Already at sample limit, discarding %d "
                        "buffered samples",
                        fifoSize);
                    av_audio_fifo_reset(audioFifo);
                }
                break;
            }

            if (fifoSize <= 0 && maxSamples == INT64_MAX) {
                break;
            }

            const int targetFrameSize =
                maxSamples == INT64_MAX
                    ? std::min(fifoSize, frame_size)
                    : static_cast<int>(std::min<int64_t>(frame_size, remainingAllowed));
            if (targetFrameSize <= 0) {
                break;
            }

            // Combine any partial FIFO tail with trailing silence before sending so a
            // short frame (< frame_size) is emitted ONLY when samplesCount + samplesToRead >= maxSamples.
            if (maxSamples != INT64_MAX && fifoSize < targetFrameSize) {
                const int silenceChunk = targetFrameSize - fifoSize;
                if (queueSilenceToFifo(silenceChunk) <= 0) {
                    break;
                }
                fifoSize = av_audio_fifo_size(audioFifo);
            }

            int samplesToRead =
                (int)std::min<int64_t>((int64_t)fifoSize, std::min<int64_t>((int64_t)frame_size, remainingAllowed));
            int samplesToSend =
                canSendShortFrame ? samplesToRead : ((codecCtx->frame_size > 0) ? codecCtx->frame_size : samplesToRead);

            if (samplesToSend <= 0)
                break;

            if (frame->nb_samples != samplesToSend) {
                av_frame_unref(frame);
                frame->nb_samples = samplesToSend;
                frame->format = codecCtx->sample_fmt;
                av_channel_layout_copy(&frame->ch_layout, &codecCtx->ch_layout);
                frame->sample_rate = codecCtx->sample_rate;
                int bret = av_frame_get_buffer(frame, 0);
                if (bret < 0) {
                    DLL_Log("[AudioEncoder] ERROR: Flush av_frame_get_buffer failed: %d", bret);
                    finalizationReport.protocolError = true;
                    break;
                }
            }

            int ret = av_frame_make_writable(frame);
            if (ret < 0) {
                DLL_Log("[AudioEncoder] ERROR: Flush av_frame_make_writable failed: %d", ret);
                finalizationReport.protocolError = true;
                break;
            }

            int rret = av_audio_fifo_read(audioFifo, (void**)frame->data, samplesToRead);
            if (rret < samplesToRead) {
                DLL_Log("[AudioEncoder] ERROR: Flush av_audio_fifo_read failed: got %d of %d", rret, samplesToRead);
                finalizationReport.protocolError = true;
                break;
            }

            if (samplesToSend > samplesToRead) {
                int framePlaneStride = sampleSize * (planar ? 1 : channels);
                int padBytes = (samplesToSend - samplesToRead) * framePlaneStride;
                for (int p = 0; p < numPlanes && frame->data[p]; p++) {
                    uint8_t* dst = (uint8_t*)frame->data[p] + (samplesToRead * framePlaneStride);
                    memset(dst, 0, padBytes);
                }
            }

            frame->pts = samplesCount;

            ret = avcodec_send_frame(codecCtx, frame);
            if (ret == AVERROR(EAGAIN)) {
                drainPackets();
                ret = avcodec_send_frame(codecCtx, frame);
            }
            if (ret < 0) {
                char errbuf[256];
                av_strerror(ret, errbuf, sizeof(errbuf));
                DLL_Log("[AudioEncoder] ERROR: Flush avcodec_send_frame failed (nb_samples=%d): %s",
                        samplesToSend, errbuf);
                finalizationReport.protocolError = true;
                break;
            }
            samplesCount += samplesToSend;
            drainPackets();
        }
    }

    int64_t discardPaddingSamples = 0;
    if (!canSendShortFrame && recordingEndUs > 0 && maxSamples != INT64_MAX) {
        discardPaddingSamples = samplesCount - targetSamples;

        if (discardPaddingSamples > 0 && codecCtx->frame_size > 0 && discardPaddingSamples < codecCtx->frame_size) {
            DLL_Log(
                "[AudioEncoder] Setting trailing_padding for sample-accurate "
                "end: %lld samples (target=%lld, actual=%lld)",
                discardPaddingSamples, targetSamples, samplesCount);
            codecCtx->trailing_padding = (int)discardPaddingSamples;
        }
    }

    DLL_Log(
        "[AudioEncoder] Flush: stream=%d samplesCount=%lld targetSamples=%lld codecLimitSamples=%lld "
        "discardPadding=%lld priming=%d trailing=%d",
        streamIndex, samplesCount, targetSamples, maxSamples, discardPaddingSamples, codecCtx->initial_padding,
        codecCtx->trailing_padding);
    const int drainStartResult = avcodec_send_frame(codecCtx, nullptr);
    if (drainStartResult < 0 && drainStartResult != AVERROR_EOF) {
        char errbuf[256];
        av_strerror(drainStartResult, errbuf, sizeof(errbuf));
        DLL_Log("[AudioEncoder] ERROR: failed to begin encoder drain: %s", errbuf);
        finalizationReport.protocolError = true;
    }
    while (true) {
        AVPacket* pkt = av_packet_alloc();
        int ret = avcodec_receive_packet(codecCtx, pkt);
        if (ret == AVERROR_EOF) {
            finalizationReport.drainReachedEof = true;
            av_packet_free(&pkt);
            break;
        }
        if (ret == AVERROR(EAGAIN)) {
            DLL_Log("[AudioEncoder] ERROR: encoder drain returned EAGAIN before EOF");
            finalizationReport.protocolError = true;
            av_packet_free(&pkt);
            break;
        }
        if (ret < 0) {
            char errbuf[256];
            av_strerror(ret, errbuf, sizeof(errbuf));
            DLL_Log("[AudioEncoder] ERROR: encoder drain failed before EOF: %s", errbuf);
            finalizationReport.protocolError = true;
            av_packet_free(&pkt);
            break;
        }
        ApplyPacketDuration(pkt);
        pkt->stream_index = streamIndex;
        flushedPackets.push_back(pkt);
    }

    if (!canSendShortFrame && fixedFrameSize > 0 && targetSamples != INT64_MAX && recordingEndUs > 0 &&
        !flushedPackets.empty()) {
        int droppedPastTarget = 0;
        while (flushedPackets.size() > 1) {
            AVPacket* tail = flushedPackets.back();
            if (!tail || tail->size <= 0 || tail->pts == AV_NOPTS_VALUE || tail->pts < targetSamples) {
                break;
            }
            if (finalizationReport.packetCount > 0) {
                --finalizationReport.packetCount;
            }
            finalizationReport.packetBytes -= std::min<uint64_t>(finalizationReport.packetBytes, tail->size);
            av_packet_free(&tail);
            flushedPackets.pop_back();
            ++droppedPastTarget;
        }
        AVPacket* keptLast = flushedPackets.back();
        if (keptLast && keptLast->pts != AV_NOPTS_VALUE) {
            size_t skipSize = 0;
            const uint8_t* skipData = av_packet_get_side_data(keptLast, AV_PKT_DATA_SKIP_SAMPLES, &skipSize);
            const int64_t existingEndSkip = (skipData && skipSize >= 10) ? static_cast<int64_t>(AV_RL32(skipData + 4)) : 0;
            const int64_t neededEndSkip = keptLast->pts + fixedFrameSize - targetSamples;
            const int64_t addEndSkip = neededEndSkip - existingEndSkip;
            if (neededEndSkip >= 0 && neededEndSkip < fixedFrameSize && addEndSkip >= 0 &&
                addEndSkip != discardPaddingSamples) {
                DLL_Log(
                    "[AudioEncoder] Final packet end discard from packet timeline: stream=%d add=%lld (was %lld) "
                    "total=%lld existing=%lld droppedPastTarget=%d lastPts=%lld frame=%d target=%lld",
                    streamIndex, static_cast<long long>(addEndSkip), static_cast<long long>(discardPaddingSamples),
                    static_cast<long long>(neededEndSkip), static_cast<long long>(existingEndSkip), droppedPastTarget,
                    static_cast<long long>(keptLast->pts), fixedFrameSize, static_cast<long long>(targetSamples));
                discardPaddingSamples = addEndSkip;
                codecCtx->trailing_padding = static_cast<int>(addEndSkip);
            } else if (droppedPastTarget > 0 || neededEndSkip < 0 || neededEndSkip >= fixedFrameSize ||
                       addEndSkip < 0) {
                DLL_Log(
                    "[AudioEncoder] Final packet end discard kept: stream=%d add=%lld total=%lld existing=%lld "
                    "droppedPastTarget=%d lastPts=%lld frame=%d target=%lld",
                    streamIndex, static_cast<long long>(discardPaddingSamples), static_cast<long long>(neededEndSkip),
                    static_cast<long long>(existingEndSkip), droppedPastTarget, static_cast<long long>(keptLast->pts),
                    fixedFrameSize, static_cast<long long>(targetSamples));
            }
        }
        if (droppedPastTarget > 0) {
            int64_t keptEnd = std::numeric_limits<int64_t>::min();
            for (const AVPacket* kept : flushedPackets) {
                if (kept && kept->pts != AV_NOPTS_VALUE && kept->duration > 0) {
                    keptEnd = std::max<int64_t>(keptEnd, kept->pts + kept->duration);
                }
            }
            if (keptEnd != std::numeric_limits<int64_t>::min()) {
                finalizationReport.packetEndpointSamples = keptEnd;
            }
        }
    }

    if (discardPaddingSamples > 0 && !finalDiscardSideDataAttached && !flushedPackets.empty()) {
        AVPacket* lastPkt = flushedPackets.back();
        attachEndSkipSideData(lastPkt, discardPaddingSamples);
    } else if (discardPaddingSamples > 0 && finalDiscardSideDataAttached) {
        DLL_Log(
            "[AudioEncoder] Final discard side data already attached while clamping: stream=%d endSkip=%lld/%lld "
            "samples",
            streamIndex, finalDiscardSideDataSamples, discardPaddingSamples);
    }

    for (AVPacket* pkt : flushedPackets) {
        if (onPacket) {
            onPacket(pkt);
        }
        av_packet_free(&pkt);
    }

    finalizationReport.timelineTargetSamples = targetSamples == INT64_MAX ? samplesCount : targetSamples;
    finalizationReport.inputTimelineSamples = totalAcceptedSamples;
    finalizationReport.codecSubmittedSamples = samplesCount;
    finalizationReport.primingSamples = codecCtx->initial_padding;
    finalizationReport.terminalPaddingSamples = std::max<int64_t>(0, discardPaddingSamples);
    finalizationReport.expectedDecodedSamples = finalizationReport.timelineTargetSamples;
    if (!finalizationReport.drainReachedEof || finalizationReport.durationlessPacketCount > 0 ||
        finalizationReport.codecSubmittedSamples < finalizationReport.timelineTargetSamples) {
        finalizationReport.protocolError = true;
    }
    DLL_Log(
        "[AudioFinalization] encoder=%s stream=%d target=%lld input=%lld expectedSilence=%lld submitted=%lld "
        "priming=%lld terminalPadding=%lld packetEnd=%lld expectedDecoded=%lld packets=%llu bytes=%llu "
        "controlPackets=%llu durationless=%llu contentHoles=%lld drainEof=%d protocolError=%d",
        runtimeContract.encoderName.c_str(), streamIndex,
        static_cast<long long>(finalizationReport.timelineTargetSamples),
        static_cast<long long>(finalizationReport.inputTimelineSamples),
        static_cast<long long>(finalizationReport.expectedSourceSilenceSamples),
        static_cast<long long>(finalizationReport.codecSubmittedSamples),
        static_cast<long long>(finalizationReport.primingSamples),
        static_cast<long long>(finalizationReport.terminalPaddingSamples),
        static_cast<long long>(finalizationReport.packetEndpointSamples),
        static_cast<long long>(finalizationReport.expectedDecodedSamples),
        static_cast<unsigned long long>(finalizationReport.packetCount),
        static_cast<unsigned long long>(finalizationReport.packetBytes),
        static_cast<unsigned long long>(finalizationReport.controlPacketCount),
        static_cast<unsigned long long>(finalizationReport.durationlessPacketCount),
        static_cast<long long>(finalizationReport.contentHoleSamples), finalizationReport.drainReachedEof ? 1 : 0,
        finalizationReport.protocolError ? 1 : 0);
    DLL_Log("[AudioEncoder] Flush complete");
}
