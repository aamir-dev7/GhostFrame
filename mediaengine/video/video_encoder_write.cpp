#include "video_encoder_internal.h"

bool VideoEncoder::NormalizeHdrPacketIfNeeded(AVPacket* packet) {
    if (!packet || !stream || packet->stream_index != stream->index || !ShouldEncodeHdrOutput()) {
        return true;
    }

    const int result =
        ce::video_metadata::NormalizeHdrPacketMetadata(packet, stream->codecpar, codecCtx->time_base);
    if (result < 0) {
        char error[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(result, error, sizeof(error));
        DLL_Log(
            "[HDR Metadata] ERROR: Failed to normalize packet-carried sequence header: %d (%s); dropping this "
            "packet, output will report as degraded",
            result, error);
        hdrMetadataDropCount.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (result > 0 && !hdrPacketMetadataLogged) {
        DLL_Log(
            "[HDR Metadata] Normalized packet-carried sequence header and NEW_EXTRADATA; ordinary packets bypass "
            "the metadata filter");
        hdrPacketMetadataLogged = true;
    }
    return true;
}

void VideoEncoder::WriteFrame(AVPacket* pkt) {
    if (!fileOpened || !fmtCtx)
        return;
    if (liveOutput && liveOutputFailed.load(std::memory_order_acquire))
        return;
    CancelExpiredOutputIo("write_frame");

    if (!NormalizeHdrPacketIfNeeded(pkt)) {
        return;
    }

    AVStream* st = fmtCtx->streams[pkt->stream_index];
    AVRational codec_tb;

    if (pkt->stream_index == stream->index) {
        codec_tb = codecCtx->time_base;
    } else {
        codec_tb = {1, st->codecpar->sample_rate};

        if (audioPacketCount++ % 500 == 0) {
            DLL_Log(
                "[VideoEncoder] Queuing audio pkt #%d size=%d pts=%lld "
                "dur=%lld stream_idx=%d",
                audioPacketCount, pkt->size, (long long)pkt->pts, (long long)pkt->duration, pkt->stream_index);
        }
    }

    if (pkt->stream_index == stream->index && videoPacketCount++ < 20) {
        bool isKeyframe = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
        bool isTiny = (pkt->size <= 5 && codecCtx->max_b_frames > 0);
        bool isTemporalDelimiter = false;
        if (isTiny && pkt->size >= 3 && pkt->data) {
            uint8_t obuType = (pkt->data[0] >> 3) & 0x0F;
            if (obuType == 2)
                isTemporalDelimiter = true;
        }
        const char* type = isKeyframe ? "KEY" : (isTemporalDelimiter ? "TD" : (isTiny ? "SEF" : "DATA"));
        DLL_Log(
            "[VideoEncoder] Queuing video pkt #%d: pts=%lld dts=%lld dur=%lld "
            "size=%d %s codec_tb=%d/%d st_tb=%d/%d",
            videoPacketCount, (long long)pkt->pts, (long long)pkt->dts, (long long)pkt->duration, pkt->size, type,
            codec_tb.num, codec_tb.den, st->time_base.num, st->time_base.den);
    }

    if (pkt->stream_index == stream->index) {
        packetStats.totalPackets++;
        if (pkt->flags & AV_PKT_FLAG_KEY) {
            packetStats.keyframeBytes += pkt->size;
            packetStats.keyframeCount++;
        } else if (pkt->size <= 5 && codecCtx->max_b_frames > 0) {
            bool isTemporalDelimiter = false;
            if (pkt->size >= 3 && pkt->data) {
                uint8_t obuType = (pkt->data[0] >> 3) & 0x0F;
                if (obuType == 2) {
                    isTemporalDelimiter = true;
                }
            }
            if (!isTemporalDelimiter) {
                packetStats.sefBytes += pkt->size;
                packetStats.sefCount++;
            }
        } else if (pkt->size < 2000 && codecCtx->max_b_frames > 0) {
            packetStats.bframeBytes += pkt->size;
            packetStats.bframeCount++;
        } else {
            packetStats.refBytes += pkt->size;

            packetStats.refCount++;
        }

        if (packetStats.totalPackets > 0 && packetStats.totalPackets % 600 == 0) {
            int total = packetStats.totalPackets;
            int64_t avgKey = packetStats.keyframeCount > 0 ? packetStats.keyframeBytes / packetStats.keyframeCount : 0;
            int64_t avgRef = packetStats.refCount > 0 ? packetStats.refBytes / packetStats.refCount : 0;
            int64_t avgB = packetStats.bframeCount > 0 ? packetStats.bframeBytes / packetStats.bframeCount : 0;
            DLL_Log(
                "[VideoEncoder] PACKET STATS (%d pkts): "
                "Key=%d(avg %lldKB) Ref=%d(avg %lldKB) "
                "SEF=%d(%d%%) B-small=%d(avg %lldB)",
                total, packetStats.keyframeCount, avgKey / 1024, packetStats.refCount, avgRef / 1024,
                packetStats.sefCount, total > 0 ? packetStats.sefCount * 100 / total : 0, packetStats.bframeCount,
                avgB);

            if (packetStats.sefCount + packetStats.bframeCount > total / 3 && avgRef > 0 && avgB > 0 &&
                avgB < avgRef / 50) {
                DLL_Log(
                    "[VideoEncoder] WARNING: B-frame quality oscillation detected! "
                    "B-frames average %lldB vs reference frames %lldKB (ratio 1:%lld). "
                    "Consider b_frames=0 for smoothest capture.",
                    avgB, avgRef / 1024, avgRef / (avgB > 0 ? avgB : 1));
            }
        }
    }

    av_packet_rescale_ts(pkt, codec_tb, st->time_base);
    if (pkt->stream_index == stream->index && pkt->dts == AV_NOPTS_VALUE) {
        pkt->dts = pkt->pts;
    }

    if (pkt->stream_index == stream->index) {
        if (vidDebugCount++ < 20 || pkt->pts < 0) {
            DLL_Log("[VideoEncoder] PTS PRECISE: frame=%lld pts_us=%lld st_tb=%d/%d", pkt->pts, pkt->pts,
                    st->time_base.num, st->time_base.den);
        }

        if (vidDebugCount % 600 == 0) {
            size_t qBytes = currentQueueBytes.load();
            size_t qSize = 0;
            {
                std::lock_guard<std::mutex> lock(queueMutex);
                qSize = packetQueue.size();
            }
            const size_t queueLimit = ActiveQueueLimitBytes();
            DLL_Log("[VideoEncoder] QUEUE STATS: Count=%zu Bytes=%zu (Max=%zu)", qSize, qBytes, queueLimit);

            if (qBytes > queueLimit) {
                DLL_Log("[VideoEncoder] CRITICAL: Queue exceeds limit! Dropping disabled?");
            }
        }
    }

    AVPacket* ownedReadyVfrPacket = nullptr;
    const AVRational nominalFrameRate = (codecCtx && codecCtx->framerate.num > 0 && codecCtx->framerate.den > 0)
                                            ? codecCtx->framerate
                                            : AVRational{savedConfig.fps > 0 ? savedConfig.fps : 60, 1};
    const int64_t prevQueuedVideoPts = lastQueuedVideoPts;

    if (pkt->stream_index == stream->index) {
        NormalizeMonotonicStreamPacketPts(pkt);
        const int64_t preClampDuration = pkt->duration;
        if (!savedConfig.useVFR) {
            if (pkt->duration <= 0) {
                int64_t frameNum = av_rescale_q_rnd(pkt->pts, st->time_base, codecCtx->time_base, AV_ROUND_NEAR_INF);
                int64_t nextPts = av_rescale_q(frameNum + 1, codecCtx->time_base, st->time_base);
                pkt->duration = nextPts - pkt->pts;
            }
            if (pkt->duration <= 0)
                pkt->duration = 1;
            pkt->duration = ce::mux::ClampCfrVideoPacketDuration(pkt->duration, av1Repeats.HeldSlotsInSink(),
                                                                 codecCtx->time_base, st->time_base);
            if (pkt->duration != preClampDuration) {
                packetDurationClampCount.fetch_add(1, std::memory_order_relaxed);
            }
            ObserveVideoPacketEndUs(pkt, st->time_base);
        } else if (!liveOutput && codecCtx->max_b_frames == 0) {
            // Buffer 1 VFR packet so each frame receives its exact forward presentation interval (next_pts - cur_pts),
            // preventing retroactive pause gaps from overlapping subsequent packets or inflating stream duration.
            if (!HoldOrAdvanceVfrPacket(pkt, nominalFrameRate, st->time_base, &ownedReadyVfrPacket)) {
                return;
            }
            if (!ownedReadyVfrPacket) {
                return;
            }
            ObserveVideoPacketEndUs(ownedReadyVfrPacket, st->time_base);
        } else {
            int64_t vfrDuration = 0;
            if (codecCtx->max_b_frames == 0 && prevQueuedVideoPts != AV_NOPTS_VALUE && pkt->pts != AV_NOPTS_VALUE &&
                pkt->pts > prevQueuedVideoPts) {
                vfrDuration = pkt->pts - prevQueuedVideoPts;
            }
            if (vfrDuration <= 0) {
                vfrDuration = av_rescale_q(1, av_inv_q(nominalFrameRate), st->time_base);
            }
            pkt->duration = std::max<int64_t>(1, vfrDuration);
            ObserveVideoPacketEndUs(pkt, st->time_base);
        }
    }

    const size_t queueLimit = ActiveQueueLimitBytes();
    uint64_t backpressureWaitUs = 0;
    while (true) {
        size_t qBytes = currentQueueBytes.load(std::memory_order_relaxed);
        if (qBytes <= queueLimit) {
            break;
        }

        lastMuxOverloadTickMs.store(GetTickCount64(), std::memory_order_relaxed);
        muxBackpressureCount.fetch_add(1, std::memory_order_relaxed);
        PublishRuntimeState();

        if (diagnostics.overloadLogCount++ % 60 == 0) {
            DLL_Log(
                "[VideoEncoder] WARNING: Packet queue overloaded (%zu bytes) - "
                "applying backpressure",
                qBytes);
        }

        CancelExpiredOutputIo("backpressure");

        const auto waitStart = std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> lock(queueMutex);
        queueCV.wait_for(lock, std::chrono::milliseconds(2), [this] {
            return currentQueueBytes.load(std::memory_order_relaxed) <= ActiveQueueLimitBytes() || isStopping ||
                   !writerRunning;
        });
        backpressureWaitUs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - waitStart)
                .count());
        if (isStopping || !writerRunning) {
            break;
        }
    }
    if (backpressureWaitUs > 0) {
        const uint32_t waitUs32 = SaturatingToUint32(backpressureWaitUs);
        muxBackpressureWaitUs.store(waitUs32, std::memory_order_relaxed);
        UpdateAtomicPeak(muxBackpressureMaxWaitUs, waitUs32);
    }

    AVPacket* clonePkt = ownedReadyVfrPacket ? ownedReadyVfrPacket : av_packet_clone(pkt);
    if (clonePkt) {
        bool rejectedByLiveBudget = false;
        ce::mux::MuxQueuePressureUpdate pressure;
        MuxPressureWindow pressureWindow;
        size_t pressureQueuedBytes = 0;
        uint32_t pressureQueuedPackets = 0;
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            const size_t clonedBytes = static_cast<size_t>(std::max(clonePkt->size, 0)) + sizeof(AVPacket);
            if (true) {
                packetQueue.push(clonePkt);
                currentQueueBytes += clonedBytes;
                currentQueuePackets.store(SaturatingToUint32(packetQueue.size()), std::memory_order_relaxed);

                muxEnqueuedBytesTotal += clonedBytes;
                muxEnqueuedPayloadBytes.fetch_add(static_cast<uint64_t>(std::max(clonePkt->size, 0)),
                                                  std::memory_order_relaxed);
                const uint64_t nowMs = GetTickCount64();
                pressureQueuedBytes = currentQueueBytes.load(std::memory_order_relaxed);
                pressureQueuedPackets = SaturatingToUint32(packetQueue.size());
                pressure = muxQueuePressure.Observe(pressureQueuedBytes, queueLimit, nowMs);
                if (pressure.event != ce::mux::MuxQueuePressureEvent::kNone) {
                    pressureWindow = TakeMuxPressureWindowLocked(nowMs);
                } else if (!muxQueuePressure.EpisodeActive() &&
                           (nowMs < muxPressureWindowStartMs ||
                            nowMs - muxPressureWindowStartMs >= ce::mux::kMuxPressureBaselineRefreshMs)) {
                    TakeMuxPressureWindowLocked(nowMs);
                }
            }
        }
        if (pressure.event != ce::mux::MuxQueuePressureEvent::kNone) {
            LogMuxQueuePressure(pressure, pressureWindow, pressureQueuedBytes, pressureQueuedPackets, queueLimit);
        }
        if (rejectedByLiveBudget) {
            av_packet_free(&clonePkt);
            RequestLiveOutputFailure("queue_budget", AVERROR_BUFFER_TOO_SMALL);
            return;
        }
        UpdateAtomicPeak(peakQueueBytes, static_cast<size_t>(currentQueueBytes.load(std::memory_order_relaxed)));
        UpdateAtomicPeak(peakQueuePackets, currentQueuePackets.load(std::memory_order_relaxed));
        PublishRuntimeState();
        queueCV.notify_one();
    } else {
        RequestOutputFailure("clone_packet", AVERROR(ENOMEM));
    }
}

