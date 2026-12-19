#include "video_encoder_internal.h"

#include "common/logging/log_privacy.h"
#include "mediaengine/audio/audio_encoder.h"

#include <io.h>
#include <cerrno>

namespace {
constexpr uint64_t kOutputIoDeadlineMs = 15000;
// Refuse to start on a nearly-full volume, and stop cleanly during recording
// before the muxer runs out mid-cluster.
constexpr uint64_t kMinFreeBytesAtStart = 1024ull * 1024ull * 1024ull;
constexpr uint64_t kMinFreeBytesWhileRecording = 256ull * 1024ull * 1024ull;
constexpr uint64_t kDiskSpaceCheckIntervalMs = 5000;
}

std::string VideoEncoder::OutputTargetForLog() const {
    if (outputReservation) {
        return ce::privacy::CollapsePathForLog(outputReservation.Utf8Path());
    }
    return outputFilename.empty() ? std::string("<unset>") : ce::privacy::CollapsePathForLog(outputFilename);
}

void VideoEncoder::ArmOutputIoDeadline() {
    outputIoDeadlineMs.store(GetTickCount64() + kOutputIoDeadlineMs, std::memory_order_release);
}

void VideoEncoder::ClearOutputIoDeadline() {
    outputIoDeadlineMs.store(0, std::memory_order_release);
}

void VideoEncoder::SetWriterFinalizePhase(uint32_t phase) {
    writerFinalizePhase.store(phase, std::memory_order_release);
    writerProgressCount.fetch_add(1, std::memory_order_release);
}

void VideoEncoder::RegisterOutputIoThread() {
    std::lock_guard<std::mutex> lock(outputIoCancelMutex);
    if (outputIoThread) {
        CloseHandle(outputIoThread);
        outputIoThread = nullptr;
    }
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &outputIoThread, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
}

void VideoEncoder::UnregisterOutputIoThread() {
    std::lock_guard<std::mutex> lock(outputIoCancelMutex);
    if (outputIoThread) {
        CloseHandle(outputIoThread);
        outputIoThread = nullptr;
    }
}

bool VideoEncoder::CancelExpiredOutputIo(const char* context) {
    const uint64_t deadline = outputIoDeadlineMs.load(std::memory_order_acquire);
    if (deadline == 0 || GetTickCount64() < deadline) {
        return false;
    }
    outputIoAbort.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> lock(outputIoCancelMutex);
    if (outputIoThread) {
        CancelSynchronousIo(outputIoThread);
    }
    DLL_Log("[VideoEncoder] Output IO deadline expired (%s)", context ? context : "unknown");
    return true;
}

void VideoEncoder::ConfigureLiveMuxTimestampOffset() {
}

int VideoEncoder::InterruptOutputIo(void* opaque) {
    auto* self = static_cast<VideoEncoder*>(opaque);
    if (!self) {
        return 0;
    }
    if (self->outputIoAbort.load(std::memory_order_acquire)) {
        return 1;
    }
    const uint64_t deadline = self->outputIoDeadlineMs.load(std::memory_order_acquire);
    if (deadline != 0 && GetTickCount64() >= deadline) {
        return 1;
    }
    // Disk-space guard. A full volume kills the muxer mid-cluster, so stop the
    // output IO through the same clean-abort path the deadline uses and let
    // finalization keep what was written. Throttled; a failed query (network
    // volume, denied path) simply means no guard.
    const uint64_t now = GetTickCount64();
    uint64_t lastCheck = self->lastDiskSpaceCheckMs.load(std::memory_order_relaxed);
    if (now - lastCheck >= kDiskSpaceCheckIntervalMs &&
        self->lastDiskSpaceCheckMs.compare_exchange_strong(lastCheck, now, std::memory_order_relaxed)) {
        if (self->outputReservation) {
            ULARGE_INTEGER freeBytes{};
            if (GetDiskFreeSpaceExW(self->outputReservation.Path().parent_path().c_str(), &freeBytes, nullptr,
                                   nullptr) &&
                freeBytes.QuadPart < kMinFreeBytesWhileRecording) {
                self->outputIoAbort.store(true, std::memory_order_release);
                DLL_Log("[VideoEncoder] Output volume is nearly full (%llu MB free); aborting output IO so the "
                        "recording can be finalized",
                        static_cast<unsigned long long>(freeBytes.QuadPart / (1024ull * 1024ull)));
                return 1;
            }
        }
    }
    return 0;
}

int VideoEncoder::OpenOutputIo(AVDictionary** ) {
    if (!fmtCtx) {
        return AVERROR(EINVAL);
    }
    if (outputReservation) {
        ULARGE_INTEGER freeBytes{};
        if (GetDiskFreeSpaceExW(outputReservation.Path().parent_path().c_str(), &freeBytes, nullptr, nullptr) &&
            freeBytes.QuadPart < kMinFreeBytesAtStart) {
            DLL_Log("[VideoEncoder] Refusing to start: output volume has only %llu MB free (need at least %llu MB)",
                    static_cast<unsigned long long>(freeBytes.QuadPart / (1024ull * 1024ull)),
                    static_cast<unsigned long long>(kMinFreeBytesAtStart / (1024ull * 1024ull)));
            return AVERROR(ENOSPC);
        }
    }
    const std::filesystem::path stagingPath =
        outputReservation ? outputReservation.Path() : std::filesystem::path(outputFilename);
    ce::mux::ResilientOutputSink::Options opts;
    opts.onRefreshDeadline = [this]() {
        ArmOutputIoDeadline();
        writerProgressCount.fetch_add(1, std::memory_order_release);
    };
    opts.isAbortRequested = [this]() { return outputIoAbort.load(std::memory_order_acquire); };
    const int openErr = outputSink.Open(stagingPath, &fmtCtx->pb, std::move(opts));
    if (openErr < 0) {
        DLL_Log("[VideoEncoder] ResilientOutputSink::Open failed (%d); falling back to avio_open", openErr);
        const std::string target = outputReservation ? outputReservation.Utf8Path() : outputFilename;
        return avio_open(&fmtCtx->pb, target.c_str(), AVIO_FLAG_WRITE);
    }
    return 0;
}

int VideoEncoder::WriteInterleavedPacket(AVPacket* packet) {
    if (!fmtCtx || !packet) {
        return AVERROR(EINVAL);
    }
    if (replayBufferEnabled && packet->stream_index >= 0 &&
        static_cast<unsigned int>(packet->stream_index) < fmtCtx->nb_streams) {
        replayBuffer.PushPacket(packet, fmtCtx->streams[packet->stream_index]->time_base, stream ? stream->index : 0);
    }
    ArmOutputIoDeadline();
    const int ret = av_interleaved_write_frame(fmtCtx, packet);
    ClearOutputIoDeadline();
    writerProgressCount.fetch_add(1, std::memory_order_release);
    return ret;
}

void VideoEncoder::ConfigureReplayBuffer(bool enabled, int durationSeconds, int maxMemoryMb) {
    replayBufferEnabled = enabled;
    replayBuffer.Configure(durationSeconds, maxMemoryMb);
    if (!enabled) {
        replayBuffer.Clear();
    }
}

bool VideoEncoder::SaveInstantReplay(const std::string& outputPath, std::string* errorOut) const {
    if (!replayBufferEnabled) {
        if (errorOut) {
            *errorOut = "Instant Replay is not enabled";
        }
        return false;
    }
    return replayBuffer.SaveToFile(outputPath, savedConfig.container, errorOut);
}

int VideoEncoder::CloseOutputIo() {
    if (!fmtCtx) {
        return 0;
    }
    if (outputSink.IsOpen()) {
        const int ret = outputSink.Close(&fmtCtx->pb);
        if (outputSink.HasPendingSpool()) {
            outputSpoolDegraded.store(true, std::memory_order_release);
        }
        return ret;
    }
    if (fmtCtx->pb) {
        return avio_closep(&fmtCtx->pb);
    }
    return 0;
}

void VideoEncoder::CheckLocalOutputSpoolHealth() {
    if (outputSink.SpoolExhausted() || outputSink.IsSpooling()) {
        outputSpoolDegraded.store(true, std::memory_order_release);
    }
}

void VideoEncoder::RequestOutputFailure(const char* operation, int errorCode) {
    muxOutputErrorCount.fetch_add(1, std::memory_order_relaxed);
    if (liveOutput) {
        RequestLiveOutputFailure(operation, errorCode);
    } else {
        RequestLocalOutputFailure(operation, errorCode);
    }
}

void VideoEncoder::RequestLiveOutputFailure(const char* operation, int errorCode) {
    liveOutputFailed.store(true, std::memory_order_release);
    RequestLocalOutputFailure(operation, errorCode);
}

void VideoEncoder::RequestLocalOutputFailure(const char* operation, int errorCode) {
    DLL_Log("[VideoEncoder] Output IO error during %s: %d", operation ? operation : "unknown", errorCode);
}

size_t VideoEncoder::ActiveQueueLimitBytes() const {
    return liveOutput ? liveQueueLimitBytes : MAX_QUEUE_BYTES;
}