void VideoEncoder::NormalizeMonotonicStreamPacketPts(AVPacket* pkt) {
    if (!pkt || !stream || pkt->stream_index != stream->index) {
        return;
    }
    if (pkt->pts < 0 || pkt->dts < 0) {
        negativePtsCount.fetch_add(1, std::memory_order_relaxed);
    }
    const bool canClampInPresentationOrder = !codecCtx || codecCtx->max_b_frames == 0;
    if (canClampInPresentationOrder && lastQueuedVideoPts != AV_NOPTS_VALUE && pkt->pts != AV_NOPTS_VALUE &&
        pkt->pts <= lastQueuedVideoPts) {
        nonMonotonicPtsCount.fetch_add(1, std::memory_order_relaxed);
        if (pkt->pts < lastQueuedVideoPts || nonMonotonicPtsCount.load(std::memory_order_relaxed) <= 10) {
            DLL_Log("[VideoEncoder] Clamping colliding/non-monotonic video pts prev=%lld cur=%lld -> %lld",
                    static_cast<long long>(lastQueuedVideoPts), static_cast<long long>(pkt->pts),
                    static_cast<long long>(lastQueuedVideoPts + 1));
        }
        pkt->pts = lastQueuedVideoPts + 1;
        if (pkt->dts != AV_NOPTS_VALUE && pkt->dts <= lastQueuedVideoPts) {
            pkt->dts = pkt->pts;
        }
    }
    const int64_t packetTimelinePts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts : pkt->dts;
    if (packetTimelinePts != AV_NOPTS_VALUE &&
        (lastQueuedVideoPts == AV_NOPTS_VALUE || packetTimelinePts > lastQueuedVideoPts)) {
        lastQueuedVideoPts = packetTimelinePts;
    }
}

void VideoEncoder::ObserveVideoPacketEndUs(const AVPacket* pkt, const AVRational& streamTb) {
    if (!pkt || streamTb.den <= 0 || streamTb.num <= 0) {
        return;
    }
    const int64_t packetPts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts : pkt->dts;
    if (packetPts == AV_NOPTS_VALUE) {
        return;
    }
    const int64_t packetDuration = (pkt->duration > 0) ? pkt->duration : 1;
    const int64_t packetEnd = packetPts + packetDuration;
    const int64_t packetEndUs = av_rescale_q(packetEnd, streamTb, AVRational{1, 1000000});
    int64_t prevEndUs = encodedDurationUs.load(std::memory_order_relaxed);
    while (packetEndUs > prevEndUs &&
           !encodedDurationUs.compare_exchange_weak(prevEndUs, packetEndUs, std::memory_order_relaxed)) {
    }
}

bool VideoEncoder::HoldOrAdvanceVfrPacket(AVPacket* pkt, AVRational nominalFrameRate, const AVRational& streamTb,
                                          AVPacket** outReadyPacket) {
    if (!outReadyPacket || !pkt) {
        return false;
    }
    *outReadyPacket = nullptr;
    AVPacket* cloned = av_packet_clone(pkt);
    if (!cloned) {
        RequestOutputFailure("clone_packet", AVERROR(ENOMEM));
        return false;
    }
    if (pendingVfrPacket) {
        if (pkt->pts != AV_NOPTS_VALUE && pendingVfrPacket->pts != AV_NOPTS_VALUE &&
            pkt->pts > pendingVfrPacket->pts) {
            pendingVfrPacket->duration = pkt->pts - pendingVfrPacket->pts;
        } else {
            const int64_t nominalDur = av_rescale_q(1, av_inv_q(nominalFrameRate), streamTb);
            pendingVfrPacket->duration = std::max<int64_t>(1, nominalDur);
        }
        *outReadyPacket = pendingVfrPacket;
    }
    pendingVfrPacket = cloned;
    return true;
}

AVPacket* VideoEncoder::TakeFinalPendingVfrPacket(AVRational nominalFrameRate, const AVRational& streamTb) {
    if (!pendingVfrPacket) {
        return nullptr;
    }
    const int64_t nominalDur = av_rescale_q(1, av_inv_q(nominalFrameRate), streamTb);
    pendingVfrPacket->duration = std::max<int64_t>(1, nominalDur);
    AVPacket* ready = pendingVfrPacket;
    pendingVfrPacket = nullptr;
    return ready;
}

void VideoEncoder::DiscardPendingVfrPacket() {
    if (pendingVfrPacket) {
        av_packet_free(&pendingVfrPacket);
    }
}

void VideoEncoder::ResetMuxQueuePressure() {
    std::lock_guard<std::mutex> lock(queueMutex);
    muxQueuePressure.Reset();
    muxEnqueuedBytesTotal = 0;
    muxEnqueuedPayloadBytes.store(0, std::memory_order_relaxed);
    muxPressureWindowStartMs = GetTickCount64();
    muxPressureWindowEnqueuedBytes = 0;
    muxPressureWindowWrittenBytes = 0;
    muxPressureWindowBusyUs = 0;
    muxWriterActivity.Reset();
    lastSlowMuxWriteLogMs = 0;
    suppressedSlowMuxWrites = 0;
}

ce::media::MuxFlowSnapshotV1 VideoEncoder::GetMuxFlowSnapshot() const {
    ce::media::MuxFlowSnapshotV1 snapshot;
    snapshot.valid = 1;
    snapshot.enqueuedBytes = muxEnqueuedPayloadBytes.load(std::memory_order_relaxed);
    snapshot.writtenBytes = muxWriterActivity.WrittenBytes();
    snapshot.writerBusyUs = muxWriterActivity.CompletedBusyUs();
    snapshot.queuedBytes = currentQueueBytes.load(std::memory_order_relaxed);
    snapshot.queueLimitBytes = ActiveQueueLimitBytes();
    return snapshot;
}

VideoEncoder::MuxPressureWindow VideoEncoder::TakeMuxPressureWindowLocked(uint64_t nowMs) {
    const ce::mux::MuxWriterActivitySnapshot activity =
        muxWriterActivity.TakeWindowSnapshot(ce::mux::MuxSteadyNowUs());
    const uint64_t written = activity.writtenBytes;
    const uint64_t busyUs = activity.effectiveBusyUs;
    MuxPressureWindow window;
    window.windowMs = nowMs >= muxPressureWindowStartMs ? nowMs - muxPressureWindowStartMs : 0;
    window.maxWriteUs = activity.maxWriteUs;
    window.rates = ce::mux::ComputeMuxWriterWindowRates(
        written >= muxPressureWindowWrittenBytes ? written - muxPressureWindowWrittenBytes : 0,
        muxEnqueuedBytesTotal >= muxPressureWindowEnqueuedBytes
            ? muxEnqueuedBytesTotal - muxPressureWindowEnqueuedBytes
            : 0,
        busyUs >= muxPressureWindowBusyUs ? busyUs - muxPressureWindowBusyUs : 0, window.windowMs * 1000u);
    muxPressureWindowStartMs = nowMs;
    muxPressureWindowEnqueuedBytes = muxEnqueuedBytesTotal;
    muxPressureWindowWrittenBytes = written;
    muxPressureWindowBusyUs = busyUs;
    return window;
}

void VideoEncoder::LogMuxQueuePressure(const ce::mux::MuxQueuePressureUpdate& update, const MuxPressureWindow& window,
                                       size_t queuedBytes, uint32_t queuedPackets, size_t limitBytes) {
    constexpr double kMiB = 1024.0 * 1024.0;
    const ce::mux::MuxWriterWindowRates& rates = window.rates;
    if (update.event == ce::mux::MuxQueuePressureEvent::kRaised) {
        const bool writerBlockedOnOutput = rates.busyPermille >= 900;
        DLL_Log(
            "[VideoEncoder] WARNING: Mux write queue reached %u%% of its limit (%.1f/%.1f MB, %u packets, "
            "episode %llums). Last %llums: writer %.2f MB/s vs encoder %.2f MB/s, writer busy in writes %u.%u%%, "
            "slowest write %.1fms. %s Packets are never dropped; at 100%% the encoder is held back (capture "
            "stutter).",
            update.fillPermille / 10u, static_cast<double>(queuedBytes) / kMiB, static_cast<double>(limitBytes) / kMiB,
            queuedPackets, static_cast<unsigned long long>(update.episodeDurationMs),
            static_cast<unsigned long long>(window.windowMs), static_cast<double>(rates.writerBytesPerSecond) / kMiB,
            static_cast<double>(rates.encoderBytesPerSecond) / kMiB, rates.busyPermille / 10u, rates.busyPermille % 10u,
            static_cast<double>(window.maxWriteUs) / 1000.0,
            writerBlockedOnOutput ? "The output target (disk or network share) is not keeping up."
                                  : "The writer was mostly idle; its thread is not being serviced.");
        return;
    }
    DLL_Log(
        "[VideoEncoder] Mux write queue recovered: %u%% (%.1f MB) after a %llums episode that peaked at %.1f MB "
        "(band %u%%). Last %llums: writer %.2f MB/s vs encoder %.2f MB/s, writer busy in writes %u.%u%%, slowest "
        "write %.1fms",
        update.fillPermille / 10u, static_cast<double>(queuedBytes) / kMiB,
        static_cast<unsigned long long>(update.episodeDurationMs), static_cast<double>(update.episodePeakBytes) / kMiB,
        update.bandPermille / 10u, static_cast<unsigned long long>(window.windowMs),
        static_cast<double>(rates.writerBytesPerSecond) / kMiB, static_cast<double>(rates.encoderBytesPerSecond) / kMiB,
        rates.busyPermille / 10u, rates.busyPermille % 10u, static_cast<double>(window.maxWriteUs) / 1000.0);
}

void VideoEncoder::ObserveMuxWrite(size_t packetBytes, uint64_t writeUs) {
    muxWriterActivity.EndWrite(packetBytes, writeUs);
    if (!ce::mux::IsSlowMuxWrite(writeUs)) {
        return;
    }
    const uint64_t nowMs = GetTickCount64();
    if (!ce::mux::ShouldLogSlowMuxWrite(nowMs, lastSlowMuxWriteLogMs)) {
        ++suppressedSlowMuxWrites;
        return;
    }
    constexpr double kMiB = 1024.0 * 1024.0;
    DLL_Log(
        "[VideoEncoder] WARNING: Mux write blocked for %.1fms (%zu bytes; queue %.1f/%.1f MB; %u further slow "
        "write(s) since the last report). The output target stalled.",
        static_cast<double>(writeUs) / 1000.0, packetBytes,
        static_cast<double>(currentQueueBytes.load(std::memory_order_relaxed)) / kMiB,
        static_cast<double>(ActiveQueueLimitBytes()) / kMiB, suppressedSlowMuxWrites);
    lastSlowMuxWriteLogMs = nowMs;
    suppressedSlowMuxWrites = 0;
}

void VideoEncoder::PublishRuntimeState() {
    if (!pSharedMem) {
        return;
    }

    uint32_t flags = 0;
    uint64_t nowMs = GetTickCount64();

    constexpr uint64_t kOverloadHoldMs = 1000;
    uint64_t encTick = lastEncoderOverloadTickMs.load(std::memory_order_relaxed);
    uint64_t muxTick = lastMuxOverloadTickMs.load(std::memory_order_relaxed);

    if (encTick != 0 && (nowMs - encTick) <= kOverloadHoldMs) {
        flags |= ce::capture_policy::kEncoderOverloadFlagEncoder;
    }
    if (pSharedMem->runtimeState.encoderBottlenecked.load(std::memory_order_relaxed) != 0) {
        flags |= ce::capture_policy::kEncoderOverloadFlagEncoder;
    }
    if (muxTick != 0 && (nowMs - muxTick) <= kOverloadHoldMs) {
        flags |= ce::capture_policy::kEncoderOverloadFlagMux;
    }

    const double encodeMs = static_cast<double>(std::max<int64_t>(lastEncodeTimeUs, 0)) / 1000.0;
    UpdateAdaptiveGpuThreadPriority(nowMs, encodeMs, (flags & ce::capture_policy::kEncoderOverloadFlagEncoder) != 0);
    const double sustainFps = ce::capture_policy::GetEncoderSustainableOutputFps(encodeMs);
    const uint32_t sustainFpsX100 =
        sustainFps > 0.0 ? static_cast<uint32_t>(std::clamp(sustainFps * 100.0, 0.0, 4294967295.0)) : 0u;
    auto publication = pSharedMem.Publish();
    if (!publication)
        return;
    publication->runtimeState.encoderOverloadFlags.store(flags, std::memory_order_relaxed);
    publication->runtimeState.encoderSustainFpsX100.store(sustainFpsX100, std::memory_order_relaxed);

    size_t qBytes = currentQueueBytes.load(std::memory_order_relaxed);
    uint32_t qBytes32 = (qBytes > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)qBytes;
    publication->runtimeState.muxQueueBytes.store(qBytes32, std::memory_order_relaxed);
    publication->runtimeState.muxQueuePackets.store(currentQueuePackets.load(std::memory_order_relaxed),
                                                   std::memory_order_relaxed);
    publication->runtimeState.muxQueuePeakBytes.store(peakQueueBytes.load(std::memory_order_relaxed),
                                                     std::memory_order_relaxed);
    publication->runtimeState.muxQueuePeakPackets.store(peakQueuePackets.load(std::memory_order_relaxed),
                                                       std::memory_order_relaxed);
    publication->runtimeState.muxBackpressureCount.store(muxBackpressureCount.load(std::memory_order_relaxed),
                                                        std::memory_order_relaxed);
    publication->runtimeState.muxBackpressureWaitUs.store(muxBackpressureWaitUs.load(std::memory_order_relaxed),
                                                         std::memory_order_relaxed);
    publication->runtimeState.muxBackpressureMaxWaitUs.store(muxBackpressureMaxWaitUs.load(std::memory_order_relaxed),
                                                            std::memory_order_relaxed);
    publication->runtimeState.packetDurationClamps.store(packetDurationClampCount.load(std::memory_order_relaxed),
                                                        std::memory_order_relaxed);
    publication->runtimeState.negativePtsCount.store(negativePtsCount.load(std::memory_order_relaxed),
                                                    std::memory_order_relaxed);
    publication->runtimeState.nonMonotonicPtsCount.store(nonMonotonicPtsCount.load(std::memory_order_relaxed),
                                                        std::memory_order_relaxed);
}
